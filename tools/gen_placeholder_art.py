#!/usr/bin/env python3
"""Generates the game palette and placeholder art into data/.

    python tools/gen_placeholder_art.py
    python tools/gen_placeholder_art.py --text-images
    python tools/gen_placeholder_art.py --force

It never overwrites real art: an existing PNG that is not indexed (truecolor,
as PixelLab and most editors save) is left alone. --force overwrites it
anyway, putting the placeholder back.

The --text-images form only redraws the images with words in them (status bar,
exit sign) for every language in IMAGE_TEXTS, leaving all
other art alone.

Writes data/palette.pal and indexed PNGs (using that palette) under
data/textures, data/flats, data/sprites and data/hud. Everything is drawn
procedurally with a fixed seed, so reruns give identical files. Replace any
PNG with real art at any time; this script is only a starting point.

The palette is 16 ramps of 16 shades, dark to light. Ramp 0 is a pure grey
ramp, so index 0 is black, 7 is mid grey and 15 is white.
"""

import math
import random
import re
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from shortnames import short_path  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data"

GRAY, STONE, BROWN, TAN, BRICK, RED, ORANGE, YELLOW = range(8)
OLIVE, GREEN, TEAL, SKY, BLUE, STEEL, PURPLE, SKIN = range(8, 16)
RAMP_BASES = [
    None,               # GRAY: exact linear ramp
    (150, 140, 125),    # STONE
    (125, 82, 45),      # BROWN
    (195, 165, 115),    # TAN
    (155, 62, 42),      # BRICK
    (215, 32, 32),      # RED
    (240, 130, 30),     # ORANGE
    (240, 215, 60),     # YELLOW
    (120, 130, 60),     # OLIVE
    (60, 170, 60),      # GREEN
    (40, 160, 150),     # TEAL
    (110, 170, 230),    # SKY
    (45, 75, 205),      # BLUE
    (105, 118, 138),    # STEEL
    (130, 60, 165),     # PURPLE
    (230, 170, 130),    # SKIN
]
TRANSPARENT = 255  # index marked transparent (tRNS) in sprite PNGs


def build_palette():
    pal = []
    for ramp, base in enumerate(RAMP_BASES):
        for i in range(16):
            if ramp == GRAY:
                pal.append((i * 17,) * 3)
                continue
            t = (i + 1) / 16
            if t <= 0.7:
                k = t / 0.7
                pal.append(tuple(round(b * k) for b in base))
            else:
                k = (t - 0.7) / 0.3 * 0.55
                pal.append(tuple(round(b + (255 - b) * k) for b in base))
    return pal


def P(ramp, shade):
    return ramp * 16 + max(0, min(15, shade))


class Image:
    def __init__(self, w, h, fill=0):
        self.w, self.h = w, h
        self.px = bytearray([fill]) * (w * h)

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y * self.w + x] = c

    def get(self, x, y):
        return self.px[(y % self.h) * self.w + (x % self.w)]

    def rect(self, x0, y0, x1, y1, c):
        """Fills [x0, x1) x [y0, y1)."""
        for y in range(max(0, y0), min(self.h, y1)):
            for x in range(max(0, x0), min(self.w, x1)):
                self.px[y * self.w + x] = c

    def shade_rect(self, x0, y0, x1, y1, ramp, shade, noise, rng):
        for y in range(max(0, y0), min(self.h, y1)):
            for x in range(max(0, x0), min(self.w, x1)):
                self.px[y * self.w + x] = P(ramp, shade + rng.randint(-noise, noise))

    def line(self, x0, y0, x1, y1, c, width=1):
        steps = max(abs(x1 - x0), abs(y1 - y0), 1)
        for i in range(steps + 1):
            x = round(x0 + (x1 - x0) * i / steps)
            y = round(y0 + (y1 - y0) * i / steps)
            self.rect(x - width // 2, y - width // 2, x - width // 2 + width,
                      y - width // 2 + width, c)

    def disc(self, cx, cy, r, c):
        for y in range(-r, r + 1):
            for x in range(-r, r + 1):
                if x * x + y * y <= r * r + r:
                    self.set(cx + x, cy + y, c)

    def blit(self, other, dx, dy, skip=TRANSPARENT):
        for y in range(other.h):
            for x in range(other.w):
                c = other.px[y * other.w + x]
                if c != skip:
                    self.set(dx + x, dy + y, c)

    def scaled(self, k):
        """Nearest-neighbour enlargement by an integer factor."""
        out = Image(self.w * k, self.h * k)
        for y in range(out.h):
            row = self.px[(y // k) * self.w:(y // k + 1) * self.w]
            out.px[y * out.w:(y + 1) * out.w] = bytes(c for c in row for _ in range(k))
        return out

    def bevel(self, x0, y0, x1, y1, ramp, light, dark):
        for x in range(x0, x1):
            self.set(x, y0, P(ramp, light))
            self.set(x, y1 - 1, P(ramp, dark))
        for y in range(y0, y1):
            self.set(x0, y, P(ramp, light))
            self.set(x1 - 1, y, P(ramp, dark))


FORCE = False
kept = []


def is_real_art(path):
    """True for an existing PNG that is not indexed: art from elsewhere,
    since this script only writes indexed PNGs."""
    try:
        with open(path, "rb") as f:
            head = f.read(26)
    except FileNotFoundError:
        return False
    return len(head) == 26 and head[:8] == b"\x89PNG\r\n\x1a\n" and head[25] != 3


def write_png(path, img, palette, transparent=None):
    if not FORCE and is_real_art(path):
        kept.append(path)
        return
    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))
    raw = b"".join(b"\0" + bytes(img.px[y * img.w:(y + 1) * img.w]) for y in range(img.h))
    pal = list(palette)
    extra = b""
    if transparent is not None:
        pal[transparent] = (255, 0, 255)
        extra = chunk(b"tRNS", bytes([255] * transparent + [0]))
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", img.w, img.h, 8, 3, 0, 0, 0))
           + chunk(b"PLTE", bytes(c for rgb in pal for c in rgb))
           + extra
           + chunk(b"IDAT", zlib.compress(raw, 9))
           + chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    short_path(path).write_bytes(png)


def load_font():
    lines = (ROOT / "src" / "font8x8.c").read_text().splitlines()
    return [[int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{2})", line)]
            for line in lines if line.strip().startswith("{ 0x")]


def text(img, font, x, y, s, c):
    for ch in s:
        g = font[ord(ch) & 0x7F]
        for row in range(8):
            for col in range(8):
                if g[row] >> col & 1:
                    img.set(x + col, y + row, c)
        x += 8


class GameFont:
    """A font from data/fonts/ (see tools/mkpak.py), for text in images."""

    def __init__(self, name):
        import json
        sys.path.insert(0, str(ROOT / "tools"))
        import mkpak
        folder = DATA / "fonts" / name
        self.meta = json.loads((folder / "font.json").read_text(encoding="utf-8"))
        self.glyphs = {}
        for path in folder.glob("u*.png"):
            png = mkpak.read_png(path)
            rows = [[None if a < 128 else (max(r, g, b) * 15 + 127) // 255
                     for r, g, b, a in png.rgba[y * png.width:(y + 1) * png.width]]
                    for y in range(png.height)]
            self.glyphs[int(path.stem[1:], 16)] = rows

    def glyph(self, ch):
        c = ord(ch)
        if c == 32:
            return [[None] * self.meta["space"]] * 1
        return self.glyphs.get(c) or self.glyphs.get(ord(ch.upper())) or self.glyphs[ord("?")]

    def width(self, s):
        return sum(len(self.glyph(ch)[0]) for ch in s) + self.meta["spacing"] * (len(s) - 1)

    def draw(self, img, x, y, s, ramp, scale=1):
        """Draws s with the top of its capitals at y, shades mapped onto
        `ramp`."""
        for ch in s:
            rows = self.glyph(ch)
            for gy, row in enumerate(rows):
                for gx, v in enumerate(row):
                    if v is not None:
                        img.rect(x + gx * scale, y + (gy - self.meta["ascent"]) * scale,
                                 x + (gx + 1) * scale, y + (gy - self.meta["ascent"] + 1) * scale,
                                 P(ramp, v))
            x += (len(rows[0]) + self.meta["spacing"]) * scale


# Words drawn into images, per language. English images go in data/, the
# others in data/lang/<code>/ with the same path (they replace the English
# ones while that language is active).
IMAGE_TEXTS = {
    "en": {"stbar": ("AMMO", "HEALTH", "SCORE"), "exit": "EXIT", "win": "MISSION COMPLETE"},
    "es": {"stbar": ("MUNIC.", "SALUD", "PUNT."), "exit": "SALIDA", "win": "MISIÓN CUMPLIDA"},
    "pt": {"stbar": ("MUNIÇ.", "SAÚDE", "PTOS."), "exit": "SAÍDA", "win": "MISSÃO CUMPRIDA"},
    "fr": {"stbar": ("MUNIT.", "SANTÉ", "SCORE"), "exit": "SORTIE", "win": "MISSION ACCOMPLIE"},
    "de": {"stbar": ("MUNI", "LEBEN", "PKTE."), "exit": "AUSGANG", "win": "MISSION ERFÜLLT"},
    "it": {"stbar": ("MUNIZ.", "SALUTE", "PUNTI"), "exit": "USCITA", "win": "MISSIONE COMPIUTA"},
    "nl": {"stbar": ("MUNI", "LEVEN", "PNT."), "exit": "UITGANG", "win": "MISSIE VOLTOOID"},
    "pl": {"stbar": ("AMUN.", "ZDROWIE", "PKT."), "exit": "WYJŚCIE", "win": "MISJA WYKONANA"},
    "ca": {"stbar": ("MUNIC.", "SALUT", "PUNTS"), "exit": "SORTIDA", "win": "MISSIÓ COMPLERTA"},
}


# --- wall textures (width and height must be powers of two) ----------------

def tex_tech(rng):
    img = Image(64, 128)
    for y0 in (0, 64):
        img.shade_rect(0, y0, 64, y0 + 64, STEEL, 7, 1, rng)
        img.bevel(0, y0, 64, y0 + 64, STEEL, 10, 3)
        for rx, ry in ((4, 4), (59, 4), (4, 59), (59, 59)):
            img.set(rx, y0 + ry, P(STEEL, 12))
            img.set(rx + 1, y0 + ry + 1, P(STEEL, 3))
    # Glowing strip in the upper panel, vents in the lower one.
    img.rect(8, 26, 56, 32, P(TEAL, 6))
    img.rect(10, 27, 54, 31, P(TEAL, 13))
    img.rect(12, 28, 52, 30, P(TEAL, 15))
    for y in range(76, 116, 6):
        img.rect(10, y, 54, y + 3, P(STEEL, 2))
        img.rect(10, y + 3, 54, y + 4, P(STEEL, 10))
    return img


def tex_metal(rng):
    img = Image(64, 128)
    img.shade_rect(0, 0, 64, 128, STEEL, 6, 1, rng)
    for y in range(0, 128, 8):
        for x in range(0, 64, 8):
            ox = 4 if (y // 8) % 2 else 0
            img.set(x + ox, y + 2, P(STEEL, 11))
            img.set(x + ox + 1, y + 3, P(STEEL, 11))
            img.set(x + ox + 1, y + 2, P(STEEL, 3))
    for y in (0, 63, 64, 127):
        img.rect(0, y, 64, y + 1, P(STEEL, 2))
    return img


def tex_brick(rng):
    img = Image(64, 128, P(GRAY, 5))
    for row in range(16):
        off = 8 if row % 2 else 0
        for col in range(-1, 4):
            x0 = col * 16 + off
            shade = rng.randint(6, 9)
            img.shade_rect(x0 + 1, row * 8 + 1, x0 + 16, row * 8 + 8, BRICK, shade, 1, rng)
            for x in range(x0 + 1, x0 + 16):
                img.set(x, row * 8 + 1, P(BRICK, shade + 2))
    return img


def tex_stone(rng):
    img = Image(64, 128, P(STONE, 2))
    for row in range(4):
        off = 16 if row % 2 else 0
        for col in range(-1, 2):
            x0 = col * 32 + off
            shade = rng.randint(6, 9)
            img.shade_rect(x0 + 1, row * 32 + 1, x0 + 32, row * 32 + 32, STONE, shade, 1, rng)
            img.bevel(x0 + 1, row * 32 + 1, x0 + 32, row * 32 + 32, STONE, shade + 3, shade - 3)
    return img


def tex_wood(rng):
    img = Image(64, 128)
    for plank in range(4):
        shade = rng.randint(6, 9)
        x0 = plank * 16
        img.shade_rect(x0, 0, x0 + 16, 128, BROWN, shade, 1, rng)
        img.rect(x0, 0, x0 + 1, 128, P(BROWN, 2))
        for _ in range(6):  # grain
            gx, gy = x0 + rng.randint(3, 13), rng.randint(0, 127)
            for y in range(gy, gy + rng.randint(10, 30)):
                img.set(gx, y % 128, P(BROWN, shade - 2))
        for ny in (12, 116):
            img.set(x0 + 8, ny, P(STEEL, 12))
    return img


def tex_door(rng):
    img = Image(64, 128)
    img.shade_rect(0, 0, 64, 128, STEEL, 8, 1, rng)
    img.bevel(0, 0, 64, 128, STEEL, 11, 3)
    for y0, y1 in ((8, 52), (60, 104)):
        img.bevel(8, y0, 56, y1, STEEL, 3, 11)
        img.shade_rect(9, y0 + 1, 55, y1 - 1, STEEL, 6, 1, rng)
    img.rect(26, 54, 38, 58, P(RED, 12))  # status light
    for x in range(0, 64):  # hazard stripes along the bottom edge
        for y in range(112, 124):
            img.set(x, y, P(YELLOW, 11) if ((x + y) // 6) % 2 else P(GRAY, 2))
    return img


def tex_door_locked(ramp):
    """A door needing a keycard: the plain door with a band, light and
    stripes in the card's color."""
    def make(rng):
        img = tex_door(rng)
        img.rect(0, 53, 64, 59, P(ramp, 11))
        img.rect(0, 53, 64, 54, P(ramp, 14))
        img.rect(26, 54, 38, 58, P(ramp, 15))
        for x in range(0, 64):
            for y in range(112, 124):
                img.set(x, y, P(ramp, 11) if ((x + y) // 6) % 2 else P(GRAY, 2))
        return img
    return make


def tex_doortrak_locked(ramp):
    def make(rng):
        img = tex_doortrak(rng)
        for y in range(0, 128, 16):
            img.rect(0, y, 16, y + 6, P(ramp, 10))
            img.rect(0, y, 16, y + 1, P(ramp, 13))
        return img
    return make


def tex_doortrak(rng):
    img = Image(16, 128)
    img.shade_rect(0, 0, 16, 128, STEEL, 4, 1, rng)
    for x in (3, 12):
        img.rect(x, 0, x + 1, 128, P(STEEL, 1))
        img.rect(x + 1, 0, x + 2, 128, P(STEEL, 8))
    return img


def tex_lift(rng):
    img = Image(64, 64)
    for y in range(64):
        for x in range(64):
            img.set(x, y, P(YELLOW, 11) if ((x + y) // 8) % 2 else P(GRAY, 2))
    img.bevel(0, 0, 64, 64, STEEL, 10, 2)
    return img


def tex_step(rng):
    img = Image(64, 16)
    img.shade_rect(0, 0, 64, 16, STEEL, 6, 1, rng)
    img.rect(0, 0, 64, 2, P(YELLOW, 12))
    img.rect(0, 15, 64, 16, P(STEEL, 2))
    return img


def tex_sky(rng):
    img = Image(256, 128)
    stops = [(0, P(BLUE, 2)), (40, P(PURPLE, 4)), (80, P(PURPLE, 8)),
             (104, P(ORANGE, 9)), (127, P(ORANGE, 13))]
    for y in range(128):
        for (y0, c0), (y1, c1) in zip(stops, stops[1:]):
            if y0 <= y <= y1:
                t = (y - y0) / (y1 - y0)
                for x in range(256):
                    img.set(x, y, c1 if rng.random() < t else c0)
                break
    for _ in range(60):
        img.set(rng.randrange(256), rng.randrange(40), P(GRAY, rng.choice((10, 13, 15))))
    # Distant mountains, tiling seamlessly across the 256-pixel width.
    heights = [0] * 256
    for k, (amp, freq) in enumerate(((10, 1), (6, 3), (3, 7))):
        phase = rng.random() * 6.283
        for x in range(256):
            heights[x] += amp * math.sin(x / 256 * 2 * math.pi * freq + phase)
    for x in range(256):
        top = int(108 - heights[x])
        for y in range(top, 128):
            img.set(x, y, P(PURPLE, 2))
    return img


# --- flats (64x64) -----------------------------------------------------------

def flat_tiles(rng):
    img = Image(64, 64, P(GRAY, 4))
    for ty in range(4):
        for tx in range(4):
            shade = 8 if (tx + ty) % 2 else 9
            img.shade_rect(tx * 16 + 1, ty * 16 + 1, tx * 16 + 16, ty * 16 + 16, GRAY, shade, 1, rng)
    return img


def flat_grate(rng):
    img = Image(64, 64)
    img.shade_rect(0, 0, 64, 64, STEEL, 6, 1, rng)
    for y in range(0, 64, 8):
        for x in range(0, 64, 8):
            img.rect(x + 2, y + 2, x + 6, y + 6, P(STEEL, 1))
    return img


def flat_light(rng):
    img = Image(64, 64)
    img.shade_rect(0, 0, 64, 64, STEEL, 6, 1, rng)
    img.bevel(12, 12, 52, 52, STEEL, 3, 10)
    img.rect(14, 14, 50, 50, P(GRAY, 13))
    img.rect(18, 18, 46, 46, P(GRAY, 15))
    return img


def flat_concrete(rng):
    img = Image(64, 64)
    img.shade_rect(0, 0, 64, 64, GRAY, 7, 1, rng)
    for _ in range(40):
        img.set(rng.randrange(64), rng.randrange(64), P(GRAY, 4))
    return img


def flat_noise(ramp, lo, hi):
    def make(rng):
        img = Image(64, 64)
        for y in range(64):
            for x in range(64):
                img.set(x, y, P(ramp, rng.randint(lo, hi)))
        return img
    return make


def flat_dirt(rng):
    img = flat_noise(BROWN, 4, 7)(rng)
    for _ in range(30):
        x, y = rng.randrange(64), rng.randrange(64)
        img.set(x, y, P(STONE, 9))
        img.set(x + 1, y, P(STONE, 6))
    return img


def flat_slime(rng):
    img = flat_noise(GREEN, 8, 11)(rng)
    for _ in range(14):
        cx, cy, r = rng.randrange(64), rng.randrange(64), rng.randint(2, 5)
        for y in range(-r, r + 1):
            for x in range(-r, r + 1):
                if x * x + y * y <= r * r:
                    img.set((cx + x) % 64, (cy + y) % 64, P(TEAL, 13))
    return img


def flat_hazard(rng):
    img = Image(64, 64)
    for y in range(64):
        for x in range(64):
            img.set(x, y, P(YELLOW, 10) if ((x - y) // 8) % 2 else P(GRAY, 3))
    return img


# --- sprites (index TRANSPARENT is see-through; origin is bottom centre) ----

def spr_lamp(rng):
    img = Image(24, 56, TRANSPARENT)
    img.rect(6, 50, 18, 56, P(STEEL, 5))
    img.rect(10, 14, 14, 50, P(STEEL, 7))
    img.rect(11, 14, 12, 50, P(STEEL, 11))
    img.rect(4, 2, 20, 14, P(STEEL, 4))
    img.rect(6, 4, 18, 12, P(YELLOW, 13))
    img.rect(8, 5, 16, 11, P(YELLOW, 15))
    return img


def spr_column(rng):
    img = Image(24, 64, TRANSPARENT)
    img.rect(2, 56, 22, 64, P(STEEL, 4))
    img.rect(2, 0, 22, 6, P(STEEL, 4))
    img.shade_rect(5, 6, 19, 56, STEEL, 7, 1, rng)
    img.rect(5, 6, 7, 56, P(STEEL, 11))
    for y in range(12, 52, 10):
        img.rect(9, y, 15, y + 4, P(TEAL, 14))
    return img


def spr_barrel(rng):
    img = Image(24, 32, TRANSPARENT)
    for y in range(32):
        for x in range(2, 22):
            shade = 10 - abs(x - 9) // 2
            img.set(x, y, P(GREEN, shade))
    for y in (2, 15, 29):
        img.rect(2, y, 22, y + 2, P(STEEL, 6))
    img.rect(4, 0, 20, 2, P(GREEN, 4))
    return img


def spr_exit(rng, small, label):
    """The level exit: a terminal with a big button, used to finish. The
    sign widens to fit its label."""
    w = max(32, small.width(label) + 6)
    w += w % 2
    img = Image(w, 48, TRANSPARENT)
    o = (w - 32) // 2
    img.rect(o + 4, 40, o + 28, 48, P(STEEL, 4))            # base
    img.shade_rect(o + 6, 14, o + 26, 40, STEEL, 7, 1, rng)  # pedestal
    img.rect(o + 6, 14, o + 8, 40, P(STEEL, 11))
    img.rect(0, 0, w, 14, P(STEEL, 3))                      # sign
    small.draw(img, (w - small.width(label)) // 2, 4, label, GREEN)
    img.rect(o + 9, 18, o + 23, 28, P(TEAL, 6))             # screen
    img.rect(o + 11, 20, o + 21, 26, P(TEAL, 12))
    img.rect(o + 12, 31, o + 20, 37, P(RED, 9))             # button
    img.rect(o + 13, 31, o + 19, 34, P(RED, 13))
    return img


# --- first-person weapons ---------------------------------------------------
# Drawn with their bottom edge at the bottom of the 3D view, centred. All
# frames of a weapon share one canvas size so they line up; the flash
# sprites only contain the muzzle flash (drawn full bright on top).

def hand(img, x0, y0, x1, y1):
    """A gloveless fist seen from behind: rounded knuckles, shaded sides."""
    w = x1 - x0
    for x in range(x0, x1):
        t = (x - x0) / max(1, w - 1)
        edge = min(x - x0, x1 - 1 - x)
        top = y0 + max(0, 3 - edge)              # rounded corners
        shade = 9 - round(abs(t - 0.4) * 6)      # lit from the left
        for y in range(top, y1):
            img.set(x, y, P(SKIN, shade - (1 if y > y0 + 10 else 0)))
        img.set(x, top, P(SKIN, min(15, shade + 3)))
    for x in range(x0 + w // 4, x1 - 2, max(3, w // 4)):  # knuckle creases
        img.rect(x, y0 + 2, x + 1, y0 + 7, P(SKIN, 5))


def knife_frame(pose):
    """pose 0: ready, 1: drawn back, 2: thrust."""
    img = Image(96, 80, TRANSPARENT)
    tip, base = {0: ((58, 14), (44, 52)), 1: ((70, 30), (58, 62)), 2: ((48, 0), (46, 40))}[pose]
    img.line(base[0], base[1], tip[0], tip[1], P(STEEL, 9), 5)      # blade
    img.line(base[0] - 1, base[1], tip[0] - 1, tip[1], P(STEEL, 13), 1)
    img.line(base[0] - 7, base[1] + 1, base[0] + 7, base[1] - 1, P(STEEL, 3), 3)  # guard
    img.line(base[0], base[1] + 2, base[0] + 3, base[1] + 14, P(BROWN, 3), 6)    # grip
    hy = base[1] + 6
    hand(img, base[0] - 10, hy, base[0] + 14, 80)
    return img


def pistol_frame(recoil):
    img = Image(64, 80, TRANSPARENT)
    up = 6 if recoil else 0
    y = 26 - up
    img.rect(25, y, 39, y + 18, P(STEEL, 4))       # slide, seen from behind
    img.rect(25, y, 27, y + 18, P(STEEL, 9))
    img.rect(29, y - 3, 35, y, P(STEEL, 3))        # rear sight
    img.rect(31, y - 3, 33, y - 1, P(GRAY, 1))
    img.rect(27, y + 18, 37, y + 32, P(STEEL, 3))  # frame and grip
    hand(img, 14, y + 26, 50, 80)                  # both hands around the grip
    img.rect(30, y + 26, 34, y + 34, P(SKIN, 10))  # thumbs
    return img


def pistol_flash():
    img = Image(64, 80, TRANSPARENT)
    cx, cy = 32, 12
    img.disc(cx, cy, 8, P(ORANGE, 12))
    img.disc(cx, cy, 5, P(YELLOW, 14))
    img.disc(cx, cy, 2, P(GRAY, 15))
    for dx, dy in ((10, 0), (-10, 0), (0, -10), (7, -7), (-7, -7)):
        img.line(cx, cy, cx + dx, cy + dy, P(YELLOW, 13))
    return img


def shotgun_frame(pose):
    """pose 0: ready, 1: recoil, 2: broken open, 3: loading shells."""
    img = Image(112, 80, TRANSPARENT)
    up = 8 if pose == 1 else 0
    if pose >= 2:
        # Barrels tipped down: only their back ends show, low in the view.
        img.rect(42, 44, 70, 56, P(STEEL, 3))
        img.disc(49, 48, 5, P(GRAY, 1))
        img.disc(63, 48, 5, P(GRAY, 1))
        img.rect(36, 56, 76, 72, P(BROWN, 6))      # stock
        hand(img, 20, 58, 48, 80)
        if pose == 3:
            img.rect(72, 46, 92, 52, P(RED, 10))   # two shells in hand
            img.rect(72, 53, 92, 59, P(RED, 10))
            img.rect(90, 46, 94, 59, P(YELLOW, 12))
            hand(img, 74, 58, 104, 80)
        else:
            hand(img, 70, 62, 98, 80)
        return img
    y = 12 - up
    # Two barrels side by side, seen from behind: they narrow towards the
    # muzzle (perspective), with a rib and sight bead on top.
    for row in range(36):
        t = row / 35                       # 0 at the muzzle end, 1 near us
        half = round(4 + 3 * t)
        for side in (-1, 1):
            cx = 56 + side * round(4 + 3 * t)
            img.rect(cx - half, y + row, cx + half, y + row + 1, P(STEEL, 4))
            img.set(cx - half + 1, y + row, P(STEEL, 10))
        img.set(56, y + row, P(STEEL, 2))   # gap between the barrels
    img.rect(55, y - 2, 58, y + 1, P(GRAY, 14))    # sight bead
    img.rect(38, y + 34, 74, y + 52, P(BROWN, 7))  # fore-end
    img.rect(38, y + 34, 74, y + 36, P(BROWN, 10))
    hand(img, 22, y + 44, 52, 80)
    hand(img, 62, y + 48, 92, 80)
    return img


def shotgun_flash():
    img = Image(112, 80, TRANSPARENT)
    for cx in (49, 63):
        img.disc(cx, 6, 9, P(ORANGE, 12))
        img.disc(cx, 6, 5, P(YELLOW, 14))
        img.disc(cx, 6, 2, P(GRAY, 15))
    return img


# --- pickups (world sprites) ---------------------------------------------------

def spr_clip(rng):
    img = Image(10, 16, TRANSPARENT)
    img.rect(1, 3, 9, 16, P(STEEL, 4))
    img.rect(1, 3, 3, 16, P(STEEL, 9))
    img.rect(2, 0, 8, 3, P(YELLOW, 10))
    return img


def spr_shells(rng):
    img = Image(22, 12, TRANSPARENT)
    img.rect(0, 4, 22, 12, P(RED, 7))
    img.rect(0, 4, 22, 5, P(RED, 10))
    for x in range(2, 20, 4):
        img.rect(x, 0, x + 3, 4, P(RED, 11))
        img.rect(x, 3, x + 3, 4, P(YELLOW, 11))
    return img


def keycard(ramp):
    """10x11 keycard: colored body, white stripe, gold chip."""
    img = Image(10, 11, TRANSPARENT)
    img.rect(0, 0, 10, 11, P(ramp, 10))
    img.rect(0, 0, 10, 1, P(ramp, 14))
    img.rect(0, 0, 1, 11, P(ramp, 13))
    img.rect(0, 3, 10, 5, P(GRAY, 15))
    img.rect(2, 7, 5, 9, P(YELLOW, 12))
    img.rect(9, 1, 10, 11, P(ramp, 6))
    return img


def spr_sgun_pickup(rng):
    img = Image(56, 12, TRANSPARENT)
    img.rect(0, 2, 34, 5, P(STEEL, 5))     # barrels
    img.rect(0, 5, 34, 8, P(STEEL, 4))
    img.rect(0, 2, 34, 3, P(STEEL, 10))
    img.rect(30, 1, 40, 9, P(STEEL, 3))    # action
    img.rect(40, 2, 56, 10, P(BROWN, 7))   # stock
    img.rect(40, 2, 56, 3, P(BROWN, 10))
    return img


# --- status bar face ---------------------------------------------------------
# 24x29 frames: for each of 5 pain levels (healthy .. badly hurt) the face
# looking straight, left, right, grinning, and in a rage; then a dead face.

FACE_W, FACE_H = 24, 29


def face(rng, pain, kind):
    img = Image(FACE_W, FACE_H, P(GRAY, 1))
    dead = kind == "dead"
    skin = STEEL if dead else SKIN
    shift = {"left": -1, "right": 1}.get(kind, 0)
    cx = 12 + shift
    for y in range(4, 28):  # head
        half = int(9.5 * (1 - ((y - 15) / 13.5) ** 2) ** 0.5)
        shade = 9 - pain // 2 if not dead else 7
        for x in range(cx - half, cx + half + 1):
            img.set(x, y, P(skin, shade - (1 if x > cx + 4 else 0)))
    img.rect(cx - 8, 2, cx + 9, 8, P(BROWN, 3))      # hair
    img.rect(cx - 9, 7, cx + 10, 9, P(TEAL, 9))      # headband
    # Eyes
    for ex in (cx - 5, cx + 3):
        if dead:
            img.line(ex, 12, ex + 2, 14, P(RED, 6))
            img.line(ex + 2, 12, ex, 14, P(RED, 6))
            continue
        img.rect(ex, 12, ex + 3, 14, P(GRAY, 15))
        look = {"left": 0, "right": 2}.get(kind, 1)
        img.set(ex + look, 12, P(GRAY, 1))
        img.set(ex + look, 13, P(GRAY, 1))
        if pain >= 3:
            img.rect(ex, 12, ex + 3, 13, P(skin, 6))  # heavy eyelids
    # Brows
    if kind == "rampage":
        img.line(cx - 6, 9, cx - 2, 11, P(BROWN, 2))
        img.line(cx + 6, 9, cx + 2, 11, P(BROWN, 2))
    elif not dead:
        img.rect(cx - 6, 10, cx - 1, 11, P(BROWN, 2))
        img.rect(cx + 2, 10, cx + 7, 11, P(BROWN, 2))
    img.rect(cx, 15, cx + 1, 19, P(skin, 6))          # nose
    # Mouth
    if kind == "grin":
        img.rect(cx - 5, 21, cx + 6, 24, P(GRAY, 1))
        img.rect(cx - 4, 21, cx + 5, 23, P(GRAY, 15))
    elif kind == "rampage":
        img.rect(cx - 3, 20, cx + 4, 25, P(GRAY, 1))
        img.rect(cx - 3, 20, cx + 4, 21, P(GRAY, 14))
    elif dead:
        img.rect(cx - 2, 21, cx + 3, 24, P(GRAY, 1))
    else:
        img.rect(cx - 3, 22, cx + 4, 23, P(RED, 4))
    # Damage: bruises, then blood.
    if pain >= 1:
        img.rect(cx + 4, 17, cx + 7, 19, P(PURPLE, 6))
    if pain >= 2 or dead:
        img.line(cx - 4, 9, cx - 6, 18, P(RED, 7))
    if pain >= 3 or dead:
        img.line(cx + 6, 9, cx + 7, 16, P(RED, 7))
        img.rect(cx - 7, 19, cx - 4, 21, P(PURPLE, 5))
    if pain >= 4 or dead:
        img.line(cx - 1, 9, cx - 2, 14, P(RED, 6))
        img.line(cx + 2, 24, cx + 3, 27, P(RED, 6))
    return img


def hud_faces(rng):
    frames = [face(rng, pain, kind) for pain in range(5)
              for kind in ("straight", "left", "right", "grin", "rampage")]
    frames.append(face(rng, 4, "dead"))
    strip = Image(FACE_W * len(frames), FACE_H)
    for i, f in enumerate(frames):
        strip.blit(f, i * FACE_W, 0, skip=None)
    return strip


# --- weapon slot icons -----------------------------------------------------------
# 24x12 each, slots 1-6 in a strip: the slot number, then a silhouette.

def hud_arms(rng, font):
    icon_w, icon_h = 24, 12
    strip = Image(icon_w * 6, icon_h, P(GRAY, 1))
    steel, wood = P(STEEL, 10), P(BROWN, 9)
    for slot in range(6):
        ox = slot * icon_w
        text(strip, font, ox, 2, str(slot + 1), P(YELLOW, 12))
        x = ox + 9
        if slot == 0:    # knife
            strip.line(x + 1, 8, x + 11, 3, steel, 2)
            strip.rect(x, 7, x + 4, 10, wood)
        elif slot == 1:  # pistol
            strip.rect(x, 3, x + 12, 6, steel)
            strip.rect(x + 7, 6, x + 11, 10, steel)
        elif slot == 2:  # double-barrel shotgun
            strip.rect(x, 3, x + 10, 5, steel)
            strip.rect(x, 5, x + 10, 7, P(STEEL, 7))
            strip.rect(x + 9, 3, x + 14, 9, wood)
        elif slot == 3:  # future: rifle
            strip.rect(x, 4, x + 14, 6, steel)
            strip.rect(x + 4, 6, x + 7, 10, steel)
        elif slot == 4:  # future: launcher
            strip.rect(x, 3, x + 14, 8, steel)
            strip.rect(x + 5, 8, x + 8, 10, steel)
        else:            # future: energy weapon
            strip.rect(x, 3, x + 12, 8, steel)
            strip.rect(x + 2, 4, x + 6, 7, P(TEAL, 13))
    return strip


# --- screens ---------------------------------------------------------------------

def gfx_win(rng, medium, title):
    """Win screen background (320x200). The game prints its result, score
    and prompt lines on the plain ground below y = 150."""
    img = Image(320, 200)
    stops = [(0, P(BLUE, 2)), (70, P(PURPLE, 6)), (120, P(ORANGE, 10)), (150, P(YELLOW, 13))]
    for y in range(150):
        for (y0, c0), (y1, c1) in zip(stops, stops[1:]):
            if y0 <= y <= y1:
                t = (y - y0) / (y1 - y0)
                for x in range(320):
                    img.set(x, y, c1 if rng.random() < t else c0)
                break
    for _ in range(50):
        img.set(rng.randrange(320), rng.randrange(60), P(GRAY, rng.choice((11, 15))))
    for y in range(110, 150):  # rising sun
        half = int((40 * 40 - (y - 150) ** 2) ** 0.5) if abs(y - 150) < 40 else 0
        img.rect(160 - half, y, 160 + half, y + 1, P(YELLOW, 15))
    img.rect(0, 150, 320, 200, P(GREEN, 3))  # ground
    for x in range(0, 320, 2):
        img.set(x, 150, P(GREEN, 6))
    # Title in the medium font, gold, at 2x if it fits.
    scale = 2 if medium.width(title) * 2 <= 304 else 1
    medium.draw(img, (320 - medium.width(title) * scale) // 2, 40, title, YELLOW, scale)
    return img


# --- status bar ----------------------------------------------------------------

def hud_stbar(rng, small, labels):
    """Boxes for AMMO | HEALTH | face | weapon slots | SCORE. The game draws
    the numbers, face and icons; see the layout constants in src/hud.c."""
    img = Image(320, 32)
    img.shade_rect(0, 0, 320, 32, STEEL, 5, 1, rng)
    img.rect(0, 0, 320, 1, P(STEEL, 10))
    boxes = ((2, 58, 3, 29, labels[0]), (60, 134, 3, 29, labels[1]), (137, 167, 1, 31, None),
             (169, 251, 1, 31, None), (253, 302, 3, 29, labels[2]), (304, 318, 1, 31, None))
    for x0, x1, y0, y1, label in boxes:
        img.bevel(x0, y0, x1, y1, STEEL, 2, 9)
        img.rect(x0 + 1, y0 + 1, x1 - 1, y1 - 1, P(GRAY, 1))
        if label:
            if small.width(label) > x1 - x0 - 6:
                raise SystemExit(f"status bar label {label!r} is too wide")
            small.draw(img, x0 + 5, 21, label, STEEL)
    return img


def text_images(palette):
    """Writes the images with words in them, for every language. Each has
    its own random seed so the languages differ only in their words."""
    small, medium = GameFont("small"), GameFont("medium")
    for lang, texts in IMAGE_TEXTS.items():
        base = DATA if lang == "en" else DATA / "lang" / lang
        write_png(base / "hud" / "stbar.png",
                  hud_stbar(random.Random("stbar"), small, texts["stbar"]), palette)
        write_png(base / "sprites" / "exit.png",
                  spr_exit(random.Random("exit"), small, texts["exit"]), palette, TRANSPARENT)


def main():
    global FORCE
    args = sys.argv[1:]
    FORCE = "--force" in args
    args = [a for a in args if a != "--force"]
    if args not in ([], ["--text-images"]):
        raise SystemExit("usage: gen_placeholder_art.py [--text-images] [--force]")
    if args == ["--text-images"]:
        text_images(build_palette())
        print(f"wrote the status bar and exit sign for: {', '.join(IMAGE_TEXTS)}")
        return
    palette = build_palette()
    (DATA / "palette.pal").write_bytes(bytes(c for rgb in palette for c in rgb))
    font = load_font()
    rng = random.Random(486)

    art = {
        "textures/tech1": tex_tech, "textures/metal1": tex_metal,
        "textures/brick1": tex_brick, "textures/stone1": tex_stone,
        "textures/wood1": tex_wood, "textures/door1": tex_door,
        "textures/doortrak": tex_doortrak, "textures/lift1": tex_lift,
        "textures/step1": tex_step, "textures/sky1": tex_sky,
        "flats/floor1": flat_tiles, "flats/floor2": flat_grate,
        "flats/ceil1": flat_light, "flats/ceil2": flat_concrete,
        "flats/grass1": flat_noise(GREEN, 5, 8), "flats/dirt1": flat_dirt,
        "flats/slime1": flat_slime, "flats/liftflr": flat_hazard,
    }
    for name, make in art.items():
        write_png(DATA / f"{name}.png", make(rng), palette)
    sprites = {"lamp": spr_lamp, "column": spr_column, "barrel": spr_barrel}
    for name, make in sprites.items():
        write_png(DATA / "sprites" / f"{name}.png", make(rng), palette, TRANSPARENT)
    text_images(palette)

    # First-person weapons are drawn at half size and doubled, which gives
    # them roughly Doom's on-screen size with chunky placeholder pixels.
    weapons = {
        "w_knife": knife_frame(0), "w_knife2": knife_frame(1), "w_knife3": knife_frame(2),
        "w_pistol": pistol_frame(False), "w_pistol2": pistol_frame(True),
        "w_pflash": pistol_flash(),
        "w_sgun": shotgun_frame(0), "w_sgun2": shotgun_frame(1),
        "w_sgun3": shotgun_frame(2), "w_sgun4": shotgun_frame(3),
        "w_sflash": shotgun_flash(),
    }
    more = {name: img.scaled(2) for name, img in weapons.items()}
    more.update({"p_clip": spr_clip(rng), "p_shells": spr_shells(rng),
                 "p_sgun": spr_sgun_pickup(rng)})
    for name, img in more.items():
        write_png(DATA / "sprites" / f"{name}.png", img, palette, TRANSPARENT)
    write_png(DATA / "hud" / "faces.png", hud_faces(rng), palette)
    write_png(DATA / "hud" / "arms.png", hud_arms(rng, font), palette)

    # Keycards and the doors they open.
    locked = {"textures/doorred": tex_door_locked(RED), "textures/dooryel": tex_door_locked(YELLOW),
              "textures/trakred": tex_doortrak_locked(RED),
              "textures/trakyel": tex_doortrak_locked(YELLOW)}
    for name, make in locked.items():
        write_png(DATA / f"{name}.png", make(rng), palette)
    red, yellow = keycard(RED), keycard(YELLOW)
    write_png(DATA / "sprites" / "p_redcard.png", red, palette, TRANSPARENT)
    write_png(DATA / "sprites" / "p_yelcard.png", yellow, palette, TRANSPARENT)
    cards = Image(20, 11, P(GRAY, 1))
    cards.blit(red, 0, 0)
    cards.blit(yellow, 10, 0)
    write_png(DATA / "hud" / "cards.png", cards, palette)
    print(f"wrote palette, {len(art) + len(locked)} textures/flats, "
          f"{len(sprites) + len(more) + 3} sprites, status bar, faces, weapon and card icons")
    if kept:
        print(f"kept {len(kept)} files of real art (--force overwrites them)")


if __name__ == "__main__":
    main()
