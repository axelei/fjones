# Making a mod

A mod is a folder of its own inside `mods/`, next to the game
(or in the save folder, see below):

```
mods/
    hellpack/       mod.ini, maps/, textures/, rules.ini...
    mytext/         lang/
```

A file in a mod replaces the game's file of the same name, or adds a new one.
Players turn each mod on or off and set their order under Options, Mods; a new
one is on. Where two mods change the same file the later one wins, except for
texts and `rules.ini`, which apply line by line, one mod after another. Changes
count from the next start.

`mod.ini` says what the list shows (all optional):

```ini
name = Hell pack
author = you
description = Twelve new levels
```

The game loads **compiled files**; you make them from your PNG, WAV, MIDI and
JSON with `tools/mkmod.py`.

`mods/` in the save folder works too, and is the one to use where the game's
own folder can't be written to (the Linux AppImage, the macOS app). The game
makes it on its first start:

- Windows: `%APPDATA%\Frankie Jones 3D\mods\`
- Linux: `~/.local/share/Frankie Jones 3D/mods/`
- macOS: `~/Library/Application Support/Frankie Jones 3D/mods/`

A folder of the same name in both places is read from the save folder.

The game comes with `mods/example/`, a mod that changes nothing: copy it to
start your own.

Without writing commands: the [level editor](../tools/editor/README.md) draws levels, converts
files into a mod and edits its `rules.ini`.

## Memory

The game itself needs an 8 MB PC. **With mods, 16 MB is recommended** on DOS:
what a mod adds takes memory, and on 8 MB there is very little to spare. The
game says so on the title screen and on the Mods page.

## The converter

It needs Python 3, `DATA.PAK` from the same version of the game, and from
`tools/`: `mkmod.py`, `mkpak.py`, `mapbuild.py`, `shortnames.py`.

```sh
python tools/mkmod.py mymod-src mods/mymod --game DATA.PAK
```

`mymod-src` is laid out like the game's `data/` folder (which is the best
source of examples: every file there is something you can replace).

| You write | The game loads | What it is |
|---|---|---|
| `textures/*.png` | `.tex` | walls; width and height powers of two |
| `flats/*.png` | `.flt` | floors and ceilings, 64x64 |
| `sprites/*.png` | `.spr` | things, monsters, weapons, decals, grates |
| `hud/*.png`, `gfx/*.png` | `.pic`, `.img` | the status bar and the screens; keep the size of the one you replace |
| `sounds/*.wav` | `.snd` | effects; `v*.wav` are spoken lines |
| `music/*.mid` | `.mid` | songs, taken as they are |
| `maps/*.json` | `.map` | levels; the format is at the top of `tools/mapbuild.py` |
| `lang/XX.ini` | `.ini` | texts: only the lines you change |
| `fonts/NAME/` | `.fnt` | a font |
| `rules.ini` | `rules.ini` | gameplay values ([MODS.md](MODS.md)) |
| `mod.ini` | `mod.ini` | the mod's name, author and description |

- Colours are fitted to the game's palette.
- A map of yours can use the game's textures, flats and decals as well as your
  own.
- Plain DOS only finds names of 8 characters and 3; the converter says which
  are longer.
- A file the game can't use (damaged, or made for a newer version) is named on
  the title screen, and the game's own is used.
- With maps or rules of your own, achievements and level records are off.

## Playing with others

Only the host needs the mod. A guest without it is sent the maps, `rules.ini`
and the new textures, floor textures and wall decals (8 MB at most, 2 MB on
DOS), for that game only, and keeps a copy in `downloads/` in the save folder
for next time. Everything else a mod changes (our pictures redrawn, sounds,
music, translations) stays on the machine that has the mod.

A deathmatch arena can have any name: every map of the mods is in the host's
list.

## Names

What to call a replacement is the name in `DATA.PAK`:

```sh
python tools/mkpak.py list DATA.PAK
```

Monster pictures are `<monster><a><frame><rotation>`: `gobw14` is the goblin
(`gob`) walking (`w`; `a` attacking, `i` idle), frame 1, rotation 4; `gobd3` is
the third frame of its death. Levels are `maps/level01.map` to `level99.map`,
deathmatch maps `maps/dm01.map` and on; a level's song has its name.
