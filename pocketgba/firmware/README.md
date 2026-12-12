# PocketGBA firmware

This is the active ESP32-S3 firmware project. Install ESP-IDF 5.5.6 and build
from this folder:

```powershell
idf.py build
idf.py -p COM9 flash monitor
```

For a fresh configuration, run `idf.py set-target esp32s3` first. Replace
COM9 with the board's serial port. Exit the monitor with Ctrl+] before using
another serial tool. The ILI9488 package version is pinned by
`dependencies.lock`.

The firmware uses an ESP32-S3 N16R8 with a 480 × 320 ILI9488 display. It starts
in the game library, connects to a configured home Wi-Fi network, and offers a
local library page. First-time network setup uses the console's setup access
point. Gameplay disables Wi-Fi; Exit to Library returns to the library.

## Controls and saves

The LCD library has Games and Saves tabs; Select switches tabs. A launches the
selected game immediately, or loads the selected state in Saves. Start opens
the selected file's options: Play/Delete for games and Load Save/Delete Save
for saved states. Both delete actions require confirmation. In a game, the
existing Options menu still handles resume, save, load, or exit to the library.
ROM saves are identified by game CRC and length rather than library slot.

The optional serial console runs at 115200 baud. In the library, `w`/`s` +
Enter moves selection, `select` switches Games/Saves, `start` opens item
options, and empty Enter launches a game or loads a save. `list` displays game
IDs; `select N` highlights one, and `delete N` opens its delete confirmation.
During gameplay, `menu` + Enter opens Options; `save`, `load`, `resume`, `exit`,
and `status` are available. `press a`, `press start`, and other `press BUTTON`
commands provide temporary test input.

The phone page lives in `main/index.html`; its Wi-Fi setup page is
`main/wifi.html`. See [web page changes](docs/README-web-ui.md),
[runtime and emulator changes](docs/README-emulator.md),
[Wi-Fi setup](docs/README-wifi.md), and [hardware pin use](docs/README-hardware.md).

## Flash layout

`partitions.csv` assigns 8 MiB to the game library and 4 MiB to saved states
and cartridge RAM. Normal flashing preserves these partitions. `idf.py
erase-flash` deletes games, profiles, and saves. Do not change partition
offsets or data schemas without planning migration for devices with data.

## Check changes

The firmware `tests/` folder holds focused tests; those files are not linked
into the game. Run browser checks with:

```powershell
node --test tests/web_ui_test.cjs tests/wifi_ui_test.cjs
```

The C suites run through `tests/run_rom_tests.py`; setup instructions and
suite descriptions are in the [emulator guide](docs/README-emulator.md).
These optional checks are not linked into the firmware image.

## Limitations

Physical buttons are implemented, but the user's switches are not wired yet.
The emulator sends GBA audio samples to the MAX98357A over I2S. Connect the
amplifier SD/SD_MODE pin to 3.3 V to enable it; grounding that pin shuts audio
off. SD and touch drivers are not implemented. Emulator frame rate and LCD refresh rate
can differ substantially; the serial FPS log reports them separately.
