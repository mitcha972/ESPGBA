/* Standalone gpSP frontend. Existing gpSP/Xtensa core licensing is unchanged. */
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "display.h"
#include "emulator.h"
#include "rom.h"
#include "wifi.h"
#include "web_server.h"
#include "home.h"

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    /* The library directory lives in NVS: never erase it automatically. */
    if (err != ESP_OK) home_storage_error(err);
    err = rom_init();
    if (err != ESP_OK) home_storage_error(err);

    bool game_boot = false, load_state = false;
    /* Commit the consumed flag before any emulator allocation or ROM checks. */
    ESP_ERROR_CHECK(rom_consume_game_boot_mode(&game_boot, &load_state));
    if (game_boot && rom_validate_installed() == ESP_OK) {
        ESP_LOGI("app", "GAME MODE: %s (%lu bytes)", rom_get_info()->name,
                 (unsigned long)rom_get_info()->size);
        ESP_ERROR_CHECK(rom_register_vfs());
        display_init();
        display_fill(0);
        err = emulator_start(load_state);
        if (err == ESP_OK) {
            return;
        }
        ESP_LOGE("app", "Emulator startup failed: %s", esp_err_to_name(err));
        esp_restart();
    }

    ESP_LOGI("app", "HOME MODE: connect to %s, open http://192.168.4.1", APP_WIFI_SSID);
    home_run();
}
