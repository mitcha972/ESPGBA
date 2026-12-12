# PocketGBA

PocketGBA is a proof-of-concept Game Boy Advance console for an ESP32-S3 with
an ILI9488 screen. This workspace contains the firmware, GBA engine, and guides.

## Folders

| Folder | Purpose |
| --- | --- |
| `pocketgba/` | PocketGBA source tree |
| `pocketgba/firmware/` | Active ESP-IDF game firmware project |
| `pocketgba/components/gpsp-core/` | gpSP Game Boy Advance emulation engine |
| `pocketgba/components/xjit/` | Xtensa code-generation support required by the dynarec |

Within `firmware/`, `main/` contains application code and the embedded phone
pages; `tests/` contains checks for the firmware. `components/gpsp/` connects
the application build to the shared GBA engine. Build the project in
`pocketgba/firmware/`.

## Build and flash

Install ESP-IDF 5.5.6 with ESP32-S3 support. Open its PowerShell terminal and
run:

```powershell
cd C:\Users\mitch\Documents\Coding\ESP\gba-project\pocketgba\firmware
idf.py build
```

For a new checkout without an `sdkconfig`, first run `idf.py set-target
esp32s3`. The committed dependency lock pins the ILI9488 component. Then flash
with the board's serial port, for example:

```powershell
idf.py -p COM9 flash monitor
```

Normal flashing preserves game and save partitions. `idf.py erase-flash`
deletes them. Do not change the partition table without planning a data
migration.

## Use the console

On the console, the LCD library lets the physical directional controls and A
button select a game. Options opens settings. The connected Wi-Fi network
serves the local library page; first-time network setup uses the console's
setup access point. Gameplay disables Wi-Fi. Exit to Library returns to the
library.

See the [firmware user guide](pocketgba/firmware/README.md) for controls and
saves, [web page guide](pocketgba/firmware/docs/README-web-ui.md) for browser
changes, [emulator guide](pocketgba/firmware/docs/README-emulator.md) for
firmware changes, [Wi-Fi guide](pocketgba/firmware/docs/README-wifi.md), and
[hardware guide](pocketgba/firmware/docs/README-hardware.md).

## Keep the build lean

The firmware's `tests/` folder contains focused offline checks; it does not
get linked into the firmware image. `build/` and
`managed_components/` are generated ESP-IDF output and downloaded dependencies.
They can be recreated by the build system. The source repository keeps the
emulator's upstream files and license notices that its firmware component uses.
