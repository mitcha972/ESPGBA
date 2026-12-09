#pragma once
#include "test_sdk.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#include "savestate.h"
extern u32 palette_ram_converted[512],reg[128],instruction_count;
extern u16 palette_ram[512];
#define OAM_UPDATED 64
unsigned convert_palette(unsigned);
unsigned eswap16(unsigned);
void video_reload_counters(void);
#define DECL(n) bool n##_check_savestate(const u8 *); bool n##_read_savestate(const u8 *); unsigned n##_write_savestate(u8 *);
DECL(cpu) DECL(input) DECL(main) DECL(memory) DECL(sound)
