#!/usr/bin/env python3
"""Builds and inspects DATA.PAK archives.

Format (all integers little-endian):

    header     16 bytes   magic "FJPK", u32 version, u32 count, u32 dir_offset
    directory  count x 64 bytes, sorted by name:
                          u32 offset, u32 size, char name[56] (NUL-padded)
    data       the files, uncompressed, back to back

Entry names are paths relative to the data directory, lowercase, with '/'
separators, at most 55 bytes of ASCII.

Usage:
    mkpak.py build OUTPUT DATA_DIR
    mkpak.py list PAK
"""

import struct
import sys
from pathlib import Path

MAGIC = b"FJPK"
VERSION = 1
HEADER = struct.Struct("<4sIII")
ENTRY = struct.Struct("<II56s")
NAME_MAX = ENTRY.size - 8 - 1


def collect(data_dir):
    files = {}
    for path in sorted(p for p in data_dir.rglob("*") if p.is_file()):
        name = path.relative_to(data_dir).as_posix().lower()
        if not name.isascii():
            sys.exit(f"mkpak: non-ASCII file name: {name}")
        if len(name) > NAME_MAX:
            sys.exit(f"mkpak: name longer than {NAME_MAX} bytes: {name}")
        if name in files:
            sys.exit(f"mkpak: names differ only in case: {files[name]} and {path}")
        files[name] = path
    return dict(sorted(files.items()))


def build(output, data_dir):
    files = collect(data_dir)
    dir_offset = HEADER.size
    offset = dir_offset + ENTRY.size * len(files)

    directory, blobs = [], []
    for name, path in files.items():
        blob = path.read_bytes()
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
