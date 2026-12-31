# Making a mod

A mod is a folder named `mods` next to the game. A file in it replaces the
game's file of the same name, or adds a new one. The game loads **compiled
files**; you make them from your PNG, WAV, MIDI and JSON with
`tools/mkmod.py`.

## The converter

It needs Python 3, `DATA.PAK` from the same version of the game, and from
`tools/`: `mkmod.py`, `mkpak.py`, `mapbuild.py`, `shortnames.py`.

```sh
python tools/mkmod.py mymod-src mods --game DATA.PAK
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
| `rules.ini` | `rules.ini` | gameplay values, see below |

- Colours are fitted to the game's palette.
- A map of yours can use the game's textures, flats and decals as well as your
  own.
- Plain DOS only finds names of 8 characters and 3; the converter says which
  are longer.
- A file the game can't use (damaged, or made for a newer version) is named on
  the title screen, and the game's own is used.
- With maps or rules of your own, achievements and level records are off.

## Names

What to call a replacement is the name in `DATA.PAK`:

```sh
python tools/mkpak.py list DATA.PAK
```

Monster pictures are `<monster><a><frame><rotation>`: `gobw14` is the goblin
(`gob`) walking (`w`; `a` attacking, `i` idle), frame 1, rotation 4; `gobd3` is
the third frame of its death. Levels are `maps/level01.map` to `level99.map`,
deathmatch maps `maps/dm01.map` and on; a level's song has its name.
