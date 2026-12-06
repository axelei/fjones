#!/usr/bin/env python3
"""Builds and inspects DATA.PAK archives.

Format (all integers little-endian):

    header     16 bytes   magic "FJPK", u32 version, u32 count, u32 dir_offset
    directory  count x 64 bytes, sorted by name:
                          u32 offset, u32 size, char name[56] (NUL-padded)
    data       the files, uncompressed, back to back

Entry names are paths relative to the data directory, lowercase, with '/'
separators, at most 55 bytes of ASCII.

Some source files are converted while packing. Images must be indexed
(palette) PNGs. "Game palette" means data/palette.pal; image colors are
mapped to its nearest entries.

    gfx/*.png       -> .img   u16 width, u16 height, u8 palette[256 * 3]
                              (the image's own palette, 8-bit RGB, padded
                              with black), u8 pixels[width * height]
    hud/*.png       -> .pic   u16 width, u16 height, pixels row-major,
                              game palette
    textures/*.png  -> .tex   u16 width, u16 height (both powers of two),
                              pixels column-major, game palette
    flats/*.png     -> .flt   64 x 64 pixels row-major, game palette
    sprites/*.png   -> .spr   u16 width, u16 height, i16 left offset,
                              i16 top offset, u32 column offsets[width]
                              (from the entry start), then per column:
                              posts of (u8 top, u8 length, pixels[length])
                              ended by 0xFF. Transparent palette entries
                              (tRNS alpha < 128) are left out. The origin is
                              the bottom centre.
    *.cmap          -> .lmp   light tables: "palette = FILE" and
                              "levels = N" lines; N x 256 bytes mapping each
                              color to its nearest match darkened by
                              level / N (level 0 = full brightness)
    maps/*.json     -> .map   see tools/mapbuild.py

Usage:
    mkpak.py build OUTPUT DATA_DIR
    mkpak.py list PAK
"""

import struct
import sys
import zlib
from pathlib import Path

import mapbuild

MAGIC = b"FJPK"
VERSION = 1
HEADER = struct.Struct("<4sIII")
ENTRY = struct.Struct("<II56s")
NAME_MAX = ENTRY.size - 8 - 1
GAME_PALETTE = "palette.pal"


def fail(msg):
    sys.exit(f"mkpak: {msg}")


def read_indexed_png(path):
    """Decodes a non-interlaced, palette-based PNG of bit depth 1, 2, 4 or 8.

    Returns (width, height, palette as RGB bytes, one byte per pixel,
    alpha per palette entry as bytes, 255 where tRNS gives none)."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        fail(f"{path}: not a PNG file")
    pos, idat, palette, header, trns = 8, [], None, None, b""
    while pos < len(data):
        length, tag = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif tag == b"PLTE":
            palette = body
        elif tag == b"tRNS":
            trns = body
        elif tag == b"IDAT":
            idat.append(body)
        elif tag == b"IEND":
            break

    width, height, depth, color_type, _, _, interlace = header
    if color_type != 3 or palette is None:
        fail(f"{path}: must be an indexed (palette) PNG; "
             "convert it in your editor, e.g. 'Image > Mode > Indexed'")
    if depth not in (1, 2, 4, 8) or interlace:
        fail(f"{path}: unsupported bit depth or interlacing")

    raw = zlib.decompress(b"".join(idat))
    stride = (width * depth + 7) // 8
    pixels = bytearray()
    prev = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        filt, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        # Undo the scanline filter; the filter unit is one byte for depth <= 8.
        for i in range(stride):
            a = line[i - 1] if i else 0
            b = prev[i]
            c = prev[i - 1] if i else 0
            if filt == 1:
                line[i] = (line[i] + a) & 255
            elif filt == 2:
                line[i] = (line[i] + b) & 255
            elif filt == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif filt == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else b if pb <= pc else c
                line[i] = (line[i] + pred) & 255
        prev = line
        if depth == 8:
            pixels += line
        else:
            per_byte, mask = 8 // depth, (1 << depth) - 1
            for x in range(width):
                byte = line[x // per_byte]
                shift = 8 - depth * (x % per_byte + 1)
                pixels.append(byte >> shift & mask)
    alpha = trns.ljust(256, b"\xff")
    return width, height, palette, bytes(pixels), alpha


class Context:
    """Shared state for converters: the data directory and game palette."""

    def __init__(self, data_dir):
        self.data_dir = data_dir
        self._palette = None

    @property
    def palette(self):
        if self._palette is None:
            raw = (self.data_dir / GAME_PALETTE).read_bytes()
            if len(raw) != 768:
                fail(f"{GAME_PALETTE} must be 768 bytes")
            self._palette = [tuple(raw[i:i + 3]) for i in range(0, 768, 3)]
        return self._palette

    def nearest(self, rgb):
        if not hasattr(self, "_exact"):
            self._exact = {}
            for i, c in enumerate(self.palette):
                self._exact.setdefault(c, i)
        if rgb in self._exact:
            return self._exact[rgb]
        best, best_d = 0, None
        for i, c in enumerate(self.palette):
            d = (2 * (c[0] - rgb[0]) ** 2 + 4 * (c[1] - rgb[1]) ** 2
                 + 3 * (c[2] - rgb[2]) ** 2)
            if best_d is None or d < best_d:
                best, best_d = i, d
                if d == 0:
                    break
        return best

    def remap(self, path):
        """Loads a PNG with its pixels mapped to game palette indices.

        Returns (width, height, pixels, transparent) where transparent[i]
        tells whether pixel i is see-through."""
        width, height, pal, pixels, alpha = read_indexed_png(path)
        table = [self.nearest(tuple(pal[i * 3:i * 3 + 3])) if i * 3 < len(pal) else 0
                 for i in range(256)]
        return (width, height, bytes(table[p] for p in pixels),
                [alpha[p] < 128 for p in pixels])


def is_pow2(n):
    return n > 0 and n & (n - 1) == 0


def convert_img(path, ctx):
    width, height, palette, pixels, _ = read_indexed_png(path)
    if width > 0xFFFF or height > 0xFFFF:
        fail(f"{path}: image too large")
    return struct.pack("<HH", width, height) + palette.ljust(768, b"\0") + pixels


def convert_pic(path, ctx):
    width, height, pixels, _ = ctx.remap(path)
    return struct.pack("<HH", width, height) + pixels


def convert_tex(path, ctx):
    width, height, pixels, _ = ctx.remap(path)
    if not (is_pow2(width) and is_pow2(height)) or height > 256:
        fail(f"{path}: textures need power-of-two sizes, at most 256 high")
    columns = bytes(pixels[y * width + x] for x in range(width) for y in range(height))
    return struct.pack("<HH", width, height) + columns


def convert_flt(path, ctx):
    width, height, pixels, _ = ctx.remap(path)
    if (width, height) != (64, 64):
        fail(f"{path}: flats must be 64x64")
    return pixels


def convert_spr(path, ctx):
    width, height, pixels, transparent = ctx.remap(path)
    if height > 254:
        fail(f"{path}: sprites can be at most 254 pixels high")
    header = struct.pack("<HHhh", width, height, width // 2, height)
    columns, offset = [], len(header) + 4 * width
    offsets = []
    for x in range(width):
        col = bytearray()
        y = 0
        while y < height:
            if transparent[y * width + x]:
                y += 1
                continue
            start = y
            while y < height and not transparent[y * width + x]:
                y += 1
            col += bytes((start, y - start))
            col += bytes(pixels[yy * width + x] for yy in range(start, y))
        col.append(0xFF)
        offsets.append(offset)
        offset += len(col)
        columns.append(bytes(col))
    return header + struct.pack(f"<{width}I", *offsets) + b"".join(columns)


def convert_cmap(path, ctx):
    settings = {}
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            key, _, value = line.partition("=")
            settings[key.strip()] = value.strip()
    levels = int(settings.get("levels", 32))
    out = bytearray()
    cache = {}
    for level in range(levels):
        k = (levels - level) / levels
        for r, g, b in ctx.palette:
            rgb = (round(r * k), round(g * k), round(b * k))
            if rgb not in cache:
                cache[rgb] = ctx.nearest(rgb)
            out.append(cache[rgb])
    return bytes(out)


def convert_map(path, ctx):
    try:
        return mapbuild.build(path, ctx.data_dir)
    except mapbuild.MapError as e:
        fail(f"{path}: {e}")


def converter_for(rel):
    """Returns (packed extension, converter) for a source path, or None."""
    parts, ext = rel.parts, rel.suffix.lower()
    top = parts[0] if len(parts) > 1 else ""
    if ext == ".png":
        return {
            "hud": (".pic", convert_pic),
            "textures": (".tex", convert_tex),
            "flats": (".flt", convert_flt),
            "sprites": (".spr", convert_spr),
        }.get(top, (".img", convert_img))
    if ext == ".cmap":
        return (".lmp", convert_cmap)
    if ext == ".json" and top == "maps":
        return (".map", convert_map)
    return None


def collect(data_dir):
    files = {}
    for path in sorted(p for p in data_dir.rglob("*") if p.is_file()):
        rel = path.relative_to(data_dir)
        name = rel.as_posix().lower()
        converter = converter_for(rel)
        if converter:
            name = name[:-len(path.suffix)] + converter[0]
        if not name.isascii():
            fail(f"non-ASCII file name: {name}")
        if len(name) > NAME_MAX:
            fail(f"name longer than {NAME_MAX} bytes: {name}")
        if name in files:
            fail(f"{files[name][0]} and {path} both map to entry {name}")
        files[name] = (path, converter)
    return dict(sorted(files.items()))


def build(output, data_dir):
    files = collect(data_dir)
    ctx = Context(data_dir)
    dir_offset = HEADER.size
    offset = dir_offset + ENTRY.size * len(files)

    directory, blobs = [], []
    for name, (path, converter) in files.items():
        blob = converter[1](path, ctx) if converter else path.read_bytes()
        directory.append(ENTRY.pack(offset, len(blob), name.encode("ascii")))
        blobs.append(blob)
        offset += len(blob)

    # Write to a temporary file first so a failed build never leaves a
    # truncated archive behind.
    tmp = output.with_name(output.name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(HEADER.pack(MAGIC, VERSION, len(files), dir_offset))
        f.writelines(directory)
        f.writelines(blobs)
    tmp.replace(output)
    print(f"mkpak: {output.name}: {len(files)} entries, {offset} bytes")


def list_pak(pak):
    data = pak.read_bytes()
    magic, version, count, dir_offset = HEADER.unpack_from(data)
    if magic != MAGIC:
        fail(f"{pak}: not a PAK file")
    print(f"version {version}, {count} entries")
    for i in range(count):
        offset, size, raw = ENTRY.unpack_from(data, dir_offset + i * ENTRY.size)
        name = raw.split(b"\0", 1)[0].decode("ascii")
        print(f"{offset:10} {size:10}  {name}")


def main(argv):
    if len(argv) == 4 and argv[1] == "build":
        build(Path(argv[2]), Path(argv[3]))
    elif len(argv) == 3 and argv[1] == "list":
        list_pak(Path(argv[2]))
    else:
        fail(__doc__.split("Usage:", 1)[1].rstrip())


if __name__ == "__main__":
    main(sys.argv)
