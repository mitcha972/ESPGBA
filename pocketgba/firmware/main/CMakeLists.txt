set(emulator_ui_palette_json "${CMAKE_CURRENT_LIST_DIR}/emulator_ui_palette.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${emulator_ui_palette_json}")
file(READ "${emulator_ui_palette_json}" emulator_ui_palette)

foreach(color IN ITEMS BACKGROUND PANEL MUTED TEXT ACCENT SELECTED DISABLED WARNING)
    string(TOLOWER "${color}" color_key)
    string(JSON color_value GET "${emulator_ui_palette}" "${color_key}")
    if(NOT color_value MATCHES "^#[0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f][0-9A-Fa-f]$")
        message(FATAL_ERROR "emulator_ui_palette.json ${color_key} must be a #RRGGBB color")
    endif()
    string(SUBSTRING "${color_value}" 1 6 EMULATOR_UI_${color}_HEX)
endforeach()

set(emulator_ui_generated_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${emulator_ui_generated_dir}")
configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/emulator_ui_palette.h.in"
    "${emulator_ui_generated_dir}/emulator_ui_palette.h"
    @ONLY)

idf_component_register(
    SRCS "main.c" "home.c" "console.c" "buttons.c" "keyboard.c" "ui.c" "progress.c" "emulator.c" "display.c" "audio_output.c" "rom.c" "wifi.c" "wifi_profiles.c" "wifi_settings.c" "web_server.c"
    INCLUDE_DIRS "." "${emulator_ui_generated_dir}"
    REQUIRES gpsp vfs esp_partition heap esp_driver_spi esp_driver_gpio esp_driver_i2s esp_timer esp_lcd
             nvs_flash esp_wifi esp_event esp_netif esp_http_server json
    EMBED_TXTFILES "index.html" "wifi.html")
