#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

enum { PROGRESS_STATE = 1, PROGRESS_BATTERY = 2 };
typedef struct { uint32_t crc, size; } progress_key_t;
typedef struct { uint32_t capacity, used, free; bool locked; } progress_space_t;
typedef struct { uint32_t schema, size, crc; } progress_info_t;
/* Calls are serialized; the home screen may query/delete while HTTP exports
 * read, and the emulator uses storage between frames with rendering quiescent. */
esp_err_t progress_init(void);
esp_err_t progress_put(progress_key_t game, uint32_t kind, uint32_t schema, const void *data, size_t size);
esp_err_t progress_get(progress_key_t game, uint32_t kind, uint32_t schema, void *data, size_t size);
bool progress_exists(progress_key_t game, uint32_t kind);
esp_err_t progress_get_info(progress_key_t game, uint32_t kind, progress_info_t *info);
esp_err_t progress_delete(progress_key_t game, uint32_t kind);
void progress_space(progress_space_t *out);
