# Mods: players' own content

Design, agreed on 2026-12-31. Nothing of it is written yet (branch `mods`).

## Goal

Like Doom, with loose files: what a player puts in `data/`, next to the game,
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
    data/
        maps/level05.map    replaces level 5
        textures/marble.tex new, usable by any map
        sprites/....spr
        sounds/....snd
        lang/es.ini         only the lines that change
```

## Loading

- A file in `data/` replaces the entry of the same name; a new one is added.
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
`data/` to distribute. It needs only Python's standard library. To decide: how
it is handed to people who don't have Python (a program, or a web page).

## DOS names: everything in 8.3

Plain DOS has no long names, so the files are renamed to at most 8 characters
(about 1000 of the 1871 are longer now). First, because mods made against the
old names would break. The compiled extensions already have 3 characters.

To settle while renaming:

- Folder names longer than 8: `translations`.
- Sprite frames need a short naming scheme (monster, action, frame).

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
  name: ours, and those in `data/maps/`.
- The host's map and rules apply. A guest who lacks them downloads the map,
  the textures it needs and the rules.
- Downloads go to `downloads/`, never into `data/`: a host can't overwrite a
  player's files. They are told apart by hash.
- Sprites, sounds and translations in a player's `data/` stay their own.

## Other effects

- Achievements are off with custom maps or rules.
- A saved game has to remember which maps and rules it was made with.
- Downloaded and local files are untrusted: every loader checks every size and
  index. This comes before downloads.

## Order of work

1. Rename the data to 8.3.
2. Loose files in `data/` win over `DATA.PAK`, with the loaders checking
   them.
3. The modder's converter.
4. New levels and `[levels]`, then the rest of `RULES.INI`.
5. Deathmatch map menu and downloads.
