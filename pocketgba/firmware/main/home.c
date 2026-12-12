/* Lightweight frontend for the existing gpSP core. No extra GUI framework. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "driver/uart_vfs.h"
#include "display.h"
#include "home.h"
#include "console.h"
#include "buttons.h"
#include "ui.h"
#include "rom.h"
#include "wifi.h"
#include "wifi_settings.h"
#include "web_server.h"

static uint16_t *canvas;
static rom_library_t library;
static unsigned selected;
static char notice[72] = "READY TO PLAY";
static wifi_status_t network;
#define rect(...) ui_rect(canvas, __VA_ARGS__)
#define text(...) ui_text(canvas, __VA_ARGS__)
static void render(void)
{
    const uint16_t bg = 0x18e5, panel = 0x2968, muted = 0xad75, white = 0xffff, lime = 0xc7ee;
    rect(0, 0, 480, 320, bg);
    text(20, 16, "POCKETGBA", 3, white, 20);
    text(324, 25, "GAME LIBRARY", 1, lime, 24);
    char s[96];
    snprintf(s, sizeof(s), "%u GAMES / %.2f MIB FREE", (unsigned)library.count, library.free / 1048576.0);
    text(20, 51, s, 1, muted, 70);
    rect(20, 67, 440, 4, panel);
    if (library.capacity) rect(20, 67, (uint64_t)440 * library.used / library.capacity, 4, lime);
    if (!library.count) {
        text(42, 117, "YOUR LIBRARY STARTS HERE", 2, white, 36);
        text(42, 151, "UPLOAD A .GBA GAME OVER WI-FI", 1, muted, 60);
    }
    unsigned start = selected / 4 * 4;
    for (unsigned i = start; i < library.count && i < start + 4; i++) {
        int y = 83 + (i - start) * 40;
        bool on = i == selected;
        rect(16, y, 448, 35, on ? 0x5a70 : panel);
        if (on) rect(16, y, 4, 35, lime);
        snprintf(s, sizeof(s), "%02u", (unsigned)library.games[i].id);
        text(27, y + 11, s, 2, on ? lime : muted, 2);
        char name[APP_ROM_NAME_LENGTH];
        memcpy(name, library.games[i].name, sizeof(name));
        size_t n = strlen(name); if (n > 4) name[n - 4] = 0;
        text(66, y + 7, name, 2, white, 31);
        snprintf(s, sizeof(s), "%.2f MIB", library.games[i].size / 1048576.0);
        text(66, y + 24, s, 1, muted, 30);
    }
    if (library.uploading) snprintf(s, sizeof(s), "UPLOADING %u%% / DO NOT RESET", library.upload_size ? (unsigned)((uint64_t)library.upload_written * 100 / library.upload_size) : 0);
    else snprintf(s, sizeof(s), "%s", library.locked ? "STORAGE LOCKED / RESET CONSOLE" : notice);
    text(20, 250, s, 1, lime, 72);
    rect(0, 270, 480, 50, panel);
    text(20, 280, "UP/DOWN MOVE / A OR START PLAY / CENTER SETTINGS", 1, white, 72);
    wifi_get_status(&network);
    snprintf(s, sizeof(s), "%s: %s", network.connected ? "WI-FI" : network.busy ? "CONNECTING" : "SETUP HOTSPOT",
        network.ip[0] ? network.ip : network.ssid);
    ui_text_case(canvas, 20, 299, s, 1, muted, 72);
    display_draw_ui(canvas);
}
static void print_library(void)
{
    printf("\nHOME: %u games; used=%lu free=%lu largest=%lu bytes%s\n", (unsigned)library.count,
        (unsigned long)library.used, (unsigned long)library.free, (unsigned long)library.largest_free,
        library.uploading ? " [uploading]" : "");
    for (unsigned i = 0; i < library.count; i++) printf("%c [%lu] %s (%lu bytes)\n", i == selected ? '>' : ' ',
        (unsigned long)library.games[i].id, library.games[i].name, (unsigned long)library.games[i].size);
    printf("HOME_HEAP internal_free=%u largest=%u stack_min=%u\n",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
    printf("Commands + Enter: w/up, s/down, run (or empty Enter), list, select ID, delete ID, help. Reset returns home.\n");
}
static void command(const char *line)
{
    bool was_settings = wifi_settings_active();
    if (wifi_settings_command(line, canvas)) {
        if (was_settings && !wifi_settings_active()) { render(); print_library(); }
        return;
    }
    if (!strncmp(line, "press ", 6)) {
        switch (buttons_navigation(buttons_named(line + 6))) {
        case BUTTON_NAV_UP: line = "up"; break;
        case BUTTON_NAV_DOWN: line = "down"; break;
        case BUTTON_NAV_CONFIRM: line = "run"; break;
        case BUTTON_NAV_OPTIONS: wifi_settings_open(canvas); return;
        default: printf("Library controls: press up/down/a/start.\n"); return;
        }
    }
    if (!strcmp(line, "w") || !strcmp(line, "up")) {
        if (library.count) selected = (selected + library.count - 1) % library.count;
    } else if (!strcmp(line, "s") || !strcmp(line, "down")) {
        if (library.count) selected = (selected + 1) % library.count;
    } else if (!strncmp(line, "select ", 7)) {
        uint32_t id;
        if (!rom_parse_id(line + 7, &id)) { printf("Invalid game ID. Use 1..%u.\n", ROM_MAX_GAMES); return; }
        for (unsigned i = 0; i < library.count; i++) if (library.games[i].id == id) selected = i;
    } else if (!strncmp(line, "delete ", 7)) {
        uint32_t id;
        if (!rom_parse_id(line + 7, &id)) { printf("Invalid game ID. Use 1..%u.\n", ROM_MAX_GAMES); return; }
        esp_err_t err = rom_delete(id);
        snprintf(notice, sizeof(notice), err == ESP_OK ? "GAME REMOVED" : "DELETE BLOCKED / CHECK SERIAL");
        printf("Delete %u: %s\n", (unsigned)id, esp_err_to_name(err));
    } else if (!*line || !strcmp(line, "run")) {
        if (library.count) {
            esp_err_t err = rom_request_game_boot(library.games[selected].id);
            if (err == ESP_OK) {
                snprintf(notice, sizeof(notice), "STARTING GAME / WI-FI WILL TURN OFF");
                render(); printf("Launching [%lu] %s\n", (unsigned long)library.games[selected].id, library.games[selected].name);
                web_server_stop(); wifi_stop(); esp_restart();
            }
            printf("Launch blocked: %s. Wait for any upload to finish.\n", esp_err_to_name(err));
        }
    } else if (strcmp(line, "list") && strcmp(line, "l") && strcmp(line, "help")) {
        printf("Unknown command: %s\n", line);
    }
    rom_get_library(&library);
    if (selected >= library.count) selected = 0;
    render(); print_library();
}
static void init_ui(void)
{
    canvas = heap_caps_malloc(LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    assert(canvas);
    display_init_home();
}
void home_storage_error(esp_err_t error)
{
    init_ui();
    rect(0, 0, 480, 320, 0x18e5);
    text(22, 30, "POCKETGBA", 3, 0xffff, 20);
    text(22, 105, "LIBRARY STORAGE ERROR", 2, 0xfbae, 35);
    text(22, 144, esp_err_to_name(error), 1, 0xffff, 70);
    text(22, 186, "NO GAME DATA WAS ERASED", 1, 0xc7ee, 70);
    text(22, 212, "CHECK SERIAL LOG BEFORE REPAIRING STORAGE", 1, 0xad75, 70);
    display_draw_ui(canvas);
    ESP_LOGE("home", "Storage initialization failed: %s. NVS/game data retained; automatic erase disabled.", esp_err_to_name(error));
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
void home_run(void)
{
    init_ui();
    ESP_ERROR_CHECK(wifi_start());
    ESP_ERROR_CHECK(web_server_start(xTaskGetCurrentTaskHandle()));
    console_init();
    buttons_init();
    rom_get_library(&library); render(); print_library();
    ESP_LOGI("home", "Ready; internal_free=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    unsigned polls = 0; wifi_get_status(&network); uint32_t wifi_revision = network.revision;
    for (;;) {
        wifi_poll();
        console_poll(command);
        buttons_state_t buttons = buttons_poll();
        bool was_settings = wifi_settings_active();
        if (was_settings) {
            wifi_settings_press(buttons.pressed);
            if (!wifi_settings_active()) { render(); print_library(); }
        } else switch (buttons_navigation(buttons.pressed)) {
        case BUTTON_NAV_UP: command("up"); break;
        case BUTTON_NAV_DOWN: command("down"); break;
        case BUTTON_NAV_CONFIRM: command("run"); break;
        case BUTTON_NAV_OPTIONS: wifi_settings_open(canvas); break;
        default: break;
        }
        wifi_settings_poll();
        if (web_server_take_launch()) {
            snprintf(notice, sizeof(notice), "STARTING GAME / WI-FI WILL TURN OFF"); render();
            printf("WEB_LAUNCH: restarting into the selected game.\n");
            web_server_stop(); wifi_stop(); esp_restart();
        }
        wifi_get_status(&network);
        if (network.revision != wifi_revision) {
            wifi_revision = network.revision;
            if (!wifi_settings_active()) render();
        }
        bool changed = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50)) != 0;
        if (changed || ++polls >= 20) {
            polls = 0;
            bool was_uploading = library.uploading;
            uint32_t old_count = library.count;
            rom_get_library(&library);
            if (selected >= library.count) selected = 0;
            if (changed || library.uploading || was_uploading || old_count != library.count) {
                if (!wifi_settings_active()) render();
                if (changed || old_count != library.count) print_library();
            }
        }
    }
}
