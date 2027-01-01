"""A mod holds its pictures as the game reads them (.tex, .flt, .spr). The
editor shows PNGs: they are turned back into them here, in a temporary folder."""

import atexit
import shutil
import struct
import tempfile
from pathlib import Path

import mkpak

made = []  # the folders, removed on the way out
atexit.register(lambda: [shutil.rmtree(f, ignore_errors=True) for f in made])


def indices(kind, blob):
    """(width, height, palette indices by rows, None where see-through)"""
    if blob[:2] == b"FJ":  # the version header
        blob = blob[4:]
    if kind == ".flt":
        if len(blob) != 64 * 64:
            raise ValueError("not a floor")
        return 64, 64, list(blob)
    width, height = struct.unpack_from("<HH", blob)
    if not 0 < width <= 1024 or not 0 < height <= 1024:
        raise ValueError("not a picture")
    if kind == ".tex":  # by columns
        return width, height, [blob[4 + x * height + y] for y in range(height) for x in range(width)]
    pixels = [None] * (width * height)
    for x, at in enumerate(struct.unpack_from(f"<{width}I", blob, 8)):
        while blob[at] != 0xFF:
            top, length = blob[at], blob[at + 1]
            for i in range(length):
                pixels[(top + i) * width + x] = blob[at + 2 + i]
            at += 2 + length
    return width, height, pixels


def unpack(mod, palette_file):
    """The mod's textures, flats and sprites as PNGs. Returns (folder, entries
    as the map builder knows them). Files that can't be read are left out."""
    out = Path(tempfile.mkdtemp(prefix="fjones-mod-"))
    made.append(out)
    own = mod / mkpak.GAME_PALETTE
    raw = (own if own.is_file() else palette_file).read_bytes()
    colors = [(*raw[i:i + 3], 255) for i in range(0, 768, 3)]
    entries = set()
    for folder, kind in (("textures", ".tex"), ("flats", ".flt"), ("sprites", ".spr")):
        (out / folder).mkdir()
        for path in sorted((mod / folder).glob("*" + kind)):
            name = path.stem.lower()
            try:
                width, height, pixels = indices(kind, path.read_bytes())
                mkpak.write_png(out / folder / f"{name}.png", width, height,
                                [(0, 0, 0, 0) if p is None else colors[p] for p in pixels])
            except (OSError, ValueError, IndexError, struct.error):
                continue
            entries.add(f"{folder}/{name}{kind}")
    return out, entries
