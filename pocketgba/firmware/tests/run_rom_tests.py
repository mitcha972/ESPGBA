"""Run production rom.c against simulated flash/NVS, without an ESP32.

Pass --cc pointing to a native clang/gcc, or use --emulate with IDF's esp-clang
and the optional unicorn and pyelftools Python packages.
The tiny SDK/libc declarations below are test doubles, never firmware inputs.
"""
import argparse
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SDK = r"""
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_FOUND 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_ARG 3
#define ESP_ERR_INVALID_CRC 4
#define ESP_ERR_INVALID_RESPONSE 5
#define ESP_ERR_INVALID_SIZE 6
#define ESP_ERR_NO_MEM 9
#define ESP_ERR_NOT_SUPPORTED 10
#define ESP_ERR_NVS_NOT_FOUND 7
#define ESP_ERR_NVS_INVALID_LENGTH 8
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_VFS_FLAG_DEFAULT 0
#define NVS_READWRITE 1
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
typedef int64_t off_t;
typedef int64_t ssize_t;
typedef unsigned nvs_handle_t;
typedef struct { uint32_t size, address, erase_size; } esp_partition_t;
struct stat { off_t st_size; int st_mode; };
#define S_IFREG 0x8000
#define S_IRUSR 0x100
#define O_RDONLY 0
#define O_WRONLY 1
#define O_ACCMODE 3
#define O_CREAT 0x100
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
extern int test_errno;
#define errno test_errno
#define ENOENT 2
#define EACCES 13
#define EMFILE 24
#define EBADF 9
#define EINVAL 22
#define EIO 5
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
size_t strlen(const char *);
size_t strnlen(const char *, size_t);
int strcmp(const char *, const char *);
int memcmp(const void *, const void *, size_t);
void *memchr(const void *, int, size_t);
int strncmp(const char *, const char *, size_t);
typedef int SemaphoreHandle_t;
#define portMAX_DELAY 0xffffffff
#define pdTRUE 1
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t, unsigned);
int xSemaphoreGive(SemaphoreHandle_t);
int strcasecmp(const char *, const char *);
typedef struct {
    int flags;
    int (*open)(const char *, int, int);
    ssize_t (*read)(int, void *, size_t);
    off_t (*lseek)(int, off_t, int);
    int (*close)(int);
    int (*fstat)(int, struct stat *);
} esp_vfs_t;
const esp_partition_t *esp_partition_find_first(int, int, const char *);
esp_err_t esp_partition_read(const esp_partition_t *, size_t, void *, size_t);
esp_err_t esp_partition_write(const esp_partition_t *, size_t, const void *, size_t);
esp_err_t esp_partition_erase_range(const esp_partition_t *, size_t, size_t);
uint32_t esp_rom_crc32_le(uint32_t, const uint8_t *, uint32_t);
esp_err_t nvs_open(const char *, int, nvs_handle_t *);
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *, size_t *);
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *, size_t);
esp_err_t nvs_get_u8(nvs_handle_t, const char *, uint8_t *);
esp_err_t nvs_set_u8(nvs_handle_t, const char *, uint8_t);
esp_err_t nvs_commit(nvs_handle_t);
esp_err_t esp_vfs_register(const char *, const esp_vfs_t *, void *);
void vTaskDelay(unsigned);
"""
HEADERS = [
    "errno.h", "fcntl.h", "stdio.h", "string.h", "strings.h", "sys/stat.h",
    "esp_err.h", "esp_log.h", "esp_partition.h", "esp_rom_crc.h", "esp_vfs.h",
    "nvs.h", "freertos/FreeRTOS.h", "freertos/task.h", "freertos/semphr.h",
]
CASES = ['empty library cannot launch', 'multiple games persist with aligned allocation', 'oversized request never erases saved games', 'unsafe names and small files rejected', 'interrupted upload preserves existing game', 'launch and delete blocked during upload', 'bad GBA header never published', 'bad header checksum never published', 'readback corruption never published', 'failed directory commit blocks mutations until reboot', 'erase and write failures preserve saved games', 'deleted space reused without moving other games', 'corrupted game fails launch validation', 'selected game ID consumed exactly once', 'VFS reads selected second extent with exact bounds', 'duplicate filename rejected without erase', 'full partition rejects another game', 'chunk and remaining-length bounds enforced', 'fragmentation reports largest usable gap', 'invalid directory fails closed', 'legacy single ROM migrates without erase', 'all sixteen library slots enforced', 'failed delete commit cannot free uncertain extents', 'boot request blocks subsequent storage mutations', 'strict numeric IDs reject overflow and trailing junk', 'UTF-8 filenames reject overlong sequences and surrogates']
SAVE_CASES = ['empty saves and schema rejection', 'save persists across reboot with exact bytes', 'replacement keeps other ROM save intact', 'failed erase keeps old save', 'failed payload write keeps old save', 'failed commit locks storage until reload', 'flash readback corruption never published', 'corrupt saved payload rejected before use', 'full storage rejects before erase', 'ROM CRC and size isolate saves', 'state and cartridge RAM occupy separate records', 'overlapping directory rejected without erase', 'interrupted unpublished payload does not replace save', 'full snapshot and cartridge payload sizes', 'repeated replacements reuse freed extents', 'wrong length never loads', 'delete state preserves cartridge save and other ROM', 'failed delete commit preserves old save', '1,000 randomized journal operations with injected failures']
CORE_CASES = ['array count cannot overwrite destination', 'missing array returns false without null access', 'wrong scalar type is rejected', 'unterminated key fails bounded lookup', 'nested document cannot escape parent', 'unknown element type is rejected', 'binary size mismatch leaves output untouched', 'legacy state format remains valid', 'oversized state field rejected', '20,000 malformed BSON documents terminate safely']
CONSOLE_CASES = ['CR LF and CRLF dispatch once', 'overflowed command is discarded and recovers', 'binary command cannot become an action', 'arrows only navigate on an empty line', 'incomplete escape cannot launch on Enter', 'backspace editing remains valid', '63-byte limit is exact', '100,000 random serial bytes stay bounded']
BUTTON_CASES = ['all ten GBA buttons and independent options', 'contact bounce and release debounce', 'held and simultaneous buttons produce one edge', 'menu transition requires release before another action', 'pending contact is blocked during transition', 'held boot button cannot launch or act until released', 'menu navigation priorities and confirm/back controls', 'serial C/D aliases preserve L/R and reject unknown names', 'opposing directions neutralize and diagonals survive']
WIFI_CASES = ['SSID and password bounds reject truncation and control bytes', 'profile schema and corrupt records rejected', 'four-profile capacity preserves existing networks', 'confirmed networks reorder and update without duplicates', 'forget erases only the selected credential slot', 'QWERTY pages expose all printable ASCII characters', 'visible abc ABC symbols space backspace show cancel and OK actions', 'SSID/password input limits and empty backspace stay bounded', '10,000 navigation moves stay within keyboard rows', 'case-sensitive font covers printable ASCII and keyboard fits canvas']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "clang"))
    parser.add_argument("--emulate", action="store_true", help="Use IDF esp-clang and a simulated RISC-V CPU")
    parser.add_argument("--suite", choices=["rom", "progress", "core", "console", "buttons", "wifi"], default="rom")
    args = parser.parse_args()
    cases = {"rom": CASES, "progress": SAVE_CASES, "core": CORE_CASES,
             "console": CONSOLE_CASES, "buttons": BUTTON_CASES, "wifi": WIFI_CASES}[args.suite]
    compiler = shutil.which(args.cc)
    if not compiler:
        parser.error("Compiler not found. Pass --cc with a native clang/gcc, or esp-clang with --emulate.")
    out = ROOT / "build" / "host-tests"
    include = out / "include"
    include.mkdir(parents=True, exist_ok=True)
    (include / "test_sdk.h").write_text(SDK)
    for name in HEADERS:
        path = include / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('#include "test_sdk.h"\n')
    if args.suite == "core":
        core = ROOT.parents[0] / "components" / "gpsp-core"
        original = (core / "savestate.c").read_text()
        (include / "core_savestate.c").write_text(original.replace('#include "common.h"', '#include "parser_sdk.h"'))
        (include / "savestate.h").write_text((core / "savestate.h").read_text())
        (include / "parser_sdk.h").write_text((ROOT / "tests" / "parser_sdk.h").read_text())
    flags = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
             "-ffreestanding", "-fno-builtin", "-I", str(include)]
    if args.suite == "core": flags.append("-Wno-sign-compare")
    if args.suite == "wifi": flags.append("-D_GNU_SOURCE")
    if args.suite == "buttons":
        flags.extend(["-I", str(ROOT.parents[0] / "components" / "gpsp-core" /
                                "libretro" / "libretro-common" / "include")])
    source = ROOT / "tests" / (args.suite + "_test.c")
    if args.emulate:
        library = out / (args.suite + "_test.elf")
        subprocess.run([compiler, "--target=riscv32-unknown-elf", "-march=rv32im", "-mabi=ilp32",
                        "-msmall-data-limit=0", *flags, "-fno-stack-protector", "-nostdlib",
                        "-Wl,-Ttext=0x10000,-Tdata=0x200000,-e,run_test_case,--no-relax,--threads=1",
                        str(source), "-o", str(library)], check=True)
        run_case = emulated_runner(library, out)
    elif os.name == "nt":
        obj = out / (args.suite + "_test.obj")
        library = out / (args.suite + "_test.dll")
        subprocess.run([compiler, "--target=x86_64-pc-windows-msvc", *flags,
                        "-c", str(source), "-o", str(obj)], check=True)
        linker = Path(compiler).with_name("lld.exe")
        subprocess.run([str(linker), "-flavor", "link", "/dll", "/noentry", "/nodefaultlib",
                        "/export:run_test_case", f"/out:{library}", str(obj)], check=True)
    else:
        library = out / (args.suite + "_test.so")
        subprocess.run([compiler, *flags, "-fPIC", "-shared", str(source), "-o", str(library)], check=True)
    if not args.emulate:
        tests = ctypes.CDLL(str(library))
        tests.run_test_case.argtypes = [ctypes.c_int]
        tests.run_test_case.restype = ctypes.c_int
        run_case = tests.run_test_case
    for index, name in enumerate(cases):
        line = run_case(index)
        if line:
            raise AssertionError(f"FAIL: {name} ({source.name} line {line})")
        print(f"PASS: {name}")
    print(f"{len(cases)} {args.suite} tests passed.")


def emulated_runner(library, out):
    import zlib
    # Optional dependencies can be installed locally without changing Python globally.
    sys.path.insert(0, str(out / "python"))
    from elftools.elf.elffile import ELFFile
    from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE
    from unicorn.riscv_const import UC_RISCV_REG_A0, UC_RISCV_REG_A1, UC_RISCV_REG_A2
    from unicorn.riscv_const import UC_RISCV_REG_SP, UC_RISCV_REG_RA, UC_RISCV_REG_PC

    cpu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
    cpu.mem_map(0x10000, 0x3000000)
    with library.open("rb") as stream:
        elf = ELFFile(stream)
        for segment in elf.iter_segments():
            if segment["p_type"] == "PT_LOAD":
                cpu.mem_write(segment["p_vaddr"], segment.data())
        symbols = {symbol.name: symbol["st_value"] for symbol in elf.get_section_by_name(".symtab").iter_symbols()}

    def accelerated_crc(uc, address, size, context):
        crc = uc.reg_read(UC_RISCV_REG_A0)
        data = uc.mem_read(uc.reg_read(UC_RISCV_REG_A1), uc.reg_read(UC_RISCV_REG_A2))
        uc.reg_write(UC_RISCV_REG_A0, zlib.crc32(data, crc))
        uc.reg_write(UC_RISCV_REG_PC, uc.reg_read(UC_RISCV_REG_RA))

    crc_address = symbols["esp_rom_crc32_le"]
    cpu.hook_add(UC_HOOK_CODE, accelerated_crc, begin=crc_address, end=crc_address)

    def run_case(index):
        cpu.reg_write(UC_RISCV_REG_SP, 0x2ff0000)
        cpu.reg_write(UC_RISCV_REG_RA, 0x2fff000)
        cpu.reg_write(UC_RISCV_REG_A0, index)
        cpu.emu_start(symbols["run_test_case"], 0x2fff000, timeout=60000000)
        if cpu.reg_read(UC_RISCV_REG_PC) != 0x2fff000:
            raise RuntimeError("Storage test exceeded its 60 second CPU time limit")
        return cpu.reg_read(UC_RISCV_REG_A0)

    return run_case


if __name__ == "__main__":
    main()
