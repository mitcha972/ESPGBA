idf_component_register(
    SRCS "main.c" "home.c" "console.c" "ui.c" "progress.c" "emulator.c" "display.c" "rom.c" "wifi.c" "web_server.c"
    INCLUDE_DIRS "."
    REQUIRES gpsp vfs esp_partition heap esp_driver_spi esp_lcd
             nvs_flash esp_wifi esp_event esp_netif esp_http_server json
    EMBED_TXTFILES "index.html")
