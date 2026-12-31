# Mods: players' own content

Design, agreed on 2026-12-31 (branch `mods`); what is done is under "Order of
work", at the end.

## Goal

Like Doom, with loose files: what a player puts in `mods/`, next to the game,
wins over `DATA.PAK`. It can replace or add anything the game loads;
`rules.ini` in it changes the gameplay.

Players get **compiled files**, the same ones `DATA.PAK` holds: nothing is
converted in the game. PNG, JSON and WAV are the modder's sources.

For DOS and the modern systems, and the consoles whose folder the player can
write to.

```
FJONES/
    DATA.PAK
    mods/
        hellpack/           one folder a mod
            mod.ini             name, author, description (optional)
            rules.ini           optional
            maps/level05.map    replaces level 5
            textures/marble.tex new, usable by any map
            sprites/....spr
            sounds/....snd
            lang/es.ini         only the lines that change
```

- The game lists the mods under Options, where each is turned on or off and
  moved up or down. A new one is on. The choice is kept with the settings
  (`FJMODS.CFG`) and counts from the next start: nothing is reloaded mid-game.
- Later mods go over earlier ones. Texts and `rules.ini` apply line by line,
  mod after mod; any other file, the last one wins.
- `mods/` in the save folder is read too, for systems where the game's folder
  can't be written to. A folder of the same name there wins.
- Loose files straight in `mods/` are not read, and the title screen says so.

## Loading

- A file in a mod replaces the entry of the same name; a new one is added.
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

`tools/mkmod.py`, made from `tools/mkpak.py` and `tools/mapbuild.py`; see
[MODDING.md](MODDING.md). It needs only Python's standard library. To decide:
how it is handed to people who don't have Python (a program, or a web page).

## Music and sound

All of it is moddable, by putting a file of the same name in `mods/`:

| File | What it is |
|---|---|
| `music/title.mid`, `levelNN.mid`, `inter.mid`, `ending.mid` | the songs (any MIDI) |
| `music/genmidi.op2` | the FM instruments (OPL2, OPL3) |
| `music/awe32.bnk` | the wavetable instruments (`tools/build_awe_bank.py`) |
| `TIMGM6MB.SF2` | the SoundFont of the PC builds that use one |
| `sounds/*.snd` | effects; `sounds/v*.snd` are Frankie's lines |
| `lang/XX/sounds/v*.snd` | his lines in another language |
| `sounds/pcspkr.txt` | the PC speaker's tunes |

## DOS names: everything in 8.3

Plain DOS has no long names, so every file has at most 8 characters (done: 1213
files renamed, the folder `translations` to `trans`). The rules are in
`tools/shortnames.py`, which the art and sound scripts use; thing names in maps
(`w_tombstone`, `firebarrel`) didn't change. The compiled extensions already
have 3 characters.

## RULES.INI

`rules.ini` in a mod's folder, so a mod is one folder and a guest downloads it
like any other file. Only what it mentions changes. Lines
are `key = value` under `[section]` headings; `#` and `;` start a comment. A
line that means nothing (unknown section or key, value out of range) is left
out and named on the title screen, with its number; the rest applies.

```ini
version = 1

[monster zombie]          # thing names as the maps use them
health = 40               # 1..30000
speed = 10                # 0..32, map units a step
damage = 5-20             # one number, or low-high
drop = clip               # a thing, or "none"
score = 100

[weapon shotgun]          # knife pistol shotgun smg launcher plasma
damage = 5                # a hit does damage x (1..dice)
dice = 3
pellets = 7               # shotgun only
ammo = 1                  # used by a shot, 0..50

[ammo]                    # the most that can be carried
bullets = 300
shells = 80
grenades = 60
plasma = 400

[thing turkey]            # anything else that has a name in the maps
amount = 50               # what picking it up gives
score = 10
health = 80               # scenery that can be smashed
speed = 20                # what flies (plasmabolt, grenade...)
splash = 100              # the strength of its blast

[levels]
count = 36                # up to 99; levels are maps/levelNN.map
level33 = My bonus level  # instead of the name in the map
weather33 = rain          # clear, rain or snow (any level, ours too)
```

- Every monster also takes `pellets`, `lob_damage` (those that lob) and
  `aim_error` (grenadiers).
- A weapon's `damage` for the launcher is its grenade's blast; `dice` does not
  apply to it.
- New levels bring their own music (`music/levelNN.mid`) and, if wanted, comic
  pages (`gfx/comicN.img` with `text/comicN.txt`, one every 8 levels). The
  ending follows the last one.
- What can't change: what monsters and weapons do, how many frames they have,
  and their size. There are no new kinds of thing.
- With rules or maps of a player's own, achievements and level records are off.

## Network games

- **Map selection for deathmatch** lists the arenas by file name: ours
  (`dm01` to `dm08`), then every map of the mods.
- A host and its guests need the same maps, rules and added textures. A
  fingerprint of them says whether they do. Replaced pictures, sounds and
  texts may differ.
- A guest who differs is sent the host's before joining: the maps, the rules,
  and the textures, flats and decals the mods add (8 MB at most, 2 MB on DOS).
  They are used for that game only, in place of the guest's own maps and
  rules; leaving puts everything back. Nothing is written into `mods/`.
- They are kept in `downloads/` in the save folder, one file per host setup,
  named by the fingerprint, so that joining it again downloads nothing. The
  folder can be deleted at any time.
- The host asks for the password (if it has one) before it sends anything.

## Other effects

- Achievements and level records are off with a mod's maps or rules.
- A saved game keeps the same fingerprint, and loads only with the mods it was
  made with.
- Downloaded and local files are untrusted: every loader checks every size and
  index. This comes before downloads.

## Order of work

1. Rename the data to 8.3. (done)
2. The files of the mods in `mods/` win over `DATA.PAK`, with the loaders checking
   them. (done)
3. The modder's converter. (done: `tools/mkmod.py`, `docs/MODDING.md`)
4. New levels and `[levels]`, then the rest of `RULES.INI`. (done: `src/modrules.c`)
5. Deathmatch map menu and downloads (done).
