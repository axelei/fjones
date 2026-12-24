#!/usr/bin/env python3
"""Adds the Latin-1 characters (u00a0-u00ff) to the fonts in data/fonts/.

    python tools/gen_font_latin1.py [--force]

Run after import_freedoom_fonts.py. Existing glyphs are kept unless --force
is given, so hand-edited glyphs survive a rerun. How each glyph is made:

  * accented letters (A-grave, N-tilde, ...): the base letter from the font
    with an accent mark drawn for that font placed above (or a cedilla
    below), using Unicode's decompositions;
  * O-slash, D-stroke: a slash or bar drawn over the font's own O / D;
  * inverted ! and ?: the font's ! and ? turned upside down;
  * everything else (currency, (c), fractions, ...): a 7-row mask below,
    used as is by the small font and doubled by the medium one, shaded in
    the font's style.

Lowercase letters the small font lacks fall back to capitals when packing,
so only capitals are generated for it.
"""

import json
import sys
import unicodedata
from pathlib import Path

import mkpak

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "data" / "fonts"

# --- glyph grids --------------------------------------------------------------
# A glyph is (width, rows) where rows[y][x] is a shade 0-15 or None.


class Glyph:
    def __init__(self, w, h, fill=None):
        self.w, self.h = w, h
        self.px = [[fill] * w for _ in range(h)]

    @classmethod
    def load(cls, path):
        png = mkpak.read_png(path)
        g = cls(png.width, png.height)
        for i, (r, gg, b, a) in enumerate(png.rgba):
            if a >= 128:
                g.px[i // png.width][i % png.width] = (max(r, gg, b) * 15 + 127) // 255
        return g

    def copy(self):
        g = Glyph(self.w, self.h)
        g.px = [row[:] for row in self.px]
        return g

    def ink_box(self):
        pts = [(x, y) for y in range(self.h) for x in range(self.w) if self.px[y][x] is not None]
        if not pts:
            return None
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        return min(xs), min(ys), max(xs), max(ys)

    def widen(self, left, right):
        g = Glyph(self.w + left + right, self.h)
        for y in range(self.h):
            g.px[y][left:left + self.w] = self.px[y]
        return g

    def paste(self, other, ox, oy):
        """Draws other's opaque pixels at ox, oy (clipped)."""
        for y in range(other.h):
            for x in range(other.w):
                v = other.px[y][x]
                if v is not None and 0 <= x + ox < self.w and 0 <= y + oy < self.h:
                    self.px[y + oy][x + ox] = v

    def save(self, path, tint):
        rgba = []
        for row in self.px:
            for v in row:
                if v is None:
                    rgba.append((0, 0, 0, 0))
                else:
                    c = v * 17
                    rgba.append((c, 0, 0, 255) if tint == "red" else (c, c, c, 255))
        mkpak.write_png(path, self.w, self.h, rgba)


def mask(rows):
    """Parses '#'/'.' rows into a set of (x, y) and the size."""
    pts = {(x, y) for y, row in enumerate(rows) for x, ch in enumerate(row) if ch == "#"}
    return pts, max(len(r) for r in rows), len(rows)


# --- shading styles -------------------------------------------------------------

def shade_small(pts, w, h):
    """Small font: bright red core, darker rims (like Freedoom's HUD font)."""
    g = Glyph(w, h)
    for x, y in pts:
        n = sum((x + dx, y + dy) in pts for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        if n == 4:
            v = 13
        elif (x + 1, y) in pts and (x, y + 1) in pts:
            v = 11
        elif (x - 1, y) not in pts and (x, y - 1) not in pts:
            v = 9
        else:
            v = 7
        g.px[y][x] = v
    return g


def chrome_shade(row, top, bottom):
    """Denex-style chrome: bright top, dark band below the middle, lighter
    bottom."""
    f = (row - top) / max(1, bottom - top)
    if f < 0.45:
        return round(15 - f / 0.45 * 4)
    if f < 0.6:
        return 6
    return round(9 + (f - 0.6) / 0.4 * 3)


def shade_medium(pts, w, h, outline_top=False):
    """Medium font: chrome fill with a black outline on the sides and
    bottom (and the top when outline_top). Returns a glyph one pixel larger
    on each side."""
    g = Glyph(w + 2, h + 2)
    top = min(y for _, y in pts)
    bottom = max(y for _, y in pts)
    for x, y in pts:
        g.px[y + 1][x + 1] = chrome_shade(y, top, bottom)
    for y in range(h + 2):
        for x in range(w + 2):
            if g.px[y][x] is not None:
                continue
            near = [(x - 1 + dx, y - 1 + dy) in pts for dx, dy in ((1, 0), (-1, 0), (0, -1))]
            if any(near) or (outline_top and (x - 1, y) in pts):
                g.px[y][x] = 0
    return g


def double(pts):
    return {(2 * x + dx, 2 * y + dy) for x, y in pts for dx in (0, 1) for dy in (0, 1)}


# --- accent marks ---------------------------------------------------------------
# Small font: bright masks, outlined all round like the letters, their outline
# meeting the letter's (a thin unoutlined mark does not show at that size).
# Medium font: fill masks, outlined all round, placed right above the letter.

SMALL_MARKS = {
    "grave": ["##.", ".##"],
    "acute": [".##", "##."],
    "circumflex": [".#.", "#.#"],
    "tilde": [".#.#", "#.#."],
    "diaeresis": ["##.##"],
    "ring": ["###", "#.#", "###"],
    "macron": ["####"],
    "cedilla": [".#", "#."],
    "ogonek": ["#.", ".#"],
    "dotabove": ["#"],
}
MEDIUM_MARKS = {
    "grave": ["##..", ".###"],
    "acute": ["..##", "###."],
    "circumflex": ["..##..", "##..##"],
    "tilde": [".##.##", "##.##."],
    "diaeresis": ["##..##", "##..##"],
    "ring": [".##.", "#..#", ".##."],
    "macron": ["######"],
    "cedilla": [".##", "##."],
    "ogonek": ["##.", ".##"],
    "dotabove": ["##", "##"],
}
COMBINING = {
    "0300": "grave", "0301": "acute", "0302": "circumflex", "0303": "tilde",
    "0308": "diaeresis", "030A": "ring", "0304": "macron", "0327": "cedilla",
    "0328": "ogonek", "0307": "dotabove",
}


def make_mark(font, name):
    rows = (SMALL_MARKS if font == "small" else MEDIUM_MARKS)[name]
    pts, w, h = mask(rows)
    if font == "small":
        return shade_small(pts, w, h)
    return shade_medium(pts, w, h, outline_top=True)


def make_outlined_mark(name):
    """The small font's mark over or under a letter."""
    pts, w, h = mask(SMALL_MARKS[name])
    g = Glyph(w + 2, h + 2)
    for x, y in pts:
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                g.px[y + 1 + dy][x + 1 + dx] = 5
    for x, y in pts:
        g.px[y + 1][x + 1] = 13
    return g


def add_mark(font, meta, base, name):
    mark = make_outlined_mark(name) if font == "small" else make_mark(font, name)
    box = base.ink_box()
    cx = (box[0] + box[2] + 1) / 2
    left = max(0, -int(cx - mark.w / 2))
    right = max(0, int(cx + mark.w / 2 + 0.5) - base.w)
    g = base.widen(left, right)
    mx = round(cx + left - mark.w / 2)
    cap_bottom = meta["ascent"] + meta["cap"] - 1
    if name == "ogonek":
        # Under the bottom right of the letter, curling out to the right.
        mx = box[2] + left - mark.w + 1
        my = box[3]
        if my + mark.h > g.h:
            my = g.h - mark.h
    elif name == "cedilla":
        my = box[3]
        if my + mark.h > g.h:
            my = g.h - mark.h
    else:
        overlap = 1 if name == "ring" and font == "medium" else 0
        if font == "small":
            overlap = 1  # (the two outlines share a row)
        my = box[1] - mark.h + overlap
        if my < 0:
            my = 0 if font == "small" else None
        if my is None:
            raise SystemExit(f"{font}: no room for {name} above the letter")
    if font == "small":  # the letter's own bright pixels stay on top
        for y in range(mark.h):
            for x in range(mark.w):
                v, at = mark.px[y][x], g.px[my + y][mx + x] if 0 <= mx + x < g.w else 0
                if v is not None and 0 <= mx + x < g.w and (at is None or at < v):
                    g.px[my + y][mx + x] = v
    else:
        g.paste(mark, mx, my)
    return g


# --- symbols (7 cap rows; rows past 6 go below the baseline) --------------------

SYMBOLS = {
    0xA2: ["..#..", ".####", "##.#.", "##.#.", ".####", "..#.."],                # cent
    0xA3: ["..###.", ".##..#", ".##...", "####..", ".##...", "##...#", "######"],  # pound
    0xA4: ["#....#", ".####.", ".#..#.", ".#..#.", ".####.", "#....#"],          # currency
    0xA5: ["##..##", ".####.", "..##..", ".####.", "..##..", ".####.", "..##.."],  # yen
    0xA6: ["##", "##", "##", "..", "##", "##", "##"],                           # broken bar
    0xA7: [".####", "##...", ".###.", "##.##", ".###.", "...##", "####."],        # section
    0xA9: [".#####.", "#.....#", "#.###.#", "#.#...#", "#.###.#", "#.....#", ".#####."],  # (c)
    0xAA: [".##.", "#.##", ".###", "....", "####"],                             # ordinal a
    0xAB: [".......", "..#..#.", ".##.##.", "##.##..", ".##.##.", "..#..#."],     # <<
    0xAC: ["......", "......", "######", "######", "....##", "....##"],          # not
    0xAE: [".#####.", "#.##..#", "#.#.#.#", "#.##..#", "#.#.#.#", "#.....#", ".#####."],  # (r)
    0xB0: [".##.", "#..#", "#..#", ".##."],                                     # degree
    0xB1: ["..##..", "..##..", "######", "..##..", "..##..", "......", "######"],  # plus-minus
    0xB2: ["###.", "...#", ".##.", "#...", "####"],                             # superscript 2
    0xB3: ["###.", "..##", ".##.", "..##", "###."],                             # superscript 3
    0xB5: ["......", "##..##", "##..##", "##..##", "##..##", "######", "##....", "##...."],  # micro
    0xB6: [".#####", "####.#", "####.#", ".###.#", "...#.#", "...#.#", "...#.#"],  # pilcrow
    0xB7: ["..", "..", "..", "##", "##"],                                       # middle dot
    0xB9: [".#.", "##.", ".#.", ".#.", "###"],                                  # superscript 1
    0xBA: [".##.", "#..#", ".##.", "....", "####"],                             # ordinal o
    0xBB: [".......", ".#..#..", ".##.##.", "..##.##", ".##.##.", ".#..#.."],     # >>
    0xBC: ["#....#.", "#...#..", "#..#...", "..#.#.#", ".#..###", "#.....#", "......#"],  # 1/4
    0xBD: ["#....#.", "#...#..", "#..#...", "..#.##.", ".#....#", "#....#.", "....###"],  # 1/2
    0xBE: ["##...#.", ".#..#..", "##.#...", ".##.#.#", ".#..###", "#.....#", "......#"],  # 3/4
    0xC6: [".#######", "##..##..", "##..##..", "#######.", "##..##..", "##..##..", "##..####"],  # AE
    0xD7: ["......", "##..##", ".####.", "..##..", ".####.", "##..##"],          # times
    0xDE: ["##....", "#####.", "##..##", "##..##", "#####.", "##....", "##...."],  # thorn
    0xDF: [".####.", "##..##", "##.##.", "##..##", "##..##", "##.##.", "##...."],  # sharp s
    0xF7: ["......", "..##..", "......", "######", "......", "..##.."],          # divide
}
SMALL_ONLY = {
    0x7E: ["......", "......", ".##..#", "#..##.", "......"],                   # tilde (missing)
}


def make_symbol(font, meta, rows):
    pts, w, h = mask(rows)
    cell = meta["ascent"] + meta["cap"] + meta["descent"]
    g = Glyph(1, cell)
    if font == "small":
        s = shade_small(pts, w, h)
        g = Glyph(w, cell)
        g.paste(s, 0, meta["ascent"])
    else:
        s = shade_medium(double(pts), 2 * w, 2 * h)
        g = Glyph(s.w, cell)
        g.paste(s, 0, meta["ascent"] - 1)
    return g


def spacing_mark(font, meta, name):
    """A mark on its own (diaeresis, macron, acute, cedilla characters)."""
    mark = make_mark(font, name)
    cell = meta["ascent"] + meta["cap"] + meta["descent"]
    g = Glyph(mark.w, cell)
    if name == "cedilla":
        g.paste(mark, 0, meta["ascent"] + meta["cap"] - (0 if font == "small" else 1))
    else:
        g.paste(mark, 0, meta["ascent"] + (0 if font == "small" else 1))
    return g


def turned(font, meta, base):
    """Turns a glyph upside down (180 degrees) within the capital rows,
    keeping its shades: inverted ! and ?."""
    a, cap = meta["ascent"], meta["cap"]
    g = Glyph(base.w, base.h)
    for y in range(cap):
        for x in range(base.w):
            g.px[a + y][x] = base.px[a + cap - 1 - y][base.w - 1 - x]
    return g


def slashed(font, meta, base):
    """Adds a slash from bottom left to top right (O-slash)."""
    g = base.copy()
    x0, y0, x1, y1 = base.ink_box()
    # A short slash just past the letter: the medium O is a small diamond,
    # and a corner-to-corner stroke would swamp it.
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    half = min(x1 - x0, y1 - y0) * (0.5 if font == "small" else 0.36)
    n = round(2 * half)
    for i in range(n + 1):
        x = round(cx - half + i)
        y = round(cy + half - i)
        if font == "small":
            g.px[y][x] = 12
        else:
            for dx, v in ((-1, 0), (0, 15), (1, 0)):
                if 0 <= x + dx < g.w:
                    g.px[y][x + dx] = v
    return g


def stroked(font, meta, base):
    """Adds a slanted bar across the stem (Polish L-stroke and l-stroke)."""
    x0, y0, x1, y1 = base.ink_box()
    g = base.widen(2, 1)
    mid = (y0 + y1) // 2 if font == "small" else (y0 + y1) // 2 - 1
    if font == "small":
        for dx, dy in ((0, 1), (1, 1), (2, 0), (3, 0), (4, -1)):
            g.px[mid + dy][x0 + dx] = 12
    else:
        for dx, dy in ((0, 1), (1, 1), (2, 0), (3, 0), (4, -1), (5, -1)):
            for ddy, v in ((-1, 0), (0, 15), (1, 11)):
                y = mid + dy + ddy
                if 0 <= y < g.h and 0 <= x0 + dx < g.w and (ddy == 0 or g.px[y][x0 + dx] is None):
                    g.px[y][x0 + dx] = v
    return g


def barred(font, meta, base):
    """Adds a bar across the left stem (D-stroke, eth)."""
    x0, y0, x1, y1 = base.ink_box()
    g = base.widen(2, 0)
    mid = (y0 + y1) // 2
    if font == "small":
        for x in range(0, 5):
            g.px[mid][x] = 12
    else:
        for x in range(0, 9):
            g.px[mid - 1][x] = 0 if g.px[mid - 1][x] is None else g.px[mid - 1][x]
            g.px[mid][x] = 15
            g.px[mid + 1][x] = 11
            g.px[mid + 2][x] = 0 if g.px[mid + 2][x] is None or x < 2 else g.px[mid + 2][x]
    return g


# --- driver ------------------------------------------------------------------------

def glyph_file(font, code):
    return FONTS / font / f"u{code:04x}.png"


def build(font, force):
    meta = json.loads((FONTS / font / "font.json").read_text(encoding="utf-8"))
    tint = meta["tint"]
    cache = {}

    def get(code):
        if code not in cache:
            p = glyph_file(font, code)
            cache[code] = Glyph.load(p) if p.exists() else None
        return cache[code]

    made = {}
    for code, rows in SYMBOLS.items():
        made[code] = lambda rows=rows: make_symbol(font, meta, rows)
    if font == "small":
        for code, rows in SMALL_ONLY.items():
            made[code] = lambda rows=rows: make_symbol(font, meta, rows)
    else:
        for upper, lower in ((0xC6, 0xE6), (0xDE, 0xFE)):
            made[lower] = lambda upper=upper: made[upper]()
    made[0xA1] = lambda: turned(font, meta, get(0x21))
    made[0xBF] = lambda: turned(font, meta, get(0x3F))
    made[0xA8] = lambda: spacing_mark(font, meta, "diaeresis")
    made[0xAF] = lambda: spacing_mark(font, meta, "macron")
    made[0xB4] = lambda: spacing_mark(font, meta, "acute")
    made[0xB8] = lambda: spacing_mark(font, meta, "cedilla")
    made[0xD8] = lambda: slashed(font, meta, get(0x4F))
    made[0xD0] = lambda: barred(font, meta, get(0x44))
    made[0x141] = lambda: stroked(font, meta, get(0x4C))
    if font == "medium":
        made[0x142] = lambda: stroked(font, meta, get(0x6C))
    if font == "medium":
        made[0xF8] = lambda: slashed(font, meta, get(0x6F))
        made[0xF0] = lambda: barred(font, meta, get(0x64))

    for code in list(range(0xC0, 0x100)) + mkpak.EXTRA_LETTERS:
        decomp = unicodedata.decomposition(chr(code)).split()
        if len(decomp) != 2 or decomp[1] not in COMBINING:
            continue
        base = int(decomp[0], 16)
        if get(base) is None:
            # The small font has no lowercase: skip, it falls back to the
            # accented capital, unless that capital is not in Latin-1.
            upper = chr(code).upper()
            if len(upper) == 1 and (ord(upper) <= 0xFF or ord(upper) in mkpak.EXTRA_LETTERS):
                continue
            base = ord(chr(base).upper())
        made[code] = lambda base=base, mark=COMBINING[decomp[1]]: add_mark(font, meta, get(base), mark)

    written = 0
    for code, make in sorted(made.items()):
        path = glyph_file(font, code)
        if path.exists() and not force:
            continue
        make().save(path, tint)
        written += 1
    print(f"{font}: {written} glyphs written")


def main(argv):
    force = "--force" in argv[1:]
    for font in ("small", "medium"):
        build(font, force)


if __name__ == "__main__":
    main(sys.argv)
