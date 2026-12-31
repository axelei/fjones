#!/usr/bin/env python3
"""Builds and inspects DATA.PAK archives.

Format (all integers little-endian):

    header     16 bytes   magic "FJPK", u32 version (2), u32 count, u32 dir_offset
    directory  count x 64 bytes, sorted by name:
                          u32 offset, u32 size, char name[56] (NUL-padded)
    data       the files, uncompressed, back to back

Our own formats (.img .pic .tex .flt .spr .snd .lmp .fnt) start with 4 bytes,
"FJ", u8 version of the format, u8 0, so that a player's file (mods/) says
what it is; the layouts below are what follows them. The game skips them
(src/pak.c). Maps have their own version (tools/mapbuild.py).

Entry names are paths relative to the data directory, lowercase, with '/'
separators, at most 55 bytes of ASCII.

Some source files are converted while packing. Images can be PNGs of any
kind: grayscale, RGB, RGBA or indexed, 1 to 16 bits per channel,
interlaced or not. "Game palette" means data/palette.pal. Colors that are
in the game palette are used as they are; any other color is dithered to
it (serpentine Floyd-Steinberg at half strength, matching colors as the eye
does), so art drawn with the game palette packs exactly and any other art is
converted automatically, without much grain.

    gfx/*.png       -> .img   u16 width, u16 height, u8 palette[256 * 3]
                              (8-bit RGB, padded with black), u8
                              pixels[width * height]. An indexed PNG keeps
                              its own palette (the title screen fades into
                              it); any other PNG is dithered to the game
                              palette, which is stored with it
    hud/*.png       -> .pic   u16 width, u16 height, pixels row-major,
                              game palette
    textures/*.png  -> .tex   u16 width, u16 height (both powers of two),
                              pixels column-major, game palette
    flats/*.png     -> .flt   64 x 64 pixels row-major, game palette
    sprites/*.png   -> .spr   u16 width, u16 height, i16 left offset,
                              i16 top offset, u32 column offsets[width]
                              (from the entry start), then per column:
                              posts of (u8 top, u8 length, pixels[length])
                              ended by 0xFF. Pixels with alpha < 128 are
                              left out. The origin is the bottom centre.

Images other than sprites are opaque: partly transparent pixels are blended
onto black.
    *.cmap          -> .lmp   light tables: "palette = FILE" and
                              "levels = N" lines; N x 256 bytes mapping each
                              color to its nearest match darkened by
                              level / N (level 0 = full brightness)
    *.trans         -> .lmp   a colour swap: 256 bytes mapping each color
                              of the "from" hues to the color of the same
                              brightness among the "strong" (or, for a
                              greyer one, "weak") hues; the rest kept as is
    *.shirts        -> .lmp   the players' shirt colours: a line "turn sat
                              val" each; 256 bytes a line mapping each color
                              to itself, or for the shirt's reds to the
                              nearest of the turned color
    maps/*.json     -> .map   see tools/mapbuild.py
    sounds/v*.wav -> .snd   as below, but at 11025 (spoken lines)
    sounds/*.wav    -> .snd   u16 sample rate (22050), u16 0, u32 length,
                              then 8-bit unsigned mono samples. PCM WAV of
                              8 or 16 bits, any rate (resampled to 22050),
                              mono or stereo (mixed down: the game places
                              sounds left and right itself)
    lang/CODE.ini   -> as is, after checking: texts of one language as
                              UTF-8 "key = value" lines (see src/lang.c).
                              Other languages are checked against en.ini:
                              no unknown keys, the same printf placeholders.
    lang/CODE/PATH  -> converted like PATH: that resource in language CODE
    fonts/NAME/     -> fonts/NAME.fnt: a folder with font.json (cap,
                              ascent, descent, spacing, space, tint) and
                              one uXXXX.png per Latin-1 character, all
                              ascent + cap + descent high. Packed as
                              "FJFN", u8 height, u8 ascent, u8 cap,
                              i8 spacing, u8 space, u8 tint, u16 256,
                              u8 widths[256] (0 = none), u32 offsets[256],
                              then each glyph's rows: shade 0-15 (the
                              pixel's brightness) or 0xFF transparent.
                              Missing lowercase falls back to capitals.

Voices: the texts and pictures of every language in data/lang always go into the
pack, but the spoken lines (lang/<code>/sounds, the bulk of a language) only
for the languages in a list: --voices es,fr or the environment variable
FJ_VOICES ("all", or nothing, is every one). English's are the game's own and
always in. A language without its voices is still offered, and Frankie speaks
English in it.

Usage:
    mkpak.py build OUTPUT DATA_DIR [--voices CODES]
    mkpak.py list PAK
"""

import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import zlib
from pathlib import Path

import mapbuild

MAGIC = b"FJPK"
VERSION = 2
HEADER = struct.Struct("<4sIII")
ENTRY = struct.Struct("<II56s")
NAME_MAX = ENTRY.size - 8 - 1
GAME_PALETTE = "palette.pal"


def fail(msg):
    sys.exit(f"mkpak: {msg}")


CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
# Adam7 passes: x start, y start, x step, y step.
ADAM7 = ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4),
         (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2))


class Png:
    """A decoded PNG: width, height, rgba (one (r, g, b, a) tuple of 8-bit
    values per pixel, row-major) and, for indexed images, palette (RGB
    bytes) and indices (one byte per pixel); both None otherwise."""

    def __init__(self, width, height, rgba, palette=None, indices=None):
        self.width, self.height, self.rgba = width, height, rgba
        self.palette, self.indices = palette, indices


def unfilter(raw, pos, rows, stride, bpp, path):
    """Undoes the scanline filters of rows lines of stride bytes starting
    at raw[pos]. Returns (lines, position after them)."""
    lines, prev = [], bytearray(stride)
    for _ in range(rows):
        filt = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        if len(line) != stride:
            fail(f"{path}: truncated image data")
        if filt == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif filt == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif filt == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + (a + prev[i]) // 2) & 255
        elif filt == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else b if pb <= pc else c
                line[i] = (line[i] + pred) & 255
        elif filt != 0:
            fail(f"{path}: bad scanline filter {filt}")
        lines.append(line)
        prev = line
    return lines, pos


def samples(line, count, depth):
    """Returns the first count samples of a scanline at the bit depth."""
    if depth == 8:
        return line[:count]
    if depth == 16:
        return [line[i] << 8 | line[i + 1] for i in range(0, 2 * count, 2)]
    per_byte, mask = 8 // depth, (1 << depth) - 1
    return [line[i // per_byte] >> (8 - depth * (i % per_byte + 1)) & mask
            for i in range(count)]


def read_png(path):
    """Decodes a PNG of any color type and bit depth, interlaced or not."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        fail(f"{path}: not a PNG file")
    pos, idat, palette, header, trns = 8, [], None, None, None
    while pos + 8 <= len(data):
        length, tag = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif tag == b"PLTE":
            palette = body
        elif tag == b"tRNS":
            trns = body
        elif tag == b"IDAT":
            idat.append(body)
        elif tag == b"IEND":
            break
    if header is None:
        fail(f"{path}: no IHDR chunk")

    width, height, depth, color_type, _, _, interlace = header
    channels = CHANNELS.get(color_type)
    if channels is None or depth not in (1, 2, 4, 8, 16):
        fail(f"{path}: unsupported color type {color_type} / bit depth {depth}")
    if color_type == 3 and palette is None:
        fail(f"{path}: indexed PNG without a palette")

    raw = zlib.decompress(b"".join(idat))
    bpp = max(1, depth * channels // 8)
    passes = ADAM7 if interlace else ((0, 0, 1, 1),)
    values = [None] * (width * height)  # raw samples per pixel
    pos = 0
    for xs, ys, xstep, ystep in passes:
        pw = (width - xs + xstep - 1) // xstep
        ph = (height - ys + ystep - 1) // ystep
        if pw <= 0 or ph <= 0:
            continue
        stride = (pw * channels * depth + 7) // 8
        lines, pos = unfilter(raw, pos, ph, stride, bpp, path)
        for row, line in enumerate(lines):
            s = samples(line, pw * channels, depth)
            base = (ys + row * ystep) * width + xs
            for col in range(pw):
                values[base + col * xstep] = tuple(s[col * channels:(col + 1) * channels])

    if color_type == 3:
        alpha = (trns or b"").ljust(256, b"\xff")
        pal = palette.ljust(768, b"\0")
        indices = bytes(v[0] for v in values)
        rgba = [(pal[3 * i], pal[3 * i + 1], pal[3 * i + 2], alpha[i]) for i in indices]
        return Png(width, height, rgba, palette, indices)

    maxv = (1 << depth) - 1
    scale = [v * 255 // maxv for v in range(maxv + 1)] if depth <= 8 else None

    def to8(v):
        return scale[v] if scale else (v * 255 + 32767) // 65535

    # tRNS for gray and RGB images names one fully transparent color.
    key = None
    if trns and color_type in (0, 2):
        n = channels
        key = struct.unpack(f">{n}H", trns[:2 * n]) if len(trns) >= 2 * n else None

    rgba = []
    for v in values:
        if color_type == 0:
            g = to8(v[0])
            rgba.append((g, g, g, 0 if v == key else 255))
        elif color_type == 4:
            g = to8(v[0])
            rgba.append((g, g, g, to8(v[1])))
        elif color_type == 2:
            rgba.append((to8(v[0]), to8(v[1]), to8(v[2]), 0 if v == key else 255))
        else:
            rgba.append((to8(v[0]), to8(v[1]), to8(v[2]), to8(v[3])))
    return Png(width, height, rgba)


def write_png(path, width, height, rgba):
    """Writes 8-bit RGBA pixels ((r, g, b, a) tuples, row-major) as a PNG."""
    def chunk(tag, body):
        return (struct.pack(">I", len(body)) + tag + body
                + struct.pack(">I", zlib.crc32(tag + body)))
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for p in rgba[y * width:(y + 1) * width]:
            raw += bytes(p)
    Path(path).write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b""))


# sRGB levels as linear light.
LINEAR = [v / 255 / 12.92 if v <= 10 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in range(256)]


def oklab(rgb):
    """A color as (lightness, green-red, blue-yellow), where equal distances
    look about equally different."""
    r, g, b = (LINEAR[v] for v in rgb[:3])
    l = (0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b) ** (1 / 3)
    m = (0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b) ** (1 / 3)
    s = (0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b) ** (1 / 3)
    return (0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s)


class Context:
    """Shared state for converters: the data directory and game palette."""

    def __init__(self, data_dir):
        self.data_dir = data_dir
        self._palette = None
        self._nearest = None
        self._seen = None

    @property
    def palette(self):
        if self._palette is None:
            raw = (self.data_dir / GAME_PALETTE).read_bytes()
            if len(raw) != 768:
                fail(f"{GAME_PALETTE} must be 768 bytes")
            self._palette = [tuple(raw[i:i + 3]) for i in range(0, 768, 3)]
        return self._palette

    def nearest(self, rgb):
        if self._nearest is None:
            self._nearest = {}
            for i, c in reversed(list(enumerate(self.palette))):
                self._nearest[c] = i  # exact colors; the first index wins
        best = self._nearest.get(rgb)
        if best is not None:
            return best
        r, g, b = rgb
        best_d = None
        for i, c in enumerate(self.palette):
            d = 2 * (c[0] - r) ** 2 + 4 * (c[1] - g) ** 2 + 3 * (c[2] - b) ** 2
            if best_d is None or d < best_d:
                best, best_d = i, d
        self._nearest[rgb] = best
        return best

    def seen_nearest(self, rgb):
        """The palette color that looks closest: in OKLab, with a difference of
        hue or saturation counting twice as much as one of lightness."""
        if self._seen is None:
            self._seen = {}
            for i, c in reversed(list(enumerate(self.palette))):
                self._seen[c] = i  # exact colors; the first index wins
            self._labs = [oklab(c) for c in self.palette]
        best = self._seen.get(rgb)
        if best is None:
            l, a, b = oklab(rgb)
            best_d = 1e9
            for i, c in enumerate(self._labs):
                d = (c[0] - l) * (c[0] - l) + 2 * ((c[1] - a) * (c[1] - a) + (c[2] - b) * (c[2] - b))
                if d < best_d:
                    best, best_d = i, d
            self._seen[rgb] = best
        return best

    def dither(self, width, height, rgb, skip):
        """Maps RGB pixels to game palette indices with serpentine
        Floyd-Steinberg error diffusion that passes on half of each error
        (all of it gives a harsh grain, with specks of the wrong color; none
        of it changes the color of whole surfaces). Pixels whose color is in the game
        palette produce no error, so an image drawn in the game palette
        comes out exact. Pixels flagged in skip are left at index 0 and
        neither take nor spread error."""
        out = bytearray(width * height)
        stride = 3 * (width + 2)  # one pixel of padding on each side
        cur, nxt = [0] * stride, [0] * stride
        for y in range(height):
            forward = not y & 1
            step = 1 if forward else -1
            for x in (range(width) if forward else range(width - 1, -1, -1)):
                i = y * width + x
                if skip[i]:
                    continue
                k = 3 * (x + 1)
                want = [min(255, max(0, rgb[i][c] + (cur[k + c] + 16 >> 5))) for c in range(3)]
                idx = self.seen_nearest(tuple(want))
                out[i] = idx
                got = self.palette[idx]
                ahead, behind = k + 3 * step, k - 3 * step
                for c in range(3):
                    e = want[c] - got[c]
                    if e:
                        cur[ahead + c] += 7 * e
                        nxt[behind + c] += 3 * e
                        nxt[k + c] += 5 * e
                        nxt[ahead + c] += e
            cur, nxt = nxt, [0] * stride
        return bytes(out)

    def to_game(self, path, keep_alpha=False):
        """Loads any PNG as game palette indices, dithering colors that are
        not in the palette.

        Returns (width, height, pixels, transparent) where transparent[i]
        tells whether pixel i is see-through (alpha < 128). With keep_alpha
        false, the image is opaque: partly transparent pixels are blended
        onto black."""
        png = read_png(path)
        if keep_alpha:
            transparent = [p[3] < 128 for p in png.rgba]
            rgb = png.rgba
        else:
            transparent = [False] * len(png.rgba)
            rgb = [p if p[3] == 255 else
                   (p[0] * p[3] // 255, p[1] * p[3] // 255, p[2] * p[3] // 255, 255)
                   for p in png.rgba]
        pixels = self.dither(png.width, png.height, rgb, transparent)
        return png.width, png.height, pixels, transparent


def is_pow2(n):
    return n > 0 and n & (n - 1) == 0


def convert_img(path, ctx):
    png = read_png(path)
    if png.width > 0xFFFF or png.height > 0xFFFF:
        fail(f"{path}: image too large")
    if png.palette is not None:
        palette, pixels = png.palette, png.indices
    else:
        _, _, pixels, _ = ctx.to_game(path)
        palette = b"".join(bytes(c) for c in ctx.palette)
    return struct.pack("<HH", png.width, png.height) + palette.ljust(768, b"\0") + pixels


def convert_pic(path, ctx):
    width, height, pixels, _ = ctx.to_game(path)
    return struct.pack("<HH", width, height) + pixels


def convert_tex(path, ctx):
    width, height, pixels, _ = ctx.to_game(path)
    if not (is_pow2(width) and is_pow2(height)) or height > 256:
        fail(f"{path}: textures need power-of-two sizes, at most 256 high")
    columns = bytes(pixels[y * width + x] for x in range(width) for y in range(height))
    return struct.pack("<HH", width, height) + columns


def convert_flt(path, ctx):
    width, height, pixels, _ = ctx.to_game(path)
    if (width, height) != (64, 64):
        fail(f"{path}: flats must be 64x64")
    return pixels


def convert_spr(path, ctx):
    width, height, pixels, transparent = ctx.to_game(path, keep_alpha=True)
    if height > 254:
        fail(f"{path}: sprites can be at most 254 pixels high")
    header = struct.pack("<HHhh", width, height, width // 2, height)
    columns, offset = [], len(header) + 4 * width
    offsets = []
    for x in range(width):
        col = bytearray()
        y = 0
        while y < height:
            if transparent[y * width + x]:
                y += 1
                continue
            start = y
            while y < height and not transparent[y * width + x]:
                y += 1
            col += bytes((start, y - start))
            col += bytes(pixels[yy * width + x] for yy in range(start, y))
        col.append(0xFF)
        offsets.append(offset)
        offset += len(col)
        columns.append(bytes(col))
    return header + struct.pack(f"<{width}I", *offsets) + b"".join(columns)


def convert_cmap(path, ctx):
    settings = {}
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            key, _, value = line.partition("=")
            settings[key.strip()] = value.strip()
    levels = int(settings.get("levels", 32))
    out = bytearray()
    cache = {}
    for level in range(levels):
        k = (levels - level) / levels
        for r, g, b in ctx.palette:
            rgb = (round(r * k), round(g * k), round(b * k))
            if rgb not in cache:
                cache[rgb] = ctx.nearest(rgb)
            out.append(cache[rgb])
    return bytes(out)


def convert_trans(path, ctx):
    import colorsys
    settings = {}
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            key, _, value = line.partition("=")
            settings[key.strip()] = value.strip()

    def hues(key):
        lo, _, hi = settings[key].partition("-")
        lo, hi = float(lo), float(hi)
        return (lambda h: lo <= h <= hi) if lo <= hi else (lambda h: h >= lo or h <= hi)

    def hsv(rgb):
        h, s, v = colorsys.rgb_to_hsv(*(c / 255 for c in rgb))
        return h * 360, s, v

    def luma(rgb):
        return 30 * rgb[0] + 59 * rgb[1] + 11 * rgb[2]

    src, strong, weak = hues("from"), hues("strong"), hues("weak")
    min_s, min_v = float(settings.get("min_saturation", 0)), float(settings.get("min_value", 0))
    strong_s = float(settings.get("strong_saturation", 0.4))
    pal = ctx.palette
    strong_ramp = [i for i in range(1, 256) if hsv(pal[i])[1] >= 0.3 and strong(hsv(pal[i])[0])]
    weak_ramp = [i for i in range(1, 256) if hsv(pal[i])[1] >= 0.2 and weak(hsv(pal[i])[0])
                 and i not in strong_ramp]
    if not strong_ramp or not weak_ramp:
        fail(f"{path}: the palette has no colours of the \"to\" hues")
    out = bytearray(range(256))
    for c in range(1, 256):
        h, s, v = hsv(pal[c])
        if src(h) and s >= min_s and v >= min_v:
            ramp = strong_ramp if s >= strong_s else weak_ramp
            out[c] = min(ramp, key=lambda i: abs(luma(pal[i]) - luma(pal[c])))
    return bytes(out)


def shirt_color(rgb, turn, sat, val):
    """The colour a player's shirt colour turns `rgb` into, or None where it is left as it is (only the shirt's pure reds turn)."""
    r, g, b = (c / 255 for c in rgb)
    mx, mn = max(r, g, b), min(r, g, b)
    d = mx - mn
    if d <= 0 or d / mx < 0.5:
        return None
    if mx == r:
        h = 60.0 * ((g - b) / d)
    elif mx == g:
        h = 60.0 * (2 + (b - r) / d)
    else:
        h = 60.0 * (4 + (r - g) / d)
    if h < 0:
        h += 360
    if 4 < h < 350:  # the skin and the shoes are from 10 up
        return None
    h = (h + turn) % 360
    s, v = min(1.0, d / mx * sat), mx * val
    # not colorsys.hsv_to_rgb: it rounds another way, one off in places
    f = h / 60.0 - int(h / 60.0)
    p, q, t = v * (1 - s), v * (1 - s * f), v * (1 - s * (1 - f))
    turned = ((v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q))[int(h / 60.0) % 6]
    return tuple(int(c * 255) for c in turned)


def read_shirts(path):
    colors = []
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].split()
        if line:
            colors.append((int(line[0]), float(line[1]), float(line[2])))
    if len(colors) != 16:  # NUM_PLAYER_COLORS in src/render.h
        fail(f"{path}: {len(colors)} colours, 16 are needed")
    return colors


def convert_shirts(path, ctx):
    pal = ctx.palette
    out = bytearray()
    for k, color in enumerate(read_shirts(path)):
        table = bytearray(range(256))
        for c in range(256):
            want = shirt_color(pal[c], *color) if k else None
            if want:
                table[c] = min(range(256), key=lambda i: 3 * (want[0] - pal[i][0]) ** 2
                               + 4 * (want[1] - pal[i][1]) ** 2 + 2 * (want[2] - pal[i][2]) ** 2)
        out += table
    return bytes(out)


# Tint names in the order of tint_id in src/font.h.
FONT_TINTS = ["chrome", "red", "gold", "green", "blue", "gray"]
FONT_HEADER = struct.Struct("<4sBBBbBBH")
# Polish letters beyond Latin-1, kept in the font's slots 0x80-0x8F in this order
# (the table in src/font.c is the same).
EXTRA_LETTERS = [0x104, 0x105, 0x106, 0x107, 0x118, 0x119, 0x141, 0x142,
                 0x143, 0x144, 0x15A, 0x15B, 0x179, 0x17A, 0x17B, 0x17C]


def convert_fnt(folder, ctx):
    """Packs a font folder: font.json plus one uXXXX.png per character."""
    meta_path = folder / "font.json"
    if not meta_path.exists():
        fail(f"{folder}: missing font.json")
    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    try:
        cap, ascent, descent = meta["cap"], meta["ascent"], meta["descent"]
        spacing, space, tint = meta["spacing"], meta["space"], FONT_TINTS.index(meta["tint"])
    except (KeyError, ValueError) as e:
        fail(f"{meta_path}: bad or missing setting ({e}); tints: {', '.join(FONT_TINTS)}")
    height = ascent + cap + descent
    if not 0 < height <= 255 or not -8 <= spacing <= 8 or not 0 < space < 64:
        fail(f"{meta_path}: settings out of range")

    glyphs = {}
    for path in sorted(folder.iterdir()):
        if path.name == "font.json":
            continue
        stem = path.stem.lower()
        if path.suffix.lower() != ".png" or len(stem) != 5 or stem[0] != "u":
            fail(f"{path}: font folders hold only font.json and uXXXX.png glyphs")
        code = int(stem[1:], 16)
        if code > 0xFF and code not in EXTRA_LETTERS:
            fail(f"{path}: only Latin-1 characters (u0000-u00ff) and the Polish letters are supported")
        png = read_png(path)
        if png.height != height or not 0 < png.width <= 255:
            fail(f"{path}: glyphs must be {height} pixels high (ascent + cap + descent)"
                 f" and 1-255 wide, not {png.width}x{png.height}")
        glyphs[code] = (png.width, bytes(
            0xFF if a < 128 else (max(r, g, b) * 15 + 127) // 255 for r, g, b, a in png.rgba))

    # Fill gaps: space and no-break space are blank, lowercase falls back
    # to uppercase (the small font has capitals only), soft hyphen to '-'.
    for code in (0x20, 0xA0):
        glyphs.setdefault(code, (space, b"\xff" * (space * height)))
    for code in list(range(256)) + EXTRA_LETTERS:
        upper = chr(code).upper()
        if code not in glyphs and len(upper) == 1 and ord(upper) in glyphs:
            glyphs[code] = glyphs[ord(upper)]
    # The Polish letters go in the font's slots 0x80-0x8F (src/font.c has the same table).
    glyphs = {EXTRA_LETTERS.index(c) + 0x80 if c > 0xFF else c: g for c, g in glyphs.items()}
    if 0xAD not in glyphs and 0x2D in glyphs:
        glyphs[0xAD] = glyphs[0x2D]

    widths, offsets, data = bytearray(256), [0] * 256, bytearray()
    base = FONT_HEADER.size + 256 + 4 * 256
    for code, (width, pixels) in sorted(glyphs.items()):
        widths[code] = width
        offsets[code] = base + len(data)
        data += pixels
    return (FONT_HEADER.pack(b"FJFN", height, ascent, cap, spacing, space, tint, 256)
            + bytes(widths) + struct.pack("<256I", *offsets) + bytes(data))


def convert_map(path, ctx):
    try:
        return mapbuild.build(path, ctx.data_dir)
    except mapbuild.MapError as e:
        fail(f"{path}: {e}")


PLACEHOLDER = re.compile(r"%(?:%|[-+ #0]*[0-9]*(?:\.[0-9]+)?((?:hh|h|ll|l|L|z|j|t)?[a-zA-Z]))")


def read_lang(path):
    """Parses a language file into {key: value}; see src/lang.c."""
    try:
        text = path.read_bytes().decode("utf-8")
    except UnicodeDecodeError:
        fail(f"{path}: not UTF-8")
    entries = {}
    for n, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line[0] in "#;":
            continue
        key, eq, value = line.partition("=")
        key, value = key.strip(), value.strip()
        if not eq or not key:
            fail(f"{path}:{n}: expected key = value")
        if key in entries:
            fail(f"{path}:{n}: {key} appears twice")
        bad = [c for c in value if (ord(c) > 0xFF and ord(c) not in EXTRA_LETTERS) or ord(c) < 0x20]
        if bad:
            fail(f"{path}:{n}: {bad[0]!r} is not a character the fonts have (Latin-1 and the Polish letters)")
        entries[key] = value
    return entries


def placeholders(value):
    return [m.group(1) for m in PLACEHOLDER.finditer(value) if m.group(1)]


def convert_lang(path, ctx):
    """Checks a language file against English (lang/en.ini) and packs it
    unchanged."""
    entries = read_lang(path)
    if path.stem.lower() != "en":
        english = read_lang(path.parent / "en.ini")
        for key, value in entries.items():
            if key not in english:
                fail(f"{path}: unknown key {key} (not in en.ini)")
            if placeholders(value) != placeholders(english[key]):
                fail(f"{path}: {key} must have the placeholders of en.ini "
                     f"({' '.join('%' + p for p in placeholders(english[key])) or 'none'})")
        missing = sorted(set(english) - set(entries))
        if missing:
            print(f"mkpak: {path.name}: {len(missing)} texts not translated, English is used: "
                  + ", ".join(missing[:5]) + (" ..." if len(missing) > 5 else ""))
    return path.read_bytes()


SOUND_RATE = 22050
VOICE_RATE = 11025  # v*.wav, spoken lines: half the size to read as one plays


def convert_snd(path, ctx):
    import wave
    target = VOICE_RATE if path.stem.lower().startswith("v") else SOUND_RATE
    try:
        with wave.open(str(path), "rb") as w:
            channels, width, rate = w.getnchannels(), w.getsampwidth(), w.getframerate()
            frames = w.readframes(w.getnframes())
    except (wave.Error, EOFError) as e:
        fail(f"{path}: not a PCM WAV file ({e})")
    if width not in (1, 2):
        fail(f"{path}: {8 * width}-bit samples (8 or 16 expected)")
    if width == 1:
        values = [b - 128 for b in frames]
        scale = 1
    else:
        values = list(struct.unpack(f"<{len(frames) // 2}h", frames))
        scale = 256
    mono = [sum(values[i:i + channels]) / channels / scale
            for i in range(0, len(values) - channels + 1, channels)]
    if rate != target and mono:
        # Linear interpolation; going down, a moving average first so
        # what's above the new Nyquist doesn't fold back.
        if rate > target:
            k = max(1, round(rate / target))
            mono = [sum(mono[max(0, i - k + 1):i + 1]) / min(k, i + 1) for i in range(len(mono))]
        n = int(len(mono) * target / rate)
        out_vals = []
        for j in range(n):
            t = j * rate / target
            i = int(t)
            f = t - i
            a = mono[min(i, len(mono) - 1)]
            b = mono[min(i + 1, len(mono) - 1)]
            out_vals.append(a + (b - a) * f)
        mono = out_vals
    out = bytes(max(0, min(255, int(round(v)) + 128)) for v in mono)
    return struct.pack("<HHI", target, 0, len(out)) + out


def converter_for(rel):
    """Returns (packed extension, converter) for a source path, or None."""
    parts, ext = rel.parts, rel.suffix.lower()
    top = parts[0] if len(parts) > 1 else ""
    if top.lower() == "lang":
        if len(parts) == 2 and ext == ".ini":
            return (".ini", convert_lang)
        if len(parts) > 3:
            # lang/<code>/<path>: a translated resource, converted like
            # the one at <path>.
            return converter_for(Path(*parts[2:]))
        fail(f"lang/{'/'.join(parts[1:])}: expected lang/<code>.ini or lang/<code>/<path>")
    if ext == ".png":
        return {
            "hud": (".pic", convert_pic),
            "textures": (".tex", convert_tex),
            "flats": (".flt", convert_flt),
            "sprites": (".spr", convert_spr),
        }.get(top, (".img", convert_img))
    if ext == ".cmap":
        return (".lmp", convert_cmap)
    if ext == ".trans":
        return (".lmp", convert_trans)
    if ext == ".shirts":
        return (".lmp", convert_shirts)
    if ext == ".json" and top == "maps":
        return (".map", convert_map)
    if ext == ".wav" and top == "sounds":
        return (".snd", convert_snd)
    return None


def voice_language(rel):
    """The language of a spoken line (lang/<code>/sounds/...), or None for any other file."""
    if len(rel.parts) >= 4 and rel.parts[0].lower() == "lang" and rel.parts[2].lower() == "sounds":
        return rel.parts[1].lower()
    return None


def voice_languages(data_dir):
    return sorted({voice_language(p.relative_to(data_dir)) for p in data_dir.rglob("*")
                   if p.is_file() and voice_language(p.relative_to(data_dir))})


def parse_voices(text, data_dir):
    """Which languages' spoken lines go in: 'all' (or nothing) is every one, else a
    comma list. English's (the game's own) are always in, and so is every
    language's text and pictures: only the voices are optional."""
    if text is None or text.strip().lower() in ("", "all"):
        return None
    wanted = {c.strip().lower() for c in text.split(",") if c.strip()} - {"en"}
    unknown = wanted - set(voice_languages(data_dir))
    if unknown:
        fail(f"no voices for: {', '.join(sorted(unknown))} "
             f"(there are voices for {', '.join(voice_languages(data_dir))})")
    return sorted(wanted)


def collect(data_dir, voices=None):
    files = {}
    for path in sorted(p for p in data_dir.rglob("*") if p.is_file()):
        rel = path.relative_to(data_dir)
        if voices is not None and voice_language(rel) not in (None, *voices):
            continue
        name = rel.as_posix().lower()
        if len(rel.parts) == 3 and rel.parts[0].lower() == "fonts":
            # A font folder becomes one entry; its files are read together.
            name = f"fonts/{rel.parts[1].lower()}.fnt"
            if name not in files:
                files[name] = (path.parent, (".fnt", convert_fnt))
            continue
        converter = converter_for(rel)
        if converter:
            name = name[:-len(path.suffix)] + converter[0]
        if not name.isascii():
            fail(f"non-ASCII file name: {name}")
        if len(name) > NAME_MAX:
            fail(f"name longer than {NAME_MAX} bytes: {name}")
        if name in files:
            fail(f"{files[name][0]} and {path} both map to entry {name}")
        files[name] = (path, converter)
    return dict(sorted(files.items()))


_worker_ctx = {}


def _convert(job):
    """Converts one file in a worker process; (blob, None), or (None,
    message) where a converter gave up."""
    path, convert, data_dir = job
    ctx = _worker_ctx.get(data_dir)
    if ctx is None:
        ctx = _worker_ctx[data_dir] = Context(data_dir)
    try:
        return convert(path, ctx), None
    except SystemExit as e:
        return None, str(e.code)


# The formats that start with their version (see the top; src/pak.c, src/mods.c).
FORMATS = (".img", ".pic", ".tex", ".flt", ".spr", ".snd", ".lmp", ".fnt")
FORMAT_VERSION = 1


def with_version(name, blob):
    """An entry as it is stored, and as a loose file of that name is."""
    return struct.pack("<2sBB", b"FJ", FORMAT_VERSION, 0) + blob if name.endswith(FORMATS) else blob


def convert_all(files, data_dir):
    """The packed contents of every entry, in order. The conversions take
    a while (they are plain Python), so they run on all the processors,
    the slowest files first."""
    todo = [(name, path, converter[1]) for name, (path, converter) in files.items() if converter]
    todo.sort(key=lambda t: -sum(f.stat().st_size for f in
                                 (t[1].iterdir() if t[1].is_dir() else [t[1]])))
    blobs = {}
    jobs = len(todo) > 8 and (os.cpu_count() or 1) > 1
    if jobs:
        with concurrent.futures.ProcessPoolExecutor() as pool:
            results = pool.map(_convert, [(p, c, data_dir) for _, p, c in todo], chunksize=1)
            for (name, _, _), (blob, error) in zip(todo, results):
                if error is not None:
                    fail(error)
                blobs[name] = blob
    else:
        ctx = Context(data_dir)
        for name, path, convert in todo:
            blobs[name] = convert(path, ctx)
    for name, (path, converter) in files.items():
        if not converter:
            blobs[name] = path.read_bytes()
    return [with_version(name, blobs[name]) for name in files]


KEEP_CACHED = 3 # packs kept in the cache, the newest


def inputs_hash(data_dir, voices=None):
    """What the pack is made from: the data files, the voices in it, and the
    tools that convert them."""
    h = hashlib.sha256()
    h.update(f"{MAGIC!r} {VERSION} {voices}".encode())
    for base in (data_dir, Path(__file__).parent):
        for path in sorted(p for p in base.rglob("*") if p.is_file() and "__pycache__" not in p.parts
                           and (base == data_dir or p.suffix == ".py")):
            h.update(path.relative_to(base).as_posix().encode() + b"\0")
            h.update(hashlib.sha256(path.read_bytes()).digest())
    return h.hexdigest()[:24]


def cache_dir():
    """Where finished packs are kept, so that every build of the same data
    (any platform, any build directory) reuses one: $FJ_PAK_CACHE, or
    build/pakcache in the source tree."""
    env = os.environ.get("FJ_PAK_CACHE")
    return Path(env) if env else Path(__file__).resolve().parent.parent / "build" / "pakcache"


def build(output, data_dir, voices=None):
    cached = cache_dir() / f"{inputs_hash(data_dir, voices)}.pak"
    if cached.is_file():
        shutil.copyfile(cached, output)
        print(f"mkpak: {output.name}: from the cache ({cached.name})")
        return
    build_new(output, data_dir, voices)
    try:
        cached.parent.mkdir(parents=True, exist_ok=True)
        tmp = cached.with_name(cached.name + f".{os.getpid()}.tmp")
        shutil.copyfile(output, tmp)
        tmp.replace(cached)
        for old in sorted(cached.parent.glob("*.pak"), key=lambda p: p.stat().st_mtime)[:-KEEP_CACHED]:
            old.unlink()
    except OSError:
        pass # a cache that can't be written is only slower


def build_new(output, data_dir, voices=None):
    files = collect(data_dir, voices)
    for name in files:
        parts = name.split("/")
        if parts[0] == "lang" and len(parts) > 2 and "/".join(parts[2:]) not in files:
            fail(f"{files[name][0]} translates {'/'.join(parts[2:])}, which does not exist")
    dir_offset = HEADER.size
    offset = dir_offset + ENTRY.size * len(files)

    directory = []
    blobs = convert_all(files, data_dir)
    for name, blob in zip(files, blobs):
        directory.append(ENTRY.pack(offset, len(blob), name.encode("ascii")))
        offset += len(blob)

    # Write to a temporary file first so a failed build never leaves a
    # truncated archive behind.
    tmp = output.with_name(output.name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(HEADER.pack(MAGIC, VERSION, len(files), dir_offset))
        f.writelines(directory)
        f.writelines(blobs)
    tmp.replace(output)
    print(f"mkpak: {output.name}: {len(files)} entries, {offset} bytes")


def list_pak(pak):
    data = pak.read_bytes()
    magic, version, count, dir_offset = HEADER.unpack_from(data)
    if magic != MAGIC:
        fail(f"{pak}: not a PAK file")
    print(f"version {version}, {count} entries")
    for i in range(count):
        offset, size, raw = ENTRY.unpack_from(data, dir_offset + i * ENTRY.size)
        name = raw.split(b"\0", 1)[0].decode("ascii")
        print(f"{offset:10} {size:10}  {name}")


def main(argv):
    if len(argv) >= 4 and argv[1] == "build":
        rest = argv[4:]
        text = os.environ.get("FJ_VOICES")
        if rest[:1] == ["--voices"] and len(rest) == 2:
            text = rest[1]
        elif rest:
            fail(__doc__.split("Usage:", 1)[1].rstrip())
        build(Path(argv[2]), Path(argv[3]), parse_voices(text, Path(argv[3])))
    elif len(argv) == 3 and argv[1] == "list":
        list_pak(Path(argv[2]))
    else:
        fail(__doc__.split("Usage:", 1)[1].rstrip())


if __name__ == "__main__":
    main(sys.argv)
