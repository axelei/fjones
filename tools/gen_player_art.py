#!/usr/bin/env python3
"""Stand-in art for what a dead player drops in a network game: a backpack.

    python tools/gen_player_art.py

Writes data/sprites/p_backpack.png, a small olive pack drawn here until there is real art (drop a PNG
of the same name over it and nothing else needs to change).  The players themselves are
tools/build_player_art.py, from the PixelLab frames in art/player/.
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mkpak  # noqa: E402

SPRITES = Path(__file__).resolve().parent.parent / "data" / "sprites"

def backpack():
    """A 14x16 pack seen from the side, drawn on a transparent ground."""
    w, hgt = 14, 16
    px = [(0, 0, 0, 0)] * (w * hgt)

    def put(x, y, c):
        if 0 <= x < w and 0 <= y < hgt:
            px[y * w + x] = c + (255,)

    def box(x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                put(x, y, c)

    edge, body, light, dark, strap, metal = (24, 28, 16), (88, 104, 52), (122, 140, 72), (58, 70, 34), (46, 40, 32), (200, 190, 120)
    box(1, 2, 12, 15, edge)                  # outline
    box(2, 3, 11, 14, body)                  # the pack
    box(2, 3, 11, 4, light)                  # lit top
    box(2, 13, 11, 14, dark)                 # shadowed bottom
    box(1, 0, 12, 1, edge)                   # the roll on top
    box(2, 0, 11, 1, dark)
    box(2, 0, 11, 0, light)
    box(3, 7, 10, 11, dark)                  # front pocket
    box(3, 7, 10, 7, edge)
    box(4, 8, 9, 8, light)
    box(6, 6, 7, 8, metal)                   # buckle
    put(6, 7, edge)
    put(7, 7, edge)
    box(2, 5, 2, 12, strap)                  # straps
    box(11, 5, 11, 12, strap)
    return px, w, hgt


def main():
    SPRITES.mkdir(parents=True, exist_ok=True)
    px, w, h = backpack()
    mkpak.write_png(SPRITES / "p_backpack.png", w, h, px)
    print("the backpack written to", SPRITES)


if __name__ == "__main__":
    main()
