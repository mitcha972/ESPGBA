#include "parser_sdk.h"
#include "core_savestate.c"
#define CHECK(x) do { if (!(x)) return __LINE__; } while(0)
int test_errno;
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


int memcmp(const void *a, const void *b, size_t n) { const u8 *x=a,*y=b; for(size_t i=0;i<n;i++) if(x[i]!=y[i]) return x[i]-y[i]; return 0; }
void *memchr(const void *a, int c, size_t n) { const u8 *p=a; for(size_t i=0;i<n;i++) if(p[i]==(u8)c) return (void *)(p+i); return NULL; }
u32 palette_ram_converted[512], reg[128], instruction_count;
u16 palette_ram[512];
unsigned convert_palette(unsigned n) { return n; }
unsigned eswap16(unsigned n) { return n; }
void video_reload_counters(void) {}
#define STUB(n) bool n##_check_savestate(const u8 *p){return true;} bool n##_read_savestate(const u8 *p){return true;} unsigned n##_write_savestate(u8 *p){return 0;}
STUB(cpu) STUB(input) STUB(main) STUB(memory) STUB(sound)
uint32_t esp_rom_crc32_le(uint32_t a, const uint8_t *b, uint32_t n) { return a; }
static u8 data[GBA_STATE_MEM_SIZE];
static u32 rnd=1234567;
static u32 random32(void) { rnd^=rnd<<13; rnd^=rnd>>17; rnd^=rnd<<5; return rnd; }
int run_test_case(int test)
{
    memset(data,0,sizeof(data));
    u8 *p=data,*hdr=data; u32 output[3]={0xaaaaaaaa,0xbbbbbbbb,0xcccccccc};
    switch(test) {
    case 0: {
        bson_write_u32(p,0); u32 array[2]={123,456}; bson_write_int32array(p,"arr",array,2); *p++=0;
        bson_write_u32(hdr,p-data);
        CHECK(!bson_read_int32_array(data,"arr",output,1)); CHECK(output[1]==0xbbbbbbbb); break; }
    case 1:
        data[0]=5; CHECK(!bson_read_int32_array(data,"absent",output,1)); break;
    case 2:
        bson_write_u32(p,0); bson_write_bytes(p,"number","1234",4); *p++=0; bson_write_u32(hdr,p-data);
        CHECK(!bson_read_int32(data,"number",output)); break;
    case 3:
        data[0]=12; data[4]=BSON_TYPE_INT32; memset(data+5,'x',6); data[11]=0;
        CHECK(!bson_contains_key(data,"x",BSON_TYPE_INT32)); break;
    case 4:
        data[0]=13; data[4]=BSON_TYPE_DOC; data[5]='d'; data[6]=0; data[7]=255;
        CHECK(bson_find_key(data,"d")==NULL); break;
    case 5:
        data[0]=10; data[4]=0x77; data[5]='k'; data[6]=0;
        CHECK(!bson_contains_key(data,"k",0x77)); break;
    case 6:
        bson_write_u32(p,0); bson_write_bytes(p,"bytes","1234",4); *p++=0; bson_write_u32(hdr,p-data);
        CHECK(!bson_read_bytes(data,"bytes",output,5) && output[0]==0xaaaaaaaa); break;
    case 7:
        gba_save_state(data); CHECK(gba_load_state(data)); break;
    case 8:
        gba_save_state(data); data[4]=BSON_TYPE_BIN;
        CHECK(!gba_load_state(data)); break;
    case 9:
        for(unsigned n=0;n<20000;n++) {
            unsigned len=5+random32()%250;
            for(unsigned i=0;i<len;i++) data[i]=random32();
            p=data; bson_write_u32(p,len); data[len-1]=0;
            (void)bson_find_key(data,"key"); (void)bson_contains_key(data,"key",BSON_TYPE_INT32);
            (void)bson_read_int32(data,"key",output);
            output[0]=0xaaaaaaaa; output[1]=0xbbbbbbbb;
            (void)bson_read_int32_array(data,"key",output,1);
            CHECK(output[1]==0xbbbbbbbb);
        }
        break;
    default: return __LINE__;
    }
    return 0;
}
