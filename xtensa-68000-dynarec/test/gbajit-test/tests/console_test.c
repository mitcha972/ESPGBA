#include "test_sdk.h"
#define CONSOLE_PARSER_TEST
#include "../main/console.c"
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


uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t *data,uint32_t n){return crc;}
static unsigned calls,bad_callback; static char last[64];
static void callback(const char *text) { unsigned n=strnlen(text,64); if(n>=64){bad_callback=1;return;} for(unsigned i=0;i<n;i++) if((unsigned char)text[i]<32 || (unsigned char)text[i]>=127) bad_callback=1; memcpy(last,text,n+1); calls++; }
static void feed(const char *s) { while(*s) console_feed(*s++,callback); }
int run_test_case(int test)
{
    console_reset();calls=bad_callback=0;
    switch(test) {
    case 0: feed("menu\r\n");CHECK(calls==1&&!strcmp(last,"menu"));feed("resume\r");CHECK(calls==2);feed("\n");CHECK(calls==2);break;
    case 1: feed("exit");for(unsigned i=0;i<100;i++)console_feed('x',callback);feed("\n");CHECK(!calls);feed("resume\n");CHECK(calls==1&&!strcmp(last,"resume"));break;
    case 2: feed("ex");console_feed(0,callback);feed("it\n");CHECK(!calls);break;
    case 3: feed("\x1b[A");CHECK(calls==1&&!strcmp(last,"up"));feed("save\x1b[B\n");CHECK(calls==1);break;
    case 4: feed("\x1b[\n");CHECK(!calls);feed("menu\n");CHECK(calls==1&&!strcmp(last,"menu"));break;
    case 5: feed("mex\bnu\n");CHECK(calls==1&&!strcmp(last,"menu"));break;
    case 6: for(unsigned i=0;i<63;i++)console_feed('x',callback);feed("\n");CHECK(calls==1&&strlen(last)==63);for(unsigned i=0;i<64;i++)console_feed('x',callback);feed("\n");CHECK(calls==1);break;
    case 7: { unsigned r=12345;for(unsigned i=0;i<100000;i++){r^=r<<13;r^=r>>17;r^=r<<5;console_feed(r&255,callback);}console_reset();feed("resume\n");CHECK(!strcmp(last,"resume"));break; }
    default:return __LINE__;
    }
    CHECK(!bad_callback);return 0;
}
