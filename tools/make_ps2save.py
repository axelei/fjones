#!/usr/bin/env python3
"""Makes what the PlayStation 2's memory card browser shows for the saves.

    python tools/make_ps2save.py OUT_DIR ICON.png

ICON.SYS (the title, the background and the lights) and FJONES.ICN (the 3D
icon: a flat card with the game's icon on both sides). The game copies both to
its folder on the card.
"""

import struct
import sys
from pathlib import Path

from PIL import Image

TITLE = "Frankie Jones 3D"
ICON_NAME = "FJONES.ICN"


def wide(text):
    """The browser's titles are Shift-JIS with full-width letters."""
    out = "".join("\u3000" if c == " " else chr(ord(c) + 0xFEE0) for c in text)
    return out.encode("shift_jis")


def icon_sys():
    title = wide(TITLE)
    second = len(wide("Frankie Jones "))  # where the second line starts
    data = struct.pack("<4sHHII", b"PS2D", 0, second, 0, 0x60)
    for colour in ((40, 10, 10), (40, 10, 10), (0, 0, 0), (0, 0, 0)):  # the corners
        data += struct.pack("<4i", *colour, 0)
    for direction in ((0.5, 0.5, 0.5), (0.0, -0.4, -1.0), (-0.5, -0.5, 0.5)):
        data += struct.pack("<4f", *direction, 0)
    for light in ((0.5, 0.5, 0.5), (0.3, 0.3, 0.3), (0.3, 0.3, 0.3)):
        data += struct.pack("<4f", *light, 0)
    data += struct.pack("<4f", 0.6, 0.6, 0.6, 0)  # ambient
    data += title.ljust(68, b"\0")
    data += ICON_NAME.encode().ljust(64, b"\0") * 3  # as listed, copied and deleted
    data += b"\0" * 512
    assert len(data) == 964
    return data


def icon_model(png):
    image = Image.open(png).convert("RGBA").resize((128, 128), Image.LANCZOS)
    texture = bytearray()
    for r, g, b, a in image.getdata():
        if a < 128:
            r = g = b = 0
        texture += struct.pack("<H", 0x8000 | (b >> 3) << 10 | (g >> 3) << 5 | r >> 3)

    # 4.12 fixed point. Up is -y; the card stands on y = 0.
    one = 4096
    half, height = int(2.2 * one), int(4.4 * one)
    corners = [(-half, -height, 0, 0), (half, -height, one, 0), (-half, 0, 0, one), (half, 0, one, one)]
    vertices = bytearray()
    for normal in (one, -one):  # the front, then the back (mirrored, to read the same)
        order = (0, 1, 2, 2, 1, 3) if normal > 0 else (0, 2, 1, 1, 2, 3)
        for i in order:
            x, y, u, v = corners[i]
            if normal < 0:
                u = one - u
            vertices += struct.pack("<4h4h2h4B", x, y, 0, one, 0, 0, normal, 0, u, v, 128, 128, 128, 128)

    header = struct.pack("<IIIfI", 0x00010000, 1, 0x07, 1.0, 12)
    # One frame of one shape: nothing moves.
    animation = struct.pack("<IIfII", 1, 1, 1.0, 0, 1) + struct.pack("<IIII", 0, 1, 0, 0)
    return header + bytes(vertices) + animation + bytes(texture)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    (out / "ICON.SYS").write_bytes(icon_sys())
    (out / ICON_NAME).write_bytes(icon_model(sys.argv[2]))


if __name__ == "__main__":
    main()
