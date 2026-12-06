#!/usr/bin/env python3
"""Builds and inspects DATA.PAK archives.

Format (all integers little-endian):

    header     16 bytes   magic "FJPK", u32 version, u32 count, u32 dir_offset
    directory  count x 64 bytes, sorted by name:
                          u32 offset, u32 size, char name[56] (NUL-padded)
    data       the files, uncompressed, back to back

Entry names are paths relative to the data directory, lowercase, with '/'
separators, at most 55 bytes of ASCII.

Some source files are converted while packing:

    *.png  ->  *.img   Indexed (palette) PNG to a raw image:
                       u16 width, u16 height, u8 palette[256 * 3] (8-bit RGB),
                       u8 pixels[width * height] (row-major, top to bottom).
                       Palettes with fewer than 256 entries are padded with
                       black.

Usage:
    mkpak.py build OUTPUT DATA_DIR
    mkpak.py list PAK
"""

import struct
import sys
import zlib
from pathlib import Path

MAGIC = b"FJPK"
VERSION = 1
HEADER = struct.Struct("<4sIII")
ENTRY = struct.Struct("<II56s")
NAME_MAX = ENTRY.size - 8 - 1


def read_indexed_png(path):
    """Decodes a non-interlaced, palette-based PNG of bit depth 1, 2, 4 or 8.

    Returns (width, height, palette as RGB bytes, one byte per pixel)."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"mkpak: {path}: not a PNG file")
    pos, idat, palette, header = 8, [], None, None
    while pos < len(data):
        length, tag = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif tag == b"PLTE":
            palette = body
        elif tag == b"IDAT":
            idat.append(body)
        elif tag == b"IEND":
            break

    width, height, depth, color_type, _, _, interlace = header
    if color_type != 3 or palette is None:
        sys.exit(f"mkpak: {path}: must be an indexed (palette) PNG; "
                 "convert it in your editor, e.g. 'Image > Mode > Indexed'")
    if depth not in (1, 2, 4, 8) or interlace:
        sys.exit(f"mkpak: {path}: unsupported bit depth or interlacing")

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
    return width, height, palette, bytes(pixels)


def convert_png(path):
    width, height, palette, pixels = read_indexed_png(path)
    if width > 0xFFFF or height > 0xFFFF:
        sys.exit(f"mkpak: {path}: image too large")
    return (struct.pack("<HH", width, height)
            + palette.ljust(256 * 3, b"\0")
            + pixels)


# Source extension -> (packed extension, converter).
CONVERTERS = {
    ".png": (".img", convert_png),
}


def collect(data_dir):
    files = {}
    for path in sorted(p for p in data_dir.rglob("*") if p.is_file()):
        name = path.relative_to(data_dir).as_posix().lower()
        converter = CONVERTERS.get(path.suffix.lower())
        if converter:
            name = name[:-len(path.suffix)] + converter[0]
        if not name.isascii():
            sys.exit(f"mkpak: non-ASCII file name: {name}")
        if len(name) > NAME_MAX:
            sys.exit(f"mkpak: name longer than {NAME_MAX} bytes: {name}")
        if name in files:
            sys.exit(f"mkpak: {files[name]} and {path} both map to entry {name}")
        files[name] = path
    return dict(sorted(files.items()))


def build(output, data_dir):
    files = collect(data_dir)
    dir_offset = HEADER.size
    offset = dir_offset + ENTRY.size * len(files)

    directory, blobs = [], []
    for name, path in files.items():
        converter = CONVERTERS.get(path.suffix.lower())
        blob = converter[1](path) if converter else path.read_bytes()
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
        sys.exit(f"mkpak: {pak}: not a PAK file")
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
        sys.exit(__doc__.split("Usage:", 1)[1].rstrip())


if __name__ == "__main__":
    main(sys.argv)
