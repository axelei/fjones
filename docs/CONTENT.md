# Resources: DATA.PAK and the game's content

(Part of the technical documentation of Frankie Jones 3D: [README](../README.md) has the player's side.)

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
| `gfx/*.png`          | `.img`            | image with a palette (title, logo and win screens); an indexed PNG keeps its own palette |
| `textures/*.png`     | `.tex`            | wall texture, column-major; sizes must be powers of two |
| `flats/*.png`        | `.flt`            | 64x64 floor/ceiling texture |
| `sprites/*.png`      | `.spr`            | sprite as columns of opaque runs; pixels with alpha below 128 are skipped; origin bottom centre |
| `hud/*.png`          | `.pic`            | status bar graphics |
| `colormap.cmap`      | `colormap.lmp`    | 32 light tables computed from `palette.pal` |
| `trans/*.trans` | `trans/*.lmp` | a 256-byte colour swap computed from `palette.pal` |
| `maps/*.json`        | `.map`            | level, compiled to lines, sides, sectors and a BSP |
| `sounds/*.wav`       | `.snd`            | sound effect: 22 kHz, 8-bit mono |
| `fonts/<name>/`      | `fonts/<name>.fnt` | a font: `font.json` plus one `uXXXX.png` per character |
| `lang/<code>.ini`    | `lang/<code>.ini` | the texts of one language, checked against `en.ini` |
| `lang/<code>/<path>` | `lang/<code>/<entry>` | `<path>` in that language, converted like the original |

**File names are 8.3** (8 characters and an extension of 3), which plain DOS
needs for [mods](MODS.md). The art and sound scripts think in longer names and
shorten them with `tools/shortnames.py`; the sources under `art/` keep theirs.

Source PNGs can be any kind: grayscale, RGB, RGBA or indexed, 1 to 16 bits
per channel, interlaced or not. Colors already in the game palette
(`data/palette.pal`, 16 ramps of 16 shades) are used as they are; any other
color is dithered to the game palette (Floyd-Steinberg at half strength,
matching colors as the eye does, so that there is little grain). Art drawn with
the game palette therefore packs exactly, and any other art is converted
automatically. The one exception is an indexed PNG in `gfx/`, which keeps
its own palette. Only sprites can be transparent; other images are opaque,
with partly transparent pixels blended onto black.

`tools/gen_placeholder_art.py` regenerates `palette.pal` and all the
placeholder textures, flats, sprites and the status bar. Replace any of
those PNGs with real art: the script only writes indexed PNGs, and leaves
any existing PNG that is not indexed (truecolor, as most tools save) alone,
so rerunning it keeps real art. `--force` puts the placeholders back.
`gen_placeholder_art.py --text-images` redraws only the images with words in
them (status bar labels, exit sign) in every language, leaving
the rest alone.

### Generated art

Much of the art is generated with PixelLab, in a 90s action / rock'n'roll
style. Single pictures (textures, flats, pickups) go straight into `data/`.
Art that needs arranging has its sources in `art/`, and
`python tools/build_art.py` builds it into `data/`:

- `art/icon/icon.png`, `icon_256.png`, `icon_512.png`: the hero's face at
  128x128, 256x256 and 512x512 for the program icon.
  `python tools/build_icon.py` turns them into `res/fjones.ico`,
  `res/fjones.icns` and the icons of Android and every console, using the
  status bar face (`art/faces/base.png`, without its background) for 16 to
  32 pixels, where it reads better.
- `art/faces/`: the hero's 32x32 portrait (`base.png`), grin, rage, four
  injured versions and dead, made by editing the portrait so he stays the
  same. The script builds the 26 status bar frames: looking left and right
  by moving pupils and head, and grin and rage at each pain level by laying
  that level's injuries over them.
- `art/weapons/`: first-person knife, pistol, shotgun, submachine gun,
  grenade launcher and plasma blaster (plus the shotgun and the launcher
  broken open and being loaded). The submachine gun's pickup is
  `art/props/p_smg.png`, the plasma blaster's `p_plasgun.png` and the plasma
  pack `p_plasma.png`; the plasma bolt is `art/effects/plas1-2.png` and its
  blast `pboom1-4.png`. The launcher's pickup is `art/props/p_glaunch.png`, the grenade crate
  `p_grenades.png`, the roast turkey `turkey.png` and the can of beer `beer.png` (health), the berserker orb `p_berserk.png` and the life force `p_lifeforce.png` and the boots `p_boots.png` (the orbs float: `HOVER` in `build_art.py` adds air under it), the treasures `bills.png`, `coins.png`, `moneybag.png` and `goldbar.png`, and the grenade in flight `art/effects/grenade.png`,
  which the script turns a quarter at a time into `gren1-4`; the status
  bar's weapon icons (`data/hud/arms.png`) are shrunk from `art/ui/arms/`. The script makes the swing and recoil
  frames by moving them, draws the muzzle flashes, and extends arms that
  the picture cuts off at a side, so they reach the edge of the screen.
- `art/effects/`: bullet puff and knife spark, three frames each, halved
  to 16x16; the script fades the third frame out for a fourth. Blood (four
  frames) is halved too. The barrel explosion (`boom1-5`) is kept at 64x64.
  The beast's acid glob is `acid1-2.png` (each also mirrored: four frames of
  wobbling, 12 high) and its splash `asplash1-4.png`.
- `art/monsters/<name>/<animation>/<direction>/frame_NNN.png`: monster
  animations as PixelLab exports a character (`idle`, `walk`, `attack` in
  eight directions, and the beast's `spit`; `death` facing south only).
  The beast is drawn 15% larger than the others, a head taller than a man. The script cuts every frame
  to one box centred on the feet, so the monster doesn't jump about as it
  turns, and drops each death frame to the floor. The sprites are
  `<prefix><a><frame><rotation>`, `<a>` the animation's letter (`w` walk, `a`
  attack, `i` idle, `s` spit; `gobw14` is `gob_walk1_4`), rotation 0 facing
  the viewer, 1 its front turned to the viewer's left, round to 7, and
  `<prefix>d<frame>` for the deaths; prefixes are in `MONSTERS` in the script.
- `art/title/`: the title picture (`title.png`, 320x200 with no text: the
  hero grinning as he shotguns zombies) and the game's name (`logo.png`,
  "Frankie Jones 3D" over an explosion, transparent). They become `gfx/title.png` and `gfx/logo.png` with one
  256-color palette made for them, color 0 black and transparent in the
  logo; the game draws the logo over the picture. A language can have its
  own name: `art/title/lang/<code>/logo.png` becomes
  `lang/<code>/gfx/logo.png`, in the same palette.
  `art/title/unused/` keeps earlier versions (a close-up of the scene, the
  old FJONES logo, another take on the new one).
- `art/menu/skull.png`: the menu cursor, a skull in sunglasses (PixelLab).
  It keeps its own colors; the game matches them to the palette showing.
- `art/ui/disk.png`: a red 3.5" diskette (PixelLab), shown in the bottom
  left corner while the game loads: at startup (the screen comes up first,
  before the sprites and the level names load behind it) and on entering a
  level, new or loaded (the screen is black then: scenes change behind a star-shaped curtain that closes and opens again). It
  is cropped to its 26 pixels and kept with its own colors like the menu
  cursor, scaled with the HUD on larger screens.
- `art/skies/`: the four skies (day, afternoon, sunset, night), sky and
  clouds only, drawn 320 wide. The script makes 256x128 textures that wrap
  without a visible seam: the 64 extra columns overlap the first ones, and
  each row switches from one to the other where they look most alike,
  along a line that winds between the clouds ("image quilting").
- `art/props/`: lamp, column and barrel, cropped (the barrel scaled to
  barrel height). `art/props/unused/` has props with no thing type yet
  (amplifier stack, jukebox, arcade cabinet).
- `art/switches/`: a lever switch and a push button, each off and on
  (`lever.png`, `lever_on.png`, `button.png`, `button_on.png`). The script
  makes them the decals `dclever`, `dcbuttn` and their on versions, `dclever2` and `dcbuttn2`
  (off and on cropped alike, so they line up), and also sets them into
  five walls (`tech1`, `metal1`, `stone1`, `brick1`, `concret1`) as the
  textures `sw1<wall>` and `bt1<wall>` with their on versions, `sw2` and `bt2` (`sw1tech`,
  `sw2tech`, `bt1conc`, ...), the panel's centre 48 units above the floor,
  with a soft shadow.
- `art/decals/`: wall decals (PixelLab), cropped into
  `data/sprites/dc<name>.png`.
- `art/player/`: the player as seen by the others in a network game (PixelLab): Frankie in his red Hawaiian shirt and jeans, `<animation>/<direction>/frame_NNN.png` as PixelLab exports a character (92x92; idle, walk and attack in south, south-east, east, north-east and north, death in south) and `rotations/`. `python tools/build_player_art.py` makes `pl_*` sprites of them: it picks the frames, mirrors the east side for the west, cuts one box about the feet, fits the colours to the game palette and drops the death frames to the floor. Only the shirt's reds change with the 16 player colours (a 256-byte remap table each, no extra sprites; `data/translations/players.shirts`, chosen by `tools/pick_player_colors.py --min-val 0.7`); `build_player_art.py --swatch out.png` draws all 16. The dead player's backpack is `tools/gen_player_art.py`.

Wall textures, flats: `brick1`, `door1`, `lift1`, `metal1`, `stone1`,
`tech1`, `wood1` and the newer `concret1` (cracked bunker concrete),
`bathtile` (grimy white tiles), `pipes1` (rusty pipes and valves),
`computr1` (mainframe panels and tape reels), `marble1` (green marble),
`cave1` (dark rock), `neon1` (black tiles with a blue neon strip),
`crates1` (stacked crates), `sandstn1` (sandstone blocks) and `leather1`
(padded leather) are walls; the floors and ceilings are `floor1`, `floor2`,
`ceil1`, `ceil2`, `dirt1`, `grass1`, `slime1`, `liftflr`, the hazard `lava1`, `sludge1`, `hotrock1` and the newer
`concflr` (concrete with yellow lines), `grate1` (steel grate), `lino1`
(green and cream linoleum), `cobble1` (wet cobblestones), `lightpnl`
(fluorescent light panels) and `rustceil` (rusty riveted plates). The
PixelLab ones are 64x64 tiles; walls repeat theirs twice to 64x128.

### Texts and languages

Every text the player sees lives in `data/lang/<code>.ini`: `en.ini`
(English, the reference), `es.ini`, `pt.ini`, `fr.ini`, `de.ini`, `it.ini`, `nl.ini`, `pl.ini` and `ca.ini`. Lines are `key = value`,
UTF-8, `#` for comments, `\n` for a line break:

```ini
door.need_red = NECESITAS UNA TARJETA ROJA
intermission.stats = SALUD %d%%   PUNTOS %ld
level.01.name = Puerta del Puesto
```

- Values may use any Latin-1 character and the Polish letters (what the fonts have).
- printf placeholders (`%d`, `%02d`, `%ld`, `%s`) must stay, in the same
  order as in `en.ini`; the packer and the game both check.
- A key missing from a language falls back to English (the packer lists
  them); an unknown key is an error, which catches typos.
- `level.NN.name` names the levels; without it the name in the map is used.
- The keys the code uses are listed in `src/lang.h` (`TEXT_LIST`).

**Translated resources.** Any file in DATA.PAK can have a per-language
version: put it under `data/lang/<code>/` with the same path. While Spanish
is active, `data/lang/es/hud/stbar.png` replaces `data/hud/stbar.png`, and
so on for images, sprites, textures, anything. Spanish has its own status
bar labels and exit sign this way (and its own ending text, `text/ending.txt`). The packer rejects a
translation whose original does not exist.

**Longer texts.** `data/text/help.txt` and `data/text/story.txt` are the
Help and Story pages: plain UTF-8, wrapped to the screen, a blank line
between paragraphs. Translate them as `data/lang/<code>/text/...`.

**Adding a language:** copy `en.ini` to `<code>.ini` (ISO 639 code, e.g.
`fr.ini`) and translate it (`language.name` is what the options show for
it; every `lang/<code>.ini` in DATA.PAK is offered there), add translated images under `data/lang/<code>/`
(for the placeholders, add the language to `IMAGE_TEXTS` in
`tools/gen_placeholder_art.py` and run it with `--text-images`), and
rebuild. On DOS, detection by country code knows the countries of the six
languages above; extend `plat_language()` in `src/platform/plat_dos.c` for
others (`-lang` and `SET LANG=` work regardless). The cover page of the web build
has its own texts in `web/shell.html` (`TEXT` and `NOTE`): add the language there
too.

**Which voices go into DATA.PAK.** The texts and pictures of every language are always
in the pack (they are small), but the spoken lines of Frankie, `lang/<code>/sounds/`, are the
bulk of a language (about 0.8 MB each, packed at 11 kHz), so they can be left out. By
default every platform's pack has every language's voices. A language whose voices are
not in the pack is still offered, and Frankie speaks English in it (the sound falls back
like any other translated file). For a smaller download or disk image, pass the list of
the languages to keep (English's are always in):

```sh
python tools/mkpak.py build DATA.PAK data --voices es,fr     # these
python tools/mkpak.py build DATA.PAK data --voices all       # all of them
cmake -S . -B build/web -DFJ_VOICES=es,fr ...                # a CMake build of any platform
FJ_VOICES=es,fr cmake -P scripts/package.cmake web android   # the package script
```

`FJ_VOICES` (an environment variable, or the CMake variable of that name) is read by the
build and by `scripts/package.cmake`, which otherwise makes one pack for every platform
(`build/pak/DATA-all.PAK`). The CI makes it once (`data-pak`) and each job downloads it;
edit the `pak` job in `.github/workflows/ci.yml` to change the list.

### Fonts

Text uses two bitmap fonts, both based on Freedoom's (BSD license; see
`CREDITS.txt`):

- **small** (`data/fonts/small/`): 7-pixel capitals, red by default.
  Messages, stats and prompts. It has no lowercase; lowercase prints as
  capitals.
- **medium** (`data/fonts/medium/`): "Denex", 15 pixels, chrome by default,
  lowercase as small capitals. Headings and the status bar numbers.

Each character is its own PNG, named by its code in hex (`u0041.png` is
`A`, `u00f1.png` is `ñ`), all as tall as the font's cell: `ascent` rows for
accents, the `cap` rows of the capitals, `descent` rows for cedillas (see
`font.json`, which also sets the letter spacing, the space width and the
default tint). To change a character, edit or replace its PNG and rebuild.
Draw in grays: only brightness is kept (16 shades), and the game colors
text with a tint (chrome, red, gold, green, blue, gray) mapped onto the
palette in use, so any text can take any tint, even on the title and win
screens with their own palettes.

Text in the code and in level names is UTF-8 and covers Latin-1 (ASCII plus
accented letters, `¡ ¿ « » ß Æ Ø ©` and the like) and the sixteen Polish letters
(`Ą Ć Ę Ł Ń Ś Ź Ż` and their lowercase), which sit in the spare slots 0x80-0x8F of
each font (`EXTRA_LETTERS` in `tools/mkpak.py`, the same table in `src/font.c`);
anything else prints as `?`. The 8x8 font is kept only for debug output (the frame counter).

`tools/import_freedoom_fonts.py` fetched the originals from a pinned
Freedoom commit, and `tools/gen_font_latin1.py` made the Latin-1
characters (accents placed on the base letters; symbols drawn as masks and
shaded in each font's style). Both keep existing glyphs unless run with
`--force`, so hand edits are safe.

### Levels

The game has 32 levels (`NUM_LEVELS` in `src/game.h`), played in order:
`data/maps/level01.json` to `level32.json`. Each level ends when the player
uses (Space/E) the `exit` thing, a terminal; then a summary screen shows
health, score, the share of the level's enemies killed and of its treasure
found (100% when the level has none), and names the next level. After the last one comes the ending: a picture (`art/ending/ending.png`,
from PixelLab, made into `gfx/win.png` by `build_art.py`) of Frankie shaking
hands with the President, a caricature of a certain real politician, under
which the ending text (`text/ending.txt`, one file a language) scrolls up,
7 pixels a second, with the number of levels and the final score at the
end; Enter skips it. Health carries over
between levels. At startup only each level's name is read (from the
map's header); `-checkmaps` loads every level to report a missing or broken
map.

The tools write these files with `tools/mapfmt.py`, one point or thing to a line,
so that a change shows as such in a diff; `python tools/mapfmt.py FILES` puts a
hand-edited file in the same shape.

A deathmatch arena may carry the ways its bots go by, in an optional `bots`
section: `points` (`[x, y]`) and one-way `links` (`[from, to]`, or with
`"lift"`, `"door"` or `"tele"` after them). `python tools/botroutes.py FILES`
writes it from the level's geometry; it can also be edited by hand. Without it
the bots only wander and fight what they see.

They climb in size from level 1 to level 31, and level 32 is the finale: it
has the only boss, the demon, and killing it ends the game. They come in eight
themed wings of four (a strip
mall, an arcade, a shopping mall, a TV studio, a dot-com office, a rave
warehouse, a drive-in and waterpark, the Core bunker).

The *geometry* of levels 1-31 (rooms, outdoor areas,
caves, stairs, lifts, doors, switches, teleporters, scrolling walls) comes from the
maps of community WADs from the idgames archive whose authors allow reuse (CC BY, CC BY-SA or
"authors may use as a base"; the source map, authors and license of each level are in
`CREDITS.txt`; the maps stay under those terms, not the GPL), converted by `tools/levelgen/from_wad.py` (`python tools/levelgen/from_wad.py a.wad b.wad
--auto 31`: it takes the maps of the given WADs, leaves out boss maps, maps with more
than 1300 sectors and maps that cannot be finished, orders the rest by size and turns them into
levels 1..31; any Doom-format WAD works, whose author's license allows it). `tools/wad2json.py` does
the conversion proper (textures and flats become the wing's, Doom decoration becomes
our props; every line that moves something keeps what it does, how fast and which key it
needs, Boom's generalized types included; monster teleporters and the sectors that carry
sound into the rooms where monsters wait for them come across too); `levelgen/fit_switches.py` sees that every switch shows,
raising a ledge too low for its picture or moving the switch to a wall; `levelgen/populate.py` then adds keys (where the map had them, if the player can get there, else as near
as they can), the exit (where the map's own is, if the player
can be got there), monsters, ammo,
health and treasure for that level number, and `levelgen/reach.py` plays the level out
(keys, switches, teleporters, steps) to repair what cannot be finished (pits the player
could not climb out of are raised into stairs, switches out of reach get a new one,
`check.playability_check` verifies the result, including that no door can close for good behind the player
with nothing on their side to open it again: `python tools/levelgen/test_lockin.py` tests that check). Level 32 (the boss arena) is still made by
the generator below.

Three more passes keep converted levels fair. `levelgen/telecheck.py` takes out any
teleporter that would not land the player inside the map, with room to stand and a way on
to the exit. `levelgen/fit.py` moves monsters that don't fit where the original had them,
and any that could see the player's start to the nearest spot out of sight. It also adds
any weapon met by that level which the map would otherwise lack.
`levelgen/squads.py` turns about 30% of each group of zombies (any within 512 map units of
each other, chained; never more than half of a group, and lone zombies are left) into
cops, who shoot: a zombie out of reach is no danger, a cop is. They have the same
health, size and speed, so the ammo and health balance does not move, and each drops
a clip. Level 1 is left alone: cops come in from level 2. `populate.py` and `generate.py`
call it for new levels; it can also be run on the files in `data/maps`, **once**
(`python tools/levelgen/squads.py`, `-n` to only report): a second run swaps some more.

Last, `levelgen/decorate.py` gives each level its looks, by its wing's theme: up to 90
wall decals, a mix of scenery objects instead of the same few, and more of them against
the walls of levels that have little (never leaving less room than the player needs to
pass). Both generators run it. It can also be run on maps already made
(`python tools/levelgen/decorate.py`, `--out DIR` to try it on copies); a map it has
done is left alone.

Level 32 came from the generator (`python tools/levelgen/generate.py 32`), but
`data/maps/level32.json` has been changed since (its arena is four times as high, for one) and
**no longer matches what the generator writes: don't regenerate over it**.
The generator can make any level from its number (`--preview` draws the plan too), but
**without a number it writes all 32, replacing the converted ones** (`-o DIR` writes
elsewhere). Each comes from its number alone (a fixed seed), so a rerun of the same
code gives the same map; edit the
curve in `tools/levelgen/themes.py` (size, monsters, secrets, gates, the look of
each wing) and the rules in `build.py`. How a level is made: the map is cut
by BSP into cells, each holding a room (rectangle, L, cross, octagon, or a
Perlin-noise cave from level 8), joined by routed corridors into a spanning
tree plus loops; then pillars, raised platforms, cave terraces and
lava pools (from level 10, with boots lying upstream), floors of
different heights (stairs or lifts between them), plain doors, keycard doors
(red from 3, yellow from 7) and switch-opened doors (from 10) on bridges of the
path to the exit, with every key or switch on the near side (the generator floods
the map to check), crusher corridors (from 14), 3 secrets growing to 12 (hidden
and breakable doors to closets holding treasure and power-ups; converted levels can also have
illusory walls: edge attribute `illusory`, a wall that looks, shoots and maps as solid but can be
walked through), monsters by
tier, and pickups. In every level with secrets, converted or generated, the
gold and money bags are in the secret sectors, and only a little loose change
lies in the open. A level grows from about 3000x3000 units at level 1 to
9000x9000 at 31; level 32 puts the demon in the biggest far room, with its ammo
around it, and no exit: killing it ends the game. `tools/levelgen/check.py`
verifies, for each level, that the ammo lying in the open (secrets and drops
not counted) is worth more than the health of all its monsters, at pessimistic
yields (bullet 6, shell 20, plasma 9, grenade 60 damage), that every thing is inside a
room, and that no key or switch lies behind its own gate. `tools/levelpreview.py`
draws any level to a PNG for review.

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

Switches and buttons move sectors from afar. A sector with `"tag": N` is
moved by every edge with `"switch": N` or `"button": N` (an edge
attribute, on a solid wall or on a ledge, a window or a door's face). A switch works once and stays on (pressed while its floor or ceiling is still moving, it does nothing and is not used up); a button
springs back after a second and works again. Using one shows it switched
on and moves each sector of its tag: a door
opens (for good from a switch; from a button it closes again after a while,
lock or not), a lift lowers and comes back, and two more sector types move
only this way: `"type": "floor"` moves its floor to `"to"` and back the next
time, `"type": "ceiling"` its ceiling. A door or lift with `"remote": true`
can't be opened by using it, only from a switch or button.

A switch, button or trigger can also say what it does (map format version 9):
`"action": "floor_lowest"`, `"door_open_fast"`, `"light_off"` and so on, applied to
every sector of its tag whatever its type, so one sector can be moved in different
ways by different switches. `"lock": "red"` makes a switch need that card. The full
list is in `tools/mapbuild.py`. `"monsterteleport": TAG` is a teleporter only
monsters use; a sector with `"closet": true` holds monsters waiting for one, and
sectors with the same `"sound": N` hear each other's noise without touching.

Things caught between moving planes get hurt, the player, the monsters and
the barrels alike (anything shootable): a door closing on someone pinches
them for 5 and opens again; a floor or ceiling of the moving types that
can't go on because something is in the way waits for it to move, unless it is a
crushing one (or has no `"action"`): that presses on and crushes it,
10 every 8 tics (about 3 seconds for the player), so it gets through
once the thing is dead. Lifts just
open again, as in Doom, without hurting.

A floor or ceiling can also move by itself: `"cycle": true` on a
`"type": "floor"` or `"ceiling"` sector (with `"to"`, the other height)
makes it go back and forth for ever, resting 2 seconds at each end, the
first one at the start of the level a little out of step with the next. It
comes down (a ceiling) or up (a floor) at 3 units a tic, the squeezing way, and
goes back at 1; with the crushing above, that is a crusher, or a platform
that carries you (and crushes you against the ceiling). Switches and
buttons of its tag leave it alone. Saved games keep where it was. A barrel that is crushed goes off.
A sample:

```json
{"type": "door", "remote": true, "tag": 1, "floor": 0, "ceil": 128, "poly": [...]},
{"type": "floor", "tag": 2, "floor": 0, "to": 64, "ceil": 128, "poly": [...]},
{"poly": [[0, 512], [128, 512, {"switch": 1}], [192, 512],
          [320, 512, {"button": 2, "tex": "btconc"}], [384, 512], ...]}
```

Triggers move sectors without being used, as in Doom. An edge attribute `"walk": TAG`
fires the first time the player crosses the line, `"rewalk": TAG` every time, and
`"shoot": TAG` the first time the player shoots it. A floor or ceiling a trigger moves
goes to `"to"` and stays there. A sector with `"cycle": true` and `"remote": true` is a
crusher that waits until a switch or trigger sets it off. `tools/wad2json.py` converts
Doom's line types for doors, lifts, moving floors and ceilings, stair builders, crushers,
platforms, lights and teleporters, and Boom's generalized types and conveyors.

Grates, fences and death events (map format version 8). `"mid": "midbars"` on a shared
edge hangs a see-through picture across the opening (`midbars`, `midchain`,
`midgrate`, `midrail`, `midvine`, in `data/sprites/`). `"block": true` stops the
player and the monsters there, `"blockmonsters": true` only the monsters. The map's
`"lines"` lists such lines and triggers that lie inside a room. A monster with
`"tag": N` is part of a group: when the last of them dies, the sectors with that tag
move. Each teleporter gets a floating light by itself.

A Doom map's fence is a middle texture on a line, and the line stops no one unless its
author ticked "impassable", which many did not. So the converter decides by the texture's
name (`fence_kind` in `tools/wad2json.py`): bars, grates, chain-link, windows and rails
always block; vines and hanging cables are left to walk through; anything else (posters,
lasers, waterfalls) gets no fence picture, but a line the map marks impassable is a fence
whatever its texture. `tools/levelgen/fences.py` did the same once to the levels already
made (19 of them): it finds each open fence's original texture in the source WAD, makes it
solid or takes its picture off, and plays the level out again, taking the picture off
instead where a solid fence would cut something off. A fence hung from a ceiling taller
than its 128-unit picture repeats down to the floor.

A converted map keeps its author's monsters (as ours, at most 40 + 3 per level number),
keys, barrels and pickups. `tools/levelgen/from_wad.py --own-textures` also uses the
WAD's own wall and floor pictures (`tools/wadtex.py`); use it only where the WAD's
license covers them, since many WADs carry art borrowed from other games.

Scrolling and teleporters (map format version 7). An edge attribute
`"scroll": [x, y]` makes that wall's texture slide, in eighths of a unit a tic:
positive x moves it to the left as seen from the room (as Doom's scrolling
walls do), positive y moves it up. A sector's `"scroll": [x, y]` slides its
floor and carries whatever stands on it (the player, monsters, barrels: a
conveyor); east is +x and north +y, 8 is one unit a tic. `"teleport": TAG` on an edge
(solid or two-sided) sends whoever walks across it from that side (the sector whose
edge names it, so stepping back off a pad does nothing), the player or a monster, to the
`teleportdest` thing (not drawn; its angle is the way you face) standing in the sector
whose `"tag"` is TAG, with a flash at both ends.

A sector can be a hazard: `"damage": 5` hurts whoever stands on its floor
(in the air above it is safe), 5 health a second, in a hit a second, at
any rate up to 255; the damage is halved for the berserker and still
counts as the player's own wounds (it can kill). A hazard also glows: its sector and the next ones are lit like a fire's
(2 light steps for a slow burn, up to 4 for 10 a second or more). Level rule: every floor
that hurts is `lava1` (molten lava), and `lava1` is nowhere else, neither on a harmless
floor nor on a ceiling (`python tools/levelgen/lava.py` sees to it, and `check.py` reports
what breaks it). `sludge1` (green
sludge) and `hotrock1` (cracked, glowing rock) are harmless, only there for looks. Asbestos boots (`boots`, 60 seconds from the first hurting floor stood on, or
to the end of the level, kept in saves) turn the damage away, and show an
icon at the top right of the view, blinking for the last 5 seconds. The
hazard hurts the monsters too, each a hit a second on its own beat (they don't avoid it, and a kill counts as yours): only the gazer, which hovers, is safe. The boots are the player's only. Converted maps keep their pickups where the original WAD had them (health bonus and armour shard: beer; stimpack and medikit: turkey; armour: armour, at most two green and one blue a level), thinned: health is scarce (at most one turkey per 220 points of monster health, 24 a level, and 20 beers). Level rule: boots are only placed near a hazard, within 512 units of a damaging floor (the generators follow it and `check.py` reports any that don't).

Armour works as in Doom, without the shards: it wears out as it takes its share of the damage, you only pick one up if it has more points than you have left, and what is left goes with you to the next level. How much is left is not shown: its icon stays at the top right of the view while there is any, and blinks below 25 points. Level 32 has a heavy armour in the room before the boss, and every weapon, with ammo, waiting at its start. Every other level also holds each weapon met so far, so one you missed turns up again. For three seconds after a level starts (or restarts after dying) nothing can hurt you, shown by a shield icon that blinks in the last second.

Any sector can have a pulsing light: `"pulse": 40` makes its light swing 40
levels up and down (light levels run 0-255; 16 is one step of the shading),
a cycle every 2 seconds, each sector out of step with the others. The
lamps, fire barrels and candles that light up their room also come in
throbbing versions, `lamppulse`, `firebarrelpulse` and `candlespulse` (same
sprites), and the berserker and the life force pulse as they are.

A switch or button is normally a decal on whatever wall it is on (below):
`lever` for a switch and `button` for a button, or another one named by
`"decal"`, in the middle of the edge at chest height unless `"x"` and `"z"`
say otherwise, showing its on picture (the name and `2`) while it is on. Or the wall
texture itself can be the switch: when `"tex"` names a texture with an
on version (`sw1conc` and `sw2conc`, `bt1conc`...), that one is shown
while it is on, and the wall is pegged to the floor so the panel stays at
chest height. Floors and ceilings move one unit a tic, waiting while
something is in the way. Saved games keep each switch and button as it was.

A picture on a wall below or above an opening goes with that wall when it moves.
Decals are pictures over a wall: cracks, stains, signs, the switches. The
cracks mean a wall that a blast can bring down, so they are used for nothing
else. An
edge's `"decals"` lists them (or gives one):

```json
[512, 0, {"decals": [{"pic": "blood1", "x": 60}, {"pic": "vent1", "x": 420, "z": 100}]}]
```

`pic` is `data/sprites/dc<pic>.png`; `x` is where its centre is along the
edge, from the edge's left end as seen facing the wall (default: the
middle), and `z` the height of its centre above that side's floor (default
48), so it rides a moving floor. They are drawn as part of the wall, lit
like it, and cut off where the wall ends: on a two-sided line they show on
the step or the wall above the opening, never in the opening. A decal past
the end of its edge is an error. The decals: `crack1`, `crack2`, `smash1`
(a smashed hole), `stain1`, `stain2` (water running down), `oil1`,
`blood1`, `blood2`, `bullets1`, `scorch1`, `rust1` (rust running down),
`graffiti1`, `graffiti2`, `skull1` (a graffiti skull), `poster1`,
`vent1`, `hazard1` (warning sign), `exitsign1`, `arrow1` (a laughing green skull; it was a painted arrow, which looked like directions),
`fusebox1`, and the switches `lever` and `button` with their `_on`
versions. They cost nothing on walls without any; a wall with decals
draws each of its columns once more for the decals over it.

Thing types: `player` (exactly one), `exit`, `teleportdest`, `lamp`, `column`, `barrel`,
the decorations `skeleton`, `bones` (the only one that doesn't block), `skullpole`,
`tombstone`, `gravecross`, `candles`, `cage`, `coffin`, `trashcan`, `garbage`,
`firebarrel`, `cone`, `hydrant`, `crate`, `tires`, `newsbox`, `flamingo`,
`micstand`, `guitar`, `drums`, `tv`, `plant`, `cooler` and the trees `deadtree`,
`deadtree2`, `oak`, `palm` (about 110-120 units tall: for outdoor areas),
the monsters `zombie`, `cop`, `dog`, `gazer`, `cyborg`, `cyborgred`, `beast`, `beastgrey`, `goblin`, `goblinred`, `charger`, the turrets `turret`, `turretsmg` and `turretgren` and the final boss `demon` (their `angle` is the way it first faces), and pickups: `turkey` (a roast turkey, +25 health; `medkit`, its old name, still works), `beer` (a can, +1 health), the treasures `bills` (a wad of bills, 50 points), `coins` (a heap of gold coins, 100), `moneybag` (a sack of money, 250) and `goldbar` (a gold bar, 500), which only add score, `clip` (10 bullets), `shells` (4
shells), `shotgun` (the weapon plus 8 shells, or just the shells if already
owned), `smg` (the submachine gun plus 20 bullets, or just the bullets),
`glauncher` (the grenade launcher plus 5 grenades, or just the
grenades), `grenades` (5), `plasmagun` (the plasma blaster plus 40 plasma,
or just the plasma), `plasmapack` (20 plasma), `boots` (asbestos boots, 50 points: floors that hurt do no harm for 60 seconds, counted from the first one stood on), `armor` (green body armour, 50 points: 100 points of armour that take a third of each hit) and `megaarmor` (blue heavy armour, 100 points: 200 points that take half), `lifeforce` (a floating green orb, rare: health to 200%, the only way above 100; 250 points; taking it plays the weapon pickup sound, lights the room and sends up sparkles), `berserker` (a floating red orb: until 40 seconds after your first hit on a monster or player, or to the end of the level, you run half as fast again, swing the knife three times as fast, do double damage with it and take half the damage, the picture is tinted red, and the knife is drawn; 50 points), `redcard`, `yellowcard`, `bluecard`. See `data/maps/level01.json` and the
docstring of `tools/mapbuild.py` for all options.

`sky` picks the sky shown over sectors whose ceiling is `"sky"`: any
texture, normally one of the four skies, a day passing through the game.
Levels 1-8 use `sky1` (day), 9-16 `sky2` (late afternoon), 17-24 `sky3`
(sunset) and 25-32 `sky4` (night); `levelgen` follows the
same rule. A sky is 256 texels for a quarter turn, so a 256-wide one shows
four times around the player.

### Player and weapons

A new game starts with the knife and the pistol and 50 bullets. The
shotgun, the submachine gun, the grenade launcher and the plasma blaster
are found in the levels. Health, weapons,
ammo (max 200 bullets, 50 shells, 50 grenades, 300 plasma) and score carry over from level to level. Switching weapons lowers
the current one out of view and raises the new one; firing with no ammo
switches to the best weapon that has some (never the grenade launcher,
which is only taken up on purpose). Weapons, ammo and frame timings are
defined in `src/p_weapon.c`.
Pickups add to the score. Keycards only count for the level they are found
in: a new level starts without any.

Cheats are typed during play, as in Doom (`check_cheats` in `src/game.c`):
`krsgod` turns god mode on or off (no damage; health back to 100),
`krsarms` gives every weapon and full ammo, `krsmapNN` (two digits, 01 to 32) goes
to that level keeping what you carry, and `krsghost` turns no-clip on
or off (walking through walls and things). Each shows a message. Using any
of them sets the score to 0 for the rest of the game: the flag is kept with
the player's stats, in saves too, and survives dying; only a new game, or
loading a save made before cheating, clears it. God mode and no-clip last
until switched off, a new game or a load.

On platforms with no keyboard (PSP, Vita, 3DS, Android) there is nothing to type,
so the same cheats are button sequences, pressed during play, and only there
(`check_pad_cheats` in `src/game.c`; where there is a keyboard, they do nothing).
U, D, L, R are the d-pad and A, B, X, Y the face buttons. Every sequence begins
with Down, a button that does nothing while playing (Up and Down are bound to
nothing on any pad), so playing normally can't start one by accident:

| Cheat | Sequence |
|-------|----------|
| God mode (`krsgod`) | D U U D D L R L R |
| All weapons and ammo (`krsarms`) | D X X Y Y A B A B |
| No-clip (`krsghost`) | D L L R R U D U D |
| Go to a level (`krsmapNN`) | D A B X Y U D L R |

The level cheat pauses the game and shows a list of the 32 levels: Up and Down
choose, Left and Right move a page, Enter or A goes there, Escape or B goes
back. Going to a level counts as cheating like the rest. There are no touch
sequences or taps: on Android the on-screen pad has no d-pad in play, so the
sequences need a gamepad connected there.

Weapons are drawn sideways at rest and swing to aim straight ahead, in the
middle of the view, while firing. A muzzle flash lights the room up as
Doom's does (`r_extralight`): one light level for the pistol and the
submachine gun, two for the shotgun, the grenade launcher and the plasma
blaster.
Light sources light up the sector they are in by some light levels, and
the sectors next to it by half as much, while they last (`light_glows` in
`src/game.c`, the `glow` of each thing type): fireballs 5, fading as they
burn out, plasma blasts 3, flying plasma bolts, grenades (the player's and
the goblins') and the gazer's energy balls
2, and, all the time, lamps and fire barrels 4 and candles 3.

Shots are traced from gun height (`src/p_shoot.c`) to the first wall,
floor, ceiling or solid thing within range. The pistol fires one bullet,
accurate when tapped and wandering a little when the trigger is held; the
submachine gun (inspired by the MP5) is the same with the same bullets, but
fires one every 4 tics (almost 9 a second) where the pistol manages 2; the
shotgun fires 10 pellets spread sideways and a little up and down. Each
bullet or pellet leaves a puff of smoke where it hits (nothing in the sky).
The knife reaches 64 units, and only things at about the player's height (32
units up or down at most), and strikes a spark on whatever it hits. Puffs
and sparks are short animated things (`puff1-4`, `spark1-4`) that remove
themselves. A shotgun blast takes up to about 5 ms on the 486 profile.
Bullets, pellets and the knife hurt monsters instead, with a splat of blood
(`blood1-4`); turrets throw sparks. Aiming up and down is automatic, as in Doom: each shot is
tilted towards the middle of the first thing that can be hurt along its
line, if one can be seen, so short targets like barrels are hit too.
Monsters' shots are aimed the same way, at the player's direction: a
barrel standing in between takes the bullet.

### Detail amount

**Detail amount** in the video setup sets how much the fighting leaves
behind, and how much else goes on around you:

| | Off | Low | Normal (default) | High |
|---|---|---|---|---|
| Marks kept (the newest replace the oldest) | none | 32 | 64 | 128 |
| Marks on | | walls | walls and floors | walls and floors |
| Smoke or blood from a shotgun blast | 3 puffs | 3 puffs | all 10 | all 10 |
| Far-off bones and wreckage | hidden | hidden | drawn | drawn |
| Debris when scenery or a wall bursts | | | a little | a lot |
| Smoke after explosions | | | brief | lingering |
| Sparks when bullets hit metal | | | yes | yes |
| Explosions light up the room | | | yes | yes, and energy bolts |
| Explosions shake the view | | | yes | yes |
| Casings hop out of guns, yours and the enemies', and stay on the floor | | | | yes |
| Bloody footprints after walking through a pool | | | | yes |
| Blood flying in an arc off whatever is shot | | a few drops | more | lots, staining the floor |
| A red bar on the side you are being hit from | | yes | yes | yes |
| Critters: chickens and rats | | | up to 8 | up to 16 |
| Rain or snow under the open sky | | | light | heavy, with lightning |

At every setting, dying tells you what did it. With blood turned off there
is none of it anywhere, the stains painted into the maps included.

Chickens (mostly out of doors) and rats (mostly in) wander about, run when
you come near and burst when shot or caught in a blast. They block nothing
and count for nothing. It rains on levels 2, 3, 7, 11, 17, 21, 23 and 27
and snows on 15, 29 and 30. The pictures of the critters are provisional.
That code is `src/p_ambient.c` and `src/r_weather.c`.

The marks are bullet holes where bullets and pellets hit walls and floors,
blood on the floor and walls around whatever is shot (and a pool where it
dies; not with blood turned off), and scorching from barrels, grenades and
energy balls. Whatever blocks the way is drawn at every setting.

The casings are a brass one from each pistol or SMG shot and red shells
from shotguns (two from yours); cops, cyborgs and the bullet turrets throw
them too. The last 48 are kept, apart from the other marks.

A few marks on screen cost next to nothing. With as many as Normal keeps all
in view at once, a frame on the 486 profile took 66 ms instead of 60; with
High's 128, 74 ms.

On level 2 on the same profile, a frame took about 30 ms standing in the
rain at any setting (High adds 1 ms). In a scripted fight, with the shotgun
firing, blood flying and explosions, it took 31 ms with the effects off or
on Low, 34 ms on Normal and 46 ms on High.

They are only looks: saved games don't keep them. A mark on a wall that
moves (a door, a lift) is not drawn while the wall is out of place, and
there are none on fake walls, sliding textures or lava. The pictures are
`mk*.png`, drawn by `tools/build_art.py`; the code is `src/p_marks.c`
(where they go), `src/r_segs.c` (drawing them on walls) and `src/r_marks.c`
(on floors). The rest (what flies, the light, the shaking, the footprints)
is `src/p_fx.c`; none of it changes how the game plays.

Some of the scenery can be smashed: TVs, water coolers, crates, neon
flamingos, hydrants, newspaper boxes, trash cans, potted plants, drum kits,
guitars, traffic cones and tombstones. It bursts and leaves wreckage that
can be walked over. Auto-aim picks it only when there is nothing alive
behind it, doors and conveyor floors ignore it, and blasts break it without
throwing it around, so it can't end up in the way. Saved games keep what
has been broken.

Barrels have 20 health. A barrel shot to nothing (by anyone) blows up 3
tics later in a fireball (`boom1-5`): the blast hurts everything that can
be hurt and that it can see, 128 points at its centre and one less per
unit away (measured to the edge of the thing), so it ends at about 128
units. It also throws them away from it, an eighth of a unit per tic for
each point of damage: the player, monsters, and other barrels, which may
blow up in turn. Monsters killed by a barrel the player set off count for
the player's score.

The plasma blaster fires a bolt of plasma every 3 tics (almost 12 a
second), one plasma each: a missile flying 32 units a tic (faster than
the gazer's ball), tilted up or down by auto-aim. It bursts like the
gazer's ball, hurting what it hits by 5-20, and the burst (`pboom1-4`) is a
small blast like a barrel's, 32 points at its centre and gone at 32 units,
which can hurt the player too. Plasma packs give 20; gazers drop one.

The grenade launcher throws a grenade on an arc, as in Quake (in map
units: 600 a second forward, 200 up, gravity 800), one every 1.5 s; it lands
about 390 units ahead on level ground. Auto-aim tilts the throw towards a
target in line. The grenade (`src/p_enemy.c`, moved by `p_grenade_move` in
`src/p_map.c`) bounces off walls, ledges, ceilings and solid things,
keeping its speed along the surface and half of it into it, and rolls to a
stop once it lands slowly. It blows up like a barrel, the player getting
the blame, 2.5 s after it was fired, or at once when it touches anything
that can be hurt: a monster, a barrel, or the player, once it has left the
player who fired it (so a grenade bounced back hurts its owner). One lying
on the floor goes off when something that can be hurt walks into it.

Gunshots are heard (the knife is silent): they wake every monster within 768
units that the sound can reach: through openings and round corners, not
through walls or closed doors. Some maps have lines a noise gets through
only once (`"soundblock"`). A monster marked deaf in the map (`"deaf": true`,
Doom's ambush flag) hears it but waits until it also sees the player, from any
side. Those waiting in a monster closet to be teleported in hear from any
distance, the map's sound links included. When the player is hurt the screen flashes red, more for more damage.
At 0 health the view sinks to the floor and the weapon drops; a key
(Space, Enter or fire) then restarts the level with what the player had on
entering it.

### Monsters

Monsters are defined in `src/p_enemy.c` (health, speed, damage, animations)
and `src/p_mobj.c` (size, score). Each one is idle, wandering, chasing,
attacking or dead:

- Idle, it stands for 1-3 seconds, then wanders to a random spot within
  160 units of where it started, and so on. Either way it is looking:
  every 8 tics it notices the player if they are within 1024 units, in
  front of it (or close behind) and in plain sight. A gunshot it can hear,
  or being hurt by the player, also sets it on the player.
- Chasing works like Doom's: it heads for the player in one of eight
  directions, trying another when blocked and keeping one for a few steps.
  It moves a whole step on each walking frame.
- A melee attacker swings when within reach, and the blow lands on the
  attack's fourth frame if the player is still in reach. In reach means about
  as high, too: up to 32 units above or below (`MELEEHEIGHT`), so not up or down
  a ledge; the charger's rush is the same. A shooter decides
  to fire now and then while chasing (as Doom's P_CheckMissileRange: only
  in sight, more readily the closer it is, and not again straight away);
  the bullet is an instant trace aimed at the player with up to about 20
  degrees of spread, so it can miss, and it hits whatever is in the way.
- The gazer fires an energy ball instead: a missile that flies 10 units a
  tic (a bit slower than the player runs) straight at where the player was,
  so stepping aside dodges it. It bursts on the first wall, floor, ceiling
  or solid thing it touches, hurting it if it can be hurt (a barrel, another
  monster, the player); it passes over corpses and pickups.
- The beast claws when within reach (the blow lands on the fourth of its
  swipe's six frames), and from mid range, 160 to 448 units away,
  it may spit acid instead, about every two seconds while it sees the
  player. The glob is lobbed along a grenade's arc but slower, 11 units
  a tic across the ground, thrown up
  just enough to come down on the middle of the player where they stood.
  Unlike a grenade it doesn't bounce: it bursts on the first wall, floor,
  ceiling or thing it touches, hurting what it hits by 4-9 and splashing
  everything within 24 units (24 damage at the centre, as a small blast,
  which pushes too). Stepping aside dodges it; nearer than 160 units or
  farther than 448 it doesn't spit, it comes for you. Out to 448 units the
  arc stays under about 120 units, so it clears a 128-unit ceiling.
- Monsters that have noticed the player fight each other. One hurt by
  another (a stray bullet, a missile, an acid splash, a barrel it set off)
  turns on that one, turning
  right round if need be, and leaves the player alone until the player
  hurts it again or its enemy is dead; then it goes back to the player.
  One that hasn't noticed the player just takes the damage: it neither wakes
  nor fights back. And rarely,
  unprovoked, one of two monsters hunting the player within 160 units of
  each other and in sight turns on the other (a chance of 48 in 65536 each
  walking step: about every 100 seconds for a pair side by side), which
  will fight back once hit. Monsters killed by monsters still count for
  the player's score and kills.
- A monster opens a plain door in its way (not a locked, hidden, remote or
  secret one) and sets off walk-over lifts and doors. It doesn't step off a
  drop of more than 24 units unless it floats. A monster's missile does
  nothing to its own kind; grenades and barrels hurt everyone. Arriving by
  teleporter, the player kills whatever stands there.
- Dead, it plays its death frames (seen from the front only), lies there,
  and no longer blocks or takes shots. Some leave an item.

| Monster | Type | Health | Attack | Damage | Score | Drops |
|---------|------|--------|--------|--------|-------|-------|
| Zombie | `zombie` | 20 | melee | 3-15 | 100 | - |
| Mutant policeman | `cop` | 35 | pistol, any range | 3-15 | 150 | `clip` |
| Zombie dog | `dog` | 20 | melee (bite) | 3-15 | 100 | - |
| Gazer | `gazer` | 200 | energy ball, any range | 5-20 | 150 | `plasmapack` |
| Cyborg | `cyborg` | 90 | pistol, any range | 3-15 | 200 | `clip` |
| Red cyborg | `cyborgred` | 90 | shotgun, any range: 3 pellets | 2-10 each | 250 | `shells` |
| Beast | `beast` | 250 | claws; acid lobbed from 160-448 units | 7-20; acid 4-9 + splash up to 24 | 400 | - |
| Grey beast | `beastgrey` | 250 | claws only | 6-18 | 400 | - |
| Goblin | `goblin` | 60 | hand grenades from 160-768 units, poor aim; now and then at other monsters | blast up to 32 | 150 | `grenades` |
| Red goblin | `goblinred` | 60 | hand grenades from 160-768 units, poorer aim | blast up to 32 | 150 | `grenades` |
| Charger | `charger` | 225 | claws; a charge from 192-704 units | 5-14; charge 10-28 | 250 | - |
| Pistol turret | `turret` | 80 | pistol rounds, any range, never moves | 3-15 | 150 | - |
| Red turret | `turretsmg` | 100 | bursts of 4 shots a second or so, any range | 2-6 each | 200 | - |
| Green turret | `turretgren` | 120 | a grenade every 4 s or so, from 160-768 units | blast up to 32 | 250 | - |
| Demon (boss) | `demon` | 8000 | plasma volleys, any range; acid lobbed from 160-512 units; calls up monsters | 5-14 a ball; acid 5-11 + splash up to 24 | 5000 | - |

The red cyborg has no sprites of its own: it is the cyborg drawn with a
colour swap. The swap is a precomputed 256-byte table: mkpak.py builds
`trans/red.lmp` from `data/trans/red.trans` and the palette,
turning each blue into the red of the same brightness (a pure red for a
strong blue, a brick red for a greyish one) and keeping every other colour.
The game loads it at startup; a thing type's `translation` picks the table, and its sprites go through a
column drawer of their own with one more lookup a pixel. So the second
cyborg costs 256 bytes instead of about 230 KB of sprites, and every other
sprite draws exactly as before. The grey beast is the beast drawn the same
way through `trans/grey.lmp` (`data/trans/grey.trans`): its
brown fur turned a grizzled slate grey of the same brightness, its eyes,
wounds and drool kept.

20 health is a shotgun blast or two to four pistol shots; the gazer's 200
is about ten blasts, twenty pistol shots or fourteen plasma bolts; the cyborgs'
90 four or five blasts or nine pistol shots; the beast's 250 about twelve
blasts or twenty-five pistol shots. The beast is bigger, too (radius 24,
64 tall), walks 9 units a step and claws every 30 tics or so: up close it
is as deadly as anything in the game. The grey beast is the same beast
without the acid, and quick: it runs like the dog (10 units a step, a step
every 3 tics, more than twice the beast's pace, which also stops to spit)
and claws faster (every 23 tics or so), so it has to be stopped before it
arrives.

The demon is the final boss: a red giant with wings and horns, twice a
man's height (radius 40, 120 tall, drawn on PixelLab's 128-pixel canvas
instead of the usual 64). Its sprites are big, so it breathes in two
frames instead of four. It walks 12 units a step, a step every 6 tics,
and shoots big, slow (13 units a tic) balls of red plasma in volleys,
picking one pattern each time: a fan of five spread 11.25 degrees apart,
three aimed one after the other (each at where you are then), or a ring
of 16 all around it, one of them straight at you. It volleys about every
two seconds at any range and from mid range sometimes lobs the beast's
acid instead. About one time in five it calls up a charger, a goblin or a
beast instead of firing: it turns and points at a random spot 112 to 320
units away, which flares up, and there the monster appears. No more than 5
of them (10 on normal, 15 on hard) are alive at a time, and 60 come in all; they
count for no kills or points, and they and the demon don't hurt each other
with missiles or fight each other. Blasts don't push it, and it groans only at one hit in six.
8000 health is about 230 bolts of the plasma blaster (20 seconds of
fire, most of a full load). Every other monster of the
level dies with it (no points, no kills). Five seconds after it dies the level is over
(`boss` in its monster info; the countdown is kept in saves), and on the
last level that is the end of the game.

The goblins are grinning rockers in sunglasses who throw hand grenades,
the same ones as the player's launcher (they bounce, roll and go off alike), not very well:
each throw is aimed to land at its target, but the way is off by up to
16 degrees either way and the distance by up to 32% short or long (the
red goblin, `goblinred`, a colour swap of the green one with no sprites
of its own: 24 degrees and 48%). They throw from 160 to 768 units away,
half the time they could, and keep to a middle distance: closer from
beyond 448 units, backing straight off when nearer than 224, and in
between sidestepping, a few seconds one way and then the other. The green
one doesn't care much who it hits: one throw in four goes at some other
monster that is up and about (chasing or attacking, not idle), if one is
in range and in sight; the red one only throws at you. Both leave their
spare grenades when they die. PixelLab's throw has a frame with the
goblin lying almost flat, which is left out (`KEEP_FRAMES`).

The charger is a horned, scaly beast that crawls on all fours, its forelegs
ending in huge claws (PixelLab's quadruped, 80-pixel canvas, drawn at 0.8). It
crawls after you and claws what is in reach, but seen from 192 to 704 units away it may rear
up for a third of a second, aiming all the while, and then run: straight
along the way it was facing, 10 units a tic for up to 60 tics, with no
turning and no stopping. It runs you over for twice its claw damage and
throws you clear. Anything else in the way stops it dead, hurting both by
25: a barrel (which goes off), another monster, or a wall; a breakable wall
comes down. Then it is dazed for 2 seconds (1 after hitting you or running
out of breath). So step aside and let it run into something. The turrets
are guns on tripods that never move: they see all round, turn to follow
you and shoot while they can see you; blasts don't push them.

Every monster is drawn from the front, the back and its left side only
(rotations 0-4): its right side (5-7) is the left one shown mirrored
(`SPR_FLIP` in the renderer), as in Doom. That saves three sprites in
eight: 541 monster sprites instead of 860, about 1.1 MB less in memory. A
monster that doesn't look right mirrored can be drawn all round instead
(`ALL_SIDES` in `tools/build_art.py`, `all_sides` in its animations); none
needs it so far (the cop and the cyborgs just hold the pistol in the other
hand on their right side). The goblins, added since, are another 77.

The zombie, the cop, the cyborgs and the gazer (which floats, but over the same ground) walk 8 units a step, a step every 5 tics; the dog runs 10 units a
step, a step every 3 tics (about twice as fast), and bites a little quicker. On the 486 profile
a level with some 350 things takes about 2 ms per tic to simulate, and 3 ms
with every monster in it awake and chasing.

The status bar shows ammo for the weapon in hand, health, the player's face
(five stages of injury, glancing around, grinning after a new weapon,
gritting teeth while firing for long), the six weapon slots (owned, missing,
selected), the score (up to six digits) and the keycards held.
