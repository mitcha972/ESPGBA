# PocketGBA — agent handoff

Handoff date: **2026-12-09**. This file describes this workspace's PocketGBA
app, alongside the repository's upstream JIT and reference projects.

## Start here

The active firmware project is **`test/gbajit-test/`**. Build there, not at
the repository root. Its ESP-IDF project name remains `gbajit-test`; its user
interface is branded PocketGBA.

Read the guide relevant to the requested change:

- [User setup and folder guide](../README.md), when the surrounding workspace is present.
- [Application usage and existing hardware results](test/gbajit-test/README.md).
- [Web UI and HTTP API](test/gbajit-test/docs/README-web-ui.md).
- [ESP32 frontend, emulator, display, and saves](test/gbajit-test/docs/README-emulator.md).
- [Upstream architecture](docs/architecture.md) and [verification](docs/verification.md)
  for changes to the JIT/core rather than the app frontend.

Inspect `git status --short` and the relevant diff before editing. Substantial
app/core changes and untracked app files already existed before this handoff.
Untracked source files are part of the current work; do not treat them as junk
or reset the tree to the upstream commit.

## What is implemented

| Area | Current behavior | Main files |
| --- | --- | --- |
| Startup | Home library by default; a consumed one-shot NVS request boots a selected game | `main/main.c`, `main/home.c`, `main/rom.c` |
| Phone interface | Local Wi-Fi AP; embedded page lists, uploads, and deletes library games | `main/index.html`, `main/web_server.c`, `main/wifi.c` |
| ROM library | Up to 16 games in an 8 MiB partition; aligned extent allocation, CRC/header verification, NVS directory | `main/rom.c`, `main/rom.h` |
| Gameplay | Existing gpSP core with Xtensa dynarec, PSRAM caches, and an emulator task | `main/emulator.c`, `components/gpsp/CMakeLists.txt`, shared core |
| Display | ILI9488, 480 × 320; integer 2× scaling; asynchronous transfers with one 75 KiB snapshot | `main/display.c`, `main/config.h` |
| Console UI | Library, paused options menu, bounded serial parser, temporary serial button taps | `main/home.c`, `main/emulator.c`, `main/ui.c`, `main/console.c` |
| Progress | One explicit snapshot plus cartridge save RAM per ROM; copy-on-write save storage | `main/progress.c`, snapshot helpers in `main/emulator.c` |

Paths beginning `main/` or `components/gpsp/` in this table are relative to
`test/gbajit-test/`. Shared gpSP is at repository-level
`components/gbsp-libretro/`; the common JIT is `components/xjit/`.

Physical game buttons and audio output are not configured. The core generates
audio, but the frontend drains and discards it. Serial `press BUTTON` is a
test input, not a finished physical controller implementation.

## Work completed in this chat

1. Inspected the workspace and preserved the pre-existing uncommitted work.
2. Removed 3,598 generated/duplicate files, freeing approximately 206 MiB.
   The old CMake/build cache contained absolute `C:\gba-project` paths.
3. Archived the original baseline under `../archive/baseline-v0.1/` and kept
   one copy of the byte-identical `main.c.backup` / `main.c.working` files at
   `../archive/legacy-qemu/main.c`.
4. Preserved 68 snapshot/artifact files, including raw ROM/save/NVS backups,
   under `../hardware-artifacts/`. Compiled app/bootloader/partition-table
   binaries were retained separately in `firmware-before-cleanup/`.
5. Expanded `.gitignore` for generated components and local caches. Updated
   documentation paths and the backup path in `tests/hardware_stress.py`.
6. Added the user guide, this handoff, and separate web UI/emulator change guides.
7. At the user's request, traced optional test dependencies and removed the
   unrelated `components/m68kjit/` and `test/m68k-test/` trees (46 committed
   files, with no local modifications). The active GBA app selects xjit and
   its own gpSP adapter, not the 68000 component. Kept `test/xjit-test/` and
   `test/gbahost/` because they check the GBA's shared JIT and core respectively.
   Existing 68000 design pages remain historical upstream reference material.

The archive and artifact locations above are relative to the repository root
in the surrounding `gba-project` workspace. They are local data outside this
Git repository and will not appear in a standalone clone.

The cleanup report at `../hardware-artifacts/cleanup-2026-12-09.json` is a
**historical inventory**, not a requirement to restore later edits to old
hashes. At cleanup completion, 366 retained files matched their originals;
three intended documentation/test-path edits were recorded separately.

## Validation and its limits

During cleanup on 2026-12-09:

- `node --test tests/web_ui_test.cjs`: **8 passed**.
- `run_rom_tests.py --suite console --emulate ...`: **8 passed**, including
  100,000 random serial bytes.
- 14 referenced source/documentation paths were checked; `git diff --check` passed.
- Archived files and retained source/configuration were checked by SHA-256.

The firmware was **not rebuilt or reflashed after relocation**. Older hardware
results in the application README and artifact reports are historical; they
are not new hardware validation by the cleanup or documentation pass.

The initial documentation pass changed documentation only. The subsequent
folder review removed the unused 68000 component and tests; no GBA runtime
source was edited. Following that review, 72 local links across seven documents
and all ten registered app C sources were checked, `git diff --check` passed,
and the eight browser tests passed again. Firmware was not rebuilt/reflashed.

## Environment and commands

ESP-IDF **5.5.6**, target `esp32s3`; 16 MiB flash, 8 MiB octal PSRAM; ILI9488
dependency **1.1.1** as pinned in `dependencies.lock`. COM9 was used by existing
hardware checks; confirm the actual port for hardware work.

From `test/gbajit-test/`, in an initialized ESP-IDF PowerShell terminal:

```powershell
idf.py build
node --test tests/web_ui_test.cjs
```

The retained `sdkconfig` is the current local configuration;
`sdkconfig.defaults` supplies defaults for a fresh configuration.
`managed_components/` and `build/host-tests/python/` are downloaded dependency
caches. Other generated build outputs were removed. An ordinary build should
regenerate them at the current location.

The existing Windows fallback for C tests uses these local tools:

```powershell
$idfPython = 'C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe'
$clang = 'C:\Espressif\tools\esp-clang\esp-19.1.2_20250312\esp-clang\bin\clang.exe'
& $idfPython -B tests/run_rom_tests.py --suite console --emulate --cc $clang
```

Change `--suite` to `rom`, `progress`, or `core` for those checks. Current case
counts are 26 ROM, 19 progress, 10 core parser, and 8 console. These counts
describe available tests; only the two eight-case suites above were rerun
during cleanup. Windows permissions on imported files required elevated
execution for cleanup and the C test's temporary output. Diagnose actual
access errors before changing code to work around them.

## Behaviors to preserve

- Launching consumes the selected game request before emulator startup.
  Reset returns home; uploading does not automatically launch a game.
- Wi-Fi/library writes and gameplay are separate boot modes. Preserve storage
  locking during uploads and after a game boot request.
- ROM uploads write free extents, verify contents, then commit directory
  metadata. Saves keep the old record live until its replacement is verified
  and committed. Never use automatic NVS/flash erase as error recovery.
- Save identity uses ROM CRC32 **and length**, not a reusable library slot ID.
  Keep state schema/version checks when changing serialization.
- Keep renderer/LCD synchronization and borrowed ROM-cache return ordering
  around pause/load/resume. Internal DMA RAM and executable PSRAM have different roles.
- Keep source licenses, vendored files, alternate platform implementations,
  and reference tests unless a requested change explicitly includes their removal
  and their consumers have been traced.

The user requested explanations for each folder and removal of unrelated
tests. Do not restore the removed 68000 projects merely to match the upstream
README's historical overview; they are outside this GBA workspace's scope.

`tests/hardware_stress.py` mutates device game/save data and requires the raw
backups at `../hardware-artifacts/gbajit-test/final-check/backup/`. It is not an
ordinary offline smoke test. Other hardware scripts also launch/reset the
device, write saves, or change Wi-Fi connections; inspect their behavior and
existing game-ID assumptions before using them.

## What to do next

There is no agreed new gameplay feature in this handoff. Continue with the
user's next request rather than treating the following possibilities as commitments.

1. For the next firmware change, establish a clean build at the relocated path.
   Preserve the active `sdkconfig` and locked dependencies.
2. Choose checks by affected area using the emulator guide's test table.
   Recheck real hardware when changing display, timing, input, or storage behavior.
3. Confirm device backup availability before work that changes partition layout
   or runs mutation-heavy hardware checks.
4. Potential follow-up features are physical controls and audio output. Display
   throughput is another possible investigation: older reports show about
   59 emulated FPS but only about 8 LCD updates/sec.

After meaningful changes, update the relevant guide and this handoff with what
changed, actual validation results, remaining limitations, and the next step.
Keep proposed work distinct from completed work and historical test reports.
