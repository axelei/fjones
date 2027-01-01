#!/usr/bin/env python3
"""Makes a mod: turns a folder of sources (PNG, WAV, MIDI, JSON...) into the
files the game loads from mods/. See docs/MODDING.md.

    python mkmod.py SOURCES MODS [--game DATA.PAK | --data DATA_FOLDER]

SOURCES is laid out like the game's data: textures/*.png, sprites/*.png,
flats/*.png, hud/*.png, gfx/*.png, sounds/*.wav, music/*.mid, maps/*.json,
lang/XX.ini, fonts/NAME/, rules.ini. MODS is where the result goes: copy it,
named mods, next to the game. DATA.PAK (of the same version of the game) is
read for the palette, the English texts and the names of the game's pictures,
which a map of yours may use (or they come from the game's data folder, with
--data, as the level editor does).

It needs Python 3 and the files beside it (mkpak.py, mapbuild.py,
shortnames.py), nothing else.
"""

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mapbuild  # noqa: E402
import mkpak  # noqa: E402

# Taken as they are: what the game reads directly, and files made already.
AS_IS = {".mid", ".op2", ".bnk", ".sf2", ".txt", ".pal"} | set(mkpak.FORMATS) | {".map"}


def read_pak(path):
    """{name: contents} of a DATA.PAK."""
    data = path.read_bytes()
    magic, version, count, directory = mkpak.HEADER.unpack_from(data)
    if magic != mkpak.MAGIC or version != mkpak.VERSION:
        sys.exit(f"mkmod: {path} is not the DATA.PAK of this version of the game")
    entries = {}
    for i in range(count):
        offset, size, raw = mkpak.ENTRY.unpack_from(data, directory + i * mkpak.ENTRY.size)
        entries[raw.split(b"\0", 1)[0].decode("ascii")] = data[offset:offset + size]
    return entries


def game_of_folder(data):
    """What is needed of the game, from its sources: as read_pak gives it."""
    entries = {mkpak.GAME_PALETTE: (data / mkpak.GAME_PALETTE).read_bytes(),
               "lang/en.ini": (data / "lang/en.ini").read_bytes()}
    for folder, ext in mapbuild.COMPILED.items():
        for picture in (data / folder).glob("*.png"):
            entries[f"{folder}/{picture.stem}{ext}"] = b""
    return entries


def check_lang(path, english):
    """A translation in a mod: it need only have the lines it changes."""
    for key, value in mkpak.read_lang(path).items():
        if key not in english:
            mkpak.fail(f"{path}: unknown key {key}")
        if mkpak.placeholders(value) != mkpak.placeholders(english[key]):
            mkpak.fail(f"{path}: {key} must have the same %s, %d... as in English")
    return path.read_bytes()


def english_texts(game):
    texts = {}
    for line in game["lang/en.ini"].decode("utf-8").splitlines():
        key, eq, value = line.strip().partition("=")
        if eq and not key.startswith(("#", ";")):
            texts[key.strip()] = value.strip()
    return texts


def outputs(source):
    """(source path, path under MODS, converter or None) for every file."""
    fonts = set()
    for path in sorted(p for p in source.rglob("*") if p.is_file()):
        rel = path.relative_to(source)
        parts = [p.lower() for p in rel.parts]
        ext = path.suffix.lower()
        if len(parts) == 3 and parts[0] == "fonts":
            if parts[1] not in fonts:
                fonts.add(parts[1])
                yield path.parent, f"fonts/{parts[1]}.fnt", mkpak.convert_fnt
        elif len(parts) == 2 and parts[0] == "lang" and ext == ".ini":
            yield path, "/".join(parts), check_lang
        elif ext in AS_IS or rel.as_posix().lower() in ("rules.ini", "mod.ini"):
            yield path, "/".join(parts), None
        elif ext == ".midi":
            yield path, "/".join(parts)[:-len(ext)] + ".mid", None
        else:
            converter = mkpak.converter_for(rel) if ext != ".ini" else None
            if converter:
                yield path, "/".join(parts)[:-len(ext)] + converter[0], converter[1]
            else:
                print(f"mkmod: {rel.as_posix()}: not something the game loads, left out")


def too_long(name):
    """Plain DOS only finds names of 8 characters and 3."""
    return any(len(Path(p).stem) > 8 or len(Path(p).suffix) > 4 for p in name.split("/")
               if not p.endswith(".sf2"))


def main(argv):
    args, game_path, data = argv[1:], None, None
    if "--data" in args:
        at = args.index("--data")
        data = Path(args[at + 1]) if at + 1 < len(args) else None
        del args[at:at + 2]
    if "--game" in args:
        at = args.index("--game")
        game_path = Path(args[at + 1]) if at + 1 < len(args) else None
        del args[at:at + 2]
    if len(args) != 2:
        sys.exit(__doc__.split("\n\n", 2)[1].strip())
    source, mods = Path(args[0]), Path(args[1])
    if not source.is_dir():
        sys.exit(f"mkmod: {source} is not a folder")
    if data is None and game_path is None:
        here = Path(__file__).resolve().parent
        places = [Path("DATA.PAK"), here / "DATA.PAK", here.parent / "DATA.PAK", source.parent / "DATA.PAK",
                  here.parent / "build" / "windows" / "Release" / "DATA.PAK"]
        game_path = next((p for p in places if p.is_file()), None)
    if data is None and (game_path is None or not game_path.is_file()):
        sys.exit("mkmod: give the game's data file with --game DATA.PAK")
    game = game_of_folder(data) if data else read_pak(game_path)
    mapbuild.GAME = set(game) | {f"{folder}/{p.name.lower()}" for folder, ext in mapbuild.COMPILED.items()
                                 for p in (mods / folder).glob("*" + ext)}  # what the mod has already

    ctx = mkpak.Context(source)
    own = source / mkpak.GAME_PALETTE
    raw = own.read_bytes() if own.is_file() else game[mkpak.GAME_PALETTE]
    ctx._palette = [tuple(raw[i:i + 3]) for i in range(0, 768, 3)]
    english = english_texts(game)

    done = failed = 0
    seen = {}
    for path, name, convert in outputs(source):
        try:
            if name in seen:
                mkpak.fail(f"{path} and {seen[name]} both make {name}")
            seen[name] = path
            if convert is None:
                blob = path.read_bytes()
            elif convert is check_lang:
                blob = check_lang(path, english)
            else:
                blob = mkpak.with_version(name, convert(path, ctx))
        except SystemExit as e:  # (a converter gave up: say why and go on)
            print(e.code)
            failed += 1
            continue
        except (OSError, ValueError, KeyError, TypeError, struct.error) as e:
            print(f"mkmod: {path}: {type(e).__name__}: {e}")
            failed += 1
            continue
        if too_long(name):
            print(f"mkmod: {name}: longer than 8.3, plain DOS will not find it")
        out = mods / name
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(blob)
        done += 1
    print(f"mkmod: {done} files written to {mods}" + (f", {failed} FAILED" if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
