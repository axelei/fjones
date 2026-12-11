---
name: test-game
description: Play-test every level of Frankie Jones 3D on Windows, DOSBox-X (486 profile) and 86Box (486 DX2-66, 8 MB), checking memory, renderer limits, save/load and crashes. Use before a release tag or after engine, level or platform changes.
---

# Test the game on the machines it must run on

The test is `tools/test_game.py`; this skill says how to run it and read it.
The game does the work itself: `fjones -testlevels [places [tics]] [-res N] [-detail N]`
loads each of the 32 levels, draws it from `places` points all over the map (both
ways round), runs `tics` tics asleep and `tics` more with every monster awake and
after the player, saves and loads and compares, frees the level, and writes one
line per step with the memory to `FJTEST.TXT` (ending in `testlevels: PASS` or
`FAIL`). The tool starts it in a NEW run folder under `build/test-runs/` (nothing
is deleted or overwritten) and checks the log.

## Run it

1. Build what is tested: `python tools/test_game.py --build ...`, or by hand
   `cmake --build build/windows --config Release` and, with `C:\djgpp\bin` on the
   PATH, `cmake --build --preset dos-486dx-release`.
2. `python tools/test_game.py windows` (about 2 minutes: three resolutions/details
   plus `-checkmaps`), `... dosbox` (DOSBox-X with `scripts/dosbox-486.conf`),
   `... 86box` (the "486 8mb RAM" machine under `D:\emus\86box`), or no target for all.
   `--positions-dos/--tics-dos` make the emulator runs lighter or heavier.
3. Exit code 0 only if every target passed. The log of each run is in its folder.

## Rules

- Tests are silent: the Windows run uses SDL's dummy video and audio, music and
  sound are off in the test, and `FJ_TEST=1` turns off message boxes.
- The Windows run keeps its saves in the run folder (`FJ_SAVE_DIR`), never in the
  player's `%APPDATA%\Frankie Jones 3D`. Never run `-testlevels` or `-bench` on
  Windows without `FJ_SAVE_DIR`: they overwrite `FJAUTO.SAV` and the last save slot.
- Emulator runs are slow; ask the user first, and only stop the emulator process
  the tool started.
- 86Box has no way to type into the machine on its own: the tool puts the test in a
  new folder of `D:\emus\86box\cdshare`, starts the machine, and prints the one
  command to type at the DOS prompt (`D:\FJTxxxxxx\GO.BAT`); it then reads the log
  from the floppy image `results.img` when the machine has copied it there.

## What counts as a failure

- Any `FAIL` line, a log that stops before the end (crash, page fault, out of
  memory), or a crash log (`fjones-crash.log` / `FJCRASH.LOG`).
- The renderer's visplane/drawseg/sprite counters above zero on any level.
- DOS: the heap top above 7300 KB, or free memory under 256 KB; the game refuses
  to start under 5000 KB free (`NEEDED_KB` in `src/game.c`), so a static buffer
  that grows the executable can stop it starting on an 8 MB machine.
- Windows: memory that keeps growing from level to level (a leak).

Report the numbers (highest memory, least free, overflows) with the verdict.
