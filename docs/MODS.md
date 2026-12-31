# Mods: players' own content

Design, agreed on 2026-12-31 (branch `mods`). Done so far: the 8.3 names, and
loading from `mods/` (`src/pak.c`, checks in `src/mods.c`), with translations
merged line by line and the limits at 512 textures and 256 flats. Still to do
of step 2: version numbers in the formats that have none (all but maps and
fonts).

## Goal

Like Doom, with loose files: what a player puts in `mods/`, next to the game,
wins over `DATA.PAK`. It can replace or add anything the game loads;
`RULES.INI` changes the gameplay.

Players get **compiled files**, the same ones `DATA.PAK` holds: nothing is
converted in the game. PNG, JSON and WAV are the modder's sources.

For DOS and the modern systems, and the consoles whose folder the player can
write to.

```
FJONES/
    DATA.PAK
    RULES.INI           optional
    mods/
        maps/level05.map    replaces level 5
        textures/marble.tex new, usable by any map
        sprites/....spr
        sounds/....snd
        lang/es.ini         only the lines that change
```

## Loading

- A file in `mods/` replaces the entry of the same name; a new one is added.
- A file that can't be used (damaged, or of another version of its format) is
  named on screen with the reason, and the original is used.
- A translation file replaces only the lines it has.
- Textures and flats are already found by name. The limits (192 and 128) have
  to grow.
- Every compiled format starts with its version number, from the first release
  with mods. A file of an older version is still loaded, with a warning on
  screen, what it lacks taking a default; so formats only grow in ways an old
  file can be read. A file of a newer version than the game knows is refused,
  and the original is used.

## The modder's tool

A converter from sources to loose files, made from what `tools/mkpak.py` and
`tools/mapbuild.py` already do: give it a folder of PNG, WAV and JSON, get the
`mods/` to distribute. It needs only Python's standard library. To decide: how
it is handed to people who don't have Python (a program, or a web page).

## DOS names: everything in 8.3

Plain DOS has no long names, so every file has at most 8 characters (done: 1213
files renamed, the folder `translations` to `trans`). The rules are in
`tools/shortnames.py`, which the art and sound scripts use; thing names in maps
(`w_tombstone`, `firebarrel`) didn't change. The compiled extensions already
have 3 characters.

## RULES.INI

Only what it mentions changes. A first sketch:

```ini
[monster goblin]
health = 80
speed = 10

[weapon shotgun]
damage = 12

[levels]
count = 36
level33 = My bonus level
```

- `[levels]` is how a mod has more than 32 levels.
- The monster and weapon tables become editable copies.
- What can't change: what monsters and weapons do, and how many frames they
  have.

## Network games

- **Map selection for deathmatch** is a menu that lists the levels by file
  name: ours, and those in `mods/maps/`.
- The host's map and rules apply. A guest who lacks them downloads the map,
  the textures it needs and the rules.
- Downloads go to `downloads/`, never into `mods/`: a host can't overwrite a
  player's files. They are told apart by hash.
- Sprites, sounds and translations in a player's `mods/` stay their own.

## Other effects

- Achievements are off with custom maps or rules.
- A saved game has to remember which maps and rules it was made with.
- Downloaded and local files are untrusted: every loader checks every size and
  index. This comes before downloads.

## Order of work

1. Rename the data to 8.3.
2. Loose files in `mods/` win over `DATA.PAK`, with the loaders checking
   them.
3. The modder's converter.
4. New levels and `[levels]`, then the rest of `RULES.INI`.
5. Deathmatch map menu and downloads.
