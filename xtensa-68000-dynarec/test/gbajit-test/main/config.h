#pragma once

/* Application configuration. WPA2 passwords must contain 8..63 characters. */
#define APP_WIFI_SSID "GBA-Emulator"
#define APP_WIFI_PASSWORD "gba-upload"
#define APP_WIFI_CHANNEL 1
#define APP_WIFI_MAX_CLIENTS 2

#define APP_ROM_PARTITION "rom"
#define APP_ROM_SUBTYPE 0x40
#define APP_ROM_NAME_LENGTH 96
#define APP_UPLOAD_CHUNK_SIZE 4096

#define APP_EMULATOR_STACK_SIZE 16384
#define APP_EMULATOR_PRIORITY 5
#define APP_EMULATOR_CORE 0
/* The display accepts a frame only when its previous transfer is complete. */
#define APP_DISPLAY_FRAME_INTERVAL 1
#define APP_LCD_TASK_STACK_SIZE 4096
/* Queue the next DMA chunk promptly, then block so the renderer can run. */
#define APP_LCD_TASK_PRIORITY 6
#define APP_LCD_TASK_CORE 1
/* One GBA video frame is approximately 16.743 ms (59.73 Hz). */
#define APP_EMULATOR_FRAME_US 16743
#define APP_FPS_LOG_INTERVAL_US (5 * 1000000LL)

/* Preserve the board's working ILI9488 setup. */
#define LCD_HOST SPI2_HOST
#define LCD_CS 10
#define LCD_RST 9
#define LCD_DC 8
#define LCD_MOSI 11
#define LCD_SCLK 12
#define LCD_WIDTH 480
#define LCD_HEIGHT 320
#define LCD_CHUNK_PIXELS (480 * 8)
