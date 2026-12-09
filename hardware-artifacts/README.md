# Local hardware artifacts

- `gbajit-test/` holds the previous hardware logs and reports. Its
  `final-check/backup/` folder contains raw ROM, save, NVS, partition-table,
  and firmware backups. Preserve these together with their manifest.
- `firmware-before-cleanup/` holds the app, bootloader, and partition-table
  binaries present in the build directory before the December 9, 2026 cleanup.
- `cleanup-2026-12-09.json` records removed-file totals and verifies retained
  source, snapshots, and hardware data by SHA-256.

This folder is outside the source repository. Its data is ignored by the
workspace `.gitignore` because it includes private device data and game backups.
The hardware stress script uses `gbajit-test/final-check/` here; its existing
requirement for raw device backups still applies.

Other hardware scripts accept output paths for new reports; see each script's
`--help`. They may still create fresh outputs under the app's `build/hardware/`.
