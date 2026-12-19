#!/usr/bin/env python3
"""Builds the player's sprites (Frankie in his Hawaiian shirt) from art/player/ into data/sprites/.

    python tools/build_player_art.py [--swatch OUT.png]

art/player/<animation>/<direction>/frame_NNN.png are PixelLab's export of the character
(92x92, the figure centred on the canvas): idle, walk and attack in south, south-east, east,
north-east and north, and death in south.  The game turns a sprite through eight rotations:
0 faces the viewer, 1 to 3 face the viewer's LEFT (3/4, profile, 3/4 from behind), 4 is the back;
5 to 7 are 3 to 1 mirrored by the engine.  The source has the east side, so 1 to 3 are its
mirror images.  Output, as src/p_enemy.c reads them (player_look_info):

    pl_idle<1-4>_<0-4>, pl_walk<1-4>_<0-4>, pl_attack<1-4>_<0-4>, pl_die<1-7>

Four of the eight frames of idle and walk; the four of the attack that show the aim, the flash and
the recoil, chosen by hand for each direction (the model's flash in south and south-east washes the
whole figure out, so those use the recoil frame instead); seven of the death, skipping the
reference pose and one odd frame.  Every frame is cut to one box, symmetrical about the feet and
ending at the lowest foot, so the figure does not jump about as it turns; death frames are dropped
to the floor.  The colours are fitted to the game palette here (nearest colour, no dithering), so
the player-colour swaps in src/r_main.c act on exactly the shirt's blues.

--swatch OUT.png draws the figure in the 16 colours of r_make_player_colors (a port of it here), to
see them side by side.

The backpack a dead player drops is tools/gen_player_art.py.
"""

import argparse
import colorsys
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import mkpak  # noqa: E402

ROOT = HERE.parent
SRC = ROOT / "art" / "player"
OUT = ROOT / "data" / "sprites"
SIZE = 92
CENTRE = SIZE // 2  # the feet are centred on the canvas edge between columns 45 and 46

# Rotation -> (source direction, mirrored).
ROTATIONS = [("south", False), ("south-east", True), ("east", True), ("north-east", True), ("north", False)]

SAME = [0, 2, 4, 6]
FRAMES = {
    "idle": {d: SAME for d, _ in ROTATIONS},
    "walk": {d: SAME for d, _ in ROTATIONS},
    "attack": {"south": [2, 3, 5, 7], "south-east": [2, 3, 5, 7], "east": [3, 4, 5, 7],
               "north-east": [3, 5, 6, 8], "north": [3, 4, 5, 7]},
}
DEATH = [1, 2, 3, 5, 6, 7, 8]

def player_colors():
    """The 16 player colours, read from src/r_main.c (hue turn, saturation and brightness factors)."""
    text = (ROOT / "src" / "r_main.c").read_text(encoding="utf-8")
    body = text[text.index("player_colors[NUM_PLAYER_COLORS] = {"):]
    body = body[:body.index("};")]
    found = re.findall(r"\{\s*(\d+),\s*([0-9.]+),\s*([0-9.]+)\s*\}", body)
    colors = [(int(a), float(b), float(c)) for a, b, c in found]
    assert len(colors) == 16, colors
    return colors


PLAYER_COLORS = player_colors()


def load(anim, direction, index):
    im = mkpak.read_png(SRC / anim / direction / f"frame_{index:03d}.png")
    assert (im.width, im.height) == (SIZE, SIZE), (anim, direction, index)
    return im.rgba


def mirrored(rgba):
    return [rgba[y * SIZE + SIZE - 1 - x] for y in range(SIZE) for x in range(SIZE)]


def opaque_box(rgba):
    xs = [x for y in range(SIZE) for x in range(SIZE) if rgba[y * SIZE + x][3] >= 128]
    ys = [y for y in range(SIZE) for x in range(SIZE) if rgba[y * SIZE + x][3] >= 128]
    return min(xs), min(ys), max(xs), max(ys)


def turned(index, c, k):
    """What r_make_player_colors does to palette entry `index` (rgb c) for player colour k: its new rgb target."""
    r, g, b = (v / 255.0 for v in c)
    mx, mn = max(r, g, b), min(r, g, b)
    d = mx - mn
    h = 0.0
    s = d / mx if mx > 0 else 0.0
    if d > 0:
        if mx == r:
            h = 60.0 * ((g - b) / d)
        elif mx == g:
            h = 60.0 * (2 + (b - r) / d)
        else:
            h = 60.0 * (4 + (r - g) / d)
        if h < 0:
            h += 360
    if k == 0 or s < 0.25 or h < 170 or h > 270:
        return None
    shift, sat, val = PLAYER_COLORS[k]
    h = (h + shift) % 360
    s = min(1.0, s * sat)
    mx *= val
    r2, g2, b2 = colorsys.hsv_to_rgb(h / 360.0, s, mx)
    return int(r2 * 255), int(g2 * 255), int(b2 * 255)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--swatch", help="also write a picture of the figure in the 16 player colours")
    args = ap.parse_args()
    ctx = mkpak.Context(ROOT / "data")
    palette = ctx.palette

    # What goes into which sprite: (name, rgba of the full canvas, upright?)
    jobs = []
    for anim, tables in FRAMES.items():
        for rot, (direction, flip) in enumerate(ROTATIONS):
            for n, index in enumerate(tables[direction], 1):
                rgba = load(anim, direction, index)
                jobs.append((f"pl_{anim}{n}_{rot}", mirrored(rgba) if flip else rgba, True))
    for n, index in enumerate(DEATH, 1):
        jobs.append((f"pl_die{n}", load("death", "south", index), False))

    # One box for everything: as wide as the widest figure either side of the feet, from the highest
    # point to the lowest foot of the upright frames.
    top = SIZE
    base = 0
    half = 0
    for _, rgba, upright in jobs:
        x0, y0, x1, y1 = opaque_box(rgba)
        top = min(top, y0)
        if upright:
            base = max(base, y1)
        half = max(half, CENTRE - x0, x1 + 1 - CENTRE)
    height = base + 1 - top
    print(f"box {2 * half} x {height}, from row {top} to the lowest foot at row {base}")

    OUT.mkdir(parents=True, exist_ok=True)
    kept = {}
    for name, rgba, upright in jobs:
        x0, y0, x1, y1 = opaque_box(rgba)
        drop = 0 if upright else base - y1  # a body that fell lies on the floor
        out = [(0, 0, 0, 0)] * (2 * half * height)
        index_out = bytearray(2 * half * height)
        for y in range(height):
            sy = top + y - drop
            if not 0 <= sy < SIZE:
                continue
            for x in range(2 * half):
                sx = CENTRE - half + x
                if not 0 <= sx < SIZE:
                    continue
                p = rgba[sy * SIZE + sx]
                if p[3] >= 128:
                    i = ctx.nearest(p[:3])
                    index_out[y * 2 * half + x] = i
                    out[y * 2 * half + x] = palette[i] + (255,)
        mkpak.write_png(OUT / f"{name}.png", 2 * half, height, out)
        kept[name] = (index_out, [p[3] for p in out])
    print(len(jobs), "sprites written to", OUT)

    if args.swatch:
        swatch(kept, palette, args.swatch, 2 * half, height)


def swatch(kept, palette, path, w, h):
    """The figure (south, east-facing 3/4 and from behind, idle) in each of the 16 colours."""
    views = ["pl_idle1_0", "pl_idle1_2", "pl_idle1_4", "pl_attack3_2"]
    scale = 2
    cell_w, cell_h = w * scale, h * scale
    cols = 4
    rows = 16 // cols
    sheet_w = cols * cell_w * len(views) // 2  # two views a cell pair
    per_row = 2
    sheet_w = cols * per_row * cell_w
    sheet_h = rows * ((len(views) + per_row - 1) // per_row) * cell_h
    px = [(40, 40, 48, 255)] * (sheet_w * sheet_h)
    for k in range(16):
        table = []
        for i, c in enumerate(palette):
            t = turned(i, c, k)
            table.append(i if t is None else ctx_nearest(palette, t))
        gx, gy = k % cols, k // cols
        for v, name in enumerate(views):
            idx, alpha = kept[name]
            vx, vy = v % per_row, v // per_row
            ox = (gx * per_row + vx) * cell_w
            oy = (gy * ((len(views) + per_row - 1) // per_row) + vy) * cell_h
            for y in range(cell_h):
                for x in range(cell_w):
                    j = (y // scale) * w + x // scale
                    if alpha[j]:
                        px[(oy + y) * sheet_w + ox + x] = palette[table[idx[j]]] + (255,)
    mkpak.write_png(Path(path), sheet_w, sheet_h, px)
    print("swatch written to", path)


def ctx_nearest(palette, rgb):
    """Nearest game palette entry, as src/r_main.c measures it (3, 4, 2 on red, green, blue)."""
    best, best_d = 0, 1 << 30
    for i, c in enumerate(palette):
        d = 3 * (rgb[0] - c[0]) ** 2 + 4 * (rgb[1] - c[1]) ** 2 + 2 * (rgb[2] - c[2]) ** 2
        if d < best_d:
            best, best_d = i, d
    return best


if __name__ == "__main__":
    main()
