#include "../main/progress.c"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
int test_errno;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return 1; }
int xSemaphoreTake(SemaphoreHandle_t handle, unsigned ticks) { return 1; }
int xSemaphoreGive(SemaphoreHandle_t handle) { return 1; }
static esp_partition_t fake_partition;
static uint8_t flash[0x400000], source[640 * 1024], output[640 * 1024];
static save_directory_t disk, staged;
static bool has_disk, dirty, fail_commit, fail_erase, fail_write, corrupt_write;
static unsigned erases, writes, safety_errors;
static const progress_key_t game_a = {.crc = 123, .size = 4194304};
static const progress_key_t game_b = {.crc = 456, .size = 4194304};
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
    return type == ESP_PARTITION_TYPE_DATA && subtype == 0x41 && !strcmp(name, "state") ? &fake_partition : NULL;
}
static void check_extent(size_t offset, size_t n)
{
    if (!has_disk) return;
    for (unsigned i = 0; i < SAVE_RECORDS; i++) {
        save_entry_t *e = &disk.entries[i];
        if (e->kind && offset < e->offset + extent(e->size) && e->offset < offset + n) safety_errors++;
    }
}
esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *dst, size_t n)
{
    if (off > p->size || n > p->size - off) return ESP_FAIL;
    memcpy(dst, flash + off, n); return ESP_OK;
}
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t n)
{
    check_extent(off, n);
    if (fail_erase || off % 4096 || n % 4096 || off > p->size || n > p->size - off) return ESP_FAIL;
    memset(flash + off, 255, n); erases++; return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t *p, size_t off, const void *src, size_t n)
{
    check_extent(off, n);
    if (fail_write || n > SAVE_CHUNK || off > p->size || n > p->size - off) return ESP_FAIL;
    const uint8_t *data = src;
    for (unsigned i = 0; i < n; i++) flash[off + i] &= data[i];
    if (corrupt_write && n) flash[off] ^= 1;
    writes++; return ESP_OK;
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
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *dst, size_t *size)
{
    if (!has_disk) return ESP_ERR_NVS_NOT_FOUND;
    if (*size < sizeof(disk)) return ESP_ERR_NVS_INVALID_LENGTH;
    *size = sizeof(disk); memcpy(dst, &disk, sizeof(disk)); return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *src, size_t size)
{
    if (size != sizeof(staged)) return ESP_FAIL;
    memcpy(&staged, src, size); dirty = true; return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h)
{
    if (fail_commit) return ESP_FAIL;
    if (dirty) { disk = staged; has_disk = true; dirty = false; } return ESP_OK;
}
void vTaskDelay(unsigned ticks) {}
static int equal(const void *a, const void *b, unsigned n)
{
    const uint8_t *x = a, *y = b;
    for (unsigned i = 0; i < n; i++) if (x[i] != y[i]) return 0;
    return 1;
}
int run_test_case(int test)
{
    fake_partition = (esp_partition_t){.size = sizeof(flash), .erase_size = 4096, .address = 0xc00000};
    has_disk = dirty = fail_commit = fail_erase = fail_write = corrupt_write = false;
    erases = writes = safety_errors = 0;
    memset(flash, 255, sizeof(flash)); memset(&disk, 0, sizeof(disk));
    for (unsigned i = 0; i < sizeof(source); i++) source[i] = i * 17 + 3;
    CHECK(progress_init() == ESP_OK);
    progress_info_t info;
    switch (test) {
    case 0:
        CHECK(!progress_exists(game_a, PROGRESS_STATE));
        CHECK(progress_get_info(game_a, PROGRESS_STATE, &info) == ESP_ERR_NOT_FOUND);
        CHECK(progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_ERR_NOT_FOUND); break;
    case 1:
        CHECK(progress_put(game_a, PROGRESS_STATE, 7, source, 3001) == ESP_OK);
        CHECK(progress_init() == ESP_OK && progress_exists(game_a, PROGRESS_STATE));
        CHECK(progress_get_info(game_a, PROGRESS_STATE, &info) == ESP_OK);
        CHECK(info.schema == 7 && info.size == 3001 && info.crc == esp_rom_crc32_le(0, source, 3001));
        CHECK(progress_get(game_a, PROGRESS_STATE, 7, output, 3001) == ESP_OK && equal(source, output, 3001));
        CHECK(progress_get(game_a, PROGRESS_STATE, 8, output, 3001) == ESP_ERR_INVALID_SIZE); break;
    case 2:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_put(game_b, PROGRESS_STATE, 1, source + 1, 3001) == ESP_OK);
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source + 2, 3001) == ESP_OK);
        CHECK(progress_get(game_b, PROGRESS_STATE, 1, output, 3001) == ESP_OK && equal(source + 1, output, 3001));
        CHECK(progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_OK && equal(source + 2, output, 3001)); break;
    case 3: case 4: case 5: case 6:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        fail_erase = test == 3; fail_write = test == 4; fail_commit = test == 5; corrupt_write = test == 6;
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source + 1, 3001) != ESP_OK);
        if (test == 5) CHECK(progress_put(game_b, PROGRESS_STATE, 1, source, 3001) == ESP_ERR_INVALID_STATE);
        fail_erase = fail_write = fail_commit = corrupt_write = dirty = false;
        CHECK(progress_init() == ESP_OK);
        CHECK(progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_OK && equal(source, output, 3001)); break;
    case 7:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        flash[200] ^= 1;
        CHECK(progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_ERR_INVALID_CRC); break;
    case 8:
        fake_partition.size = 4096;
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source + 1, 3001) == ESP_ERR_NO_MEM && erases == 1); break;
    case 9: {
        progress_key_t changed_size = {.crc = 123, .size = 8388608};
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_get(game_b, PROGRESS_STATE, 1, output, 3001) == ESP_ERR_NOT_FOUND);
        CHECK(progress_get(changed_size, PROGRESS_STATE, 1, output, 3001) == ESP_ERR_NOT_FOUND); break; }
    case 10:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_put(game_a, PROGRESS_BATTERY, 1, source + 1, 3001) == ESP_OK);
        CHECK(progress_get(game_a, PROGRESS_BATTERY, 1, output, 3001) == ESP_OK && equal(source + 1, output, 3001)); break;
    case 11:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_put(game_b, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        disk.entries[1].offset = 0;
        CHECK(progress_init() == ESP_ERR_INVALID_RESPONSE && erases == 2); break;
    case 12:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        memset(flash + 4096, 0, 4096); /* power loss before publishing metadata */
        CHECK(progress_init() == ESP_OK && progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_OK && equal(source, output, 3001)); break;
    case 13: {
        unsigned size = 416 * 1024 + 128 * 1024 + 240 * 160 * 2;
        CHECK(progress_put(game_a, PROGRESS_STATE, 123, source, size) == ESP_OK);
        CHECK(progress_put(game_a, PROGRESS_BATTERY, 1, source, 128 * 1024) == ESP_OK);
        CHECK(progress_init() == ESP_OK && progress_get(game_a, PROGRESS_STATE, 123, output, size) == ESP_OK && equal(source, output, size)); break; }
    case 14: {
        for (unsigned i = 0; i < 20; i++) CHECK(progress_put(game_a, PROGRESS_STATE, 1, source + i, 3001) == ESP_OK);
        progress_space_t space; progress_space(&space);
        CHECK(space.used == 4096 && space.free == sizeof(flash) - 4096);
        CHECK(progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_OK && equal(source + 19, output, 3001)); break; }
    case 15:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_get(game_a, PROGRESS_STATE, 1, output, 3000) == ESP_ERR_INVALID_SIZE); break;
    case 16:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_put(game_a, PROGRESS_BATTERY, 1, source, 3001) == ESP_OK);
        CHECK(progress_put(game_b, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        CHECK(progress_delete(game_a, PROGRESS_STATE) == ESP_OK && progress_init() == ESP_OK);
        CHECK(!progress_exists(game_a, PROGRESS_STATE) && progress_exists(game_a, PROGRESS_BATTERY) && progress_exists(game_b, PROGRESS_STATE)); break;
    case 17:
        CHECK(progress_put(game_a, PROGRESS_STATE, 1, source, 3001) == ESP_OK);
        fail_commit = true; CHECK(progress_delete(game_a, PROGRESS_STATE) != ESP_OK);
        fail_commit = dirty = false;
        CHECK(progress_init() == ESP_OK && progress_get(game_a, PROGRESS_STATE, 1, output, 3001) == ESP_OK && equal(source, output, 3001)); break;
    case 18: {
        unsigned lengths[8]={0}, tags[8]={0}, seed=4819;
        for(unsigned op=0;op<1000;op++) {
            seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
            unsigned index=seed%8, n=192+(seed%3000), tag=op%251;
            progress_key_t key={.crc=100+index/2,.size=4096};unsigned kind=index%2+1;
            fail_erase=(seed%37)==0;fail_write=(seed%41)==0;fail_commit=(seed%43)==0;
            if(seed%7==0) { if(progress_delete(key,kind)==ESP_OK) lengths[index]=0; }
            else { memset(source,tag,n);if(progress_put(key,kind,1,source,n)==ESP_OK){lengths[index]=n;tags[index]=tag;} }
            fail_erase=fail_write=fail_commit=dirty=false;
            CHECK(progress_init()==ESP_OK);
            for(unsigned i=0;i<8;i++) {
                progress_key_t check={.crc=100+i/2,.size=4096};
                if(!lengths[i]) { CHECK(!progress_exists(check,i%2+1));continue; }
                CHECK(progress_get(check,i%2+1,1,output,lengths[i])==ESP_OK);
                for(unsigned j=0;j<lengths[i];j++) CHECK(output[j]==tags[i]);
            }
        }
        break;
    }
    default: return __LINE__;
    }
    CHECK(!safety_errors); return 0;
}
