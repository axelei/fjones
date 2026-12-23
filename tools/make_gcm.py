#!/usr/bin/env python3
"""Makes a bootable GameCube disc image: the console's disc header, our boot loader
(src/platform/gc_apploader), its file table and the files.

    make_gcm.py --apploader apploader.bin --dol fjones.dol --out fjones.iso FILE...
"""
import argparse
import os
import struct

APPLOADER_AT = 0x2440
FST_AT = 0x7000
DATA_AT = 0x8000
ALIGN = 0x8000
ENTRY = 0x81200000


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--apploader", required=True)
    ap.add_argument("--dol", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--region", choices=("usa", "pal"), default="pal")
    ap.add_argument("files", nargs="*")
    a = ap.parse_args()

    # the program first, then the files, each on a 32 KB boundary
    placed, at = [], DATA_AT
    for path in [a.dol] + a.files:
        size = os.path.getsize(path)
        placed.append((os.path.basename(path).upper(), path, at, size))
        at += (size + ALIGN - 1) // ALIGN * ALIGN
    total = at

    # the file table: the root, an entry for each file (name's offset, start, size), then the names
    files = placed[1:]
    fst = bytearray(struct.pack(">III", 0x01000000, 0, 1 + len(files)))
    names = bytearray()
    for name, _, start, size in files:
        fst += struct.pack(">III", len(names), start, size)
        names += name.encode("ascii") + b"\0"
    fst += names
    assert FST_AT + len(fst) <= DATA_AT and len(fst) <= 992

    image = bytearray(DATA_AT)
    image[0:6] = b"GFJP01" if a.region == "pal" else b"GFJE01"
    struct.pack_into(">I", image, 0x1C, 0xC2339F3D)
    title = b"Frankie Jones 3D"
    image[0x20:0x20 + len(title)] = title
    struct.pack_into(">IIII", image, 0x420, placed[0][2], FST_AT, len(fst), len(fst))
    struct.pack_into(">I", image, 0x458, 2 if a.region == "pal" else 1)  # bi2: the region
    with open(a.apploader, "rb") as f:
        code = f.read()
    code += b"\0" * (-len(code) % 32)
    assert APPLOADER_AT + 32 + len(code) <= FST_AT
    header = b"2026/12/23".ljust(16, b"\0") + struct.pack(">III", ENTRY, len(code), 0)
    image[APPLOADER_AT:APPLOADER_AT + len(header)] = header
    image[APPLOADER_AT + 32:APPLOADER_AT + 32 + len(code)] = code
    image[FST_AT:FST_AT + len(fst)] = fst

    with open(a.out, "wb") as out:
        out.write(image)
        for _, path, start, size in placed:
            assert out.tell() == start
            with open(path, "rb") as f:
                out.write(f.read())
            out.write(b"\0" * (-size % ALIGN))
    print("%s: %d KB" % (a.out, total // 1024))


if __name__ == "__main__":
    main()
