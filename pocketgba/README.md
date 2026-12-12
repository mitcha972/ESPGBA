# PocketGBA source

This repository contains the ESP32-S3 firmware and the Game Boy Advance
emulation code it uses. For installation and everyday controls, read the
[workspace README](../README.md). The active firmware project is `firmware/`.

## Source layout

| Path | Contents |
| --- | --- |
| `firmware/main/` | Console app, controls, display, Wi-Fi, local web server and embedded pages |
| `firmware/components/gpsp/` | ESP-IDF adapter that compiles the shared GBA core |
| `firmware/tests/` | Focused offline and optional board checks |
| `firmware/docs/` | Web, emulator, Wi-Fi and hardware guides |
| `components/gpsp-core/` | gpSP GBA emulator engine and Xtensa backend |
| `components/xjit/` | Xtensa instruction encoding and executable-code support |
| `firmware/partitions.csv` | Flash layout for app, games and saves |
| `firmware/sdkconfig.defaults` | ESP32-S3 project defaults |

The app project is named `pocketgba`. Its build directory, downloaded display
component and local configuration are generated or machine-specific; the
dependency lock and configuration defaults are source inputs.

## Developer guides

- [Application usage](firmware/README.md)
- [Web page and API changes](firmware/docs/README-web-ui.md)
- [Emulator, display and save changes](firmware/docs/README-emulator.md)
- [Wi-Fi and keyboard](firmware/docs/README-wifi.md)
- [GPIO and hardware](firmware/docs/README-hardware.md)
- [Agent handoff](AGENTS.md)

## Build

From `firmware/` in an ESP-IDF 5.5.6 PowerShell terminal:

```powershell
idf.py build
```

The project selects ESP32-S3 and enables the gpSP Xtensa dynarec. Keep the
upstream gpSP licensing files with the emulator source.
