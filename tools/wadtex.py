#!/usr/bin/env python3
"""The wall textures and floors a Doom WAD brings of its own, written out as ours.

Only what the WAD itself made: a texture, patch or floor with the name of one of
Doom's (listed in tools/stock_textures.txt, taken from Freedoom, which uses the same
names) is left alone, since those are the commercial game's pictures or stand for
them. That is a filter, not a license check: a WAD can still carry art borrowed from
another game, so use this only on WADs whose readme says the textures may be reused.

    python tools/wadtex.py --stock-list freedoom1.wad freedoom2.wad   (rewrites the list)
"""

import struct
import sys
import zlib
from collections import Counter
from pathlib import Path

STOCK_LIST = Path(__file__).resolve().parent / "stock_textures.txt"
MAX_WALLS = 32      # per level, the most used first: the 486 has 8 MB for everything
MAX_FLATS = 16


def lump_name(b):
    return b.rstrip(b"\0").decode("ascii", "replace").upper()


class WadArt:
    def __init__(self, wad):
        """`wad` is a wad2json.Wad."""
        self.data = wad.data
        self.lumps = {}
        self.flats = {}
        in_flats = False
        for name, off, size in wad.lumps:
            name = name.upper()
            if name in ("F_START", "FF_START"):
                in_flats = True
            elif name in ("F_END", "FF_END"):
                in_flats = False
            elif in_flats and size == 4096:
                self.flats[name] = (off, size)
            if size:
                self.lumps[name] = (off, size)   # a later lump of a name wins

    def lump(self, name):
        if name not in self.lumps:
            return None
        off, size = self.lumps[name]
        return self.data[off:off + size]

    def patch_names(self):
        b = self.lump("PNAMES")
        if not b or len(b) < 4:
            return []
        n = struct.unpack_from("<i", b)[0]
        return [lump_name(b[4 + 8 * i:12 + 8 * i]) for i in range(max(0, min(n, (len(b) - 4) // 8)))]

    def textures(self):
        """name -> (width, height, [(x, y, patch name)])."""
        names, out = self.patch_names(), {}
        for lump in ("TEXTURE1", "TEXTURE2"):
            b = self.lump(lump)
            if not b:
                continue
            try:
                for i in range(struct.unpack_from("<i", b)[0]):
                    at = struct.unpack_from("<i", b, 4 + 4 * i)[0]
                    name, _, w, h, _, count = struct.unpack_from("<8sihhih", b, at)
                    parts = []
                    for j in range(count):
                        x, y, p = struct.unpack_from("<hhh", b, at + 22 + 10 * j)
                        parts.append((x, y, names[p] if 0 <= p < len(names) else ""))
                    out[lump_name(name)] = (w, h, parts)
            except struct.error:
                continue
        return out

    def draw_patch(self, canvas, w, h, x, y, patch):
        """Paints a patch (Doom's column format) onto the canvas of palette numbers."""
        pw = struct.unpack_from("<H", patch)[0]
        if not 0 < pw <= 4096:
            raise ValueError("not a patch")
        for col in range(pw):
            if not 0 <= x + col < w:
                continue
            at = struct.unpack_from("<I", patch, 8 + 4 * col)[0]
            top = -1
            while patch[at] != 255:
                delta, length = patch[at], patch[at + 1]
                top = top + delta if delta <= top else delta     # tall patches count on
                for i in range(length):
                    row = y + top + i
                    if 0 <= row < h:
                        canvas[row * w + x + col] = patch[at + 3 + i]
                at += length + 4


def stock_names():
    if not STOCK_LIST.exists():
        raise SystemExit(f"{STOCK_LIST} is missing")
    return set(STOCK_LIST.read_text(encoding="ascii").split())


def power_of_two(n, most):
    p = 8
    while p * 2 <= min(n, most):
        p *= 2
    # the nearer of the two powers around n
    return p * 2 if p * 2 <= most and n - p > p * 2 - n else p


def write_png(path, w, h, rgb):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    rows = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def export(folder, pixels, w, h, tw, th, palette):
    """Writes the picture, resized to tw x th, and returns its name (from its pixels,
    so the same picture in two maps is one file)."""
    rgb = bytearray()
    for y in range(th):
        for x in range(tw):
            c = pixels[(y * h // th) * w + x * w // tw]
            rgb += palette[3 * c:3 * c + 3]
    name = "w_%08x" % zlib.crc32(bytes(rgb), tw << 16 | th)
    folder.mkdir(parents=True, exist_ok=True)
    write_png(folder / f"{name}.png", tw, th, bytes(rgb))
    return name


def convert(wad, wall_use, flat_use, data_dir, palette):
    """wall_use, flat_use: Counter of the names a map uses. Writes the WAD's own ones
    into data_dir and returns ({doom name: ours} walls, the same for flats).
    `palette` (768 bytes) is used if the WAD has none."""
    art, stock = WadArt(wad), stock_names()
    palette = (art.lump("PLAYPAL") or palette)[:768]
    walls, flats = {}, {}
    defined = art.textures()
    for name, _ in Counter(wall_use).most_common():
        if len(walls) >= MAX_WALLS:
            break
        # (switches are drawn as ours: a plain wall with the switch laid on it)
        if name not in defined or "W:" + name in stock or name.startswith(("SW1", "SW2")):
            continue
        w, h, parts = defined[name]
        if not (0 < w <= 1024 and 0 < h <= 512 and parts):
            continue
        if any("P:" + p in stock or art.lump(p) is None for _, _, p in parts):
            continue
        canvas = bytearray(w * h)
        try:
            for x, y, p in parts:
                art.draw_patch(canvas, w, h, x, y, art.lump(p))
        except (ValueError, IndexError, struct.error):
            continue    # a PNG or damaged patch: the substitute texture serves
        walls[name] = export(data_dir / "textures", canvas, w, h, power_of_two(w, 256), power_of_two(h, 128),
                             palette)
    for name, _ in Counter(flat_use).most_common():
        if len(flats) >= MAX_FLATS:
            break
        if name not in art.flats or "F:" + name in stock or name.startswith("F_SKY"):
            continue
        off, size = art.flats[name]
        flats[name] = export(data_dir / "flats", art.data[off:off + size], 64, 64, 64, 64, palette)
    return walls, flats


def write_stock_list(paths):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import wad2json
    names = set()
    for p in paths:
        art = WadArt(wad2json.Wad(p))
        names |= {"W:" + n for n in art.textures()}
        names |= {"P:" + n for n in art.patch_names()}
        names |= {"F:" + n for n in art.flats}
    STOCK_LIST.write_text("\n".join(sorted(n for n in names if len(n.split()) == 1)) + "\n", encoding="ascii",
                          errors="replace", newline="\n")
    print(f"{len(names)} names -> {STOCK_LIST}")


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] != "--stock-list":
        sys.exit(__doc__)
    write_stock_list(sys.argv[2:])
