# Historical snapshots

The active firmware is in `../xtensa-68000-dynarec/test/gbajit-test/`.
These snapshots are retained for reference and recovery.

- `baseline-v0.1/` is the original working source/configuration/firmware snapshot.
  Its `CMakeLists.txt` registers a component; it is not a standalone IDF project.
- `legacy-qemu/main.c` is the earlier single-file QEMU frontend formerly kept
  as `main.c.backup` and `main.c.working` beside the active source. Those two
  files were byte-identical, so one copy is retained here.

These files are outside the active build and have not been updated to the
current app layout.
