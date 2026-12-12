/* Compile the actual storage implementation with failure-injectable SDK doubles. */
#include "../main/rom.c"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)
int test_errno;
static esp_partition_t fake_partition;
static uint8_t flash[0x800000], fixture[APP_UPLOAD_CHUNK_SIZE];
static uint8_t disk[sizeof(rom_directory_t)], nvs_pending[sizeof(rom_directory_t)];
static size_t disk_length, pending_length;
static bool blob_dirty;
static uint8_t disk_flag, pending_flag, disk_load_flag, pending_load_flag;
static bool flag_dirty, load_flag_dirty;
static bool fail_commit, fail_erase, fail_write, corrupt_write;
static unsigned erase_count, write_count, safety_errors;
static const esp_vfs_t *registered_vfs;
static rom_library_t snapshot;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return 1; }
int xSemaphoreTake(SemaphoreHandle_t handle, unsigned ticks) { return 1; }
int xSemaphoreGive(SemaphoreHandle_t handle) { return 1; }
static void check_write(size_t offset, size_t count)
{
    if (disk_flag) safety_errors++;
    if (disk_length != sizeof(rom_directory_t)) return;
    const rom_directory_t *d = (const rom_directory_t *)disk;
    for (unsigned i = 0; i < ROM_MAX_GAMES; i++) {
        const rom_entry_t *e = &d->games[i];
        if (e->valid && offset < e->offset + allocated(e->size) && e->offset < offset + count) safety_errors++;
    }
}
/* Freestanding libc lets the same tests run with IDF's bundled clang on Windows. */
void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst; const uint8_t *s = src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}
void *memset(void *dst, int value, size_t n)
{
    uint8_t *d = dst;
    for (size_t i = 0; i < n; i++) d[i] = value;
    return dst;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
size_t strnlen(const char *s, size_t max) { size_t n = 0; while (n < max && s[n]) n++; return n; }
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) { if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i]; if (!a[i]) return 0; }
    return 0;
}
static unsigned lower(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int strcasecmp(const char *a, const char *b)
{
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *name)
{
    return type == ESP_PARTITION_TYPE_DATA && subtype == 0x40 && !strcmp(name, "rom") ? &fake_partition : NULL;
}
esp_err_t esp_partition_read(const esp_partition_t *p, size_t offset, void *dst, size_t count)
{
    if (offset > p->size || count > p->size - offset) return ESP_FAIL;
    memcpy(dst, flash + offset, count);
    return ESP_OK;
}
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t offset, size_t count)
{
    check_write(offset, count);
    if (offset % p->erase_size || count % p->erase_size || offset > p->size || count > p->size - offset) return ESP_FAIL;
    if (fail_erase) return ESP_FAIL;
    erase_count++;
    memset(flash + offset, 0xff, count);
    return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t *p, size_t offset, const void *src, size_t count)
{
    check_write(offset, count);
    if (count > APP_UPLOAD_CHUNK_SIZE) safety_errors++;
    if (offset > p->size || count > p->size - offset || fail_write) return ESP_FAIL;
    write_count++;
    const uint8_t *data = src;
    for (size_t i = 0; i < count; i++) flash[offset + i] &= data[i];
    if (corrupt_write && count > 200) flash[offset + 200] ^= 1;
    return ESP_OK;
}
uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *data, uint32_t count)
{
    crc = ~crc;
    for (uint32_t i = 0; i < count; i++) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    return ~crc;
}
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *handle) { *handle = 1; return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *dst, size_t *size)
{
    if (!disk_length) return ESP_ERR_NVS_NOT_FOUND;
    if (*size < disk_length) return ESP_ERR_NVS_INVALID_LENGTH;
    *size = disk_length; memcpy(dst, disk, *size); return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *src, size_t size)
{
    if (size > sizeof(nvs_pending)) return ESP_FAIL;
    memcpy(nvs_pending, src, size); pending_length = size; blob_dirty = true; return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value)
{
    *value = !strcmp(key, "load_once") ? disk_load_flag : disk_flag; return ESP_OK;
}
esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value)
{
    if (!strcmp(key, "load_once")) { pending_load_flag = value; load_flag_dirty = true; }
    else { pending_flag = value; flag_dirty = true; }
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle)
{
    if (fail_commit) return ESP_FAIL;
    if (blob_dirty) { memcpy(disk, nvs_pending, pending_length); disk_length = pending_length; }
    if (flag_dirty) disk_flag = pending_flag;
    if (load_flag_dirty) disk_load_flag = pending_load_flag;
    flag_dirty = load_flag_dirty = blob_dirty = false;
    return ESP_OK;
}
esp_err_t esp_vfs_register(const char *path, const esp_vfs_t *vfs, void *context)
{
    registered_vfs = vfs; return ESP_OK;
}
void vTaskDelay(unsigned ticks) {}

static void reset_test(void)
{
    fake_partition = (esp_partition_t){.size = sizeof(flash), .address = 0x400000, .erase_size = 4096};
    disk_length = pending_length = 0; blob_dirty = flag_dirty = false;
    fail_commit = fail_write = fail_erase = corrupt_write = false;
    disk_flag = pending_flag = disk_load_flag = pending_load_flag = 0;
    flag_dirty = load_flag_dirty = false;
    erase_count = write_count = safety_errors = 0;
    registered_vfs = NULL;
    memset(&disk, 0, sizeof(disk));
    memset(flash, 0xff, sizeof(flash));
    for (size_t i = 0; i < sizeof(fixture); i++) fixture[i] = (i * 17 + 3) & 0xff;
    fixture[3] = 0xea; fixture[0xb2] = 0x96;
    uint8_t sum = 0;
    for (unsigned i = 0xa0; i <= 0xbc; i++) sum -= fixture[i];
    fixture[0xbd] = sum - 0x19;
}

static int install(const char *name, size_t size)
{
    if (rom_upload_begin(name, size) != ESP_OK) return -1;
    size_t offset = 0;
    while (offset < size) {
        size_t count = size - offset < sizeof(fixture) ? size - offset : sizeof(fixture);
        if (rom_upload_write(fixture, count) != ESP_OK) return -2;
        offset += count;
    }
    return rom_upload_finish();
}

static unsigned count(void) { rom_get_library(&snapshot); return snapshot.count; }
static int select_game(unsigned id)
{
    bool requested = false;
    if (rom_request_game_boot(id) != ESP_OK || rom_init() != ESP_OK || rom_consume_game_boot(&requested) != ESP_OK || !requested) return -1;
    return rom_validate_installed();
}
int run_test_case(int test)
{
    reset_test(); CHECK(rom_init() == ESP_OK);
    switch (test) {
    case 0: { bool requested = true;
        CHECK(count() == 0 && snapshot.free == sizeof(flash));
        CHECK(rom_request_game_boot(1) != ESP_OK);
        CHECK(rom_consume_game_boot(&requested) == ESP_OK && !requested); break; }
    case 1:
        CHECK(install("one.gba", 3001) == ESP_OK && install("two.gba", 7001) == ESP_OK);
        CHECK(rom_init() == ESP_OK && count() == 2 && snapshot.used == 12288);
        CHECK(select_game(2) == ESP_OK && rom_get_info()->size == 7001); break;
    case 2:
        CHECK(install("old.gba", 3001) == ESP_OK);
        CHECK(rom_upload_begin("large.gba", sizeof(flash) + 1) == ESP_ERR_INVALID_ARG);
        CHECK(erase_count == 1 && count() == 1); break;
    case 3:
        CHECK(rom_upload_begin("../bad.gba", 3001) == ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("._bad.gba", 3001) == ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("bad.txt", 3001) == ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("small.gba", 191) == ESP_ERR_INVALID_ARG);
        CHECK(!erase_count); break;
    case 4:
        CHECK(install("old.gba", 3001) == ESP_OK);
        CHECK(rom_upload_begin("partial.gba", 3001) == ESP_OK);
        CHECK(rom_upload_write(fixture, 192) == ESP_OK);
        CHECK(rom_init() == ESP_OK && count() == 1 && select_game(1) == ESP_OK); break;
    case 5:
        CHECK(install("old.gba", 3001) == ESP_OK);
        CHECK(rom_upload_begin("new.gba", 3001) == ESP_OK);
        CHECK(rom_request_game_boot(1) == ESP_ERR_INVALID_STATE && rom_delete(1) == ESP_ERR_INVALID_STATE);
        rom_upload_abort(); CHECK(count() == 1); break;
    case 6: case 7: case 8:
        CHECK(install("old.gba", 3001) == ESP_OK);
        if (test == 6) fixture[0xb2] = 0;
        if (test == 7) fixture[0xbd] ^= 1;
        if (test == 8) corrupt_write = true;
        CHECK(install("bad.gba", 3001) != ESP_OK);
        CHECK(count() == 1 && select_game(1) == ESP_OK); break;
    case 9:
        CHECK(install("old.gba", 3001) == ESP_OK);
        fail_commit = true; CHECK(install("new.gba", 3001) != ESP_OK);
        CHECK(rom_upload_begin("retry.gba", 3001) == ESP_ERR_INVALID_STATE);
        CHECK(count() == 1 && snapshot.locked);
        fail_commit = false; blob_dirty = flag_dirty = false;
        CHECK(rom_init() == ESP_OK && select_game(1) == ESP_OK); break;
    case 10:
        CHECK(install("old.gba", 3001) == ESP_OK);
        fail_erase = true; CHECK(install("erase.gba", 3001) != ESP_OK); rom_upload_abort();
        fail_erase = false; fail_write = true; CHECK(install("write.gba", 3001) != ESP_OK); rom_upload_abort();
        CHECK(count() == 1 && select_game(1) == ESP_OK); break;
    case 11:
        CHECK(install("one.gba", 3001) == ESP_OK && install("two.gba", 3001) == ESP_OK);
        CHECK(rom_delete(1) == ESP_OK && install("three.gba", 3001) == ESP_OK);
        CHECK(directory.games[0].offset == 0 && directory.games[1].offset == 4096);
        CHECK(select_game(2) == ESP_OK); break;
    case 12:
        CHECK(install("one.gba", 3001) == ESP_OK); flash[201] ^= 1;
        CHECK(select_game(1) == ESP_ERR_INVALID_CRC); break;
    case 13: { bool requested;
        CHECK(install("one.gba", 3001) == ESP_OK && install("two.gba", 3001) == ESP_OK);
        CHECK(rom_request_game_boot(2) == ESP_OK && disk_flag == 2);
        CHECK(rom_init() == ESP_OK && rom_consume_game_boot(&requested) == ESP_OK && requested && !disk_flag);
        CHECK(rom_get_info()->id == 2);
        CHECK(rom_init() == ESP_OK && rom_consume_game_boot(&requested) == ESP_OK && !requested); break; }
    case 14: { uint8_t data[20]; struct stat st;
        CHECK(install("one.gba", 3001) == ESP_OK);
        fixture[3000] ^= 1; CHECK(install("two.gba", 3001) == ESP_OK);
        CHECK(select_game(2) == ESP_OK && rom_register_vfs() == ESP_OK);
        CHECK(registered_vfs->open("/game.gba", O_WRONLY, 0) == -1);
        int fd = registered_vfs->open("/game.gba", O_RDONLY, 0);
        CHECK(fd == 0 && registered_vfs->fstat(fd, &st) == 0 && st.st_size == 3001);
        CHECK(registered_vfs->lseek(fd, -1, SEEK_END) == 3000);
        CHECK(registered_vfs->read(fd, data, sizeof(data)) == 1 && data[0] == fixture[3000]);
        CHECK(registered_vfs->read(fd, data, 1) == 0);
        CHECK(registered_vfs->lseek(fd, 1, SEEK_END) == -1);
        CHECK(registered_vfs->close(fd) == 0 && registered_vfs->read(fd, data, 1) == -1); break; }
    case 15:
        CHECK(install("one.gba", 3001) == ESP_OK);
        CHECK(rom_upload_begin("ONE.GBA", 3001) == ESP_ERR_NOT_SUPPORTED && erase_count == 1); break;
    case 16:
        CHECK(install("full.gba", sizeof(flash)) == ESP_OK);
        CHECK(count() == 1 && snapshot.free == 0 && snapshot.largest_free == 0);
        CHECK(rom_upload_begin("more.gba", 3001) == ESP_ERR_NO_MEM); break;
    case 17:
        CHECK(rom_upload_begin("one.gba", 3001) == ESP_OK);
        CHECK(rom_upload_write(fixture, 3002) == ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_write(fixture, 4097) == ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_write(fixture, 192) == ESP_OK);
        CHECK(rom_upload_finish() == ESP_ERR_INVALID_SIZE && count() == 0); break;
    case 18:
        fake_partition.size = 16384;
        CHECK(install("one.gba", 3001) == ESP_OK && install("two.gba", 3001) == ESP_OK);
        CHECK(install("three.gba", 3001) == ESP_OK && install("four.gba", 3001) == ESP_OK);
        CHECK(rom_delete(1) == ESP_OK && rom_delete(3) == ESP_OK);
        CHECK(count() == 2 && snapshot.free == 8192 && snapshot.largest_free == 4096);
        CHECK(rom_upload_begin("large.gba", 8192) == ESP_ERR_NO_MEM);
        CHECK(rom_delete(2) == ESP_OK && install("large.gba", 8192) == ESP_OK); break;
    case 19:
        CHECK(install("one.gba", 3001) == ESP_OK && install("two.gba", 3001) == ESP_OK);
        ((rom_directory_t *)disk)->games[1].offset = 0;
        CHECK(rom_init() == ESP_ERR_INVALID_RESPONSE); break;
    case 20: {
        rom_metadata_v1_t old = {.version = 1, .size = 3001, .valid = 1};
        memcpy(old.name, "legacy.gba", 11); memcpy(flash, fixture, 3001);
        old.crc = esp_rom_crc32_le(0, fixture, 3001);
        memcpy(disk, &old, sizeof(old)); disk_length = sizeof(old);
        CHECK(rom_init() == ESP_OK && count() == 1 && !erase_count);
        CHECK(!strcmp(snapshot.games[0].name, "legacy.gba") && select_game(1) == ESP_OK);
        CHECK(install("new.gba", 3001) == ESP_OK && count() == 2); break; }
    case 21: {
        char name[] = "A.gba";
        for (unsigned i = 0; i < ROM_MAX_GAMES; i++) { name[0] = 'A' + i; CHECK(install(name, 192) == ESP_OK); }
        CHECK(rom_upload_begin("extra.gba", 192) == ESP_ERR_NO_MEM && count() == ROM_MAX_GAMES); break; }
    case 22:
        CHECK(install("one.gba", 3001) == ESP_OK); fail_commit = true;
        CHECK(rom_delete(1) != ESP_OK && count() == 1);
        CHECK(rom_upload_begin("new.gba", 3001) == ESP_ERR_INVALID_STATE && erase_count == 1); break;
    case 23:
        CHECK(install("one.gba", 3001) == ESP_OK && rom_request_game_boot(1) == ESP_OK);
        CHECK(rom_delete(1) == ESP_ERR_INVALID_STATE && rom_upload_begin("new.gba", 3001) == ESP_ERR_INVALID_STATE); break;
    case 25:
        CHECK(rom_upload_begin("\xff.gba",192)==ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("\xc0\xaf.gba",192)==ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("\xed\xa0\x80.gba",192)==ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("\xf4\x90\x80\x80.gba",192)==ESP_ERR_INVALID_ARG);
        CHECK(rom_upload_begin("\xc3\xa9.gba",192)==ESP_OK); rom_upload_abort(); break;
    case 24: { uint32_t id; const char *bad[]={"", "0", "17", "-1", "+1", "1x", " 1", "1 ", "4294967297", "1\n"};
        for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) CHECK(!rom_parse_id(bad[i], &id));
        CHECK(rom_parse_id("1", &id) && id==1 && rom_parse_id("16", &id) && id==16); break; }
    default: return __LINE__;
    }
    CHECK(!safety_errors); return 0;
}
