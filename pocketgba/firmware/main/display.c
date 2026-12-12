/* Board-tested ILI9488 setup, with integer 2x scaling into the same DMA buffer. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_ili9488.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "config.h"
#include "display.h"
static esp_lcd_panel_handle_t lcd_panel;
static SemaphoreHandle_t lcd_done;
static uint16_t *lcd_buffer;
static int chunk_rows;
static uint16_t *frame_snapshot;
static SemaphoreHandle_t frame_free;
static TaskHandle_t lcd_task;
static bool lcd_paused;
static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
static display_stats_t display_stats;

static bool lcd_transfer_done(
    esp_lcd_panel_io_handle_t io,
    esp_lcd_panel_io_event_data_t *edata,
    void *user_ctx)
{
    BaseType_t task_woken = pdFALSE;

    xSemaphoreGiveFromISR(lcd_done, &task_woken);

    return task_woken == pdTRUE;
}

static void init_panel(int rows)
{
    /* Park the reserved SPI devices before clocking the shared bus. Their
     * touch/SD drivers are not installed yet. Add external CS pull-ups too. */
    ESP_ERROR_CHECK(gpio_set_level(APP_TOUCH_CS_GPIO, 1));
    ESP_ERROR_CHECK(gpio_set_level(APP_SD_CS_GPIO, 1));
    gpio_config_t idle_cs = {
        .pin_bit_mask = (1ULL << APP_TOUCH_CS_GPIO) | (1ULL << APP_SD_CS_GPIO),
        .mode = GPIO_MODE_OUTPUT, .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE, .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&idle_cs));
    chunk_rows = rows;
    lcd_done = xSemaphoreCreateBinary();
    assert(lcd_done);

    lcd_buffer = heap_caps_malloc(
        LCD_WIDTH * rows * sizeof(uint16_t),
        MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL
    );

    assert(lcd_buffer);

    spi_bus_config_t buscfg = {
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = APP_SPI_MISO_GPIO,
        .sclk_io_num = LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_WIDTH * rows * 3,
    };

    ESP_ERROR_CHECK(spi_bus_initialize(
        LCD_HOST,
        &buscfg,
        SPI_DMA_CH_AUTO
    ));

    esp_lcd_panel_io_handle_t io_handle = NULL;

    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = LCD_DC,
        .cs_gpio_num = LCD_CS,
        .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 1,
        .on_color_trans_done = lcd_transfer_done,
    };

    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
        (esp_lcd_spi_bus_handle_t)LCD_HOST,
        &io_config,
        &io_handle
    ));

    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 18,
    };

    ESP_ERROR_CHECK(esp_lcd_new_panel_ili9488(
        io_handle,
        &panel_config,
        LCD_WIDTH * rows,
        &lcd_panel
    ));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(lcd_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(lcd_panel));

    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(
        lcd_panel, true
    ));

    ESP_ERROR_CHECK(esp_lcd_panel_mirror(
        lcd_panel, true, false
    ));

    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(
        lcd_panel, true
    ));

    printf("LCD initialized\n");
}

void display_init(void) { init_panel(8); }
/* Wi-Fi needs internal RAM for authentication and packet buffers. A static
 * menu can use smaller transfers; the game still uses its original 8 rows. */
void display_init_home(void) { init_panel(2); }

static void lcd_send(
    int x, int y, int w, int h)
{
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(
        lcd_panel,
        x, y,
        x + w, y + h,
        lcd_buffer
    ));

    assert(xSemaphoreTake(
        lcd_done, pdMS_TO_TICKS(2000)
    ) == pdTRUE);
}

void display_fill(uint16_t color)
{
    for (int i = 0; i < LCD_WIDTH * chunk_rows; i++) {
        lcd_buffer[i] = color;
    }

    for (int y = 0; y < LCD_HEIGHT; y += chunk_rows) {
        lcd_send(0, y, LCD_WIDTH, chunk_rows);
    }
}

void display_draw_ui(const uint16_t *canvas)
{
    assert(!lcd_task || lcd_paused);
    for (int y = 0; y < LCD_HEIGHT; y += chunk_rows) {
        memcpy(lcd_buffer, canvas + y * LCD_WIDTH, LCD_WIDTH * chunk_rows * sizeof(uint16_t));
        lcd_send(0, y, LCD_WIDTH, chunk_rows);
    }
}

static void draw_scaled_frame(const uint16_t *screen)
{
    /* Four native rows become eight LCD rows. No full-size framebuffer or
     * interpolation: every original pixel becomes an exact 2x2 block. */
    for (int y = 0; y < 160; y += 4) {
        for (int row = 0; row < 4; row++) {
            const uint16_t *source = screen + (y + row) * 240;
            uint16_t *destination = lcd_buffer + row * 2 * LCD_WIDTH;
            for (int x = 0; x < 240; x++) {
                destination[x * 2] = source[x];
                destination[x * 2 + 1] = source[x];
            }
            memcpy(destination + LCD_WIDTH, destination, LCD_WIDTH * sizeof(uint16_t));
        }
        lcd_send(0, y * 2, LCD_WIDTH, 8);
    }
}

static void record_transfer(int64_t duration_us)
{
    portENTER_CRITICAL(&stats_lock);
    display_stats.frames++;
    display_stats.transfer_us += duration_us;
    portEXIT_CRITICAL(&stats_lock);
}

void display_pause(void)
{
    assert(!lcd_paused);
    if (lcd_task) assert(xSemaphoreTake(frame_free, pdMS_TO_TICKS(2000)) == pdTRUE);
    lcd_paused = true;
}
void display_resume(void)
{
    assert(lcd_paused);
    lcd_paused = false;
    if (lcd_task) xSemaphoreGive(frame_free);
}
void display_draw_paused_frame(const uint16_t *screen)
{
    assert(lcd_paused);
    draw_scaled_frame(screen);
}

static void display_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int64_t start = esp_timer_get_time();
        draw_scaled_frame(frame_snapshot);
        record_transfer(esp_timer_get_time() - start);
        /* The emulator cannot overwrite the snapshot until all DMA chunks
         * complete. While busy, new frames are dropped instead of queued. */
        xSemaphoreGive(frame_free);
    }
}

esp_err_t display_start_async(void)
{
    if (lcd_task) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Allocate AFTER gpSP/JIT/ROM caches so their working allocation order and
     * sizes are preserved. Only one native-size snapshot is needed (75 KiB). */
    frame_snapshot = heap_caps_malloc(240 * 160 * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    frame_free = xSemaphoreCreateBinary();
    if (!frame_snapshot || !frame_free ||
        xTaskCreatePinnedToCore(display_task, "gba_lcd", APP_LCD_TASK_STACK_SIZE,
                                NULL, APP_LCD_TASK_PRIORITY, &lcd_task,
                                APP_LCD_TASK_CORE) != pdPASS) {
        if (frame_snapshot) heap_caps_free(frame_snapshot);
        if (frame_free) vSemaphoreDelete(frame_free);
        frame_snapshot = NULL;
        frame_free = NULL;
        lcd_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(frame_free);
    ESP_LOGI("display", "480x320 fullscreen; background LCD transfers, 75 KiB snapshot");
    return ESP_OK;
}

void display_draw_frame(const uint16_t *screen)
{
    assert(!lcd_paused);
    if (lcd_task) {
        if (xSemaphoreTake(frame_free, 0) == pdTRUE) {
            memcpy(frame_snapshot, screen, 240 * 160 * sizeof(uint16_t));
            xTaskNotifyGive(lcd_task);
        }
        return;
    }
    int64_t start = esp_timer_get_time();
    draw_scaled_frame(screen);
    record_transfer(esp_timer_get_time() - start);
}

void display_get_stats(display_stats_t *stats)
{
    portENTER_CRITICAL(&stats_lock);
    *stats = display_stats;
    portEXIT_CRITICAL(&stats_lock);
}

