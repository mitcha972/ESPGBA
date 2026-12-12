# PocketGBA ESP32 emulator — architecture and change guide

This guide explains the firmware running on the board: startup, the LCD
library/options menus, gpSP emulation, display transfers, serial controls,
and saved progress. The phone page has a separate [web UI guide](README-web-ui.md).

The shared ESP and preview palette is
[`main/emulator_ui_palette.json`](../main/emulator_ui_palette.json). Edit its
`#RRGGBB` values. The preview server reads that file directly, and CMake
generates the ESP's RGB565 header from it during firmware configuration.

To preview the console library, in-game Options, and Wi-Fi settings with the
shared palette, start the server from the firmware folder:

```powershell
node docs/ui-preview-server.cjs
```

Open the localhost address printed by Node and refresh after changing a color.
Stop the server with Ctrl+C. It only listens on your computer. Gameplay and
Wi-Fi networks shown in the preview are samples, not a running ROM or live
network connection.

Paths below are relative to **`pocketgba/firmware/`** unless marked as repository
paths. For build/setup and everyday use, start with the
[user guide](../../../README.md) or [application guide](../README.md).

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
    Paused -->|exit: restart| Boot
```

The request is consumed before startup. A later reset therefore returns home
instead of repeatedly booting the last game. Invalid game contents fall back
to home; startup allocation/load failures restart with the request already consumed.

## Wi-Fi settings and exported saves

Library Center/Options opens the Settings hub. Choose Wi-Fi to manage saved
profiles, scans and the three-page QWERTY keyboard, as documented in the
[Wi-Fi guide](README-wifi.md). Audio is a placeholder for future controls.
Passwords start visible. Wi-Fi remains off in gameplay; browser Play requests
use the same one-shot boot path as console launch. Home HTTP exports verified
current snapshots as `.pgstate` files; imports are not implemented. Home HTTP
only reads progress; gameplay writes it in a separate boot.

## File map

| File | Responsibility and useful entry points |
| --- | --- |
| [`main/main.c`](../main/main.c) | `app_main()`: choose home or game boot |
| [`main/config.h`](../main/config.h) | Pins, display dimensions, task settings, frame pacing, Wi-Fi constants |
| [`main/home.c`](../main/home.c) | `render()`, `command()`, `home_run()`: LCD library and launching |
| [`main/ui.c`](../main/ui.c) | `ui_rect()` and `ui_text()`: pixel rectangles and compact 5×7 font |
| [`main/console.c`](../main/console.c) | UART initialization and bounded line/arrow-key parser |
| [`main/buttons.c`](../main/buttons.c) | GPIO polling, debounce, GBA mapping, menu press edges and transition suppression |
| [`main/emulator.c`](../main/emulator.c) | `run()`, input callback, frame loop, options, snapshots, clean exit |
| [`main/display.c`](../main/display.c) | Panel setup, 2× scaling, DMA completion, LCD task, transfer statistics |
| [`main/rom.c`](../main/rom.c) | Library allocation, validation, one-shot boot flag, read-only selected-ROM VFS |
| [`main/progress.c`](../main/progress.c) | Persistent snapshot and cartridge-save records |
| [`components/gpsp/CMakeLists.txt`](../components/gpsp/CMakeLists.txt) | Builds shared gpSP sources with the frontend's flags |
| [`CMakeLists.txt`](../CMakeLists.txt), [`main/CMakeLists.txt`](../main/CMakeLists.txt) | IDF project/component selection; register app C files and embedded HTML |
| [`partitions.csv`](../partitions.csv), [`sdkconfig.defaults`](../sdkconfig.defaults) | Flash layout and default board/runtime settings |

At the **project root**, [`components/gpsp-core/`](../../components/gpsp-core/)
contains the core, including `cpu.cpp`, `cpu_threaded.c`, `gba_memory.c`,
`video.cpp`, `sound.c`, `savestate.c`, and the `xtensa/` backend.
[`components/xjit/`](../../components/xjit/) contains the shared JIT layer.

## Frame, input, and display flow

`emulator_start()` creates the emulator task on **core 0**. `run()` allocates
the framebuffer/core in PSRAM, starts gpSP rendering, allocates executable
PSRAM translation caches, initializes the ROM cache and core, restores
cartridge RAM, then starts the optional background LCD task on **core 1**.

Each running iteration polls serial input, handles a menu action, updates
GBA input, executes translated CPU work, sends generated audio to the I2S output task, and offers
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

`APP_DISPLAY_FRAME_INTERVAL=1` attempts display every emulated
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

`input_cb()` supplies a libretro joypad bitmask combining debounced physical
buttons with eight-frame serial taps. `buttons.c` samples eleven active-low
inputs with internal pull-ups and 20 ms debounce. Four joystick directions
and independent A/B/C/D/Start/Select map to the ten GBA buttons (C=L, D=R).
Joystick Center opens/resumes Options. Menus use press edges with no hold
repeat; controls held across boot/pause/resume must be released before acting.
The options loop blocks held controls after each action so a slow save cannot
consume a held confirm a second time. At home, Up/Down moves, Select switches
the Games/Saves tabs, A launches or loads, and Start opens item options. Game
options are Play/Delete; saved-state options are Load Save/Delete Save. Both
delete actions ask for confirmation. Serial
`press c/d/options/center` uses the same
mapping; the old `press l/r` commands remain valid. See the
[hardware guide](README-hardware.md) for pin assignments and power prerequisites.

Display initialization holds the reserved touch/SD chip selects HIGH and
configures GPIO13 as shared MISO. LCD SDO stays disconnected. Touch, SD and
I2S have reserved pins only; their drivers are not implemented.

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
| Add/reorder an options action | `menu_items[]`, `menu_action_t`, `apply_action()` | The four-entry choice mapping, `% 4`, up-step `3`, layout, serial commands, tests |
| Add a serial command | `home.c:command()` or `game_command()` | Parser limits; preserve reject-on-overflow behavior |
| Change physical controls | `buttons.c`, `buttons.h`, GPIO macros in `config.h` | Home/options mappings, transition suppression, `--suite buttons`, reserved peripheral pins and hardware wiring guide |
| Change LCD pins | `LCD_*` macros in `config.h` | Wiring and `display.c:init_panel()` |
| Change panel orientation, SPI rate, or color order | `display.c:init_panel()` | Driver settings and real panel behavior; SPI clock is currently 40 MHz |
| Change scaling or output dimensions | `draw_scaled_frame()`, `config.h`, menu layouts | Hardcoded 240×160/480×320 values, buffer sizes, chunking, snapshot canvas limits |
| Investigate speed | Frame loop, display stats, task settings | Separate emulation from LCD transfer time; measure before changing cache sizes |
| Add actual audio output | `run()` around `sound_read_samples()`, shared `sound.c` / `sound.h` | Confirm format/rate, add an output module/driver, avoid blocking frame execution |
| Change game-library rules | `rom.c`, `rom.h` | Web validation/API, persisted directory format, ROM suite |
| Change save behavior or format | `progress.c`, snapshot helpers, shared `savestate.c` / `savestate.h` | Compatibility/schema, interrupted writes, full storage, cross-game isolation |
| Add a new C source file | `main/CMakeLists.txt` | Headers, component dependencies, relevant tests |

For example, recoloring the console library only needs `home.c`; recoloring
the phone page needs `main/index.html`. Adding another options item needs
the action mappings and navigation constants updated as well as its label.

Increasing ROM slots changes the NVS directory structure. Changing flash
offsets changes where live data is interpreted. Both need a compatibility/
migration plan before changing the data format. A simple capacity text change
cannot implement them.

The app `CMakeLists.txt` sets `GBAJIT=1`; the gpSP component enables
`HAVE_DYNAREC`, `XTENSA_ARCH`, `SMALL_TRANSLATION_CACHE`, and `ROM_BUFFER_SIZE=4`.
`emulator.c` requires the dynarec. Cache sizes and encoders are shared-core
changes; use the affected C suite and rebuild the firmware.

## Build and run focused checks

From the firmware folder, use the matching ESP-IDF environment:

```powershell
idf.py build
node --test tests/web_ui_test.cjs tests/wifi_ui_test.cjs
```

The C suites are focused host checks, not part of the firmware image. On
Windows, use a native Clang installation that includes `lld.exe`, or install
the optional packages for the Xtensa-emulated harness:

```powershell
$idfPython = 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe'
$clang = 'C:\Espressif\tools\esp-clang\esp-19.1.2_20250312\esp-clang\bin\clang.exe'
New-Item -ItemType Directory -Force build/host-tests/python | Out-Null
& $idfPython -m pip install --target build/host-tests/python unicorn pyelftools
& $idfPython -B tests/run_rom_tests.py --suite rom --emulate --cc $clang
```

Choose the suite that matches the code change: `rom`, `progress`, `core`,
`console`, `buttons`, or `wifi`. Generated test files stay in
`build/host-tests/`. The emulator executes test code only; it does not emulate
the ESP32 board, LCD, or Wi-Fi hardware.

| Check | Cases | Useful for |
| --- | ---: | --- |
| `web_ui_test.cjs` + `wifi_ui_test.cjs` | 15 | Browser library and network setup |
| `--suite rom` | 26 | Game library, uploads, migration, storage extents, ROM reads |
| `--suite progress` | 19 | Saves, isolation, failed writes, journal recovery |
| `--suite core` | 10 | Save-state parser and malformed documents |
| `--suite console` | 8 | Serial command framing and input limits |
| `--suite buttons` | 9 | Button debounce, GBA mapping, menu transitions |
| `--suite wifi` | 10 | Network profile rules and on-screen keyboard |

Host checks do not verify real LCD, DMA, Wi-Fi, or CPU timing. Test those
behaviors on the board after changing related code.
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

Keep newly collected logs under `build/`, which can be recreated at any time.

## Translation cache behavior

When either translation cache reaches 75% use, `xtensa_stub.c` recycles both
at a safe frame boundary, leaving 25% headroom. This keeps execution moving
when a game reaches the cache limit, but frequent recycling can reduce speed.
A single frame that produces more translated code than the reserved headroom
still needs a deferred overflow path.
