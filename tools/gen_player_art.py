#!/usr/bin/env python3
"""Stand-in art for the players of a network game, until there is real art.

    python tools/gen_player_art.py

Writes into data/sprites/:
  pl_idle*, pl_walk*, pl_attack*, pl_die*: the mutant cop's frames with the cap
      made dark hair and the red eyes made skin, so a player does not look like a
      cop. The uniform stays blue on purpose: the 16 player colours turn the
      blues (r_make_player_colors in src/r_main.c).
  p_backpack.png: what a dead player drops, a small olive pack drawn here.

Real art replaces them: drop the PNGs over these (same names and sizes) and
nothing else needs to change; src/p_enemy.c reads the frames by name.
"""

import colorsys
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mkpak  # noqa: E402

SPRITES = Path(__file__).resolve().parent.parent / "data" / "sprites"

ANIMS = (("idle", 4, True), ("walk", 4, True), ("attack", 4, True), ("die", 7, False))
HEAD_DEATH_FRAMES = 2  # the first death frames still stand up; later ones lie down


def hsv(p):
    h, s, v = colorsys.rgb_to_hsv(p[0] / 255, p[1] / 255, p[2] / 255)
    return h * 360, s, v


def hair(v):
    """Dark brown, brighter where the cap was brighter."""
    t = min(1.0, v / 0.55)
    return (int(18 + 70 * t), int(11 + 44 * t), int(8 + 30 * t))


def skin(v):
    t = min(1.0, v / 0.8)
    return (int(120 + 90 * t), int(70 + 62 * t), int(48 + 46 * t))


def remake(img, head, rot):
    """The frame with its head made over (when `head`) and the badges gold."""
    out = list(img.rgba)
    rows = [y for y in range(img.height) if any(img.rgba[y * img.width + x][3] for x in range(img.width))]
    top, bottom = rows[0], rows[-1]
    span = bottom - top
    cap_end = top + int(span * (0.22 if rot >= 3 else 0.17))  # the cap; from behind it is the whole back of the head
    shade_end = top + int(span * 0.24)  # the peak's shadow
    eyes_end = top + int(span * 0.36)
    for y in range(img.height):
        for x in range(img.width):
            p = img.rgba[y * img.width + x]
            if p[3] == 0:
                continue
            h, s, v = hsv(p)
            if s > 0.55 and 10 <= h <= 50 and v > 0.5:  # the orange badges and cap buttons: gold
                out[y * img.width + x] = (min(255, p[0] + 20), min(255, int(p[1] * 1.25)), p[2] // 2, p[3])
                continue
            if not head or y > eyes_end:
                continue
            if (h < 15 or h > 340) and s > 0.5 and v > 0.45:  # red eyes: skin
                out[y * img.width + x] = skin(v) + (p[3],)
            elif y <= cap_end and 150 <= h <= 280 and s > 0.04 or y <= shade_end and v < 0.2:  # the cap: hair
                out[y * img.width + x] = hair(v) + (p[3],)
    return out, img.width, img.height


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
    count = 0
    for name, frames, rotates in ANIMS:
        for f in range(1, frames + 1):
            for r in range(5 if rotates else 1):
                src = SPRITES / (f"cop_{name}{f}_{r}.png" if rotates else f"cop_{name}{f}.png")
                img = mkpak.read_png(src)
                head = name != "die" or f <= HEAD_DEATH_FRAMES
                px, w, h = remake(img, head, r)
                dst = SPRITES / src.name.replace("cop_", "pl_", 1)
                mkpak.write_png(dst, w, h, px)
                count += 1
    px, w, h = backpack()
    mkpak.write_png(SPRITES / "p_backpack.png", w, h, px)
    print(f"{count} player frames and the backpack written to {SPRITES}")


if __name__ == "__main__":
    main()
