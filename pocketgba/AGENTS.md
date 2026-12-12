# PocketGBA agent handoff

Build and run the active ESP32-S3 app from `firmware/` using ESP-IDF 5.5.6.
The app project is named `pocketgba`. User setup and controls are in
`../README.md` and `firmware/README.md`.

## Essential code

- `firmware/main/`: application startup, physical controls, LCD library and
  options, gpSP frame loop, game/save storage, Wi-Fi and embedded web pages.
- `firmware/components/gpsp/CMakeLists.txt`: app adapter compiling the shared
  core in `components/gpsp-core/` with its Xtensa backend.
- `components/xjit/`: Xtensa instruction encoding and executable-memory support.
- `firmware/partitions.csv`: game and save flash layout.
- `firmware/main/CMakeLists.txt`: app sources and embedded `index.html` and
  `wifi.html` registrations.

## Build and checks

From `firmware/` in an initialized ESP-IDF 5.5.6 shell:

```powershell
idf.py build
node --test tests/web_ui_test.cjs tests/wifi_ui_test.cjs
```

The offline C suites are `rom`, `progress`, `core`, `console`, `buttons`, and
`wifi` in `tests/run_rom_tests.py`. Their Windows ESP-IDF Python/Clang setup is
described in `firmware/docs/README-emulator.md`.

## Stored data

The 8 MiB `rom` partition stores game files; the 4 MiB `state` partition stores
snapshots and cartridge save RAM. NVS holds game metadata and Wi-Fi profiles.
Normal firmware flashing preserves them; `erase-flash` erases them. Retain
fail-closed validation and explicit schema/version handling. Do not modify
partition offsets or clear NVS automatically to recover from errors.

Generated `firmware/build/` contains compiler outputs; `managed_components/`
contains the display library pinned by the dependency lock. The runtime depends
on `main/`, `components/gpsp/`, `components/gpsp-core/`, `components/xjit/`,
and the locked display component.
