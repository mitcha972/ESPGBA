/* Emulator initialization and allocations for the PocketGBA frontend. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "common.h"
#include "sound.h"
#include "audio_output.h"
#include "gba_memory.h"
#include "libretro.h"
#include "config.h"
#include "display.h"
#include "emulator.h"
#include "console.h"
#include "buttons.h"
#include "ui.h"
#include "rom.h"
#include "progress.h"
#include "esp_rom_crc.h"

#ifndef HAVE_DYNAREC
#error "This frontend requires the existing Xtensa dynarec (GBAJIT=1)."
#endif
#include "xjit_exec.h"
int dynarec_enable = 1;
extern u32 xt_exec_delta;
extern u8 *rom_translation_cache, *ram_translation_cache;
extern u8 *rom_translation_ptr, *ram_translation_ptr;
extern u32 gamepak_buffer_count;
extern size_t (*gamepak_fread)(void *buffer, size_t length, FILE *fp);
u32 execute_arm_translate(u32 cycles);
void gbsp_render_start(void);
void gbsp_rvram_alloc(void);
void gbsp_render_sync(void);

u32 idle_loop_target_pc = 0xFFFFFFFF;
u32 translation_gate_target_pc[MAX_TRANSLATION_GATES];
u32 translation_gate_targets = 0;
boot_mode selected_boot_mode = boot_game;
u32 skip_next_frame = 0;
int sprite_limit = 1;
gbsp_memory_t *gbsp_memory;
void netpacket_poll_receive(void) {}
void netpacket_send(uint16_t client_id, const void *buf, size_t len) {}
void set_fastforward_override(bool fastforward) {}
void gbsp_display_poll(void) {}

static uint16_t serial_buttons, physical_buttons;
static int16_t input_cb(unsigned port, unsigned device, unsigned index, unsigned id)
{
    return id == RETRO_DEVICE_ID_JOYPAD_MASK ? serial_buttons | physical_buttons : 0;
}

/* A paused ROM-cache block provides 1 MiB without shrinking gameplay caches:
 * [416 KiB core][128 KiB cartridge save][75 KiB frame][gap][300 KiB menu]. */
#define SNAPSHOT_BACKUP_OFFSET GBA_STATE_MEM_SIZE
#define SNAPSHOT_FRAME_OFFSET (SNAPSHOT_BACKUP_OFFSET + 128 * 1024)
#define SNAPSHOT_SIZE (SNAPSHOT_FRAME_OFFSET + 240 * 160 * 2)
#define SNAPSHOT_SCHEMA (GBA_STATE_VERSION ^ 0x50470001u)
#define MENU_CANVAS_OFFSET 0xa0000
_Static_assert(SNAPSHOT_SIZE <= MENU_CANVAS_OFFSET, "Snapshot overlaps menu canvas");
_Static_assert(MENU_CANVAS_OFFSET + LCD_WIDTH * LCD_HEIGHT * 2 <= 1024 * 1024, "Menu exceeds borrowed cache");
static unsigned serial_button_frames;
static bool paused, delete_confirm;
static uint8_t *menu_scratch;
static unsigned menu_selected;
static char menu_notice[80] = "PAUSED";
static uint32_t battery_crc;
static progress_key_t game_key;
static esp_err_t save_storage_error;
static const char *menu_items[] = {"RESUME GAME", "SAVE STATE", "LOAD STATE", "SAVE AND EXIT", "EXIT TO LIBRARY", "DELETE SAVED STATE"};
typedef enum { ACTION_NONE, ACTION_MENU, ACTION_UP, ACTION_DOWN, ACTION_SELECT,
    ACTION_RESUME, ACTION_SAVE, ACTION_LOAD, ACTION_SAVE_EXIT, ACTION_EXIT, ACTION_DELETE, ACTION_BACK } menu_action_t;
static menu_action_t menu_action;

static void print_status(const char *label, const uint16_t *screen)
{
    printf("%s frame=%lu ticks=%lu ram=%08lx backup=%08lx screen=%08lx\n", label,
        (unsigned long)frame_counter, (unsigned long)cpu_ticks,
        (unsigned long)esp_rom_crc32_le(0, ewram, 0x40000),
        (unsigned long)esp_rom_crc32_le(0, gamepak_backup, sizeof(gamepak_backup)),
        (unsigned long)esp_rom_crc32_le(0, (const uint8_t *)screen, 240 * 160 * 2));
}
static void render_options(void)
{
    uint16_t *canvas = (uint16_t *)(menu_scratch + MENU_CANVAS_OFFSET);
    ui_rect(canvas, 0, 0, 480, 320, 0x18e5);
    ui_text(canvas, 20, 14, "GAME OPTIONS", 3, 0xffff, 25);
    ui_text(canvas, 20, 46, rom_get_info()->name, 1, 0xad75, 72);
    progress_space_t space; progress_space(&space);
    char line[80];
    snprintf(line, sizeof(line), "SAVE STORAGE: %.2f / %.2f MIB FREE", space.free / 1048576.0, space.capacity / 1048576.0);
    ui_text(canvas, 20, 66, line, 1, 0xc7ee, 72);
    for (unsigned i = 0; i < sizeof(menu_items) / sizeof(menu_items[0]); i++) {
        bool selected = i == menu_selected;
        ui_rect(canvas, 16, 82 + i * 26, 448, 23, selected ? 0x5a70 : 0x2968);
        if (selected) ui_rect(canvas, 16, 82 + i * 26, 4, 23, 0xc7ee);
        bool disabled = (i == 2 || i == 5) && !progress_exists(game_key, PROGRESS_STATE);
        ui_text(canvas, 30, 87 + i * 26, menu_items[i], 2, disabled ? 0x7bef : selected ? 0xc7ee : 0xffff, 34);
    }
    ui_text(canvas, 20, 245, menu_notice, 1, 0xc7ee, 72);
    ui_rect(canvas, 0, 274, 480, 46, 0x2968);
    ui_text(canvas, 20, 283, "UP/DOWN MOVE / A SELECT / B BACK / CENTER RESUME", 1, 0xffff, 72);
    ui_text(canvas, 20, 302, "SERIAL: W/S + ENTER MOVE / ENTER SELECT", 1, 0xad75, 72);
    display_draw_ui(canvas);
    printf("OPTIONS: selected=%u %s; state=%s; %s\n", menu_selected + 1, menu_items[menu_selected],
        progress_exists(game_key, PROGRESS_STATE) ? "saved" : "none", menu_notice);
}
static bool pause_game(void)
{
    if (paused) return true;
    gbsp_render_sync();
    display_pause();
    menu_scratch = gamepak_borrow_block();
    if (!menu_scratch) { display_resume(); printf("Cannot open options: no cache scratch buffer.\n"); return false; }
    paused = true; physical_buttons = serial_buttons = serial_button_frames = 0;
    buttons_block_held();
    menu_selected = 0; delete_confirm = false;
    snprintf(menu_notice, sizeof(menu_notice), save_storage_error == ESP_OK ? "PAUSED / ONE STATE PER GAME" : "SAVE STORAGE UNAVAILABLE / CHECK SERIAL");
    render_options();
    return true;
}
static void resume_game(const uint16_t *screen)
{
    /* Restore every borrowed ROM page before allowing another CPU frame. */
    gamepak_return_block(); menu_scratch = NULL;
    display_draw_paused_frame(screen); display_resume(); paused = false;
    buttons_block_held(); physical_buttons = 0;
    printf("GAME RESUMED; type menu + Enter for options.\n");
}
static const char *save_error_text(esp_err_t err)
{
    if (err == ESP_ERR_NOT_FOUND) return "NO SAVED STATE FOR THIS GAME";
    if (err == ESP_ERR_NO_MEM) return "SAVE STORAGE FULL / PREVIOUS SAVE KEPT";
    if (err == ESP_ERR_INVALID_CRC) return "SAVE CORRUPTED / GAME NOT CHANGED";
    if (err == ESP_ERR_INVALID_SIZE) return "SAVE INCOMPATIBLE / GAME NOT CHANGED";
    return "SAVE FAILED / CHECK SERIAL LOG";
}
static esp_err_t save_battery(void)
{
    uint32_t crc = esp_rom_crc32_le(0, gamepak_backup, sizeof(gamepak_backup));
    if (crc == battery_crc) return ESP_OK;
    esp_err_t err = progress_put(game_key, PROGRESS_BATTERY, 1, gamepak_backup, sizeof(gamepak_backup));
    if (err == ESP_OK) { battery_crc = crc; printf("CARTRIDGE SAVE STORED crc=%08lx\n", (unsigned long)crc); }
    return err;
}
static esp_err_t save_snapshot(const uint16_t *screen)
{
    snprintf(menu_notice, sizeof(menu_notice), "SAVING / DO NOT UNPLUG"); render_options();
    memset(menu_scratch, 0, SNAPSHOT_SIZE);
    gba_save_state(menu_scratch);
    memcpy(menu_scratch + SNAPSHOT_BACKUP_OFFSET, gamepak_backup, sizeof(gamepak_backup));
    memcpy(menu_scratch + SNAPSHOT_FRAME_OFFSET, screen, 240 * 160 * 2);
    esp_err_t err = progress_put(game_key, PROGRESS_STATE, SNAPSHOT_SCHEMA, menu_scratch, SNAPSHOT_SIZE);
    if (err == ESP_OK) {
        print_status("STATE_SAVED", screen);
        /* The state contains cartridge RAM too. Also persist native in-game
         * saves for a normal fresh boot, without requiring Load State. */
        esp_err_t battery = save_battery();
        if (battery != ESP_OK) printf("Cartridge save: %s (included in saved state).\n", esp_err_to_name(battery));
    }
    return err;
}
static esp_err_t load_snapshot(uint16_t *screen)
{
    snprintf(menu_notice, sizeof(menu_notice), "LOADING SAVED PROGRESS"); render_options();
    esp_err_t err = progress_get(game_key, PROGRESS_STATE, SNAPSHOT_SCHEMA, menu_scratch, SNAPSHOT_SIZE);
    if (err != ESP_OK) return err; /* Never apply a partial or corrupt read. */
    if (!gba_load_state(menu_scratch)) {
        printf("Core rejected state; restarting safely to library.\n"); esp_restart();
    }
    memcpy(gamepak_backup, menu_scratch + SNAPSHOT_BACKUP_OFFSET, sizeof(gamepak_backup));
    memcpy(screen, menu_scratch + SNAPSHOT_FRAME_OFFSET, 240 * 160 * 2);
    print_status("STATE_LOADED", screen);
    return ESP_OK;
}
static void navigate_buttons(uint16_t pressed)
{
    button_nav_t nav = buttons_navigation(pressed);
    if (nav == BUTTON_NAV_OPTIONS) menu_action = paused ? ACTION_RESUME : ACTION_MENU;
    else if (paused) {
        if (nav == BUTTON_NAV_UP) menu_action = ACTION_UP;
        if (nav == BUTTON_NAV_DOWN) menu_action = ACTION_DOWN;
        if (nav == BUTTON_NAV_CONFIRM) menu_action = ACTION_SELECT;
        if (nav == BUTTON_NAV_BACK) menu_action = ACTION_BACK;
    }
}

static void game_command(const char *line)
{
    if (!strcmp(line, "menu") || !strcmp(line, "m")) menu_action = ACTION_MENU;
    else if (!strcmp(line, "resume")) menu_action = ACTION_RESUME;
    else if (!strcmp(line, "save")) menu_action = ACTION_SAVE;
    else if (!strcmp(line, "load")) menu_action = ACTION_LOAD;
    else if (!strcmp(line, "saveexit")) menu_action = ACTION_SAVE_EXIT;
    else if (!strcmp(line, "exit")) menu_action = ACTION_EXIT;
    else if (!strcmp(line, "delete-state")) menu_action = ACTION_DELETE;
    else if (paused && (!strcmp(line, "w") || !strcmp(line, "up"))) menu_action = ACTION_UP;
    else if (paused && (!strcmp(line, "s") || !strcmp(line, "down"))) menu_action = ACTION_DOWN;
    else if (paused && !*line) menu_action = ACTION_SELECT;
    else if (!strncmp(line, "press ", 6)) {
        uint16_t button = buttons_named(line + 6);
        if (!button) {
            printf("Unknown key. Use press a/b/c/d/start/select/up/down/left/right/options (l/r/center also work).\n");
            return;
        }
        if (paused || button == BUTTON_BIT(APP_BUTTON_OPTIONS)) {
            navigate_buttons(button);
            printf("KEY: %s (menu control)\n", line + 6);
        } else {
            serial_buttons = buttons_joypad(button); serial_button_frames = 8;
            printf("KEY: %s (8 frames)\n", line + 6);
        }
    } else if (!strcmp(line, "keys")) {
        printf("INPUT: gba=%04x serial=%04x physical=%04x\n",
            (unsigned)read_ioreg(REG_P1) & 0x3ff, (unsigned)serial_buttons, (unsigned)physical_buttons);
    } else if (!strcmp(line, "status")) {
        print_status(paused ? "PAUSED_STATUS" : "GAME_STATUS", gba_screen_pixels);
    } else printf("Game commands: menu, resume, save, load, saveexit, exit, status, keys, press BUTTON (all + Enter).\n");
}
static void apply_action(uint16_t *screen)
{
    menu_action_t action = menu_action; menu_action = ACTION_NONE;
    if (action == ACTION_NONE) return;
    if (action == ACTION_BACK) {
        if (!paused) return;
        if (delete_confirm) {
            delete_confirm = false;
            snprintf(menu_notice, sizeof(menu_notice), "DELETE CANCELED / STATE KEPT");
            render_options(); return;
        }
        action = ACTION_RESUME;
    }
    if (action == ACTION_RESUME) { if (paused) resume_game(screen); return; }
    if (!pause_game()) return;
    if (action == ACTION_UP || action == ACTION_DOWN) {
        menu_selected = (menu_selected + (action == ACTION_UP ? 5 : 1)) % 6;
        if (delete_confirm) snprintf(menu_notice, sizeof(menu_notice), "DELETE CANCELED / STATE KEPT");
        delete_confirm = false; render_options(); return;
    }
    if (action == ACTION_MENU) return;
    if (action == ACTION_SELECT) {
        static const menu_action_t choices[] = {ACTION_RESUME, ACTION_SAVE, ACTION_LOAD, ACTION_SAVE_EXIT, ACTION_EXIT, ACTION_DELETE};
        action = choices[menu_selected];
    }
    if (action == ACTION_RESUME) { resume_game(screen); return; }
    esp_err_t err = ESP_OK;
    if (action == ACTION_DELETE && !delete_confirm) {
        delete_confirm = true; menu_selected = 5;
        snprintf(menu_notice, sizeof(menu_notice), "DELETE STATE? A/ENTER CONFIRMS / B/UP CANCELS"); render_options(); return;
    }
    delete_confirm = false;
    if (action == ACTION_DELETE) err = progress_delete(game_key, PROGRESS_STATE);
    if (action == ACTION_SAVE || action == ACTION_SAVE_EXIT) err = save_snapshot(screen);
    if (action == ACTION_LOAD) err = load_snapshot(screen);
    if (action == ACTION_EXIT) err = save_battery();
    if (err != ESP_OK) {
        snprintf(menu_notice, sizeof(menu_notice), "%s", save_error_text(err));
        printf("SAVE ERROR: %s\n", esp_err_to_name(err)); render_options(); return;
    }
    if (action == ACTION_EXIT || action == ACTION_SAVE_EXIT) {
        printf("EXITING TO LIBRARY; progress committed.\n"); esp_restart();
    }
    snprintf(menu_notice, sizeof(menu_notice), "%s", action == ACTION_LOAD ? "STATE LOADED / RESUME WHEN READY" :
        action == ACTION_DELETE ? "STATE DELETED / CARTRIDGE SAVE KEPT" : "STATE SAVED / RESUME WHEN READY");
    render_options();
}

static void startup_failed(const char *reason)
{
    ESP_LOGE("emulator", "%s; rebooting to home screen", reason);
    esp_restart();
}

static size_t read_rom_padded(void *buffer, size_t length, FILE *fp)
{
    /* gpSP rounds to 32 KiB pages and reads 1 MiB blocks. Keep the VFS file
     * size exact, but deterministically pad the final short page for the core. */
    size_t count = fread(buffer, 1, length, fp);
    if (ferror(fp)) {
        startup_failed("ROM flash read failed");
    }
    if (count < length) {
        memset((uint8_t *)buffer + count, 0xff, length - count);
    }
    return count;
}

static void run(void *arg)
{
    int16_t *audio;
    uint16_t *screen = heap_caps_malloc(GBA_SCREEN_WIDTH * (GBA_SCREEN_HEIGHT + 1) * 2, MALLOC_CAP_SPIRAM);
    gbsp_memory = heap_caps_calloc(1, sizeof(*gbsp_memory), MALLOC_CAP_SPIRAM);
    if (!screen || !gbsp_memory) {
        startup_failed("No memory for framebuffer or core");
    }
    gba_screen_pixels = screen;
    libretro_supports_bitmasks = true;
    retro_set_input_state(input_cb);
    gbsp_render_start();

    /* Preserve executable PSRAM caches and allocation order before ROM caching. */
    static xj_exec_t jit;
    if (!xj_exec_alloc_psram(&jit, ROM_TRANSLATION_CACHE_SIZE + RAM_TRANSLATION_CACHE_SIZE)) {
        startup_failed("No memory for translation caches");
    }
    rom_translation_cache = jit.data;
    ram_translation_cache = jit.data + ROM_TRANSLATION_CACHE_SIZE;
    rom_translation_ptr = rom_translation_cache;
    ram_translation_ptr = ram_translation_cache;
    xt_exec_delta = jit.exec - (u32)(uintptr_t)jit.data;
    ESP_LOGI("emulator", "Xtensa dynarec enabled; translation caches %u KiB",
             (unsigned)((ROM_TRANSLATION_CACHE_SIZE + RAM_TRANSLATION_CACHE_SIZE) / 1024));
    init_gamepak_buffer();
    if (!gamepak_buffer_count) {
        startup_failed("No memory for ROM cache");
    }
    gamepak_fread = read_rom_padded;
    init_sound();
    audio_output_init();
    memset(gamepak_backup, 0xff, sizeof(gamepak_backup));
    if (load_gamepak(NULL, "/rom/game.gba", FEAT_DISABLE, FEAT_DISABLE, SERIAL_MODE_DISABLED) != 0) {
        startup_failed("ROM load failed");
    }
    reset_gba();
    gbsp_rvram_alloc();
    /* Keep the discarded audio scratch out of scarce internal RAM in home mode. */
    audio = heap_caps_malloc(2 * 2048 * sizeof(*audio), MALLOC_CAP_SPIRAM);
    if (!audio) startup_failed("No memory for audio scratch");
    console_init();
    buttons_init();
    game_key = (progress_key_t){.crc = rom_get_info()->crc, .size = rom_get_info()->size};
    save_storage_error = progress_init();
    if (save_storage_error != ESP_OK) ESP_LOGE("saves", "Storage unavailable: %s", esp_err_to_name(save_storage_error));
    /* Load cartridge RAM through scratch, so a failed CRC cannot partially
     * replace the live backup array. Save states are loaded explicitly. */
    uint8_t *scratch = gamepak_borrow_block();
    if (scratch) {
        esp_err_t loaded = progress_get(game_key, PROGRESS_BATTERY, 1, scratch, sizeof(gamepak_backup));
        if (loaded == ESP_OK) { memcpy(gamepak_backup, scratch, sizeof(gamepak_backup)); printf("CARTRIDGE SAVE LOADED\n"); }
        else if (loaded != ESP_ERR_NOT_FOUND) ESP_LOGW("saves", "Cartridge save: %s", esp_err_to_name(loaded));
        gamepak_return_block();
    }
    battery_crc = esp_rom_crc32_le(0, gamepak_backup, sizeof(gamepak_backup));
    printf("GAME READY: menu + Enter opens options; save/load/exit available; press start/a for input.\n");
    if (display_start_async() != ESP_OK) {
        ESP_LOGW("emulator", "No memory for background display; using synchronous fullscreen");
    }

    unsigned frame = 0, measured_frames = 0;
    uint64_t total_frames = 0;
    int64_t window_start = esp_timer_get_time(), next_frame = window_start;
    display_stats_t last_display;
    display_get_stats(&last_display);
    for (;;) {
        console_poll(game_command);
        buttons_state_t buttons = buttons_poll();
        physical_buttons = buttons_joypad(buttons.held);
        if (menu_action == ACTION_NONE) navigate_buttons(buttons.pressed);
        /* A held confirm must never activate a second item after a slow save. */
        if (paused && menu_action != ACTION_NONE) buttons_block_held();
        bool was_paused = paused;
        apply_action(screen);
        if (paused) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (was_paused) {
            window_start = next_frame = esp_timer_get_time(); measured_frames = 0;
            display_get_stats(&last_display);
        }
        update_input();
        if (serial_button_frames && !--serial_button_frames) serial_buttons = 0;
        rumble_frame_reset();
        clear_gamepak_stickybits();
        execute_arm_translate(execute_cycles);
        memset(audio, 0, 2 * 2048 * sizeof(*audio));
        size_t audio_frames = sound_read_samples(audio, 2048);
        audio_output_submit(audio, audio_frames);
        if (frame == 0) {
            display_draw_frame(screen);
        }
        frame = (frame + 1) % APP_DISPLAY_FRAME_INTERVAL;
        measured_frames++;
        total_frames++;
        int64_t now = esp_timer_get_time();
        if (now - window_start >= APP_FPS_LOG_INTERVAL_US) {
            double seconds = (now - window_start) / 1000000.0;
            display_stats_t current_display;
            display_get_stats(&current_display);
            uint32_t displayed_frames = current_display.frames - last_display.frames;
            uint64_t lcd_time = current_display.transfer_us - last_display.transfer_us;
            uint64_t audio_played, audio_dropped;
            audio_output_get_stats(&audio_played, &audio_dropped);
            ESP_LOGI("emulator", "FPS emulated=%.2f displayed=%.2f lcd_ms=%.2f frames=%llu audio_frames=%llu audio_dropped=%llu internal_free=%u psram_free=%u",
                     measured_frames / seconds, displayed_frames / seconds,
                     displayed_frames ? lcd_time / (1000.0 * displayed_frames) : 0.0,
                     (unsigned long long)total_frames,
                     (unsigned long long)audio_played,
                     (unsigned long long)audio_dropped,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            measured_frames = 0;
            last_display = current_display;
            window_start = now;
        }
        /* Pace near the real GBA video rate once LCD DMA no longer blocks the
         * core. Missed deadlines are dropped; never build an unbounded backlog. */
        next_frame += APP_EMULATOR_FRAME_US;
        if (now - next_frame > APP_EMULATOR_FRAME_US) {
            next_frame = now;
        }
        int64_t wait_us = next_frame - now;
        TickType_t wait_ticks = wait_us > 0 ? pdMS_TO_TICKS(wait_us / 1000) : 0;
        vTaskDelay(wait_ticks ? wait_ticks : 1);
    }
}

esp_err_t emulator_start(void)
{
    return xTaskCreatePinnedToCore(run, "gbajit", APP_EMULATOR_STACK_SIZE,
                                   NULL, APP_EMULATOR_PRIORITY, NULL,
                                   APP_EMULATOR_CORE) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
