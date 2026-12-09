# PocketGBA — user guide

PocketGBA runs Game Boy Advance games on an ESP32-S3 with a 480 × 320 display.
Use your phone to upload games over the console's local Wi-Fi, then select a
game on the console through a serial terminal.

The current setup uses an **ESP32-S3 N16R8** (16 MiB flash, 8 MiB PSRAM), an
**ILI9488 display**, and **ESP-IDF 5.5.6**. Physical game buttons and speaker
output are not configured yet; serial commands provide basic test inputs.

## Choose the right guide

| You want to… | Read |
| --- | --- |
| Build, connect, and use the console | This README |
| See every serial command and detailed save behavior | [Application guide](xtensa-68000-dynarec/test/gbajit-test/README.md) |
| Change the phone web page, uploads, or HTTP API | [Web UI README](xtensa-68000-dynarec/test/gbajit-test/docs/README-web-ui.md) |
| Change console menus, display, input, saves, or emulation | [ESP32 emulator README](xtensa-68000-dynarec/test/gbajit-test/docs/README-emulator.md) |
| Continue development as a coding agent | [Agent handoff](xtensa-68000-dynarec/AGENTS.md) |

## Folder guide

```text
gba-project/
├── README.md                        User setup and folder guide
├── AGENTS.md                        Entry point for coding agents
├── xtensa-68000-dynarec/             Source code and Git repository
│   ├── AGENTS.md                    Development status and agent handoff
│   ├── components/                  Emulator cores and shared JIT
│   ├── docs/                        Upstream architecture and reference docs
│   └── test/gbajit-test/             ACTIVE PocketGBA firmware project
│       ├── main/                    Console code and embedded index.html
│       ├── components/gpsp/         Connects the app to the shared GBA core
│       ├── docs/                    Web UI and emulator change guides
│       ├── tests/                   Offline and hardware checks
│       ├── partitions.csv          Flash storage layout
│       └── sdkconfig.defaults       Default ESP-IDF settings
├── archive/                         Earlier source and firmware snapshots
└── hardware-artifacts/              Hardware reports and device backups
```

Despite its location under `test/`, **`test/gbajit-test/` is the active app**.
The repository root contains the shared emulator project; build the app from
its own folder. Git commands belong inside `xtensa-68000-dynarec/`.

### 1. `xtensa-68000-dynarec/` — the working source project

This is where the emulator and the console application live. The name comes
from the upstream project, which originally supported both GBA and Motorola
68000 work. The folder name does not mean PocketGBA uses a 68000 CPU.

| Inside this folder | What it contains | Why keep it? |
| --- | --- | --- |
| `components/gbsp-libretro/` | gpSP: the GBA CPU, graphics, memory, sound generation, save serialization, and Xtensa translation backend | The actual GBA emulation engine |
| `components/xjit/` | Shared code-generation helpers, executable-memory allocation, labels, and literal pools | Used by the GBA dynarec; required for this firmware |
| `test/gbajit-test/` | PocketGBA's boot flow, console menus, display, library storage, saves, Wi-Fi, and web page | The active firmware project you build and edit |
| `test/xjit-test/` | A separate test firmware for the shared JIT, including generated-code checks | Useful when changing JIT/core behavior; not built into normal PocketGBA firmware |
| `test/gbahost/` | Builds the GBA core on a desktop, with frame/audio comparisons and renderer benchmarks | Helps investigate GBA correctness and performance before board testing |
| `docs/` | Upstream architecture, performance, verification, and historical design notes | Explains the core; remaining 68000 pages are historical background |
| `docker/` | Container setup for upstream cross-compilation/QEMU checks | Optional development tooling, not needed for the usual native ESP-IDF build |
| `.git/` | Version history and repository metadata | Tracks changes and allows recovery of committed files |

The unrelated `test/m68k-test/` and `components/m68kjit/` folders were removed
after confirming they had no local changes and were not used by PocketGBA.
They tested/implemented a **Motorola 68000** frontend, used by other retro
systems rather than the GBA's ARM7TDMI CPU. Their committed versions remain
recoverable from Git history.

The word `test` has two meanings here: `test/gbajit-test/` grew from an upstream
test application into the working console firmware; its own `tests/` folder
contains checks for that application. Moving the app just to change its name
would require updating build paths, scripts, and documentation.

### Inside the active app: `test/gbajit-test/`

| Folder/file | Contents and purpose |
| --- | --- |
| `main/` | Editable app source: `main.c` boots, `home.c` draws the library, `emulator.c` runs games/options, `display.c` drives the screen, `rom.c` manages games, and `progress.c` stores saves |
| `main/index.html` | The phone page, with HTML, CSS, and JavaScript together; embedded in the firmware |
| `main/web_server.c`, `main/wifi.c` | HTTP API and local Wi-Fi access point |
| `components/gpsp/` | Build adapter connecting this app to the shared GBA core; not a second copy of the emulator |
| `tests/` | Checks for ROM storage, save storage, state parsing, serial input, browser requests, and real-device behavior |
| `x86ref/` | Desktop x86-dynarec reference tooling for comparing the GBA backend's results |
| `docs/` | The web UI and emulator change guides created for this workspace |
| `managed_components/` | Downloaded ILI9488 display dependency; reproducible from the lock file |
| `build/` | Generated output, not source; currently only the optional Python test dependency cache is retained |
| `CMakeLists.txt` | Selects components and enables the GBA dynarec |
| `sdkconfig` / `sdkconfig.defaults` | Current local ESP-IDF settings / defaults for a fresh configuration |
| `partitions.csv` | Where firmware, game payloads, saves, and metadata live in flash |
| `dependencies.lock` | Exact dependency version selected for reproducible builds |

`tests/hardware_stress.py` is a **script**, while the top-level
`hardware-artifacts/` folder holds **results and backups**. The script is not
a backup. Some hardware scripts create new logs under `build/hardware/`;
the older results were moved out so cleaning `build/` cannot erase them.

### 2. `hardware-artifacts/` — device evidence and recovery data

This folder contains data produced by earlier hardware work, not emulator
source and not inputs to a normal firmware build.

| Location | Contents | Why it matters |
| --- | --- | --- |
| `gbajit-test/*.log` / `*.json` | Serial transcripts and structured reports for uploads, navigation, saves, and performance | Records what was observed on hardware; useful when comparing a regression |
| `gbajit-test/final-check/backup/roms.bin` | Raw 8 MiB game-library partition | A device backup of game bytes |
| `gbajit-test/final-check/backup/saves.bin` | Raw 4 MiB save partition | A device backup of saved progress |
| `gbajit-test/final-check/backup/nvs.bin` | Directory/boot/save metadata | Needed to interpret the associated ROM/save payloads correctly |
| `gbajit-test/final-check/backup/manifest.json` | Backed-up offsets, lengths, and SHA-256 hashes | Lets recovery work verify which data belongs where |
| `gbajit-test/final-check/removed-original-source.zip` | Source bundle saved by an earlier cleanup | Historical recovery/reference material |
| `firmware-before-cleanup/` | App, bootloader, and partition-table binaries from the old build directory | Preserves compiled artifacts without retaining the whole stale build tree |
| `cleanup-2026-12-09.json` | Inventory and verification from the first workspace cleanup | Historical record of what was preserved and removed |

Keep raw ROM/save/NVS backups with their manifests. Reports and old logs are
optional for running the console, but removing backups loses a recovery copy.
These local artifacts live outside the Git repository and do not upload with
ordinary source commits.

### 3. `archive/` — older source and firmware snapshots

This is a small historical reference folder, separate from device-data backups:

| Location | Contents |
| --- | --- |
| `baseline-v0.1/main.c` | Original working single-file application source |
| `baseline-v0.1/CMakeLists.txt` | Component registration for that older source |
| `baseline-v0.1/sdkconfig` | Settings retained with the baseline |
| `baseline-v0.1/gbajit-test.bin` | Compiled baseline application binary |
| `legacy-qemu/main.c` | Earlier QEMU-oriented frontend; one copy retained from two identical backup files |

The archive is not part of the active build and occupies less than 1 MiB.
It was kept because these snapshots were outside Git or untracked, so deleting
them could lose the only local copy. The baseline is a partial historical
snapshot, not a complete independently buildable project or a full-device backup.
Use current `main/` files for changes; the archive helps compare earlier behavior.

## Build and flash

Install ESP-IDF 5.5.6 with ESP32-S3 support and open its PowerShell terminal.
From the `gba-project` workspace folder:

```powershell
cd .\xtensa-68000-dynarec\test\gbajit-test
idf.py build
```

For a **fresh checkout without `sdkconfig`**, initialize the target before
building:

```powershell
idf.py set-target esp32s3
idf.py build
```

The current workspace already retains `sdkconfig`. The display dependency is
pinned to version 1.1.1 by `dependencies.lock`; a fresh dependency download
requires internet. `managed_components/` contains the downloaded component.

Connect the board by USB and flash it:

```powershell
idf.py -p COM9 flash monitor
```

Replace `COM9` with the board's actual port. The serial console runs at
**115200 baud**, with hardware flow control disabled. Exit the monitor with
**Ctrl+]** before another program opens the port. To reopen it later:

```powershell
idf.py -p COM9 monitor
```

Normal flashing with the existing partition layout preserves the game library
and saves. **`erase-flash` removes stored data.** Changes to the partition
layout need a separate backup and migration plan.

The old build cache referred to `C:\gba-project` and was removed during cleanup.
Your next build recreates the outputs at the current location. The optional
test dependencies in `build/host-tests/python/` were retained.

## Add and play a game

1. Reset or power on the board. It opens the game library.
2. On your phone or computer, join **GBA-Emulator**, password **gba-upload**.
   Stay connected if the device reports that the network has no internet.
3. Open **http://192.168.4.1** in a browser.
4. Choose an uncompressed `.gba` file and press **Upload to library**.
5. Wait for the **verified and saved** confirmation. The upload reaching 100%
   means the bytes were sent; firmware verification still has to finish.
6. In the serial monitor, type `list` + Enter to see game IDs. Use `w`/`s`
   + Enter to move the selection, then an empty Enter to launch it.

The page manages the library; launching happens on the console. Wi-Fi is off
during gameplay. Reset returns to the library and enables Wi-Fi again.

The library holds up to **16 games sharing 8 MiB**. A file must fit into one
contiguous free region. The page accounts for flash-sector alignment and
available slots before enabling upload. Delete an existing game to replace
a file with the same name. ZIP archives and `._` metadata files are rejected.

## Controls and saving

Commands are typed in the serial monitor and followed by Enter.

| Where | Command | Action |
| --- | --- | --- |
| Library | `w` / `s`, or `up` / `down` | Move the selection |
| Library | Empty Enter or `run` | Launch the selected game |
| Library | `list`, `select 2`, `delete 2` | List, select, or delete by game ID |
| Gameplay | `press start`, `press a`, `press left` | Tap a GBA button for eight emulated frames |
| Gameplay | `menu` or `m` | Pause and open game options |
| Options | `save` / `load` | Save or load this game's snapshot; remain paused |
| Options | `resume` | Continue playing |
| Gameplay/options | `saveexit` | Save a snapshot and return to the library |
| Gameplay/options | `exit` | Commit changed cartridge save RAM and return to the library |
| Gameplay/options | `status` | Print frame and memory checksums |

There is one snapshot per game, plus separate cartridge save RAM. Save storage
has its own **4 MiB** partition. Loading a snapshot is explicit: launch the
same game, open the menu, choose Load State, then Resume.

Use **Save State**, **Save and Exit**, or a clean exit before disconnecting
power. A forced reset does not capture unsaved gameplay. Deleting a game from
the library retains its saves; uploading the identical ROM reconnects them.
See the [application guide](xtensa-68000-dynarec/test/gbajit-test/README.md)
for the complete command list and Delete Saved State behavior.

## Common problems

| Problem | Check |
| --- | --- |
| `idf.py` is not found | Open the ESP-IDF PowerShell terminal, then enter the app folder |
| The Wi-Fi hotspot is missing | Reset back to the library; Wi-Fi is off while a game runs |
| The browser cannot connect | Join the console hotspot and open `http://192.168.4.1` |
| Upload is blocked despite free space | Check largest contiguous space, game-slot count, filename, and existing uploads |
| The serial port is busy | Close the IDF monitor or other program holding the port |
| The LCD updates less often than the FPS log suggests | `emulated` FPS and `displayed` FPS measure different work; see the emulator guide |
| Library storage error appears | Keep the serial log and inspect storage; firmware deliberately retains existing data |

## Archives and backups

- `archive/baseline-v0.1/`: the original working source, component CMake file,
  configuration, and firmware binary.
- `archive/legacy-qemu/`: an earlier single-file frontend kept for reference.
- `hardware-artifacts/gbajit-test/`: earlier hardware reports and raw device
  backups, including ROMs, saves, and NVS.
- `hardware-artifacts/firmware-before-cleanup/`: the app, bootloader, and
  partition-table binaries present before cleanup.

The [artifact guide](hardware-artifacts/README.md) explains these files.
`hardware-artifacts/cleanup-2026-12-09.json` is the historical cleanup record.
Keep device backups outside disposable build output.
