idf_component_register(
    SRCS "main.c" "home.c" "console.c" "buttons.c" "keyboard.c" "ui.c" "progress.c" "emulator.c" "display.c" "audio_output.c" "rom.c" "wifi.c" "wifi_profiles.c" "wifi_settings.c" "web_server.c"
    INCLUDE_DIRS "."
    REQUIRES gpsp vfs esp_partition heap esp_driver_spi esp_driver_gpio esp_driver_i2s esp_timer esp_lcd
             nvs_flash esp_wifi esp_event esp_netif esp_http_server json
    EMBED_TXTFILES "index.html" "wifi.html")
