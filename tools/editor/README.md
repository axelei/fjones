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
| Drag out a rectangle / circle | `4` / `5` |
| Put a door in the gap between two rooms / build stairs | `6` / `7`, drag; stairs go up in the direction dragged |
| Make a breakable or hidden wall | `8`, drag across the gap from the side it is seen from |
| Cut a room in two | `9`, click a wall, any corners on the way, then another wall |
| Join two rooms | Shift-click both, `J`; the first one's settings stay |
| Turn / mirror what is selected | `R` / `M` (left to right) / `F` (top to bottom) |
| Draw a fence or trigger inside a room | `0`, drag; choose what it does in the form |
| Edit the bots' waypoints | `B`, see the form |
| Look at it in 3D | F3, from where the mouse is |
| Show floor and ceiling heights | `H` |
| Select several | Shift and click, or drag a box from empty space |
| Copy / paste at the mouse | Ctrl+C / Ctrl+V |
| Link a switch or trigger to a room | select the wall, "Link to a room...", click the room |
| Put pictures on a wall | select the wall, "Pictures on this wall..." |
| Play from where the mouse is | F6 |
| List what is wrong with the level | F4, double-click a line to go there |
| Select | `1`, then click a room, a wall, a corner or a thing |
| Change it | the form on the right; an empty value takes the setting away |
| Add a corner | double-click a wall |
| Move a corner, thing or room | drag it (a room takes its things with it) |
| Place a thing | `3`, choose its type, click |
| Delete / undo / redo | Del / Ctrl+Z / Ctrl+Y |
| Grid | `[` and `]` |
| Name, sky, default textures | Level > Properties |
| Play it | F5 |

- A room drawn inside another stands in it (a step, a pillar, a platform). Rooms
  beside each other join where their walls touch, and need no door.
- A wall has two sides when two rooms share it: click on the side you mean.
- What each setting does is described at the top of `mapbuild.py`.
- White walls are solid, grey ones open, blue ones do something. Green arrows show
  what the selection is linked with.
- Empty fields show in grey what the room inherits. "All settings" shows the
  rarely used ones too.
- `...` beside a texture shows them all to choose from.
- Level > Make the bots' waypoints, for a deathmatch arena (blue dots).
- The problem list plays the level through as the level generator does: exit,
  keys, switches, places with no way out. It is made for finished levels, so a
  half-drawn one gets a longer list.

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

## Autosave

Every 20 seconds unsaved changes are copied to `.fjones-editor-autosave` in your
home folder, never to the level's own file: only Save writes that. If the editor
or the computer stops before you save, opening the level again (or starting the
editor, for a new level) offers to bring the copy back. Saving, or saying no to
"save the changes?", throws it away.

## The 3D view

A quick look drawn by the editor itself, not by the game: textures, light and
heights, with doors shut, lifts up and nothing moving. Arrows or WASD move
(through walls too), Q and E go down and up, dragging looks around. It takes the
level as it is when the window is opened or gets the focus. Play (F6) is the way
to see it for real.

## Comic pages

Mod > Convert files, rules..., "Comic pages": the picture (320x200) and words of
the page that follows every eighth level. Pages 5 and on are for levels past 32.

## A mod's textures in a level

Convert the pictures into a mod (Files), or pick one with Mod > Use a mod's
pictures... Its textures, floors, decals and fences then show in the lists and
the 3D view, levels may use them, and Play loads the mod along with the level.
The editor remembers the mod. A guest in deathmatch is sent new textures, floors
and decals (see `docs/MODDING.md`).

"Story and help" replaces the story, ending and help texts, in any of the game's
languages. The Files tab also takes a palette (768 bytes; the light tables are
made to match) and font folders (`font.json` and a PNG a letter).

## Not done yet

Moving several waypoints at once, and looking up or down in the 3D view. New
kinds of monster or weapon are not something the game's mods can have.
