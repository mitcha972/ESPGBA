#include <string.h>

#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include "audio_output.h"
#include "config.h"

#define AUDIO_QUEUE_BYTES (16 * 1024)
#define AUDIO_CHUNK_FRAMES 256
#define AUDIO_TASK_STACK_SIZE 6144
#define AUDIO_TASK_PRIORITY (APP_LCD_TASK_PRIORITY + 1)

static const char *TAG = "audio";
static i2s_chan_handle_t tx_channel;
static StreamBufferHandle_t sample_queue;
static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
static uint64_t played_frames;
static uint64_t dropped_frames;
static int16_t audio_chunk[AUDIO_CHUNK_FRAMES * 2];

static void audio_task(void *arg)
{
    const size_t chunk_bytes = sizeof(audio_chunk);

    for (;;) {
        size_t received = 0;
        while (received < chunk_bytes) {
            received += xStreamBufferReceive(sample_queue,
                                             (uint8_t *)audio_chunk + received,
                                             chunk_bytes - received,
                                             portMAX_DELAY);
        }

        size_t written = 0;
        esp_err_t err = i2s_channel_write(tx_channel, audio_chunk, chunk_bytes,
                                          &written, portMAX_DELAY);
        if (err != ESP_OK || written != chunk_bytes) {
            ESP_LOGE(TAG, "I2S write failed: %s (%u/%u bytes)",
                     esp_err_to_name(err), (unsigned)written, (unsigned)chunk_bytes);
            portENTER_CRITICAL(&stats_lock);
            dropped_frames += AUDIO_CHUNK_FRAMES;
            portEXIT_CRITICAL(&stats_lock);
            continue;
        }

        portENTER_CRITICAL(&stats_lock);
        played_frames += AUDIO_CHUNK_FRAMES;
        portEXIT_CRITICAL(&stats_lock);
    }
}

void audio_output_init(void)
{
    sample_queue = xStreamBufferCreate(AUDIO_QUEUE_BYTES,
                                       AUDIO_CHUNK_FRAMES * 2 * sizeof(int16_t));
    ESP_ERROR_CHECK(sample_queue ? ESP_OK : ESP_ERR_NO_MEM);

    i2s_chan_config_t channel_config =
        I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    channel_config.dma_desc_num = 4;
    channel_config.dma_frame_num = AUDIO_CHUNK_FRAMES;
    ESP_ERROR_CHECK(i2s_new_channel(&channel_config, &tx_channel, NULL));

    i2s_std_config_t standard_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(APP_AUDIO_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = APP_AUDIO_BCLK_GPIO,
            .ws = APP_AUDIO_LRCLK_GPIO,
            .dout = APP_AUDIO_DOUT_GPIO,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_channel, &standard_config));
    ESP_ERROR_CHECK(i2s_channel_enable(tx_channel));

    BaseType_t task_created = xTaskCreatePinnedToCore(
        audio_task, "gba_audio", AUDIO_TASK_STACK_SIZE, NULL,
        AUDIO_TASK_PRIORITY, NULL, APP_LCD_TASK_CORE);
    ESP_ERROR_CHECK(task_created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_LOGI(TAG, "I2S output active: %u Hz, stereo, 16-bit",
             (unsigned)APP_AUDIO_SAMPLE_RATE_HZ);
}

void audio_output_submit(const int16_t *stereo_samples, size_t frames)
{
    size_t requested = frames * 2 * sizeof(*stereo_samples);
    size_t available = xStreamBufferSpacesAvailable(sample_queue);
    size_t send_bytes = requested < available ? requested : available;
    const size_t frame_bytes = 2 * sizeof(*stereo_samples);
    send_bytes -= send_bytes % frame_bytes;

    size_t accepted = send_bytes ? xStreamBufferSend(sample_queue, stereo_samples,
                                                     send_bytes, 0) : 0;
    if (accepted < requested) {
        portENTER_CRITICAL(&stats_lock);
        dropped_frames += (requested - accepted) / frame_bytes;
        portEXIT_CRITICAL(&stats_lock);
    }
}

void audio_output_get_stats(uint64_t *played, uint64_t *dropped)
{
    portENTER_CRITICAL(&stats_lock);
    *played = played_frames;
    *dropped = dropped_frames;
    portEXIT_CRITICAL(&stats_lock);
}
