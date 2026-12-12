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
point. Gameplay disables Wi-Fi; Save and Exit returns to the library.

## Controls and saves

The LCD's physical controls navigate the library and game options. A launches
the selected title; Center/Options opens settings. In a game, open Options to
resume, save, load, save and exit, exit to the library, or delete that game's
snapshot. State loading is explicit. ROM saves are identified by game CRC and
length rather than library slot.

The optional serial console runs at 115200 baud. In the library, `w`/`s` +
Enter moves selection, empty Enter launches, `list` displays game IDs, and
`select N` / `delete N` select or remove one. During gameplay, `menu` + Enter
opens options; `save`, `load`, `resume`, `saveexit`, `exit`, and `status` are
available. `press a`, `press start`, and other `press BUTTON` commands provide
temporary test input.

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
