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
#include "emulator_ui_palette.h"
#include "rom.h"
#include "progress.h"
#include "wifi.h"
#include "wifi_settings.h"
#include "web_server.h"

static uint16_t *canvas;
static rom_library_t library;
static unsigned selected;
static bool saves_tab, item_menu, delete_confirm;
static unsigned menu_selected;
static char notice[72] = "READY TO PLAY";
static wifi_status_t network;
#define rect(...) ui_rect(canvas, __VA_ARGS__)
#define text(...) ui_text(canvas, __VA_ARGS__)
static unsigned visible_count(void)
{
    if (!saves_tab) return library.count;
    unsigned count = 0;
    for (unsigned i = 0; i < library.count; i++)
        if (progress_exists((progress_key_t){library.games[i].crc, library.games[i].size}, PROGRESS_STATE)) count++;
    return count;
}
static int game_index_at(unsigned row)
{
    if (!saves_tab) return row < library.count ? (int)row : -1;
    for (unsigned i = 0; i < library.count; i++) {
        if (progress_exists((progress_key_t){library.games[i].crc, library.games[i].size}, PROGRESS_STATE)) {
            if (!row--) return (int)i;
        }
    }
    return -1;
}
static void clamp_selection(void)
{
    unsigned count = visible_count();
    if (selected >= count) selected = count ? count - 1 : 0;
}
static void render(void)
{
    const uint16_t bg = EMULATOR_UI_BACKGROUND, panel = EMULATOR_UI_PANEL;
    const uint16_t muted = EMULATOR_UI_MUTED, white = EMULATOR_UI_TEXT, lime = EMULATOR_UI_ACCENT;
    rect(0, 0, 480, 320, bg);
    text(20, 16, "POCKETGBA", 3, white, 20);
    rect(264, 14, 84, 24, saves_tab ? panel : EMULATOR_UI_SELECTED);
    rect(350, 14, 110, 24, saves_tab ? EMULATOR_UI_SELECTED : panel);
    text(269, 22, "GAME LIBRARY", 1, saves_tab ? muted : lime, 12);
    text(357, 22, "SAVED GAMES", 1, saves_tab ? lime : muted, 11);
    char s[96];
    snprintf(s, sizeof(s), "%u %s / %.2f MIB FREE", (unsigned)visible_count(), saves_tab ? "SAVES" : "GAMES", library.free / 1048576.0);
    text(20, 51, s, 1, muted, 70);
    rect(20, 67, 440, 4, panel);
    if (library.capacity) rect(20, 67, (uint64_t)440 * library.used / library.capacity, 4, lime);
    unsigned count = visible_count();
    if (!count) {
        text(42, 117, saves_tab ? "NO SAVED GAMES YET" : "YOUR LIBRARY STARTS HERE", 2, white, 36);
        text(42, 151, saves_tab ? "SAVE A STATE WHILE PLAYING" : "UPLOAD A .GBA GAME OVER WI-FI", 1, muted, 60);
    }
    unsigned start = selected / 4 * 4;
    for (unsigned i = start; i < count && i < start + 4; i++) {
        int game_index = game_index_at(i);
        if (game_index < 0) continue;
        const rom_info_t *game = &library.games[game_index];
        int y = 83 + (i - start) * 40;
        bool on = i == selected;
        rect(16, y, 448, 35, on ? EMULATOR_UI_SELECTED : panel);
        if (on) rect(16, y, 4, 35, lime);
        snprintf(s, sizeof(s), "%02u", (unsigned)game->id);
        text(27, y + 11, s, 2, on ? lime : muted, 2);
        char name[APP_ROM_NAME_LENGTH];
        memcpy(name, game->name, sizeof(name));
        size_t n = strlen(name); if (n > 4) name[n - 4] = 0;
        text(66, y + 7, name, 2, on ? lime : white, 31);
        if (saves_tab) snprintf(s, sizeof(s), "SAVED STATE");
        else snprintf(s, sizeof(s), "%.2f MIB", game->size / 1048576.0);
        text(66, y + 24, s, 1, muted, 30);
    }
    if (item_menu || delete_confirm) {
        int game_index = game_index_at(selected);
        if (game_index >= 0) {
            rect(16, 82, 448, 148, bg);
            text(24, 90, delete_confirm ? (saves_tab ? "DELETE SAVE?" : "DELETE GAME?") : (saves_tab ? "SAVE OPTIONS" : "GAME OPTIONS"), 2, white, 30);
            text(24, 112, library.games[game_index].name, 1, muted, 70);
            if (delete_confirm) {
                if (!saves_tab) text(24, 124, "STATE KEPT IF GAME IS ADDED AGAIN", 1, muted, 48);
                const char *choices[] = {"KEEP IT", saves_tab ? "DELETE SAVE" : "DELETE GAME"};
                for (unsigned i = 0; i < 2; i++) {
                    bool on = i == menu_selected;
                    rect(24, 140 + i * 30, 432, 26, on ? EMULATOR_UI_SELECTED : panel);
                    text(34, 147 + i * 30, choices[i], 1, on ? lime : white, 40);
                }
                text(24, 210, "A CONFIRMS / B CANCELS", 1, muted, 42);
            } else {
                const char *choices[] = {saves_tab ? "LOAD SAVE" : "PLAY", saves_tab ? "DELETE SAVE" : "DELETE GAME", "BACK"};
                for (unsigned i = 0; i < 3; i++) {
                    bool on = i == menu_selected;
                    rect(24, 136 + i * 27, 432, 23, on ? EMULATOR_UI_SELECTED : panel);
                    text(34, 142 + i * 27, choices[i], 1, on ? lime : white, 40);
                }
                text(24, 222, "UP/DOWN MOVE / A SELECT / B BACK", 1, muted, 52);
            }
        }
    }
    if (library.uploading) snprintf(s, sizeof(s), "UPLOADING %u%% / DO NOT RESET", library.upload_size ? (unsigned)((uint64_t)library.upload_written * 100 / library.upload_size) : 0);
    else snprintf(s, sizeof(s), "%s", library.locked ? "STORAGE LOCKED / RESET CONSOLE" : notice);
    rect(0, 270, 480, 50, panel);
    text(20, 280, s, 1, lime, 72);
    if (item_menu || delete_confirm) text(20, 299, "UP/DOWN MOVE / A SELECT / B BACK", 1, muted, 72);
    else {
        wifi_get_status(&network);
        snprintf(s, sizeof(s), "%s: %s", network.connected ? "WI-FI" : network.busy ? "CONNECTING" : "SETUP HOTSPOT",
            network.ip[0] ? network.ip : network.ssid);
        ui_text_case(canvas, 20, 299, s, 1, muted, 72);
    }
    display_draw_ui(canvas);
}
static void print_library(void)
{
    printf("\nHOME: %s; %u entries; used=%lu free=%lu largest=%lu bytes%s\n", saves_tab ? "SAVES" : "GAMES", (unsigned)visible_count(),
        (unsigned long)library.used, (unsigned long)library.free, (unsigned long)library.largest_free,
        library.uploading ? " [uploading]" : "");
    for (unsigned i = 0; i < visible_count(); i++) {
        int game_index = game_index_at(i);
        if (game_index >= 0) printf("%c [%lu] %s (%s)\n", i == selected ? '>' : ' ',
            (unsigned long)library.games[game_index].id, library.games[game_index].name,
            saves_tab ? "saved state" : "game");
    }
    printf("HOME_HEAP internal_free=%u largest=%u stack_min=%u\n",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
    printf("Controls: Up/Down move, Select switches tab, A launches/loads, Start opens options.\n");
}
static void launch_game(unsigned game_index, bool load_state)
{
    if (game_index >= library.count) return;
    const rom_info_t *game = &library.games[game_index];
    esp_err_t err = load_state ? rom_request_game_load(game->id) : rom_request_game_boot(game->id);
    if (err == ESP_OK) {
        snprintf(notice, sizeof(notice), load_state ? "LOADING SAVED GAME / WI-FI WILL TURN OFF" : "STARTING GAME / WI-FI WILL TURN OFF");
        render(); printf("Launching [%lu] %s%s\n", (unsigned long)game->id, game->name, load_state ? " with saved state" : "");
        web_server_stop(); wifi_stop(); esp_restart();
    }
    printf("Launch blocked: %s. Wait for any upload to finish.\n", esp_err_to_name(err));
}
static void launch_selected(void)
{
    int game_index = game_index_at(selected);
    if (game_index >= 0) launch_game((unsigned)game_index, saves_tab);
}
static void open_item_menu(void)
{
    if (game_index_at(selected) < 0) return;
    item_menu = true; delete_confirm = false; menu_selected = 0;
    snprintf(notice, sizeof(notice), saves_tab ? "SAVE OPTIONS" : "GAME OPTIONS");
    buttons_block_held(); render();
}
static void delete_selected(void)
{
    int game_index = game_index_at(selected);
    if (game_index < 0) return;
    uint32_t id = library.games[game_index].id;
    progress_key_t key = {library.games[game_index].crc, library.games[game_index].size};
    esp_err_t err = saves_tab ? progress_delete(key, PROGRESS_STATE) : rom_delete(id);
    item_menu = delete_confirm = false; menu_selected = 0;
    snprintf(notice, sizeof(notice), err == ESP_OK ? (saves_tab ? "SAVE DELETED" : "GAME DELETED / SAVE RETAINED") : "DELETE FAILED / CHECK SERIAL");
    printf("Delete %s [%lu]: %s\n", saves_tab ? "save" : "game", (unsigned long)id, esp_err_to_name(err));
    rom_get_library(&library); clamp_selection(); render(); print_library();
}
static void activate_menu(void)
{
    int game_index = game_index_at(selected);
    if (game_index < 0) { item_menu = delete_confirm = false; render(); return; }
    if (delete_confirm) {
        if (menu_selected == 1) delete_selected();
        else { delete_confirm = false; item_menu = true; menu_selected = 1; render(); }
        return;
    }
    if (!item_menu) { launch_selected(); return; }
    if (menu_selected == 0) { item_menu = false; launch_game((unsigned)game_index, saves_tab); return; }
    if (menu_selected == 1) {
        delete_confirm = true; menu_selected = 0;
        snprintf(notice, sizeof(notice), "CONFIRM DELETE / FILE CANNOT BE UNDONE");
        buttons_block_held(); render(); return;
    }
    item_menu = false; snprintf(notice, sizeof(notice), "READY TO PLAY"); render();
}
static void move_selection(int direction)
{
    unsigned count = delete_confirm ? 2 : item_menu ? 3 : visible_count();
    if (!count) return;
    if (item_menu || delete_confirm) menu_selected = (menu_selected + count + (direction < 0 ? count - 1 : 1)) % count;
    else selected = (selected + count + (direction < 0 ? count - 1 : 1)) % count;
    render();
}
static void switch_tab(void)
{
    saves_tab = !saves_tab; selected = 0; item_menu = delete_confirm = false; menu_selected = 0;
    snprintf(notice, sizeof(notice), saves_tab ? "SAVED GAMES" : "GAME LIBRARY");
    render(); print_library();
}
static void back_menu(void)
{
    if (delete_confirm) { delete_confirm = false; item_menu = true; menu_selected = 1; snprintf(notice, sizeof(notice), "DELETE CANCELED"); }
    else if (item_menu) { item_menu = false; snprintf(notice, sizeof(notice), "READY TO PLAY"); }
    render();
}
static void command(const char *line)
{
    bool was_settings = wifi_settings_active();
    if (wifi_settings_command(line, canvas)) {
        if (was_settings && !wifi_settings_active()) { render(); print_library(); }
        return;
    }
    if (!strncmp(line, "press ", 6)) {
        const char *button = line + 6;
        if (!strcmp(button, "select")) line = "tab";
        else if (!strcmp(button, "start")) line = item_menu || delete_confirm ? "confirm" : "context";
        else if (!strcmp(button, "a")) line = "confirm";
        else if (!strcmp(button, "b")) line = "back";
        else switch (buttons_navigation(buttons_named(button))) {
            case BUTTON_NAV_UP: line = "up"; break;
            case BUTTON_NAV_DOWN: line = "down"; break;
            case BUTTON_NAV_OPTIONS: wifi_settings_open(canvas); return;
            default: printf("Library controls: press up/down/a/b/start/select.\n"); return;
        }
    }
    if (!strcmp(line, "w") || !strcmp(line, "up")) {
        move_selection(-1);
    } else if (!strcmp(line, "s") || !strcmp(line, "down")) {
        move_selection(1);
    } else if (!strcmp(line, "tab") || !strcmp(line, "select")) {
        switch_tab();
    } else if (!strcmp(line, "context") || !strcmp(line, "start")) {
        if (item_menu || delete_confirm) activate_menu(); else open_item_menu();
    } else if (!strcmp(line, "back")) {
        if (delete_confirm || item_menu) back_menu();
    } else if (!strncmp(line, "select ", 7)) {
        uint32_t id;
        if (!rom_parse_id(line + 7, &id)) { printf("Invalid game ID. Use 1..%u.\n", ROM_MAX_GAMES); return; }
        saves_tab = false;
        for (unsigned i = 0; i < library.count; i++) if (library.games[i].id == id) selected = i;
        clamp_selection(); render(); print_library();
    } else if (!strncmp(line, "delete ", 7)) {
        uint32_t id;
        if (!rom_parse_id(line + 7, &id)) { printf("Invalid game ID. Use 1..%u.\n", ROM_MAX_GAMES); return; }
        saves_tab = false;
        bool found = false;
        for (unsigned i = 0; i < library.count; i++) if (library.games[i].id == id) { selected = i; found = true; break; }
        if (found) { open_item_menu(); menu_selected = 1; delete_confirm = true; render(); }
        else printf("Game %u not found.\n", (unsigned)id);
    } else if (!strcmp(line, "confirm")) {
        activate_menu();
    } else if (!*line || !strcmp(line, "run")) {
        if (!item_menu && !delete_confirm) launch_selected(); else activate_menu();
    } else if (strcmp(line, "list") && strcmp(line, "l") && strcmp(line, "help")) {
        printf("Unknown command: %s\n", line);
    }
    rom_get_library(&library);
    clamp_selection();
    if (!item_menu && !delete_confirm) render();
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
    rect(0, 0, 480, 320, EMULATOR_UI_BACKGROUND);
    text(22, 30, "POCKETGBA", 3, EMULATOR_UI_TEXT, 20);
    text(22, 105, "LIBRARY STORAGE ERROR", 2, EMULATOR_UI_WARNING, 35);
    text(22, 144, esp_err_to_name(error), 1, EMULATOR_UI_TEXT, 70);
    text(22, 186, "NO GAME DATA WAS ERASED", 1, EMULATOR_UI_ACCENT, 70);
    text(22, 212, "CHECK SERIAL LOG BEFORE REPAIRING STORAGE", 1, EMULATOR_UI_MUTED, 70);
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
        } else if (buttons.pressed & BUTTON_BIT(APP_BUTTON_OPTIONS)) {
            wifi_settings_open(canvas);
        } else if (buttons.pressed & BUTTON_BIT(APP_BUTTON_SELECT)) {
            switch_tab();
        } else if (buttons.pressed & BUTTON_BIT(APP_BUTTON_UP)) {
            move_selection(-1);
        } else if (buttons.pressed & BUTTON_BIT(APP_BUTTON_DOWN)) {
            move_selection(1);
        } else if (item_menu || delete_confirm) {
            if (buttons.pressed & BUTTON_BIT(APP_BUTTON_B)) back_menu();
            else if (buttons.pressed & (BUTTON_BIT(APP_BUTTON_A) | BUTTON_BIT(APP_BUTTON_START))) activate_menu();
        } else if (buttons.pressed & BUTTON_BIT(APP_BUTTON_START)) {
            open_item_menu();
        } else if (buttons.pressed & BUTTON_BIT(APP_BUTTON_A)) {
            launch_selected();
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
            clamp_selection();
            if (changed || library.uploading || was_uploading || old_count != library.count) {
                if (!wifi_settings_active()) render();
                if (changed || old_count != library.count) print_library();
            }
        }
    }
}
