#!/usr/bin/env python3
"""Picks the 16 player colours (the table in src/r_main.c) for the shirt of the player sprites.

    python tools/pick_player_colors.py [--min-val 0.7]

r_make_player_colors turns the blues of the player sprites (hue 170-270, saturation 0.25 or more):
for each colour, how far the hue turns and what saturation and brightness are multiplied by.  This
tries 324 such turns on the shirt's actual colours (the palette entries the pl_* sprites use for it,
weighted by how many pixels), takes the first (the shirt as drawn) and then, one at a time, the one
farthest from all those already taken (CIE Lab), and only among those that stay well away from the
trousers and the skin, so no shirt melts into the person.  Prints the table to paste into
src/r_main.c and the smallest distance between two of the colours.

Run tools/build_player_art.py first (it makes the sprites this reads).
"""

import colorsys
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import mkpak  # noqa: E402

ROOT = HERE.parent
SPRITES = ROOT / "data" / "sprites"
MIN_FROM_FIXED = 28  # Lab distance a shirt must keep from the trousers and from the skin


def lab(rgb):
    def lin(v):
        v /= 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = (lin(v) for v in rgb)
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883

    def f(t):
        return t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116
    return 116 * f(y) - 16, 500 * (f(x) - f(y)), 200 * (f(y) - f(z))


def dist(a, b):
    return math.dist(a, b)


def hsv(c):
    h, s, v = colorsys.rgb_to_hsv(*(x / 255.0 for x in c))
    return h * 360, s, v


def turn(c, shift, sat, val):
    h, s, v = hsv(c)
    h = (h + shift) % 360
    r, g, b = colorsys.hsv_to_rgb(h / 360.0, min(1.0, s * sat), v * val)
    return int(r * 255), int(g * 255), int(b * 255)


def main():
    min_val = 0.0
    if "--min-val" in sys.argv:
        min_val = float(sys.argv[sys.argv.index("--min-val") + 1])  # (leave out the dark shirts: they read as black in a dim level)
    ctx = mkpak.Context(ROOT / "data")
    palette = ctx.palette
    shirt = {}  # palette entry -> pixels
    trousers = {}
    for path in sorted(SPRITES.glob("pl_*.png")):
        im = mkpak.read_png(path)
        for y in range(im.height):
            for x in range(im.width):
                p = im.rgba[y * im.width + x]
                if p[3] < 128:
                    continue
                h, s, v = hsv(p[:3])
                i = ctx.nearest(p[:3])
                if s >= 0.25 and 170 <= h <= 270:
                    shirt[i] = shirt.get(i, 0) + 1
                elif 25 <= h <= 65 and 0.2 <= s <= 0.7 and 0.3 <= v <= 0.8 and y > im.height * 0.55:
                    trousers[i] = trousers.get(i, 0) + 1
    if not shirt:
        sys.exit("no shirt pixels found: run tools/build_player_art.py first")

    def mean_lab(colors, weights):
        total = sum(weights)
        parts = [lab(c) for c in colors]
        return tuple(sum(p[k] * w for p, w in zip(parts, weights)) / total for k in range(3))

    fixed = [mean_lab([palette[i] for i in trousers], list(trousers.values())), lab((207, 105, 68)), lab((244, 175, 116))]

    def shirt_lab(shift, sat, val):
        colors, weights = [], []
        for i, n in shirt.items():
            colors.append(palette[mkpak_nearest(ctx, turn(palette[i], shift, sat, val))])
            weights.append(n)
        return mean_lab(colors, weights)

    options = []
    for shift in range(0, 360, 10):
        for sat in (1.0, 0.6, 0.3):
            for val in (1.0, 0.7, 0.45):
                if val < min_val:
                    continue
                options.append(((shift, sat, val), shirt_lab(shift, sat, val)))
    chosen = [((0, 1.0, 1.0), shirt_lab(0, 1.0, 1.0))]
    usable = [o for o in options if all(dist(o[1], f) >= MIN_FROM_FIXED for f in fixed)]
    print(f"{len(usable)} of {len(options)} turns keep {MIN_FROM_FIXED} from the trousers and the skin")
    while len(chosen) < 16:
        best = max(usable, key=lambda o: min(dist(o[1], c[1]) for c in chosen))
        chosen.append(best)
        usable.remove(best)
    low = min(dist(a[1], b[1]) for i, a in enumerate(chosen) for b in chosen[:i])
    print(f"smallest distance between two shirts: {low:.1f}")
    print("static const struct { ... } player_colors[NUM_PLAYER_COLORS] = {")
    for i in range(0, 16, 4):
        print("    " + " ".join("{ %d, %.2g, %.2g }," % c[0] for c in chosen[i:i + 4]))
    print("};")


def mkpak_nearest(ctx, rgb):
    """The nearest entry the way src/r_main.c measures it (3, 4, 2 on red, green, blue)."""
    best, best_d = 0, 1 << 30
    for i, c in enumerate(ctx.palette):
        d = 3 * (rgb[0] - c[0]) ** 2 + 4 * (rgb[1] - c[1]) ** 2 + 2 * (rgb[2] - c[2]) ** 2
        if d < best_d:
            best, best_d = i, d
    return best


if __name__ == "__main__":
    main()
