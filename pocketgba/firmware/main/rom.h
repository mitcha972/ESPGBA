#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "config.h"
#define ROM_MAX_GAMES 16
typedef struct { char name[APP_ROM_NAME_LENGTH]; uint32_t id, size, crc; bool valid; } rom_info_t;
typedef struct {
    rom_info_t games[ROM_MAX_GAMES];
    uint32_t count, capacity, used, free, largest_free, block_size;
    uint32_t upload_size, upload_written;
    bool uploading, locked;
} rom_library_t;
esp_err_t rom_init(void);
bool rom_parse_id(const char *text, uint32_t *id);
void rom_get_library(rom_library_t *library);
bool rom_network_changes_allowed(void);
size_t rom_capacity(void);
esp_err_t rom_delete(uint32_t id);
esp_err_t rom_upload_begin(const char *name, size_t size);
esp_err_t rom_upload_write(const void *data, size_t size);
esp_err_t rom_upload_finish(void);
void rom_upload_abort(void);
esp_err_t rom_request_game_boot(uint32_t id);
esp_err_t rom_request_game_load(uint32_t id);
esp_err_t rom_consume_game_boot(bool *requested);
esp_err_t rom_consume_game_boot_mode(bool *requested, bool *load_state);
/* Selected game only, after reboot with Wi-Fi disabled. */
const rom_info_t *rom_get_info(void);
esp_err_t rom_validate_installed(void);
esp_err_t rom_register_vfs(void);
