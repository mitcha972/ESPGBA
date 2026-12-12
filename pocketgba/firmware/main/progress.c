/* Copy-on-write save storage. The previous extent stays live until the new
 * payload is verified and its NVS directory transaction is committed. */
#include <string.h>
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "progress.h"

#define SAVE_DIRECTORY_VERSION 1
#define SAVE_RECORDS 32
#define SAVE_CHUNK 1024
typedef struct {
    uint32_t rom_crc, rom_size, kind, schema, offset, size, crc;
} save_entry_t;
typedef struct { uint32_t version; save_entry_t entries[SAVE_RECORDS]; } save_directory_t;
static save_directory_t saves;
static const esp_partition_t *save_partition;
static nvs_handle_t save_nvs;
static bool save_locked;
static SemaphoreHandle_t save_mutex;

static bool lock_saves(void)
{
    if (!save_mutex) return false;
    xSemaphoreTake(save_mutex, portMAX_DELAY);
    return true;
}
static void unlock_saves(void) { xSemaphoreGive(save_mutex); }

static uint32_t extent(uint32_t n)
{
    uint32_t block = save_partition->erase_size;
    return (n + block - 1) / block * block;
}
static bool key_matches(const save_entry_t *e, progress_key_t key, uint32_t kind)
{
    return e->kind == kind && e->rom_crc == key.crc && e->rom_size == key.size;
}
static int lookup(progress_key_t key, uint32_t kind)
{
    for (unsigned i = 0; i < SAVE_RECORDS; i++) if (key_matches(&saves.entries[i], key, kind)) return i;
    return -1;
}
esp_err_t progress_init(void)
{
    if (!save_mutex) save_mutex = xSemaphoreCreateMutex();
    if (!save_mutex) return ESP_ERR_NO_MEM;
    save_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x41, "state");
    save_locked = true;
    if (!save_partition || !save_partition->erase_size || save_partition->size % save_partition->erase_size) return ESP_ERR_NOT_FOUND;
    esp_err_t err = nvs_open("gba_saves", NVS_READWRITE, &save_nvs);
    if (err != ESP_OK) return err;
    memset(&saves, 0, sizeof(saves));
    size_t length = sizeof(saves);
    err = nvs_get_blob(save_nvs, "directory", &saves, &length);
    if (err == ESP_ERR_NVS_NOT_FOUND) { saves.version = SAVE_DIRECTORY_VERSION; err = ESP_OK; }
    else if (err == ESP_OK && (length != sizeof(saves) || saves.version != SAVE_DIRECTORY_VERSION)) err = ESP_ERR_INVALID_RESPONSE;
    if (err != ESP_OK) return err;
    for (unsigned i = 0; i < SAVE_RECORDS; i++) {
        const save_entry_t *a = &saves.entries[i];
        if (!a->kind) continue;
        if ((a->kind != PROGRESS_STATE && a->kind != PROGRESS_BATTERY) || !a->rom_size || !a->size ||
            a->size > save_partition->size || a->offset % save_partition->erase_size ||
            a->offset > save_partition->size - extent(a->size)) return ESP_ERR_INVALID_RESPONSE;
        for (unsigned j = 0; j < i; j++) {
            const save_entry_t *b = &saves.entries[j];
            if (b->kind && ((a->offset < b->offset + extent(b->size) && b->offset < a->offset + extent(a->size)) ||
                (a->kind == b->kind && a->rom_crc == b->rom_crc && a->rom_size == b->rom_size))) return ESP_ERR_INVALID_RESPONSE;
        }
    }
    save_locked = false;
    return ESP_OK;
}
static uint32_t free_extent(uint32_t needed)
{
    uint32_t cursor = 0;
    while (cursor < save_partition->size) {
        uint32_t next = save_partition->size, end = next;
        for (unsigned i = 0; i < SAVE_RECORDS; i++) {
            const save_entry_t *e = &saves.entries[i];
            if (e->kind && e->offset >= cursor && e->offset < next) { next = e->offset; end = e->offset + extent(e->size); }
        }
        if (next - cursor >= needed) return cursor;
        cursor = end;
    }
    return UINT32_MAX;
}
static esp_err_t read_checked(const save_entry_t *e, void *destination)
{
    uint8_t chunk[SAVE_CHUNK];
    uint32_t crc = 0;
    for (uint32_t offset = 0; offset < e->size;) {
        uint32_t n = e->size - offset;
        if (n > sizeof(chunk)) n = sizeof(chunk);
        esp_err_t err = esp_partition_read(save_partition, e->offset + offset, chunk, n);
        if (err != ESP_OK) return err;
        if (destination) memcpy((uint8_t *)destination + offset, chunk, n);
        crc = esp_rom_crc32_le(crc, chunk, n);
        offset += n;
        if (!(offset % 65536)) vTaskDelay(1);
    }
    return crc == e->crc ? ESP_OK : ESP_ERR_INVALID_CRC;
}
esp_err_t progress_put(progress_key_t key, uint32_t kind, uint32_t schema, const void *data, size_t size)
{
    if (!lock_saves()) return ESP_ERR_INVALID_STATE;
    esp_err_t result = ESP_OK;
    if (save_locked || !save_partition) { result = ESP_ERR_INVALID_STATE; goto done; }
    if (!key.size || (kind != PROGRESS_STATE && kind != PROGRESS_BATTERY) || !data || !size || size > save_partition->size) { result = ESP_ERR_INVALID_ARG; goto done; }
    int slot = lookup(key, kind);
    if (slot < 0) for (unsigned i = 0; i < SAVE_RECORDS; i++) if (!saves.entries[i].kind) { slot = i; break; }
    uint32_t offset = free_extent(extent(size));
    if (slot < 0 || offset == UINT32_MAX) { result = ESP_ERR_NO_MEM; goto done; }
    save_entry_t next = {.rom_crc = key.crc, .rom_size = key.size, .kind = kind, .schema = schema, .offset = offset, .size = size};
    /* Source may live in PSRAM; keep the SPI-flash source in internal stack RAM. */
    uint8_t chunk[SAVE_CHUNK];
    for (uint32_t pos = 0; pos < extent(size); pos += save_partition->erase_size) {
        esp_err_t err = esp_partition_erase_range(save_partition, offset + pos, save_partition->erase_size);
        if (err != ESP_OK) { result = err; goto done; }
        vTaskDelay(1);
    }
    for (uint32_t pos = 0; pos < size;) {
        uint32_t n = size - pos;
        if (n > sizeof(chunk)) n = sizeof(chunk);
        memcpy(chunk, (const uint8_t *)data + pos, n);
        esp_err_t err = esp_partition_write(save_partition, offset + pos, chunk, n);
        if (err != ESP_OK) { result = err; goto done; }
        next.crc = esp_rom_crc32_le(next.crc, chunk, n);
        pos += n;
        if (!(pos % 65536)) vTaskDelay(1);
    }
    esp_err_t err = read_checked(&next, NULL);
    if (err != ESP_OK) { result = err; goto done; }
    save_entry_t old = saves.entries[slot];
    saves.entries[slot] = next;
    err = nvs_set_blob(save_nvs, "directory", &saves, sizeof(saves));
    if (err == ESP_OK) err = nvs_commit(save_nvs);
    if (err != ESP_OK) { saves.entries[slot] = old; save_locked = true; }
    result = err;
done:
    unlock_saves();
    return result;
}
esp_err_t progress_get(progress_key_t key, uint32_t kind, uint32_t schema, void *data, size_t size)
{
    if (!lock_saves()) return ESP_ERR_INVALID_STATE;
    if (save_locked || !save_partition) { unlock_saves(); return ESP_ERR_INVALID_STATE; }
    int slot = lookup(key, kind);
    if (slot < 0) { unlock_saves(); return ESP_ERR_NOT_FOUND; }
    const save_entry_t *e = &saves.entries[slot];
    esp_err_t err = (!data || size != e->size || schema != e->schema) ? ESP_ERR_INVALID_SIZE : read_checked(e, data);
    unlock_saves();
    return err;
}
bool progress_exists(progress_key_t key, uint32_t kind)
{
    if (!lock_saves()) return false;
    bool exists = !save_locked && lookup(key, kind) >= 0; unlock_saves(); return exists;
}
esp_err_t progress_get_info(progress_key_t key, uint32_t kind, progress_info_t *info)
{
    if (!info) return ESP_ERR_INVALID_ARG;
    if (!lock_saves()) return ESP_ERR_INVALID_STATE;
    if (save_locked || !save_partition) { unlock_saves(); return ESP_ERR_INVALID_STATE; }
    int slot = lookup(key, kind);
    if (slot < 0) { unlock_saves(); return ESP_ERR_NOT_FOUND; }
    *info = (progress_info_t){.schema = saves.entries[slot].schema, .size = saves.entries[slot].size, .crc = saves.entries[slot].crc};
    unlock_saves();
    return ESP_OK;
}
esp_err_t progress_delete(progress_key_t key, uint32_t kind)
{
    if (!lock_saves()) return ESP_ERR_INVALID_STATE;
    if (save_locked || !save_partition) { unlock_saves(); return ESP_ERR_INVALID_STATE; }
    int slot = lookup(key, kind);
    if (slot < 0) { unlock_saves(); return ESP_ERR_NOT_FOUND; }
    save_entry_t old = saves.entries[slot];
    memset(&saves.entries[slot], 0, sizeof(old));
    esp_err_t err = nvs_set_blob(save_nvs, "directory", &saves, sizeof(saves));
    if (err == ESP_OK) err = nvs_commit(save_nvs);
    if (err != ESP_OK) { saves.entries[slot] = old; save_locked = true; }
    unlock_saves();
    return err;
}
void progress_space(progress_space_t *out)
{
    if (!lock_saves()) { memset(out, 0, sizeof(*out)); out->locked = true; return; }
    memset(out, 0, sizeof(*out)); out->locked = save_locked;
    if (!save_partition) { unlock_saves(); return; }
    out->capacity = save_partition->size;
    for (unsigned i = 0; i < SAVE_RECORDS; i++) if (saves.entries[i].kind) out->used += extent(saves.entries[i].size);
    out->free = out->capacity - out->used;
    unlock_saves();
}
