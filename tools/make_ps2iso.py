#!/usr/bin/env python3
"""Writes a PlayStation 2 disc image.

    python tools/make_ps2iso.py OUT.iso GAME.ELF [FILE ...]

The image is a plain ISO 9660 disc: SYSTEM.CNF, which tells the console what
to run, the program, and the other files, all in the root directory under
their own names in capitals.
"""

import struct
import sys
import time
from pathlib import Path

SECTOR = 2048
BOOT_NAME = "FJONES.ELF"
VOLUME = "FRANKIE_JONES"


def both16(v):
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v):
    return struct.pack("<I", v) + struct.pack(">I", v)


def sectors(size):
    return (size + SECTOR - 1) // SECTOR


def record(name, sector, size, stamp, directory=False):
    """One entry of a directory. name is bytes: b"\\0" and b"\\1" stand for . and .."""
    length = 33 + len(name)
    length += length & 1
    return (bytes((length, 0)) + both32(sector) + both32(size) + stamp +
            bytes((2 if directory else 0, 0, 0)) + both16(1) +
            bytes((len(name),)) + name).ljust(length, b"\0")


def check_name(name):
    stem, _, ext = name.partition(".")
    ok = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
    if not stem or len(stem) > 8 or len(ext) > 3 or set(stem + ext) - ok:
        sys.exit(f"make_ps2iso: {name}: the disc takes names of 8 and 3 letters, digits or _")


def build(output, files):
    """files: {name on the disc: bytes or Path}."""
    for name in files:
        check_name(name)
    now = time.gmtime()
    stamp = bytes((now.tm_year - 1900, now.tm_mon, now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec, 0))
    date = time.strftime("%Y%m%d%H%M%S00", now).encode() + b"\0"
    no_date = b"0" * 16 + b"\0"

    # 16 empty sectors, the two volume descriptors, the two path tables, the
    # root directory, then the files.
    little, big, root = 18, 19, 20
    sizes = {name: len(data) if isinstance(data, bytes) else data.stat().st_size
             for name, data in files.items()}
    names = sorted(files)
    # A directory entry never crosses a sector.
    entry_sizes = [len(record(f"{n};1".encode(), 0, 0, stamp)) for n in names]
    root_sectors, used = 1, 2 * 34
    for n in entry_sizes:
        if used + n > SECTOR:
            root_sectors, used = root_sectors + 1, 0
        used += n
    place, at = {}, root + root_sectors
    for name in names:
        place[name] = at
        at += sectors(sizes[name])
    total = at

    directory = bytearray()
    directory += record(b"\0", root, root_sectors * SECTOR, stamp, True)
    directory += record(b"\1", root, root_sectors * SECTOR, stamp, True)
    for name in names:
        entry = record(f"{name};1".encode(), place[name], sizes[name], stamp)
        if len(directory) % SECTOR + len(entry) > SECTOR:
            directory += b"\0" * (SECTOR - len(directory) % SECTOR)
        directory += entry
    directory = directory.ljust(root_sectors * SECTOR, b"\0")

    def path_table(order):
        return struct.pack(order + "BBIH", 1, 0, root, 1) + b"\0\0"

    table_size = len(path_table("<"))
    pvd = b"".join((
        b"\1CD001\1\0",
        b"PLAYSTATION".ljust(32), VOLUME.encode().ljust(32), b"\0" * 8,
        both32(total), b"\0" * 32, both16(1), both16(1), both16(SECTOR),
        both32(table_size), struct.pack("<II", little, 0), struct.pack(">II", big, 0),
        record(b"\0", root, root_sectors * SECTOR, stamp, True),
        b" " * 128, b" " * 128, b" " * 128, b"PLAYSTATION".ljust(128),
        b" " * 37, b" " * 37, b" " * 37,
        date, date, no_date, date, b"\1\0",
    )).ljust(SECTOR, b"\0")

    with open(output, "wb") as f:
        f.write(b"\0" * 16 * SECTOR)
        f.write(pvd)
        f.write(b"\xffCD001\1".ljust(SECTOR, b"\0"))
        f.write(path_table("<").ljust(SECTOR, b"\0"))
        f.write(path_table(">").ljust(SECTOR, b"\0"))
        f.write(directory)
        for name in names:
            data = files[name] if isinstance(files[name], bytes) else files[name].read_bytes()
            f.write(data.ljust(sectors(len(data)) * SECTOR, b"\0"))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    output, elf = Path(sys.argv[1]), Path(sys.argv[2])
    cnf = f"BOOT2 = cdrom0:\\{BOOT_NAME};1\r\nVER = 1.00\r\nVMODE = NTSC\r\n"
    files = {"SYSTEM.CNF": cnf.encode("ascii"), BOOT_NAME: elf}
    for path in map(Path, sys.argv[3:]):
        files[path.name.upper()] = path
    build(output, files)
    print(f"make_ps2iso: {output.name}: {output.stat().st_size} bytes")


if __name__ == "__main__":
    main()
