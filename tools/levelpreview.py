#!/usr/bin/env python3
"""Draws a picture of a level, to look at it and comment on it.

    python tools/levelpreview.py data/maps/level05.json        # previews/level05.png
    python tools/levelpreview.py --all                         # every data/maps/*.json
    python tools/levelpreview.py level05.json -o out.png --scale 1.5 --heights
    python tools/levelpreview.py --svg data/maps/level05.json  # previews/level05.svg

With --svg it is a page to open in a browser instead: search for a sector, a
tag or a thing, click through from a switch to what it moves (see levelsvg.py).

The picture is made from the JSON source (not the .map), is a top-down plan
with north up, and is for people: it is never part of the game and is not
kept in git (previews/ is ignored); make it again whenever you like.

To refer to places in comments:
  - a grid of 512 map units, its lines labelled with the coordinates and
    every square named like a spreadsheet cell (column letters from the left,
    row numbers from the top): "D3", "the door in F7";
  - rulers on all four sides in map units (x along the top and bottom, y
    on both sides), every 128 with a number every 256;
  - the sector number (S12) of each sector big enough, so "S12" is the one
    at position 12 in the JSON's "sectors" list, and "T3" its tag;
  - things numbered in a list in the picture's margin when there are not
    too many, otherwise just drawn.

What is drawn:
  sectors   shaded by floor height (lighter = higher), green-tinted where the
            ceiling is the sky; doors orange (red/yellow outline for locks),
            lifts cyan, moving floors/ceilings purple, hazard floors red,
            secret areas get a green outline, hidden/breakable doors a
            dashed green one; switches and buttons are marked S/B with
            their tag;
  things    player (green arrow), exit (white square), keycards, monsters
            (red, with a letter; turrets are squares, the boss is big),
            health (green +), ammo and weapons (blue), treasure (yellow),
            power-ups (magenta), barrels (orange), scenery (small grey dots).
"""

import argparse
import json
import math
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
MAPS = ROOT / "data" / "maps"
OUT = ROOT / "previews"

GRID = 512  # the labelled squares, map units

MONSTERS = {
    "zombie": "Z", "cop": "C", "dog": "D", "cyborg": "Y", "cyborgred": "R", "gazer": "G",
    "beast": "B", "beastgrey": "b", "goblin": "g", "goblinred": "r", "charger": "H",
    "turret": "t", "turretsmg": "m", "turretgren": "n", "demon": "X",
}
TURRETS = {"turret", "turretsmg", "turretgren"}
HEALTH = {"turkey", "beer"}
AMMO = {"clip", "shells", "grenades", "plasmapack"}
WEAPONS = {"shotgun", "smg", "plasmagun", "glauncher"}
TREASURE = {"bills", "coins", "moneybag", "goldbar"}
POWERUPS = {"berserker", "lifeforce", "boots"}
KEYS = {"redcard": (230, 40, 40), "yellowcard": (240, 220, 40), "bluecard": (70, 110, 245)}
PUZZLE = {"barrel": (240, 140, 30)}
LIGHTS = {"lamp", "lamppulse", "firebarrelpulse", "candlespulse"}


def font(size, bold=False):
    for name in ("consolab.ttf" if bold else "consola.ttf", "DejaVuSansMono-Bold.ttf" if bold
                 else "DejaVuSansMono.ttf", "arial.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def points(poly):
    return [(p[0], p[1]) for p in poly]


def edge_attrs(poly):
    """[(p, q, attrs)] for the edges of a polygon: the attributes of an edge
    are the third element of the point it starts from."""
    n = len(poly)
    out = []
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        out.append(((a[0], a[1]), (b[0], b[1]), a[2] if len(a) > 2 else {}))
    return out


def loops(sector):
    """The outer polygon and the holes, as raw point lists."""
    outer = sector["poly"]
    holes = []
    for h in sector.get("holes", []):
        holes.append(h["poly"] if isinstance(h, dict) else h)
    return outer, holes


def shade(floor, lo, hi, outdoor, light):
    t = 0.5 if hi == lo else (floor - lo) / (hi - lo)
    v = 70 + t * 120
    v *= 0.85 + 0.3 * (light / 255)
    r, g, b = v * 0.95, v, v * 1.05
    if outdoor:
        r, g, b = r * 0.8, g * 1.05, b * 0.8
    return tuple(int(max(0, min(255, c))) for c in (r, g, b))


def sector_color(s, lo, hi):
    kind = s.get("type")
    lock = s.get("lock")
    if s.get("damage"):
        return (190, 50, 40)
    if kind == "door":
        return {"red": (200, 60, 50), "yellow": (210, 190, 50), "blue": (60, 90, 210)}.get(lock, (225, 150, 50))
    if kind == "lift":
        return (60, 190, 210)
    if kind in ("floor", "ceiling"):
        return (160, 100, 210)
    return shade(s.get("floor", 0), lo, hi, s.get("ceiltex") == "sky", s.get("light", 160))


def dashed(draw, p, q, color, width, dash=6):
    length = math.hypot(q[0] - p[0], q[1] - p[1])
    if length == 0:
        return
    n = int(length // dash)
    for i in range(0, n, 2):
        t0, t1 = i * dash / length, min(1, (i + 1) * dash / length)
        draw.line([(p[0] + (q[0] - p[0]) * t0, p[1] + (q[1] - p[1]) * t0),
                   (p[0] + (q[0] - p[0]) * t1, p[1] + (q[1] - p[1]) * t1)], fill=color, width=width)


def render(path, out, scale=None, max_px=2600, heights=False):
    src = json.loads(Path(path).read_text(encoding="utf-8"))
    defaults = src.get("defaults", {})
    sectors = [{**defaults, **s} for s in src["sectors"]]
    things = src.get("things", [])

    xs = [p[0] for s in sectors for p in s["poly"]]
    ys = [p[1] for s in sectors for p in s["poly"]]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    w, h = x1 - x0, y1 - y0
    if scale is None:
        scale = max(0.4, min(2.5, max_px / max(w, h, 1)))
    margin, top, bottom = 56, 78, 150
    iw, ih = int(w * scale) + 2 * margin, int(h * scale) + top + bottom

    def X(x):
        return margin + (x - x0) * scale

    def Y(y):
        return top + (y1 - y) * scale

    img = Image.new("RGB", (iw, ih), (24, 26, 30))
    d = ImageDraw.Draw(img)
    f_small, f_med, f_big = font(11), font(13, True), font(20, True)

    floors = [s.get("floor", 0) for s in sectors]
    lo, hi = min(floors), max(floors)

    # Sectors, each through a mask so that holes show what is under them.
    for s in sectors:
        outer, holes = loops(s)
        px = [(X(p[0]), Y(p[1])) for p in outer]
        bx0, by0 = int(min(p[0] for p in px)) - 1, int(min(p[1] for p in px)) - 1
        bx1, by1 = int(max(p[0] for p in px)) + 2, int(max(p[1] for p in px)) + 2
        mask = Image.new("L", (bx1 - bx0, by1 - by0), 0)
        md = ImageDraw.Draw(mask)
        md.polygon([(x - bx0, y - by0) for x, y in px], fill=255)
        for hole in holes:
            md.polygon([(X(p[0]) - bx0, Y(p[1]) - by0) for p in hole], fill=0)
        img.paste(Image.new("RGB", mask.size, sector_color(s, lo, hi)), (bx0, by0), mask)

    # Grid, over the sectors but under the lines and things.
    gx0 = math.floor(x0 / GRID) * GRID
    gy0 = math.floor(y0 / GRID) * GRID
    overlay = Image.new("RGBA", img.size, (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    gx = gx0
    while gx <= x1 + GRID:
        for sub in range(4):
            xx = gx + sub * GRID // 4
            if x0 <= xx <= x1:
                od.line([(X(xx), Y(y0)), (X(xx), Y(y1))],
                        fill=(255, 255, 255, 120 if sub == 0 else 28), width=1)
        gx += GRID
    gy = gy0
    while gy <= y1 + GRID:
        for sub in range(4):
            yy = gy + sub * GRID // 4
            if y0 <= yy <= y1:
                od.line([(X(x0), Y(yy)), (X(x1), Y(yy))],
                        fill=(255, 255, 255, 120 if sub == 0 else 28), width=1)
        gy += GRID
    img.paste(Image.alpha_composite(img.convert("RGBA"), overlay).convert("RGB"))
    d = ImageDraw.Draw(img)

    # Square names ("D3"): columns A.. from the left, rows 1.. from the top.
    cols = int(math.ceil((x1 - gx0) / GRID))
    rows = int(math.ceil((y1 - gy0) / GRID))
    top_row_y = gy0 + rows * GRID
    for c in range(cols):
        for r in range(rows):
            name = (chr(65 + c) if c < 26 else chr(65 + c // 26 - 1) + chr(65 + c % 26)) + str(r + 1)
            cx, cy = gx0 + c * GRID, top_row_y - r * GRID
            px, py = X(max(cx, x0)) + 3, Y(min(cy, y1)) + 2
            d.text((px, py), name, fill=(255, 255, 255, 255), font=f_med, stroke_width=2,
                   stroke_fill=(0, 0, 0))

    # Lines of the sectors.
    secret_edges, specials = [], []
    for i, s in enumerate(sectors):
        outer, holes = loops(s)
        kind = s.get("type")
        if s.get("secret"):
            color, width = (60, 240, 90), 3
        elif s.get("hidden") or s.get("breakable"):
            color, width = (60, 240, 90), 2
        elif kind == "door":
            color, width = {"red": (255, 70, 60), "yellow": (255, 235, 60), "blue": (80, 120, 255)}.get(s.get("lock"),
                                                                              (255, 170, 60)), 2
        else:
            color, width = (12, 12, 14), 1
        for poly in [outer] + holes:
            for p, q, at in edge_attrs(poly):
                a, b = (X(p[0]), Y(p[1])), (X(q[0]), Y(q[1]))
                if s.get("hidden") or s.get("breakable"):
                    dashed(d, a, b, color, width)
                else:
                    d.line([a, b], fill=color, width=width)
                for key in ("switch", "button"):
                    if key in at:
                        specials.append(((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, key[0].upper(), at[key]))

    for mx, my, letter, tag in specials:
        d.ellipse([mx - 8, my - 8, mx + 8, my + 8], fill=(240, 60, 200), outline=(0, 0, 0))
        d.text((mx - 4, my - 7), letter, fill=(0, 0, 0), font=f_small)
        d.text((mx + 9, my - 6), f"T{tag}", fill=(255, 150, 230), font=f_small, stroke_width=2,
               stroke_fill=(0, 0, 0))

    # Sector labels: number, tag, floor height.
    for i, s in enumerate(sectors):
        outer = s["poly"]
        bx0, bx1 = min(p[0] for p in outer), max(p[0] for p in outer)
        by0, by1 = min(p[1] for p in outer), max(p[1] for p in outer)
        pw, ph = (bx1 - bx0) * scale, (by1 - by0) * scale
        if pw < 46 or ph < 18:
            continue
        label = f"S{i}"
        if s.get("tag"):
            label += f" T{s['tag']}"
        if heights or s.get("type") in ("door", "lift", "floor", "ceiling"):
            label += f"\n{s.get('floor', 0)}"
            if s.get("type") in ("door", "floor", "ceiling"):
                label += f"/{s.get('ceil', '')}"
        cx, cy = X((bx0 + bx1) / 2), Y((by0 + by1) / 2)
        d.multiline_text((cx, cy), label, fill=(240, 240, 240), font=f_small, anchor="mm",
                         align="center", stroke_width=2, stroke_fill=(0, 0, 0))

    # Things.
    counts = {}
    hp_note = {}
    for t in things:
        name = t["type"]
        x, y = X(t["x"]), Y(t["y"])
        ang = math.radians(t.get("angle", 0))
        counts[name] = counts.get(name, 0) + 1
        if name == "player":
            d.polygon([(x + 12 * math.cos(ang), y - 12 * math.sin(ang)),
                       (x + 8 * math.cos(ang + 2.5), y - 8 * math.sin(ang + 2.5)),
                       (x + 8 * math.cos(ang - 2.5), y - 8 * math.sin(ang - 2.5))],
                      fill=(60, 255, 90), outline=(0, 0, 0))
            d.text((x + 12, y - 22), "START", fill=(60, 255, 90), font=f_med, stroke_width=2,
                   stroke_fill=(0, 0, 0))
        elif name == "exit":
            d.rectangle([x - 9, y - 9, x + 9, y + 9], fill=(250, 250, 250), outline=(0, 0, 0), width=2)
            d.text((x, y), "E", fill=(0, 0, 0), font=f_med, anchor="mm")
        elif name in KEYS:
            d.polygon([(x, y - 9), (x + 8, y), (x, y + 9), (x - 8, y)], fill=KEYS[name], outline=(0, 0, 0))
        elif name in MONSTERS:
            big = name == "demon"
            r = 14 if big else 7
            if name in TURRETS:
                d.rectangle([x - r, y - r, x + r, y + r], fill=(200, 40, 40), outline=(0, 0, 0))
            else:
                d.ellipse([x - r, y - r, x + r, y + r], fill=(235, 50, 50), outline=(0, 0, 0))
            d.text((x, y), MONSTERS[name], fill=(255, 255, 255), font=f_small, anchor="mm")
        elif name in HEALTH:
            d.rectangle([x - 6, y - 2, x + 6, y + 2], fill=(60, 230, 90), outline=(0, 0, 0))
            d.rectangle([x - 2, y - 6, x + 2, y + 6], fill=(60, 230, 90), outline=(0, 0, 0))
            d.rectangle([x - 5, y - 1, x + 5, y + 1], fill=(60, 230, 90))
        elif name in AMMO:
            d.rectangle([x - 5, y - 5, x + 5, y + 5], fill=(70, 130, 255), outline=(0, 0, 0))
        elif name in WEAPONS:
            d.regular_polygon((x, y, 9), 5, fill=(90, 160, 255), outline=(0, 0, 0))
        elif name in TREASURE:
            d.ellipse([x - 4, y - 4, x + 4, y + 4], fill=(250, 210, 40), outline=(0, 0, 0))
        elif name in POWERUPS:
            d.regular_polygon((x, y, 9), 6, fill=(240, 80, 240), outline=(0, 0, 0))
            d.text((x + 11, y - 6), name[0].upper(), fill=(255, 150, 255), font=f_small,
                   stroke_width=2, stroke_fill=(0, 0, 0))
        elif name in PUZZLE:
            d.ellipse([x - 5, y - 5, x + 5, y + 5], fill=PUZZLE[name], outline=(0, 0, 0))
        elif name in LIGHTS:
            d.ellipse([x - 2, y - 2, x + 2, y + 2], fill=(255, 250, 200))
        else:
            d.ellipse([x - 3, y - 3, x + 3, y + 3], fill=(150, 150, 150))

    # Rulers: x along the top and bottom, y on both sides.
    ruler = (200, 200, 205)
    step = 128
    xx = math.ceil(x0 / step) * step
    while xx <= x1:
        major = xx % 256 == 0
        for yy_ in (top - 6, top + int(h * scale) + 6):
            d.line([(X(xx), yy_ - (6 if major else 3)), (X(xx), yy_ + (6 if major else 3))], fill=ruler)
        if major:
            d.text((X(xx), top - 18), str(xx), fill=ruler, font=f_small, anchor="mm")
            d.text((X(xx), top + int(h * scale) + 18), str(xx), fill=ruler, font=f_small, anchor="mm")
        xx += step
    yy = math.ceil(y0 / step) * step
    while yy <= y1:
        major = yy % 256 == 0
        for xx_ in (margin - 6, margin + int(w * scale) + 6):
            d.line([(xx_ - (6 if major else 3), Y(yy)), (xx_ + (6 if major else 3), Y(yy))], fill=ruler)
        if major:
            d.text((margin - 12, Y(yy)), str(yy), fill=ruler, font=f_small, anchor="rm")
            d.text((margin + int(w * scale) + 12, Y(yy)), str(yy), fill=ruler, font=f_small, anchor="lm")
        yy += step

    # Header.
    kills = sum(v for k, v in counts.items() if k in MONSTERS)
    secrets = sum(1 for s in sectors if s.get("secret"))
    d.text((margin, 10), f"{Path(path).stem}: {src.get('name', '')}", fill=(255, 255, 255), font=f_big)
    d.text((margin, 40),
           f"{w} x {h} units, x {x0}..{x1}  y {y0}..{y1}   {len(sectors)} sectors, "
           f"{len(things)} things, {kills} monsters, {secrets} secret areas   sky: {src.get('sky', '-')}   "
           f"grid squares of {GRID} units",
           fill=(190, 190, 195), font=f_small)

    # Footer: legend and counts.
    fy = top + int(h * scale) + 40
    legend = [
        ((60, 255, 90), "start"), ((250, 250, 250), "exit"), ((235, 50, 50), "monster"),
        ((200, 40, 40), "turret (square)"), ((255, 70, 60), "red door/key"),
        ((255, 235, 60), "yellow door/key"), ((225, 150, 50), "door"), ((60, 190, 210), "lift"),
        ((160, 100, 210), "moving floor/ceiling"), ((190, 50, 40), "hazard floor"),
        ((60, 240, 90), "secret (outline); dashed: hidden/breakable door"),
        ((240, 60, 200), "switch S / button B (+ tag)"), ((70, 130, 255), "ammo/weapon"),
        ((60, 230, 90), "health"), ((250, 210, 40), "treasure"), ((240, 80, 240), "power-up"),
        ((240, 140, 30), "barrel"),
    ]
    lx, ly = margin, fy
    for color, text in legend:
        width_needed = 24 + len(text) * 7 + 14
        if lx + width_needed > iw - margin:
            lx, ly = margin, ly + 20
        d.rectangle([lx, ly + 2, lx + 12, ly + 14], fill=color, outline=(0, 0, 0))
        d.text((lx + 18, ly + 2), text, fill=(210, 210, 215), font=f_small)
        lx += width_needed
    names = ", ".join(f"{k} {v}" for k, v in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0])))
    d.text((margin, ly + 28), "things: " + names, fill=(170, 170, 175), font=f_small)
    lows = f"floor heights {lo}..{hi} (lighter = higher)"
    d.text((margin, ly + 46), lows, fill=(170, 170, 175), font=f_small)

    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)
    return img.size


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("maps", nargs="*", help="level JSON files")
    ap.add_argument("--all", action="store_true", help="every data/maps/*.json")
    ap.add_argument("-o", "--output", help="output file (one map) or folder (default previews/)")
    ap.add_argument("--scale", type=float, help="pixels per map unit (default: fits --max-px)")
    ap.add_argument("--max-px", type=int, default=2600, help="longest side of the plan, pixels")
    ap.add_argument("--heights", action="store_true", help="print floor heights in every sector")
    ap.add_argument("--svg", action="store_true", help="an SVG to search and click through in a browser")
    args = ap.parse_args()
    paths = sorted(MAPS.glob("*.json")) if args.all else [Path(p) for p in args.maps]
    if not paths:
        ap.error("give level files or --all")
    for p in paths:
        if args.svg:
            import levelsvg
            if args.output and args.output.lower().endswith(".svg") and len(paths) == 1:
                out = Path(args.output)
            else:
                out = Path(args.output or OUT) / (p.stem + ".svg")
            levelsvg.render(p, out)
            print(out)
            continue
        if args.output and len(paths) == 1 and not Path(args.output).is_dir() and \
                args.output.lower().endswith(".png"):
            out = Path(args.output)
        else:
            out = Path(args.output or OUT) / (p.stem + ".png")
        size = render(p, out, args.scale, args.max_px, args.heights)
        print(f"{out} ({size[0]}x{size[1]})")


if __name__ == "__main__":
    sys.exit(main())
