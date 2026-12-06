# fjones

A first-person 3D game in 320x200 and 256 colors for MS-DOS, Windows, Linux
and macOS, with a Doom-style BSP software renderer. The target machine is a
486DX with 8 MB of RAM and VLB graphics.

## Quick start

```bat
scripts\run.cmd            :: Windows: build and play
scripts\run.cmd dos        :: build the DOS version and play it in DOSBox-X
```

```sh
scripts/run.sh             # Linux, macOS (or Git Bash on Windows)
scripts/run.sh dos
```

The run scripts configure on first use, compile, pack `DATA.PAK` and start
the game. Add `debug` for a Debug build, or `art` to regenerate the
placeholder art first. See *Requirements* below for the tools they need.

## Controls

| Key | Action |
|-----|--------|
| Up / W, Down / S | move forward / back |
| Left, Right | turn (strafe while Alt is held) |
| A / `,`, D / `.` | strafe left / right |
| Shift | run |
| Space / E | use (open doors, call lifts, press the exit) |
| Ctrl | fire (hold to keep firing) |
| 1-6 | select weapon: 1 knife, 2 pistol, 3 double-barrel shotgun (4-6 not yet) |
| F5 | detail: high (320 columns), low (160), potato (80) |
| F12 | frame counter on/off |
| Esc | back to the title screen; on the title screen, quit |
| Alt+Enter / F11 | fullscreen (Windows, Linux, macOS) |

## How it fits together

```
src/
  main.c          fixed-timestep loop
  game.c          title, levels, intermission and win screens, input
  gfx.c           320x200 8-bit framebuffer + 256-color palette, 8x8 text
  font8x8.c       public-domain 8x8 font
  pak.c           reads resources from DATA.PAK
  image.c         loads converted images (*.img) from DATA.PAK
  fixed.h         16.16 fixed point (inline asm on DOS)
  tables.c        sine/tangent/arctangent tables, angles as 32-bit BAM
  level.c         loads maps (.map): vertices, sectors, lines, BSP nodes
  r_main.c        renderer: view setup, projection, light tables
  r_bsp.c           BSP walk front to back, solid-wall occlusion list
  r_segs.c          walls, drawn as textured columns
  r_plane.c         floors/ceilings (visplanes to spans) and sky
  r_things.c        sprites, sorted and clipped against walls
  r_draw.c          column/span inner loops per detail level
  r_data.c          textures, flats and sprites, loaded on demand
  p_mobj.c        things: spawning, sector links, level setup
  p_map.c           collision against lines and things
  p_user.c          player movement, view bob, step smoothing
  p_spec.c          doors, lifts, the use key
  p_weapon.c        weapons: switching, firing, ammo, pickups
  hud.c           status bar (ammo, health, face, weapon slots, score),
                  first-person weapon, messages
  platform.h      the host interface: input, timing, palette, present
  platform/
    plat_sdl3.c   Windows, Linux, macOS (SDL3)
    plat_dos.c    MS-DOS (DJGPP): VGA mode 13h, INT 9 keyboard, uclock timer
data/             game resources, packed into DATA.PAK at build time
tools/
  mkpak.py        the packer and converters
  mapbuild.py     level compiler: sector polygons to lines and BSP
  gen_placeholder_levels.py   generates placeholder levels 02-16
  gen_placeholder_art.py   generates the palette and placeholder art
```

The game draws into an indexed framebuffer exactly like mode 13h. On DOS
that is copied straight to video memory; with SDL3 it is converted through
the palette and shown at 4:3 with the largest integer scale that fits,
letterboxed. The 3D view is 320x168, above a 320x32 status bar.

The game logic runs at 35 tics per second. The renderer follows Doom's
design: the BSP gives front-to-back order, so each wall column is drawn
once; floors and ceilings are collected per column and drawn as horizontal
spans of constant depth; lighting uses 32 precomputed light tables
(`colormap.lmp`) indexed by sector light and distance. Low and potato detail
render half or a quarter of the columns and widen each pixel.

### Performance

Rendering time per frame on DOSBox-X's 486DX2-66 profile
(`scripts/dosbox-486.conf`) in the example level, plain C so far:

| Detail | ms per frame | frames per second |
|--------|--------------|-------------------|
| high   | 40-44        | ~23               |
| low    | 21-23        | ~45               |
| potato | 12-14        | ~75               |

The DOS build waits for vertical retrace before copying a frame, so the
displayed rate snaps to 70/n (35, 23.3, 17.5, ...).

## Resources: DATA.PAK

Everything the game loads comes from `DATA.PAK`, which must sit next to the
executable. The build packs every file under `data/` into it (rerunning
whenever a file there changes) and copies it into the output directory.

The format is a WAD-like archive. All integers are little-endian:

| Part      | Size         | Contents |
|-----------|--------------|----------|
| Header    | 16 bytes     | `char magic[4] = "FJPK"`, `u32 version = 1`, `u32 count`, `u32 dir_offset` |
| Directory | count × 64   | per entry: `u32 offset`, `u32 size`, `char name[56]` |
| Data      | rest of file | the files, uncompressed, one after another |

Entry names are paths relative to `data/`: lowercase, `/` separators, at
most 55 ASCII bytes, NUL-padded. The directory is sorted by name so the game
can binary-search it. At startup the game reads only the header and
directory; each resource is read from disk when the game asks for it.

```sh
python tools/mkpak.py build DATA.PAK data   # what the build runs
python tools/mkpak.py list DATA.PAK         # show the directory
```

Some source formats are converted while packing, so the game only ever reads
data it can use directly. The full formats are documented at the top of
`tools/mkpak.py` and `tools/mapbuild.py`.

| Source in `data/`    | Entry in DATA.PAK | Contents |
|----------------------|-------------------|----------|
| `gfx/*.png`          | `.img`            | full-screen image with a palette (title and win screens); an indexed PNG keeps its own palette |
| `textures/*.png`     | `.tex`            | wall texture, column-major; sizes must be powers of two |
| `flats/*.png`        | `.flt`            | 64x64 floor/ceiling texture |
| `sprites/*.png`      | `.spr`            | sprite as columns of opaque runs; pixels with alpha below 128 are skipped; origin bottom centre |
| `hud/*.png`          | `.pic`            | status bar graphics |
| `colormap.cmap`      | `colormap.lmp`    | 32 light tables computed from `palette.pal` |
| `maps/*.json`        | `.map`            | level, compiled to lines, sides, sectors and a BSP |

Source PNGs can be any kind: grayscale, RGB, RGBA or indexed, 1 to 16 bits
per channel, interlaced or not. Colors already in the game palette
(`data/palette.pal`, 16 ramps of 16 shades) are used as they are; any other
color is dithered to the game palette (Floyd-Steinberg). Art drawn with the
game palette therefore packs exactly, and any other art is converted
automatically. The one exception is an indexed PNG in `gfx/`, which keeps
its own palette. Only sprites can be transparent; other images are opaque,
with partly transparent pixels blended onto black.

`tools/gen_placeholder_art.py` regenerates `palette.pal` and all the
placeholder textures, flats, sprites and the status bar. Replace any of
those PNGs with real art; rerunning the script overwrites them.

### Levels

The game has `NUM_LEVELS` levels (16, set in `src/game.h`), played in order:
`data/maps/level01.json` to `level16.json`. Each level ends when the player
uses (Space/E) the `exit` thing, a terminal; then a summary screen names the
next level. After the last one comes the win screen. Health carries over
between levels. At startup every level is loaded once, so a missing or
broken map is reported straight away.

`level01` is hand-made. `level02`-`level16` are placeholders made by
`tools/gen_placeholder_levels.py`: grids of rooms (2x2 growing to 5x4)
joined by doors, corridors, stairs and lifts, with the exit in the room
farthest from the start. From level 3 a door on the way to the exit needs
the red keycard, and from level 7 a second one needs the yellow card; each
card lies where it can be reached before its door, usually in a side room.
Rerunning it overwrites them; replace them with real maps of the same names
whenever you like.

A level is a JSON file of sectors, each a polygon with floor/ceiling
heights, textures and light, plus things. The builder finds which edges are
shared (two-sided lines) and which are walls, splits T-junctions, picks
sensible upper/lower textures, and builds the BSP. A trimmed example:

```json
{
  "name": "Outpost Gate",
  "sky": "sky1",
  "defaults": {"floortex": "floor1", "ceiltex": "ceil2", "wall": "tech1", "light": 160},
  "sectors": [
    {"floor": 0, "ceil": 128, "light": 192,
     "poly": [[0, -256], [0, 224], [640, 224], [640, -256]]},
    {"type": "door", "floor": 0, "ceil": 128, "upper": "door1", "wall": "doortrak",
     "poly": [[256, 224], [256, 256], [384, 256], [384, 224]]}
  ],
  "things": [{"type": "player", "x": 320, "y": -128, "angle": 90},
             {"type": "exit", "x": 320, "y": 160}]
}
```

`name` (up to 31 characters) is shown when the level starts and on the
summary screen. Sector `type` can be `door` (opens on use, closes after a
few seconds) or `lift` (lowers to its lowest neighbour, waits, comes back).
A door with `"lock": "red"` or `"lock": "yellow"` opens only for a player
holding that keycard (otherwise it says which card is needed); it gets
red/yellow banded door and track textures unless the sector names its own.
Thing types: `player` (exactly one), `exit`, `lamp`, `column`, `barrel`,
and pickups: `medkit` (+25 health), `clip` (10 bullets), `shells` (4
shells), `shotgun` (the weapon plus 8 shells, or just the shells if already
owned), `redcard`, `yellowcard`. See `data/maps/level01.json` and the
docstring of `tools/mapbuild.py` for all options.

### Player and weapons

A new game starts with the knife and the pistol and 50 bullets. The
shotgun is found in the levels. Health, weapons, ammo (max 200 bullets, 50
shells) and score carry over from level to level. Switching weapons lowers
the current one out of view and raises the new one; firing with no ammo
switches to the best weapon that has some. Weapons, ammo and frame timings
are defined in `src/p_weapon.c`; slots 4-6 are reserved for later weapons.
Pickups add to the score. Keycards only count for the level they are found
in: a new level starts without any.

The status bar shows ammo for the weapon in hand, health, the player's face
(five stages of injury, glancing around, grinning after a new weapon,
gritting teeth while firing for long), the six weapon slots (owned, missing,
selected), the score (up to six digits) and the keycards held.

## Requirements

- CMake 3.25+ and Ninja
- Python 3.8+ (builds DATA.PAK)
- Windows, Linux, macOS: a C99 compiler. SDL3 (3.4.20) is downloaded and
  built automatically on first configure.
- DOS: the DJGPP cross-compiler (`i586-pc-msdosdjgpp-gcc`), found through
  `DJGPP_PREFIX`, the `PATH`, or `C:\djgpp`, `/usr/local/djgpp`, `/opt/djgpp`.
  Prebuilt toolchains: <https://github.com/andrewwutw/build-djgpp/releases>.
  `CWSDPMI.EXE` (the DPMI host) is downloaded and copied next to the
  executable by the build.

### Windows with MSYS2

From the *MSYS2 UCRT64* shell:

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

or add `C:\msys64\ucrt64\bin` to the `PATH` of your usual shell. For DOS,
unpack `djgpp-mingw-gcc1220-standalone.zip` to `C:\djgpp`.

### Linux

SDL3 needs the usual X11/Wayland/audio development packages; see
`.github/workflows/ci.yml` for the full Ubuntu list.

## Building

| Platform | Configure              | Build                                  | Output                              |
|----------|------------------------|----------------------------------------|-------------------------------------|
| Windows  | `cmake --preset windows` | `cmake --build --preset windows-release` | `build/windows/Release/fjones.exe` |
| Linux    | `cmake --preset linux`   | `cmake --build --preset linux-release`   | `build/linux/Release/fjones`       |
| macOS    | `cmake --preset macos`   | `cmake --build --preset macos-release`   | `build/macos/Release/fjones`       |
| DOS      | `cmake --preset dos`     | `cmake --build --preset dos-release`     | `build/dos/Release/FJONES.exe` + `CWSDPMI.EXE` |

`DATA.PAK` is placed next to each executable. Use the `-debug` build presets
for debug builds.

## Packaging

The package scripts do a Release build and create distributable archives in
`dist/`:

```bat
scripts\package.cmd [dos|windows|all]
```

```sh
scripts/package.sh [dos|windows|linux|macos|all]
```

Both call `cmake -P scripts/package.cmake`. With no target (or `all`) they
package the platform you are on, plus DOS if DJGPP is installed. Linux and
macOS packages have to be built on those systems.

| Target  | Archive                         | Contents |
|---------|---------------------------------|----------|
| DOS     | `fjones-<ver>-dos.zip`          | `FJONES\` with `FJONES.EXE`, `CWSDPMI.EXE`, `DATA.PAK`, `README.TXT`, `LICENSE.TXT` |
| Windows | `fjones-<ver>-windows.zip`      | `fjones.exe`, `DATA.PAK`, `README.txt`, `LICENSE.txt` |
| Linux   | `fjones-<ver>-linux.tar.gz`     | `fjones`, `DATA.PAK`, `README`, `LICENSE` |
| macOS   | `fjones-<ver>-macos.tar.gz`     | `fjones`, `DATA.PAK`, `README`, `LICENSE` |

`<ver>` is `$FJ_VERSION` if set, otherwise `git describe --tags`.

### Releases

CI (`.github/workflows/ci.yml`) runs only when a tag is pushed. It packages
all four platforms and publishes them as a GitHub Release named after the
tag:

```sh
git tag v0.1.0
git push origin v0.1.0
```

## Running the DOS build

The run scripts build the DOS target and launch it in
[DOSBox-X](https://dosbox-x.com/):

```bat
scripts\run-dos.cmd            :: debug, keep (stay at DOS prompt), nobuild, conf FILE
```

```sh
scripts/run-dos.sh             # --debug, --keep, --no-build, --conf FILE
```

By default they use `scripts/dosbox-486.conf`, which approximates a 1993-94
VLB machine: a 486DX2-66 (fixed 26800 cycles, normal core) with FPU, 8 MB
RAM and no PCI bus, plus an S3 86C928 VLB card with 1 MB and video memory
slowed to roughly VLB speed (`vmemdelay`). It replaces your personal
`dosbox-x.conf` for the run, so settings kept there (language, window
size, ...) are not applied.

DOSBox-X is looked up through the `DOSBOX_X` environment variable, then the
`PATH`, then `C:\DOSBox-X\dosbox-x.exe`.

On real hardware or another emulator, copy `FJONES.EXE`, `CWSDPMI.EXE` and
`DATA.PAK` to the same directory and run `FJONES`. It needs VGA and a 486 or later (the
compiler targets i586 by default).

## Third-party

- [SDL3](https://libsdl.org/) — zlib license.
- [font8x8](https://github.com/dhepper/font8x8) by Daniel Hepper — public domain.
- The renderer follows the design of id Software's Doom engine (GPL) and
  borrows ideas from [FastDoom](https://github.com/viti95/FastDoom); the code
  and all art and levels here are original.
- [CWSDPMI](http://sandmann.dotster.com/cwsdpmi/) by Charles W. Sandmann —
  free to redistribute unmodified with programs.
