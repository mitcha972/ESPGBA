# PocketGBA — ESP32-S3

The existing gpSP/Xtensa GBA emulator with a lightweight on-device home screen, a persistent game library, and a local Wi-Fi library manager. ESP32-S3 N16R8, ILI9488 480×320, ESP-IDF 5.5.6. No additional emulator or GUI framework is required.

For setup and the workspace folder guide, start with the [user README](../../../README.md).
For development, read the [web UI guide](docs/README-web-ui.md),
[ESP32 emulator guide](docs/README-emulator.md), or [agent handoff](../../AGENTS.md).

## Add a game from your phone

1. Power on or reset the ESP32. The LCD opens the game library.
2. Join **GBA-Emulator**, password **gba-upload**. Stay connected without internet if your phone asks.
3. Open [http://192.168.4.1](http://192.168.4.1).
4. Select an uncompressed `.gba` file. ZIPs and macOS `._` metadata files are rejected.
5. Check the available-storage indicator, then press **Upload to library**. Wait for verification and the saved confirmation.
6. Select the game on the console home screen using the serial commands below. Uploading saves the game and keeps the home screen/Wi-Fi active.

The library manager lists every saved game and shows used/free storage. **Delete** removes a selected game after confirmation and makes its space available again. To replace a game with the same filename, delete it first.

There is **8 MiB total game storage**, shared by up to **16 games**. Two 4 MiB games fit exactly; smaller games allow a larger collection. Each file reserves whole 4096-byte flash sectors. Uploads require one contiguous free region, so the page checks the largest available region as well as total free space. Both browser and firmware block uploads that cannot fit, before writing game flash.

## Navigate without buttons

Open COM9 at **115200 baud**, with **no hardware flow control**. For example, in the ESP-IDF terminal:

```powershell
idf.py -p COM9 monitor
```

Type a command and press Enter:

| Command | Action |
| --- | --- |
| `w` or `up` | Move up, wrapping at the first game |
| `s` or `down` | Move down, wrapping at the last game |
| Empty Enter or `run` | Launch the highlighted game |
| `list` | Print the library, selection, and storage information |
| `select 2` | Highlight game ID 2, as shown in the library |
| `delete 2` | Remove game ID 2 |
| `help` | Print command help |

ANSI Up/Down arrows also move immediately when supported by the monitor. CR, LF and CRLF line endings are accepted. Exit the IDF monitor with **Ctrl+]**. Close the monitor before another tool uses COM9.

Wi-Fi turns off during gameplay to keep the emulator isolated from flash writes. **Reset returns to the home screen**, with the entire library preserved. During a game, type `menu` and press Enter to open the options screen. Physical buttons and audio output are not configured yet.

## In-game options and saved progress

Type **`menu` + Enter** (or `m`) while playing. The game pauses while the options screen is open. W/S + Enter and ANSI arrow keys move the highlight; empty Enter selects:

- **Resume Game** returns to the paused frame.
- **Save State** replaces this game's single snapshot after the new data passes flash-readback CRC verification.
- **Load State** restores this game's CPU/memory, cartridge save data and displayed frame. Choose Resume when ready.
- **Save and Exit** commits a snapshot, then returns to the library with Wi-Fi enabled.
- **Exit to Library** returns without replacing the snapshot. Changed cartridge save RAM is committed first.
- **Delete Saved State** frees this game's snapshot storage. A second Enter confirms; moving the highlight cancels. Cartridge saves remain intact.

Direct serial commands are `resume`, `save`, `load`, `saveexit`, `exit`, `delete-state`, and `status`, all followed by Enter. Save/Load stay paused so you can inspect the result. `status` prints the frame count and memory/framebuffer checksums.

For testing gameplay without wired buttons, use `press start`, `press a`, `press b`, `press select`, `press up/down/left/right`, or `press l/r`. Each command taps that GBA button for eight emulated frames.

Save states survive exit, reset and power loss after a successful save confirmation. To continue later, launch the same game, open Menu, choose Load State, then Resume. State loading is explicit rather than automatic. Use Save State or Save and Exit before unplugging; a forced reset cannot capture unsaved progress.

Saves are keyed by the ROM's CRC32 and exact length, so another game reusing a library ID cannot receive the wrong progress. Deleting a ROM from the Wi-Fi library retains its saves; uploading the identical ROM again makes them available. Each ROM has one snapshot, plus separate native cartridge save RAM restored on normal startup. Native cartridge RAM is written when changed on Save State or a clean menu exit.

There is **4 MiB of dedicated save storage**, separate from the 8 MiB game library. A full snapshot uses 619 KiB, rounded to 620 KiB of flash; native cartridge RAM uses 128 KiB. Keep space for a temporary replacement snapshot. The options screen shows free save storage and refuses a save that cannot fit, preserving the previous snapshot. Delete an unwanted snapshot to free space. Snapshots are tied to the current core/state format; incompatible or corrupt records are rejected.

## Build and flash

```powershell
# From the gba-project workspace folder, in an ESP-IDF terminal:
cd .\xtensa-68000-dynarec\test\gbajit-test
idf.py build
idf.py -p COM9 flash monitor
```

Use ESP-IDF 5.5.6. For a fresh checkout, first run `idf.py set-target esp32s3`. The ILI9488 dependency is pinned by `dependencies.lock`; its initial download needs internet. Normal firmware flashing preserves ROM/NVS partitions. **Do not use erase-flash to retain games.** The save partition is now 4 MiB at `0xC00000`, extending into previously unused flash. Flash both the partition table and app when upgrading to this version; normal `idf.py flash` does this and preserves library/NVS data. The original working baseline is in the workspace's [`archive/baseline-v0.1/`](../../../archive/baseline-v0.1/).

## Storage and display implementation

The existing single ROM is migrated to the library without moving or erasing its data. A versioned NVS directory records filenames, exact lengths, offsets and CRC32. New uploads write only unused extents in bounded 4096-byte chunks. Header/checksum validation and flash-readback CRC must pass before a game is published. An interrupted upload leaves saved games intact. Deletion commits the directory before any freed extent can be reused. Failed directory transactions lock mutations until reset reloads durable state. A mutex protects HTTP and serial operations; launching/deleting is blocked during uploads.

Storage initialization errors show an LCD error and retain existing data; NVS is never erased automatically to recover.

The selected game ID is stored as a one-shot boot request, consumed before validation/emulator startup. The read-only VFS maps `/rom/game.gba` to that game's exact extent. Invalid directory bounds/overlaps fail closed rather than reusing potentially occupied storage.

Gameplay retains sharp 2× scaling from 240×160 to 480×320, 40 MHz SPI, the existing orientation/color conversion, and the asynchronous LCD task with its 75 KiB PSRAM snapshot. Emulation and actual LCD refresh rates are logged separately. The home screen uses a PSRAM canvas and smaller two-row DMA transfers to leave internal RAM available for Wi-Fi. GPIOs: CS 10, RESET 9, DC 8, MOSI 11, SCK 12.

## Verification

Run the 19 save-storage tests with `python tests/run_rom_tests.py --suite progress --emulate --cc C:/Espressif/tools/esp-clang/esp-19.1.2_20250312/esp-clang/bin/clang.exe`. They exercise atomic replacement, failed writes/commits, corruption, game isolation, full storage, save deletion, and randomized journal operations. `tests/serial_states.py` checks the actual options screen and exact state restoration across game launches.

Run browser checks with `node --test tests/web_ui_test.cjs`. The 26 production ROM-storage tests include legacy migration, full/fragmented storage, interrupted writes, NVS/flash failures, deletion/reuse, selected-game boot, VFS bounds, strict game IDs, and UTF-8 filename validation:

```powershell
python tests/run_rom_tests.py --emulate --cc C:/Espressif/tools/esp-clang/esp-19.1.2_20250312/esp-clang/bin/clang.exe
```

That Windows fallback uses optional Unicorn and pyelftools packages in `build/host-tests/python`; a native Clang/GCC can also run the tests without `--emulate`. `tests/wifi_smoke.py` checks the actual AP/library upload flow and restores the specified home Wi-Fi profile. `tests/serial_navigation.py` checks a two-game library and launches both IDs, then resets back home. Earlier hardware reports/logs and raw ROM/save/NVS backups are preserved in the workspace's [`hardware-artifacts/gbajit-test/`](../../../hardware-artifacts/gbajit-test/), outside disposable build output. `tests/hardware_stress.py` reads its required backups there. Other hardware checks may create new reports under the ignored `build/hardware/` directory. No game ROM is added to version control. Original source licenses remain in place; see `COPYING` and component notices.

## Previously recorded hardware results

These results predate the workspace cleanup and documentation pass. Neither pass rebuilt/reflashed the firmware or repeated these hardware checks.

COM9 hardware verification preserved the existing Mario game, added Arcade.gba (4 MiB) over Wi-Fi in 10.422 seconds, and rejected another upload when the 8 MiB library was full. Valid small uploads, deletion/reuse and interrupted uploads passed. W/S, ANSI arrows, CRLF input and Enter launches passed for both games; reset returned to the two-game home screen each time. Initial gameplay samples were about 59 emulated FPS and 8 full-screen LCD updates/sec. The user confirmed the home-screen layout is readable.

Options/save-state hardware checks passed on both installed games: pause freezes the core; load restores frame count, CPU ticks, EWRAM, cartridge RAM and framebuffer checksums exactly; the same state loads after a fresh launch; Save and Exit commits before reboot; and each ROM keeps its own state. Resume samples were 59.84 emulated FPS / 8.38 LCD updates for Arcade, and 58.77 / 8.00 for Mario. Reports: `hardware-artifacts/gbajit-test/options-states.json` and its serial log, relative to the workspace folder.
