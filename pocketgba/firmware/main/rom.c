#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "rom.h"
#define ROM_METADATA_VERSION 2
#define GBA_HEADER_SIZE 0xc0
typedef struct { uint32_t offset, size, crc, valid; char name[APP_ROM_NAME_LENGTH]; } rom_entry_t;
typedef struct { uint32_t version; rom_entry_t games[ROM_MAX_GAMES]; } rom_directory_t;
typedef struct { uint32_t version, size, crc, valid; char name[APP_ROM_NAME_LENGTH]; } rom_metadata_v1_t;
static const esp_partition_t *partition;
static nvs_handle_t storage;
static SemaphoreHandle_t mutex;
static rom_directory_t directory;
static rom_entry_t pending, active;
static rom_info_t info;
static bool uploading, faulted, boot_pending, file_open;
static size_t written, erased;
static unsigned upload_slot;
static off_t file_position;
bool rom_parse_id(const char *text, uint32_t *id)
{
    if (!text || !id || !*text) return false;
    uint32_t value = 0;
    for (; *text; text++) {
        if (*text < '0' || *text > '9') return false;
        value = value * 10 + (*text - '0');
        if (value > ROM_MAX_GAMES) return false;
    }
    if (!value) return false;
    *id = value;
    return true;
}
static void lock(void) { xSemaphoreTake(mutex, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(mutex); }
bool rom_network_changes_allowed(void)
{
    lock(); bool allowed = !uploading && !faulted && !boot_pending; unlock(); return allowed;
}
static uint32_t allocated(uint32_t size) { return (size + partition->erase_size - 1) / partition->erase_size * partition->erase_size; }
static bool valid_name(const char *name)
{
    size_t n = strnlen(name, APP_ROM_NAME_LENGTH);
    if (n < 5 || n >= APP_ROM_NAME_LENGTH || !strncmp(name, "._", 2) || strcasecmp(name + n - 4, ".gba")) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = name[i];
        if (c < 32 || c == 127 || c == '/' || c == '\\') return false;
        if (c >= 128) {
            unsigned extra = c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
            if (!extra || extra >= n - i) return false;
            unsigned char next = name[i + 1];
            if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
                (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90)) return false;
            for (unsigned j = 1; j <= extra; j++) if (((unsigned char)name[i + j] & 0xc0) != 0x80) return false;
            i += extra;
        }
    }
    return true;
}
static bool valid_entry(const rom_entry_t *e)
{
    return e->valid == 1 && e->size >= GBA_HEADER_SIZE && e->size <= partition->size &&
        e->offset % partition->erase_size == 0 && e->offset <= partition->size - allocated(e->size) && valid_name(e->name);
}
static esp_err_t save_directory(void)
{
    esp_err_t err = nvs_set_blob(storage, "rom", &directory, sizeof(directory));
    if (err == ESP_OK) err = nvs_commit(storage);
    /* A failed NVS transaction has uncertain durable state. Block further
     * mutations until reboot reloads it, so a published extent is never reused. */
    if (err != ESP_OK) faulted = true;
    return err;
}
static void set_active(unsigned slot)
{
    active = directory.games[slot];
    memcpy(info.name, active.name, sizeof(info.name));
    info.size = active.size; info.crc = active.crc; info.id = slot + 1; info.valid = active.valid == 1;
}
esp_err_t rom_init(void)
{
    if (!mutex) mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    uploading = faulted = boot_pending = file_open = false;
    memset(&directory, 0, sizeof(directory)); memset(&info, 0, sizeof(info));
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, APP_ROM_SUBTYPE, APP_ROM_PARTITION);
    if (!partition || !partition->erase_size || partition->size % partition->erase_size) return ESP_ERR_NOT_FOUND;
    esp_err_t err = nvs_open("gba_app", NVS_READWRITE, &storage);
    if (err != ESP_OK) return err;
    size_t length = sizeof(directory);
    err = nvs_get_blob(storage, "rom", &directory, &length);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        memset(&directory, 0, sizeof(directory)); directory.version = ROM_METADATA_VERSION;
    } else if (err == ESP_OK && length == sizeof(rom_metadata_v1_t) && directory.version == 1) {
        rom_metadata_v1_t old; memcpy(&old, &directory, sizeof(old));
        memset(&directory, 0, sizeof(directory)); directory.version = ROM_METADATA_VERSION;
        if (old.valid == 1) {
            rom_entry_t *e = &directory.games[0];
            e->size = old.size; e->crc = old.crc; e->valid = 1;
            memcpy(e->name, old.name, sizeof(e->name));
            if (!valid_entry(e)) return ESP_ERR_INVALID_RESPONSE;
        }
        err = save_directory();
        if (err != ESP_OK) return err;
        ESP_LOGI("rom", "Migrated single-ROM storage to library; game data preserved");
    } else if (err != ESP_OK || length != sizeof(directory) || directory.version != ROM_METADATA_VERSION) {
        return err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err;
    }
    for (unsigned i = 0; i < ROM_MAX_GAMES; i++) {
        const rom_entry_t *a = &directory.games[i];
        if (!a->valid) continue;
        if (!valid_entry(a)) return ESP_ERR_INVALID_RESPONSE;
        for (unsigned j = 0; j < i; j++) {
            const rom_entry_t *b = &directory.games[j];
            if (b->valid && a->offset < b->offset + allocated(b->size) && b->offset < a->offset + allocated(a->size)) return ESP_ERR_INVALID_RESPONSE;
        }
    }
    ESP_LOGI("rom", "Library ready: %lu bytes; %u game slots", (unsigned long)partition->size, ROM_MAX_GAMES);
    return ESP_OK;
}
/* Walk extents by offset, independently of menu/slot order. */
static uint32_t find_space(uint32_t need, uint32_t *largest)
{
    uint32_t cursor = 0, found = UINT32_MAX; *largest = 0;
    while (cursor < partition->size) {
        uint32_t next = partition->size, end = partition->size;
        for (unsigned i = 0; i < ROM_MAX_GAMES; i++) {
            const rom_entry_t *e = &directory.games[i];
            if (e->valid && e->offset >= cursor && e->offset < next) { next = e->offset; end = e->offset + allocated(e->size); }
        }
        uint32_t gap = next - cursor;
        if (gap > *largest) *largest = gap;
        if (found == UINT32_MAX && gap >= need) found = cursor;
        cursor = end;
    }
    return found;
}
void rom_get_library(rom_library_t *out)
{
    lock(); memset(out, 0, sizeof(*out));
    out->capacity = partition->size; out->block_size = partition->erase_size;
    for (unsigned i = 0; i < ROM_MAX_GAMES; i++) {
        rom_entry_t *e = &directory.games[i]; if (!e->valid) continue;
        rom_info_t *g = &out->games[out->count++];
        memcpy(g->name, e->name, sizeof(g->name));
        g->id = i + 1; g->size = e->size; g->crc = e->crc; g->valid = true; out->used += allocated(e->size);
    }
    out->free = out->capacity - out->used; find_space(1, &out->largest_free);
    out->uploading = uploading; out->locked = faulted || boot_pending;
    if (uploading) { out->upload_size = pending.size; out->upload_written = written; }
    unlock();
}
const rom_info_t *rom_get_info(void) { return &info; }
size_t rom_capacity(void) { return partition ? partition->size : 0; }
static esp_err_t validate_contents(const rom_entry_t *e)
{
    uint8_t buffer[1024];
    esp_err_t err = esp_partition_read(partition, e->offset, buffer, GBA_HEADER_SIZE);
    if (err != ESP_OK) return err;
    if ((buffer[3] & 0xfe) != 0xea || buffer[0xb2] != 0x96) return ESP_ERR_INVALID_RESPONSE;
    uint8_t checksum = 0;
    for (size_t i = 0xa0; i <= 0xbc; i++) checksum -= buffer[i];
    if ((uint8_t)(checksum - 0x19) != buffer[0xbd]) return ESP_ERR_INVALID_CRC;
    uint32_t crc = 0;
    for (size_t offset = 0; offset < e->size;) {
        size_t count = e->size - offset; if (count > sizeof(buffer)) count = sizeof(buffer);
        err = esp_partition_read(partition, e->offset + offset, buffer, count);
        if (err != ESP_OK) return err;
        crc = esp_rom_crc32_le(crc, buffer, count); offset += count;
        if (offset % (64 * 1024) == 0) vTaskDelay(1);
    }
    return crc == e->crc ? ESP_OK : ESP_ERR_INVALID_CRC;
}
esp_err_t rom_validate_installed(void)
{
    if (!info.valid || uploading) return ESP_ERR_INVALID_STATE;
    return validate_contents(&active);
}
esp_err_t rom_upload_begin(const char *name, size_t size)
{
    lock(); esp_err_t err = ESP_OK;
    if (uploading || file_open || faulted || boot_pending) err = ESP_ERR_INVALID_STATE;
    else if (!name || !valid_name(name) || size < GBA_HEADER_SIZE || size > partition->size) err = ESP_ERR_INVALID_ARG;
    else {
        unsigned slot = ROM_MAX_GAMES;
        for (unsigned i = 0; i < ROM_MAX_GAMES; i++) {
            if (!directory.games[i].valid && slot == ROM_MAX_GAMES) slot = i;
            if (directory.games[i].valid && !strcasecmp(name, directory.games[i].name)) { err = ESP_ERR_NOT_SUPPORTED; break; }
        }
        uint32_t largest, offset = find_space(allocated(size), &largest);
        if (err == ESP_OK && (slot == ROM_MAX_GAMES || offset == UINT32_MAX)) err = ESP_ERR_NO_MEM;
        if (err == ESP_OK) {
            memset(&pending, 0, sizeof(pending)); pending.offset = offset; pending.size = size;
            memcpy(pending.name, name, strlen(name) + 1);
            upload_slot = slot; written = erased = 0; uploading = true;
        }
    }
    unlock(); return err;
}
esp_err_t rom_upload_write(const void *data, size_t size)
{
    lock(); esp_err_t err = ESP_OK;
    if (!uploading) err = ESP_ERR_INVALID_STATE;
    else if (!data || !size || size > APP_UPLOAD_CHUNK_SIZE || size > pending.size - written) err = ESP_ERR_INVALID_ARG;
    else {
        while (erased < written + size) {
            err = esp_partition_erase_range(partition, pending.offset + erased, partition->erase_size);
            if (err != ESP_OK) break;
            erased += partition->erase_size; vTaskDelay(1);
        }
        if (err == ESP_OK) err = esp_partition_write(partition, pending.offset + written, data, size);
        if (err == ESP_OK) { pending.crc = esp_rom_crc32_le(pending.crc, data, size); written += size; }
    }
    unlock(); return err;
}
void rom_upload_abort(void) { lock(); uploading = false; unlock(); }
esp_err_t rom_upload_finish(void)
{
    lock();
    esp_err_t err = !uploading ? ESP_ERR_INVALID_STATE : written != pending.size ? ESP_ERR_INVALID_SIZE : validate_contents(&pending);
    if (err == ESP_OK) {
        pending.valid = 1; directory.games[upload_slot] = pending;
        err = save_directory();
        if (err != ESP_OK) memset(&directory.games[upload_slot], 0, sizeof(pending));
    }
    uploading = false; unlock(); return err;
}
esp_err_t rom_delete(uint32_t id)
{
    lock(); esp_err_t err = ESP_OK;
    if (uploading || file_open || faulted || boot_pending) err = ESP_ERR_INVALID_STATE;
    else if (!id || id > ROM_MAX_GAMES || !directory.games[id - 1].valid) err = ESP_ERR_NOT_FOUND;
    else {
        rom_entry_t old = directory.games[id - 1]; memset(&directory.games[id - 1], 0, sizeof(old));
        err = save_directory(); if (err != ESP_OK) directory.games[id - 1] = old;
    }
    unlock(); return err;
}
static esp_err_t request_game_boot(uint32_t id, bool load_state)
{
    lock(); esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!uploading && !faulted && !boot_pending && id && id <= ROM_MAX_GAMES && directory.games[id - 1].valid) {
        err = nvs_set_u8(storage, "play_once", id);
        if (err == ESP_OK) err = nvs_set_u8(storage, "load_once", load_state ? 1 : 0);
        if (err == ESP_OK) err = nvs_commit(storage);
        if (err == ESP_OK) boot_pending = true; else faulted = true;
    }
    unlock(); return err;
}
esp_err_t rom_request_game_boot(uint32_t id) { return request_game_boot(id, false); }
esp_err_t rom_request_game_load(uint32_t id) { return request_game_boot(id, true); }
esp_err_t rom_consume_game_boot_mode(bool *requested, bool *load_state)
{
    uint8_t flag = 0, load_flag = 0; *requested = false; *load_state = false;
    esp_err_t err = nvs_get_u8(storage, "play_once", &flag);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    err = nvs_get_u8(storage, "load_once", &load_flag);
    if (err == ESP_ERR_NVS_NOT_FOUND) load_flag = 0;
    else if (err != ESP_OK) return err;
    if (load_flag > 1) return ESP_ERR_INVALID_RESPONSE;
    if (flag) {
        err = nvs_set_u8(storage, "play_once", 0);
        if (err == ESP_OK) err = nvs_set_u8(storage, "load_once", 0);
        if (err == ESP_OK) err = nvs_commit(storage);
        if (err != ESP_OK) return err;
        if (flag <= ROM_MAX_GAMES && directory.games[flag - 1].valid) {
            set_active(flag - 1); *requested = true; *load_state = load_flag != 0;
        }
    }
    return ESP_OK;
}
esp_err_t rom_consume_game_boot(bool *requested)
{
    bool load_state;
    return rom_consume_game_boot_mode(requested, &load_state);
}
/* Game-mode-only VFS: the selected extent is immutable with Wi-Fi off. */
static int romfs_open(const char *path, int flags, int mode)
{
    if (strcmp(path, "/game.gba") || !info.valid || uploading) { errno = ENOENT; return -1; }
    if ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC | O_APPEND))) { errno = EACCES; return -1; }
    if (file_open) { errno = EMFILE; return -1; }
    file_open = true; file_position = 0; return 0;
}
static bool valid_fd(int fd)
{
    if (fd != 0 || !file_open) { errno = EBADF; return false; } return true;
}
static ssize_t romfs_read(int fd, void *dst, size_t size)
{
    if (!valid_fd(fd)) return -1;
    size_t remaining = active.size - file_position; if (size > remaining) size = remaining;
    if (size && esp_partition_read(partition, active.offset + file_position, dst, size) != ESP_OK) { errno = EIO; return -1; }
    file_position += size; return size;
}
static off_t romfs_lseek(int fd, off_t offset, int whence)
{
    if (!valid_fd(fd)) return -1;
    int64_t base;
    switch (whence) {
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = file_position; break;
    case SEEK_END: base = active.size; break;
    default: errno = EINVAL; return -1;
    }
    int64_t position = base + offset;
    if (position < 0 || position > active.size) { errno = EINVAL; return -1; }
    file_position = position; return position;
}
static int romfs_close(int fd) { if (!valid_fd(fd)) return -1; file_open = false; return 0; }
static int romfs_fstat(int fd, struct stat *st)
{
    if (!valid_fd(fd)) return -1;
    memset(st, 0, sizeof(*st)); st->st_size = active.size; st->st_mode = S_IFREG | S_IRUSR; return 0;
}
esp_err_t rom_register_vfs(void)
{
    static const esp_vfs_t vfs = {.flags = ESP_VFS_FLAG_DEFAULT, .open = romfs_open,
        .read = romfs_read, .lseek = romfs_lseek, .close = romfs_close, .fstat = romfs_fstat};
    if (!info.valid || uploading) return ESP_ERR_INVALID_STATE;
    return esp_vfs_register("/rom", &vfs, NULL);
}
