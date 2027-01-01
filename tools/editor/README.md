# The level editor

Draws and changes the game's levels (`data/maps/*.json`) from above. A first
version, for Windows, Linux and macOS.

Downloaded with a release (`fjones-VERSION-SYSTEM-editor`), it is a program to
unzip and run, with nothing else to install. From the source tree it needs
Python 3 with Tk (included in the Windows installer):

    python tools/editor/editor.py [data/maps/level01.json]

(on Windows, or double-click `editor.bat`). To play from the editor you need the
game: Level > Where is the game? takes `fjones.exe`, the AppImage or the macOS
app. A build in `build/` or a game next to the editor is found by itself.
`scripts/package_editor.py` makes the download.

## Using it

| To | Do |
|---|---|
| Move the view / zoom | drag with the right or middle button / wheel |
| Draw a room | `2`, click the corners, click the first one again or press Enter. Backspace takes the last corner back, Esc gives up |
| Select | `1`, then click a room, a wall, a corner or a thing |
| Change it | the form on the right; an empty value takes the setting away |
| Add a corner | double-click a wall |
| Move a corner, thing or room | drag it (a room takes its things with it) |
| Place a thing | `3`, choose its type, click |
| Delete / undo / redo | Del / Ctrl+Z / Ctrl+Y |
| Grid | `[` and `]` |
| Name, sky, default textures | Level > Properties |
| Compile it / play it | F4 / F5 |

- A room drawn inside another stands in it (a step, a pillar, a platform). Rooms
  beside each other join where their walls touch, and need no door.
- A wall has two sides when two rooms share it: click on the side you mean.
- What each setting does is described at the top of `mapbuild.py`.
- White walls are solid, grey ones open, blue ones do something.

Play compiles the level and starts the game on it as level 1. The game is given a
save folder of its own for this (so saved games are left alone), and the level
goes there as a mod "editor-test", removed when the game closes.

Saving keeps everything the editor has no control for. A few of the game's levels
have some lines wrapped differently after saving (their content is the same).

## Making mods

Mod > Convert files, rules... works on one mod folder (`mods/NAME` beside the
game, or in its save folder):

- **About:** its name, author and description (`mod.ini`).
- **Files:** add pictures (PNG), sounds (WAV), music (MIDI), levels or texts;
  say what each is and its name in the game (that of one of the game's files
  replaces it), and convert them into the mod. The level being edited can go in
  as any level number. This is `tools/mkmod.py` underneath.
- **Rules:** `rules.ini` as a form, with the game's own values beside each
  setting. Comments and lines written by hand are kept. Values out of range are
  only reported by the game, on its title screen.

## Not done yet

Drawing lines inside a room (the ones there can be selected and changed), the
bots' waypoints, selecting several things at once, copy and paste, and the comic
pages of new levels (see `docs/MODDING.md`).
