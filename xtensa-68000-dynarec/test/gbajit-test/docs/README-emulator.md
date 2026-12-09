# PocketGBA ESP32 emulator — architecture and change guide

This guide explains the firmware running on the board: startup, the LCD
library/options menus, gpSP emulation, display transfers, serial controls,
and saved progress. The phone page has a separate [web UI guide](README-web-ui.md).

Paths below are relative to **`test/gbajit-test/`** unless marked as repository
paths. For build/setup and everyday use, start with the
[user guide](../../../../README.md) or [application guide](../README.md).

## What runs where

The app is a frontend around the existing **gpSP GBA core** and its **Xtensa
dynamic recompiler**. A dynamic recompiler translates guest CPU instructions
into code the ESP32-S3 can execute. `xjit` supplies shared Xtensa code/memory
utilities. Most menu, storage, or display changes belong in the frontend;
CPU compatibility changes belong in the shared emulator core.

```mermaid
flowchart TD
    Boot[app_main: initialize NVS and ROM directory] --> Request{One-shot game request?}
    Request -->|No| Home[home_run: LCD library, serial, Wi-Fi and web server]
    Home -->|Select and run: store request, stop Wi-Fi, restart| Boot
    Request -->|Yes: consume and validate| Game[ROM VFS, display_init, emulator_start]
    Game --> Loop[gpSP frames and asynchronous LCD updates]
    Loop -->|menu| Paused[Paused options: save, load, resume]
    Paused -->|resume| Loop
    Paused -->|exit or saveexit: restart| Boot
```

The request is consumed before startup. A later reset therefore returns home
instead of repeatedly booting the last game. Invalid game contents fall back
to home; startup allocation/load failures restart with the request already consumed.

## File map

| File | Responsibility and useful entry points |
| --- | --- |
| [`main/main.c`](../main/main.c) | `app_main()`: choose home or game boot |
| [`main/config.h`](../main/config.h) | Pins, display dimensions, task settings, frame pacing, Wi-Fi constants |
| [`main/home.c`](../main/home.c) | `render()`, `command()`, `home_run()`: LCD library and launching |
| [`main/ui.c`](../main/ui.c) | `ui_rect()` and `ui_text()`: pixel rectangles and compact 5×7 font |
| [`main/console.c`](../main/console.c) | UART initialization and bounded line/arrow-key parser |
| [`main/emulator.c`](../main/emulator.c) | `run()`, input callback, frame loop, options, snapshots, clean exit |
| [`main/display.c`](../main/display.c) | Panel setup, 2× scaling, DMA completion, LCD task, transfer statistics |
| [`main/rom.c`](../main/rom.c) | Library allocation, validation, one-shot boot flag, read-only selected-ROM VFS |
| [`main/progress.c`](../main/progress.c) | Persistent snapshot and cartridge-save records |
| [`components/gpsp/CMakeLists.txt`](../components/gpsp/CMakeLists.txt) | Builds shared gpSP sources with the frontend's flags |
| [`CMakeLists.txt`](../CMakeLists.txt), [`main/CMakeLists.txt`](../main/CMakeLists.txt) | IDF project/component selection; register app C files and embedded HTML |
| [`partitions.csv`](../partitions.csv), [`sdkconfig.defaults`](../sdkconfig.defaults) | Flash layout and default board/runtime settings |

At the **repository root**, [`components/gbsp-libretro/`](../../../components/gbsp-libretro/)
contains the core, including `cpu.cpp`, `cpu_threaded.c`, `gba_memory.c`,
`video.cpp`, `sound.c`, `savestate.c`, and the `xtensa/` backend.
[`components/xjit/`](../../../components/xjit/) contains the shared JIT layer.
The repository's [architecture](../../../docs/architecture.md) and
[verification](../../../docs/verification.md) explain deeper core/JIT work.

## Frame, input, and display flow

`emulator_start()` creates the emulator task on **core 0**. `run()` allocates
the framebuffer/core in PSRAM, starts gpSP rendering, allocates executable
PSRAM translation caches, initializes the ROM cache and core, restores
cartridge RAM, then starts the optional background LCD task on **core 1**.

Each running iteration polls serial input, handles a menu action, updates
GBA input, executes translated CPU work, drains generated audio, and offers
a frame to the display. `APP_EMULATOR_FRAME_US` is **16743 µs**, roughly the
GBA video period. Missed pacing deadlines do not accumulate an unlimited queue.

The GBA image is **240 × 160 RGB565**. `draw_scaled_frame()` in `display.c`
duplicates each pixel into a 2×2 block for **480 × 320** output. The panel
driver uses 18-bit/BGR output with the current swap/mirror settings. Leave
the conversion/orientation chain intact unless that is the intended change.

The background display owns a **75 KiB PSRAM snapshot**. If the LCD is busy,
new frames are dropped instead of overwriting its buffer or queuing stale
frames. Allocation failure falls back to synchronous display. Home mode uses
two-row DMA transfers to leave internal RAM for Wi-Fi; gameplay uses eight rows.

The FPS log distinguishes:

| Field | Meaning |
| --- | --- |
| `emulated` | Frame-loop throughput of the emulated game |
| `displayed` | Completed full LCD frame transfers per second |
| `lcd_ms` | Average measured transfer time per displayed frame |
| `internal_free` / `psram_free` | Free memory in the two memory classes |

Older hardware reports recorded around 59 emulated FPS and around 8 LCD
updates/sec. Those are historical measurements, not a guaranteed rate for
every game. `APP_DISPLAY_FRAME_INTERVAL=1` attempts display every emulated
frame; it does not make a slow SPI display refresh at the emulator's rate.

## Menus, input, and pause ownership

The LCD UI uses a PSRAM canvas and the drawing helpers in `ui.c`, not HTML
or a GUI framework. `home.c:render()` draws the library. The game options are
defined by `menu_items[]`, `render_options()`, `game_command()`, and
`apply_action()` in `emulator.c`.

`console.c` accepts CR/LF/CRLF, backspace, and Up/Down escape sequences. Lines
are limited to 63 characters. Overflow/binary input invalidates the whole
line so it cannot become a truncated action. `home.c:command()` and
`emulator.c:game_command()` decide what valid commands mean in each mode.

`input_cb()` supplies a libretro joypad bitmask. Currently `press BUTTON`
sets a temporary mask for eight frames; physical GPIO buttons are not sampled.

Pausing first synchronizes gpSP rendering and stops concurrent LCD ownership,
then borrows a 1 MiB ROM-cache block for snapshot/menu scratch memory. Before
resume, `gamepak_return_block()` restores the borrowed pages, the paused
frame is drawn, and display ownership is released. Preserve this ordering
when changing menus, state loading, or buffers.

## Storage and saved progress

The existing 16 MiB flash layout in `partitions.csv` is:

| Partition | Offset | Size | Purpose |
| --- | --- | --- | --- |
| `nvs` | `0x9000` | `0x6000` (24 KiB) | ROM directory, boot request, save directory |
| `phy_init` | `0xf000` | `0x1000` (4 KiB) | Radio initialization data |
| `factory` | `0x10000` | `0x300000` (3 MiB) | Firmware app |
| `rom` | `0x400000` | `0x800000` (8 MiB) | Game-library payloads |
| `state` | `0xC00000` | `0x400000` (4 MiB) | Snapshots and cartridge save RAM |

The ROM directory lives in NVS namespace `gba_app`, key `rom`; the one-shot
game ID is `play_once`. `ROM_METADATA_VERSION` is currently 2. A game uses
an aligned extent; deletions free directory entries/extents without moving
other games. The selected file is exposed at `/rom/game.gba` through a bounded,
read-only VFS. `read_rom_padded()` pads short core reads with `0xff` while
keeping that VFS file's actual size exact.

Progress has a separate NVS namespace `gba_saves`, key `directory`, and
`SAVE_DIRECTORY_VERSION=1`. Its key is **ROM CRC32 + exact ROM size + record
kind**. Library IDs can be reused without inheriting another game's saves.

| Record | Contents and behavior |
| --- | --- |
| `PROGRESS_STATE` | 416 KiB core state + 128 KiB cartridge RAM + 75 KiB frame; 619 KiB payload, 620 KiB sector allocation; loaded explicitly |
| `PROGRESS_BATTERY` | 128 KiB cartridge save RAM; restored on ordinary game startup and committed when changed on save/clean exit |

Snapshots are checked against `SNAPSHOT_SCHEMA`, derived from the core's
`GBA_STATE_VERSION` and a frontend tag. Change or migrate the schema deliberately
if the serialized format changes. A save is written into a new free extent,
read back and CRC-checked, then published by committing NVS. The old save stays
live until commit; replacements need temporary free space. Uncertain commits
lock storage until reload. The frontend validates loaded bytes in scratch
before applying them to live state.

Deleting a ROM keeps its progress. Deleting a snapshot keeps cartridge RAM.
The 4 MiB save partition is shared, so 16 game slots do not imply room for
16 full snapshots. Firmware does not automatically erase NVS to recover errors.

## Recipes for specific changes

| Desired change | Start here | Also check |
| --- | --- | --- |
| LCD library colors, wording, spacing, visible rows | `home.c:render()` | Selection paging and text width on a real display |
| Shared LCD font or rectangle drawing | `ui.c` | Both home and options menus; supported glyphs |
| Options appearance | `emulator.c:render_options()` | Borrowed canvas bounds and pause/display ownership |
| Add/reorder an options action | `menu_items[]`, `menu_action_t`, `apply_action()` | The six-entry choice mapping, `% 6`, up-step `5`, delete index `5`, layout, serial commands, tests |
| Add a serial command | `home.c:command()` or `game_command()` | Parser limits; preserve reject-on-overflow behavior |
| Add physical buttons | `input_cb()` and input sampling in `run()` | Initialize GPIOs, combine/define serial-mask behavior, keep existing LCD pins free |
| Change LCD pins | `LCD_*` macros in `config.h` | Wiring and `display.c:init_panel()` |
| Change panel orientation, SPI rate, or color order | `display.c:init_panel()` | Driver settings and real panel behavior; SPI clock is currently 40 MHz |
| Change scaling or output dimensions | `draw_scaled_frame()`, `config.h`, menu layouts | Hardcoded 240×160/480×320 values, buffer sizes, chunking, snapshot canvas limits |
| Investigate speed | Frame loop, display stats, task settings | Separate emulation from LCD transfer time; measure before changing cache sizes |
| Add actual audio output | `run()` around `sound_read_samples()`, shared `sound.c` / `sound.h` | Confirm format/rate, add an output module/driver, avoid blocking frame execution |
| Change game-library rules | `rom.c`, `rom.h` | Web validation/API, persisted directory format, ROM suite |
| Change save behavior or format | `progress.c`, snapshot helpers, shared `savestate.c` / `savestate.h` | Compatibility/schema, interrupted writes, full storage, cross-game isolation |
| Add a new C source file | `main/CMakeLists.txt` | Headers, component dependencies, relevant tests |

For example, recoloring the console library only needs `home.c`; recoloring
the phone page needs `main/index.html`. Adding a seventh options item needs
the action mappings and navigation constants updated as well as its label.

Increasing ROM slots changes the NVS directory structure. Changing flash
offsets changes where live data is interpreted. Both need a compatibility/
migration plan and backups. A simple capacity text change cannot implement them.

The app `CMakeLists.txt` sets `GBAJIT=1`; the gpSP component enables
`HAVE_DYNAREC`, `XTENSA_ARCH`, `SMALL_TRANSLATION_CACHE`, and `ROM_BUFFER_SIZE=4`.
`emulator.c` requires the dynarec. Do not disable it by following an older
interpreter-only recipe for a different test target. Cache sizes/encoders are
shared-core changes; use the upstream reference checks as well as app tests.

## Build and choose checks

Run commands from the app folder in the matching ESP-IDF environment:

```powershell
idf.py build
node --test tests/web_ui_test.cjs
```

For host C tests, the runner supports native Clang with `lld.exe` on Windows,
or native Clang/GCC on Linux/macOS. This workspace also retains the Windows
RISC-V emulation fallback and its optional Unicorn/pyelftools packages:

```powershell
$idfPython = 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe'
$clang = 'C:\Espressif\tools\esp-clang\esp-19.1.2_20250312\esp-clang\bin\clang.exe'
& $idfPython -B tests/run_rom_tests.py --suite rom --emulate --cc $clang
```

Change `--suite` to match the affected code. The runner writes temporary
files under `build/host-tests/` and loads optional packages from its `python/`
subfolder. `--emulate` runs the C test harness on a simulated CPU; it is not
an end-to-end emulation of the ESP32 board or LCD.

| Check | Cases currently defined | Relevant changes |
| --- | --- | --- |
| `web_ui_test.cjs` | 8 | Browser validation and requests |
| `--suite rom` | 26 | Library, uploads, migration, free extents, VFS bounds |
| `--suite progress` | 19 | Saves, isolation, failed writes/commits, randomized journal operations |
| `--suite core` | 10 | Shared save-state parser, malformed documents |
| `--suite console` | 8 | Command framing, limits, random serial bytes |

These host checks do not prove real LCD, DMA, Wi-Fi, or CPU timing. Use a board
for those changes, and record whether a result is new or from an older report.

Hardware scripts in `tests/` include `serial_capture.py`,
`serial_navigation.py`, `serial_states.py`, `serial_benchmark.py`, and
`wifi_smoke.py`. Inspect their assumptions first: some expect existing game
IDs/snapshots and actively reset/launch games or overwrite save records.
Close any serial monitor before a script opens the port. For a basic capture:

```powershell
python tests/serial_capture.py --port COM9 --seconds 15 --out ../../../hardware-artifacts/gbajit-test/new-capture.log
```

`hardware_stress.py` is a mutation-heavy test that requires raw device backups
under the workspace's `hardware-artifacts/gbajit-test/final-check/backup/` and
a restore plan. It is not a routine offline check.

The older Docker/QEMU and `x86ref/` scripts are reference tooling from the
upstream JIT project. Review their flash/state-layout assumptions before
using them with the current multi-game frontend; they are not a substitute
for the current app's startup, storage, and hardware checks.

## Useful logs when something fails

| Message or symptom | Investigate |
| --- | --- |
| `HOME:` / `HOME_HEAP` | Library state and internal-RAM availability |
| `GAME READY` | Core/ROM/save initialization completed |
| `FPS emulated=... displayed=...` | Emulator versus display throughput |
| `STATE_SAVED` / `STATE_LOADED` | Frame/tick/RAM/cartridge/framebuffer checksums |
| `SAVE ERROR` or storage locked | Save capacity, CRC/schema rejection, uncertain metadata commit |
| Blank/wrong-color image | Wiring, panel init, orientation, color conversion, DMA completion |
| Missing Wi-Fi during play | Expected game-mode behavior; reset returns to home |

Historical reports and raw backups live outside the source repo in
`hardware-artifacts/gbajit-test/`. Keep new measurements with a clear date,
the code/configuration used, and the checks actually performed.
