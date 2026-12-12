#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "buttons.h"
#include "display.h"
#include "keyboard.h"
#include "ui.h"
#include "emulator_ui_palette.h"
#include "wifi.h"
#include "wifi_settings.h"

typedef enum { VIEW_SETTINGS, VIEW_AUDIO, VIEW_MENU, VIEW_SAVED, VIEW_SCAN, VIEW_FORGET, VIEW_CONFIRM,
    VIEW_SSID, VIEW_PASSWORD, VIEW_SERIAL_SSID, VIEW_SERIAL_PASSWORD } view_t;
static bool active;
static view_t view;
static unsigned selected, forget_index;
static uint16_t *canvas;
static wifi_status_t status;
static keyboard_t keyboard;
static char ssid[WIFI_SSID_SIZE], message[80];
static const char *settings_menu[] = {"WI-FI", "AUDIO", "BACK TO LIBRARY"};
static const char *menu[] = {"SAVED NETWORKS", "SCAN AND ADD NETWORK", "ENTER NETWORK MANUALLY",
    "SETUP HOTSPOT", "FORGET A NETWORK", "BACK TO SETTINGS"};
static const char *views[] = {"SETTINGS", "AUDIO", "WI-FI", "SAVED", "SCAN", "FORGET", "CONFIRM", "SSID", "PASSWORD", "SERIAL_SSID", "SERIAL_PASSWORD"};

bool wifi_settings_active(void) { return active; }
static void error_message(esp_err_t err)
{
    snprintf(message, sizeof(message), "%s", err == ESP_OK ? "REQUESTED / WATCH CONNECTION STATUS" :
        err == ESP_ERR_NO_MEM ? "FOUR NETWORKS SAVED / FORGET ONE FIRST" :
        err == ESP_ERR_INVALID_ARG ? "SSID 1-32 BYTES / PASSWORD 8-63 OR EMPTY" :
        "BUSY OR SETTINGS UNAVAILABLE / TRY AGAIN");
    printf("WIFI_REQUEST: %s\n", err == ESP_OK ? "accepted" : "rejected");
}
static unsigned count(void)
{
    if (view == VIEW_SETTINGS) return sizeof(settings_menu) / sizeof(settings_menu[0]);
    if (view == VIEW_AUDIO) return 1;
    if (view == VIEW_MENU) return sizeof(menu) / sizeof(menu[0]);
    if (view == VIEW_CONFIRM) return 2;
    if (view == VIEW_SCAN) return status.scan_count + 2; /* Scan again, networks, Back. */
    return status.profile_count + 1;
}

void wifi_settings_draw(void)
{
    if (!active) return;
    wifi_get_status(&status);
    if (view == VIEW_SSID || view == VIEW_PASSWORD) {
        keyboard_draw(&keyboard, canvas, view == VIEW_SSID ? "NETWORK NAME" : "WI-FI PASSWORD",
            view == VIEW_SSID ? "Enter a 2.4 GHz network name" : ssid, message);
        printf("WIFI_UI: view=%s page=%u row=%u col=%u length=%u\n", views[view], keyboard.page,
            keyboard.row, keyboard.column, (unsigned)strlen(keyboard.text));
        display_draw_ui(canvas); return;
    }
    ui_rect(canvas, 0, 0, 480, 320, EMULATOR_UI_BACKGROUND);
    ui_text(canvas, 20, 14, view == VIEW_SETTINGS ? "SETTINGS" :
        view == VIEW_AUDIO ? "SETTINGS / AUDIO" : "SETTINGS / WI-FI", 3, EMULATOR_UI_TEXT, 36);
    char line[96];
    if (view == VIEW_SETTINGS) {
        ui_text_case(canvas, 20, 51, "DEVICE OPTIONS", 1, EMULATOR_UI_MUTED, 72);
    } else if (view == VIEW_AUDIO) {
        ui_text_case(canvas, 20, 51, "AUDIO CONTROLS WILL BE ADDED HERE", 1, EMULATOR_UI_MUTED, 72);
    } else {
        snprintf(line, sizeof(line), "%s%s", status.connected ? "CONNECTED: " : status.busy ? "CONNECTING: " : "SETUP: ",
            status.ssid[0] ? status.ssid : "GBA-Emulator");
        ui_text_case(canvas, 20, 42, line, 1, EMULATOR_UI_ACCENT, 72);
        snprintf(line, sizeof(line), "WEB: http://%s  /  HOME NETWORK / 2.4 GHZ%s", status.ip[0] ? status.ip : "waiting-for-address", status.ap_active && status.connected ? " / hotspot closing" : "");
        ui_text_case(canvas, 20, 58, line, 1, EMULATOR_UI_MUTED, 76);
        ui_text_case(canvas, 20, 75, status.notice, 1, EMULATOR_UI_MUTED, 72);
    }
    if (view == VIEW_SERIAL_SSID || view == VIEW_SERIAL_PASSWORD) {
        ui_text(canvas, 20, 120, "SERIAL WI-FI SETUP", 2, EMULATOR_UI_TEXT, 34);
        ui_text(canvas, 20, 158, view == VIEW_SERIAL_SSID ? "TYPE NETWORK NAME + ENTER" : "SEND PASSWORD + ENTER IN SERIAL MONITOR", 1, EMULATOR_UI_ACCENT, 72);
        ui_text(canvas, 20, 186, "TYPE !CANCEL TO LEAVE", 1, EMULATOR_UI_MUTED, 72);
    } else {
        unsigned total = count(); if (selected >= total) selected = 0;
        unsigned start = selected / 6 * 6;
        for (unsigned i = start; i < total && i < start + 6; i++) {
            const char *label = line;
            if (view == VIEW_SETTINGS) label = settings_menu[i];
            else if (view == VIEW_AUDIO) label = "AUDIO SETTINGS COMING SOON";
            else if (view == VIEW_MENU) label = menu[i];
            else if (view == VIEW_CONFIRM) label = i ? "FORGET THIS NETWORK" : "CANCEL / KEEP NETWORK";
            else if (view == VIEW_SCAN) {
                if (!i) label = "SCAN AGAIN";
                else if (i == total - 1) label = "BACK";
                else {
                    wifi_network_t *network = &status.networks[i - 1];
                    snprintf(line, sizeof(line), "%s  %d dBm%s", network->ssid, network->rssi, !network->supported ? " [unsupported]" : network->open ? " [open]" : "");
                }
            } else {
                if (i == total - 1) label = "BACK";
                else snprintf(line, sizeof(line), "%s%s", status.profiles[i], i ? "" : " [preferred]");
            }
            int y = 82 + (i - start) * 26;
            ui_rect(canvas, 16, y, 448, 23, i == selected ? EMULATOR_UI_SELECTED : EMULATOR_UI_PANEL);
            if (i == selected) ui_rect(canvas, 16, y, 4, 23, EMULATOR_UI_ACCENT);
            ui_text_case(canvas, 30, y + 5, label, 2, i == selected ? EMULATOR_UI_ACCENT : EMULATOR_UI_TEXT, 34);
        }
    }
    ui_rect(canvas, 0, 274, 480, 46, EMULATOR_UI_PANEL);
    ui_text_case(canvas, 20, 282, message[0] ? message : "CHOOSE A SETTING", 1, EMULATOR_UI_ACCENT, 72);
    ui_text_case(canvas, 20, 302, "UP/DOWN MOVE / A SELECT / B BACK", 1, EMULATOR_UI_MUTED, 72);
    printf("WIFI_UI: view=%s selected=%u profiles=%u networks=%u\n", views[view], selected + 1, status.profile_count, status.scan_count);
    display_draw_ui(canvas);
}

void wifi_settings_open(uint16_t *target)
{
    canvas = target; active = true; view = VIEW_SETTINGS; selected = 0; message[0] = 0;
    memset(&keyboard, 0, sizeof(keyboard)); ssid[0] = 0; buttons_block_held();
    wifi_settings_draw();
}
static void password(void)
{
    view = VIEW_PASSWORD; message[0] = 0;
    keyboard_init(&keyboard, true, 63);
}
static void close_settings(void)
{
    active = false; memset(&keyboard, 0, sizeof(keyboard)); ssid[0] = 0; buttons_block_held();
}

void wifi_settings_press(uint16_t pressed)
{
    if (!active || !pressed) return;
    if (view == VIEW_SSID || view == VIEW_PASSWORD) {
        keyboard_result_t result = keyboard_press(&keyboard, pressed);
        if (result == KEYBOARD_CANCEL) {
            memset(&keyboard, 0, sizeof(keyboard)); ssid[0] = 0; view = VIEW_MENU; selected = 0;
        } else if (result == KEYBOARD_OK) {
            if (view == VIEW_SSID) {
                if (!keyboard.text[0]) snprintf(message, sizeof(message), "ENTER A NETWORK NAME FIRST");
                else if (strlen(keyboard.text) > 32) snprintf(message, sizeof(message), "NETWORK NAME IS TOO LONG");
                else { memcpy(ssid, keyboard.text, strlen(keyboard.text) + 1); password(); }
            } else {
                esp_err_t err = wifi_request_connect(ssid, keyboard.text); error_message(err);
                if (err == ESP_OK) { memset(&keyboard, 0, sizeof(keyboard)); view = VIEW_MENU; selected = 0; }
            }
            buttons_block_held();
        }
        wifi_settings_draw(); return;
    }
    if (pressed & (BUTTON_BIT(APP_BUTTON_B) | BUTTON_BIT(APP_BUTTON_OPTIONS))) {
        if (view == VIEW_SETTINGS) close_settings();
        else if (view == VIEW_MENU || view == VIEW_AUDIO) { view = VIEW_SETTINGS; selected = 0; }
        else { view = VIEW_MENU; selected = 0; }
        memset(&keyboard, 0, sizeof(keyboard)); ssid[0] = 0;
        buttons_block_held(); wifi_settings_draw(); return;
    }
    if (view == VIEW_SERIAL_SSID || view == VIEW_SERIAL_PASSWORD) return;
    wifi_get_status(&status);
    unsigned total = count(); if (selected >= total) selected = 0;
    if (pressed & BUTTON_BIT(APP_BUTTON_UP)) selected = (selected + total - 1) % total;
    else if (pressed & BUTTON_BIT(APP_BUTTON_DOWN)) selected = (selected + 1) % total;
    else if (pressed & BUTTON_BIT(APP_BUTTON_A)) {
        unsigned choice = selected;
        if (view == VIEW_SETTINGS) {
            if (choice == 0) { view = VIEW_MENU; selected = 0; }
            if (choice == 1) { view = VIEW_AUDIO; selected = 0; }
            if (choice == 2) close_settings();
        } else if (view == VIEW_AUDIO) {
            /* Placeholder screen: B returns to the Settings hub. */
        } else if (view == VIEW_MENU) {
            selected = 0;
            if (choice == 0) view = VIEW_SAVED;
            if (choice == 1) { view = VIEW_SCAN; error_message(wifi_request_scan()); }
            if (choice == 2) { view = VIEW_SSID; keyboard_init(&keyboard, false, 32); }
            if (choice == 3) error_message(wifi_request_setup());
            if (choice == 4) view = VIEW_FORGET;
            if (choice == 5) { view = VIEW_SETTINGS; selected = 0; }
        } else if (view == VIEW_CONFIRM) {
            if (choice) error_message(wifi_request_forget(forget_index));
            view = VIEW_MENU; selected = 0;
        } else if (view == VIEW_SCAN) {
            if (!choice) error_message(wifi_request_scan());
            else if (choice == total - 1) { view = VIEW_MENU; selected = 0; }
            else if (!status.networks[choice - 1].supported) snprintf(message, sizeof(message), "USE WPA2 PERSONAL OR AN OPEN HOME NETWORK");
            else {
                snprintf(ssid, sizeof(ssid), "%s", status.networks[choice - 1].ssid);
                password();
            }
        } else if (choice == total - 1) { view = VIEW_MENU; selected = 0; }
        else if (view == VIEW_FORGET) {
            forget_index = choice; view = VIEW_CONFIRM; selected = 0;
            snprintf(message, sizeof(message), "FORGET NETWORK? GAMES AND SAVES STAY");
        } else error_message(wifi_request_saved(choice));
        buttons_block_held();
    }
    wifi_settings_draw();
}

void wifi_settings_poll(void)
{
    if (!active) return;
    wifi_status_t current; wifi_get_status(&current);
    if (current.revision != status.revision) wifi_settings_draw();
}
static bool index_arg(const char *text, unsigned *index)
{
    if (!text[0] || text[1] || text[0] < '1' || text[0] > '4') return false;
    *index = text[0] - '1'; return true;
}
bool wifi_settings_command(const char *line, uint16_t *target)
{
    if (active && (view == VIEW_SERIAL_SSID || view == VIEW_SERIAL_PASSWORD)) {
        if (!strcmp(line, "!cancel")) { view = VIEW_MENU; ssid[0] = 0; message[0] = 0; }
        else if (view == VIEW_SERIAL_SSID) {
            if (!*line || strlen(line) > 32) printf("WIFI_ADD: SSID must be 1-32 bytes; try again or !cancel.\n");
            else { memcpy(ssid, line, strlen(line) + 1); view = VIEW_SERIAL_PASSWORD; printf("WIFI_ADD: password + Enter (8-63 printable characters, empty for open; no serial echo).\n"); }
        } else {
            esp_err_t err = wifi_request_connect(ssid, line); error_message(err);
            if (err == ESP_OK) { view = VIEW_MENU; selected = 0; ssid[0] = 0; }
        }
        wifi_settings_draw(); return true; /* Never echo an unrecognized credential. */
    }
    if (!strcmp(line, "settings")) { wifi_settings_open(target); return true; }
    if (!strcmp(line, "wifi")) {
        if (!active) wifi_settings_open(target);
        view = VIEW_MENU; selected = 0; wifi_settings_draw(); return true;
    }
    bool wifi_command = !strncmp(line, "wifi ", 5);
    if (wifi_command && !active) { wifi_settings_open(target); view = VIEW_MENU; }
    else if (wifi_command && view != VIEW_MENU && view != VIEW_SCAN && view != VIEW_SAVED && view != VIEW_FORGET && view != VIEW_CONFIRM) { view = VIEW_MENU; selected = 0; }
    if (wifi_command) {
        unsigned index;
        if (!strcmp(line, "wifi status")) {
            wifi_get_status(&status);
            printf("WIFI_STATUS: connected=%u ap=%u busy=%u ssid=%s ip=%s profiles=%u\n", status.connected, status.ap_active, status.busy, status.ssid, status.ip, status.profile_count);
            for (unsigned i = 0; i < status.profile_count; i++) printf("WIFI_PROFILE: %u %s\n", i + 1, status.profiles[i]);
        } else if (!strcmp(line, "wifi scan")) { view = VIEW_SCAN; selected = 0; error_message(wifi_request_scan()); }
        else if (!strcmp(line, "wifi setup")) error_message(wifi_request_setup());
        else if (!strcmp(line, "wifi add")) { view = VIEW_SERIAL_SSID; ssid[0] = 0; printf("WIFI_ADD: network name + Enter; !cancel to leave.\n"); }
        else if (!strncmp(line, "wifi connect ", 13) && index_arg(line + 13, &index)) error_message(wifi_request_saved(index));
        else if (!strncmp(line, "wifi forget ", 12) && index_arg(line + 12, &index)) {
            wifi_get_status(&status);
            if (index < status.profile_count) { forget_index = index; view = VIEW_CONFIRM; selected = 0; snprintf(message, sizeof(message), "SELECT FORGET TO CONFIRM / CANCEL KEEPS IT"); }
            else error_message(ESP_ERR_NOT_FOUND);
        } else printf("Wi-Fi commands: wifi status/scan/add/setup/connect N/forget N.\n");
        wifi_settings_draw(); return true;
    }
    if (!active) return false;
    uint16_t button = !strncmp(line, "press ", 6) ? buttons_named(line + 6) :
        !strcmp(line, "up") || !strcmp(line, "w") ? BUTTON_BIT(APP_BUTTON_UP) :
        !strcmp(line, "down") || !strcmp(line, "s") ? BUTTON_BIT(APP_BUTTON_DOWN) :
        !strcmp(line, "left") ? BUTTON_BIT(APP_BUTTON_LEFT) : !strcmp(line, "right") ? BUTTON_BIT(APP_BUTTON_RIGHT) :
        !*line ? BUTTON_BIT(APP_BUTTON_A) : !strcmp(line, "back") ? BUTTON_BIT(APP_BUTTON_B) : 0;
    if (button) wifi_settings_press(button);
    else printf("Settings: press up/down/left/right/a/b, Enter, or wifi status/scan/add/setup/connect N/forget N.\n");
    return true;
}
