#!/usr/bin/env python3
"""Generates the game palette and placeholder art into data/.

    python tools/gen_placeholder_art.py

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
import zlib
from pathlib import Path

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

    def bevel(self, x0, y0, x1, y1, ramp, light, dark):
        for x in range(x0, x1):
            self.set(x, y0, P(ramp, light))
            self.set(x, y1 - 1, P(ramp, dark))
        for y in range(y0, y1):
            self.set(x0, y, P(ramp, light))
            self.set(x1 - 1, y, P(ramp, dark))


def write_png(path, img, palette, transparent=None):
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
    path.write_bytes(png)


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


def spr_medkit(rng):
    img = Image(24, 16, TRANSPARENT)
    img.rect(0, 2, 24, 16, P(GRAY, 13))
    img.rect(0, 15, 24, 16, P(GRAY, 8))
    img.rect(8, 0, 16, 3, P(GRAY, 9))
    img.rect(10, 5, 14, 14, P(RED, 11))
    img.rect(7, 8, 17, 11, P(RED, 11))
    return img


def spr_exit(rng, font):
    """The level exit: a terminal with a big button, used to finish."""
    img = Image(32, 48, TRANSPARENT)
    img.rect(4, 40, 28, 48, P(STEEL, 4))            # base
    img.shade_rect(6, 14, 26, 40, STEEL, 7, 1, rng)  # pedestal
    img.rect(6, 14, 8, 40, P(STEEL, 11))
    img.rect(0, 0, 32, 14, P(STEEL, 3))             # sign
    text(img, font, 0, 3, "EXIT", P(GREEN, 14))
    img.rect(9, 18, 23, 28, P(TEAL, 6))             # screen
    img.rect(11, 20, 21, 26, P(TEAL, 12))
    img.rect(12, 31, 20, 37, P(RED, 9))             # button
    img.rect(13, 31, 19, 34, P(RED, 13))
    return img


def spr_gun(rng):
    """First-person weapon, drawn at the bottom centre of the view."""
    img = Image(64, 56, TRANSPARENT)
    img.rect(26, 0, 38, 30, P(STEEL, 5))      # barrel
    img.rect(28, 0, 30, 30, P(STEEL, 10))
    img.rect(24, 0, 40, 4, P(STEEL, 3))
    img.rect(20, 22, 44, 48, P(STEEL, 6))     # body
    img.rect(20, 22, 22, 48, P(STEEL, 10))
    img.rect(26, 30, 38, 40, P(TEAL, 13))     # energy cell
    img.rect(29, 32, 35, 38, P(TEAL, 15))
    img.rect(14, 40, 50, 56, P(SKIN, 8))      # hand
    img.rect(14, 40, 50, 42, P(SKIN, 11))
    for x in (20, 28, 36, 44):
        img.rect(x, 42, x + 1, 56, P(SKIN, 5))
    return img


# --- screens ---------------------------------------------------------------------

def gfx_win(rng, font):
    """Win screen background (320x200). The game prints the result line at
    y = 162 and its prompt at y = 180, on the plain ground."""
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
    # Title: the 8x8 font at 2x with a dark outline.
    s, scale = "MISSION COMPLETE", 2
    x0 = (320 - len(s) * 8 * scale) // 2
    for dx, dy, c in ((-2, 0, P(GRAY, 0)), (2, 0, P(GRAY, 0)), (0, -2, P(GRAY, 0)),
                      (0, 2, P(GRAY, 0)), (0, 0, P(YELLOW, 14))):
        for i, ch in enumerate(s):
            g = font[ord(ch)]
            for row in range(8):
                for col in range(8):
                    if g[row] >> col & 1:
                        img.rect(x0 + (i * 8 + col) * scale + dx, 40 + row * scale + dy,
                                 x0 + (i * 8 + col + 1) * scale + dx,
                                 40 + (row + 1) * scale + dy, c)
    return img


# --- status bar ----------------------------------------------------------------

def hud_stbar(rng, font):
    img = Image(320, 32)
    img.shade_rect(0, 0, 320, 32, STEEL, 5, 1, rng)
    img.rect(0, 0, 320, 1, P(STEEL, 10))
    for x0, x1, label in ((4, 104, "HEALTH"), (108, 208, "ARMOR"), (212, 316, None)):
        img.bevel(x0, 3, x1, 29, STEEL, 2, 9)
        img.rect(x0 + 1, 4, x1 - 1, 28, P(GRAY, 1))
        if label:
            text(img, font, x0 + 6, 21, label, P(STEEL, 9))
    text(img, font, 236, 12, "FJONES", P(TEAL, 12))
    return img


def main():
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
    sprites = {"lamp": spr_lamp, "column": spr_column, "barrel": spr_barrel,
               "medkit": spr_medkit, "gun": spr_gun}
    for name, make in sprites.items():
        write_png(DATA / "sprites" / f"{name}.png", make(rng), palette, TRANSPARENT)
    write_png(DATA / "hud" / "stbar.png", hud_stbar(rng, font), palette)
    write_png(DATA / "sprites" / "exit.png", spr_exit(rng, font), palette, TRANSPARENT)
    write_png(DATA / "gfx" / "win.png", gfx_win(rng, font), palette)
    print(f"wrote palette, {len(art)} textures/flats, {len(sprites) + 1} sprites, "
          "status bar, win screen")


if __name__ == "__main__":
    main()
