#!/usr/bin/env python3
"""Frankie's face for the Dreamcast's memory unit screen (48x32, one bit): drawn here as text, the status
bar's 26 faces made from it in the status bar's order (src/hud.c). Writes src/platform/dc_face.h, and with
a path as an argument a preview picture of them all. Requires Pillow for the preview only."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
W, H = 24, 29

# The left half; the right one is its mirror.
HALF = """
.......#####
.....#######
....########
...#########
...####.....
...###......
...##.......
...##.......
..###.......
..#.#.......
..#.#.......
..###.....#.
...##.....#.
...##....#..
...#....####
...#..######
...#.###....
...#........
....#.....##
.....#......
......######
......##....
....#####...
..###.##....
.###...##...
###.#...##..
##.###...##.
###.#.....##
####.#.....#
"""


def base():
    rows = [r for r in HALF.split("\n") if r]
    assert len(rows) == H and all(len(r) == W // 2 for r in rows)
    return [list(r + r[::-1]) for r in rows]


def draw(g, x, y, art):
    """'#' dark, 'o' light, '.' left as it is."""
    for j, row in enumerate(art):
        for i, c in enumerate(row):
            if c != ".":
                g[y + j][x + i] = "#" if c == "#" else "."


def features(g, brows, eyes, mouth):
    draw(g, 6, 6, brows[0])
    draw(g, 13, 6, brows[1])
    draw(g, 6, 9, eyes)
    draw(g, 13, 9, eyes)
    if mouth:
        draw(g, 8, 16, mouth)


BROWS = (["ooooo", "#####"], ["ooooo", "#####"])
ANGRY = (["##ooo", "o####"], ["ooo##", "####o"])
WORRY = (["oo###", "###oo"], ["###oo", "oo###"])
EYES = {0: ["o##oo", "o##oo"], -1: ["##ooo", "##ooo"], 1: ["ooo##", "ooo##"]}
STRAIGHT = ["oooooooo", "o######o"]
GRIN = ["########", "#oooooo#", "o######o"]
ROAR = ["o######o", "#oooooo#", "########", "o######o"]
HURT = ["o######o", "##oooo##"]

# What each level of hurt adds to the ones before (x, y, picture).
WOUNDS = [
    [],
    [(15, 3, ["##", ".#", ".#"])],
    [(7, 12, ["#.#", ".#.", "#.#"]), (16, 5, ["#", "#"])],
    [(6, 3, ["###", "##.", ".#.", ".#.", ".#."]), (14, 17, ["#", "#", "#"])],
    [(16, 11, ["##", "###", ".##", "..#"]), (11, 3, ["##", ".#", ".#"]), (9, 18, ["#", "#", "#"])],
]


def face(level, look):
    g = base()
    if look == "grin":
        features(g, BROWS, EYES[0], GRIN)
    elif look == "rage":
        features(g, ANGRY, EYES[0], ROAR)
    else:
        features(g, WORRY if level >= 3 else BROWS, EYES[look], HURT if level >= 2 else STRAIGHT)
    for wounds in WOUNDS[:level + 1]:
        for x, y, art in wounds:
            draw(g, x, y, art)
    return g


def dead():
    g = base()
    cross = ["#o#", "o#o", "#o#"]
    draw(g, 6, 6, ["ooooo", "ooooo"])
    draw(g, 13, 6, ["ooooo", "ooooo"])
    draw(g, 7, 8, cross)
    draw(g, 14, 8, cross)
    draw(g, 8, 16, ["oooooooo", "oo####oo", "o#oooo#o", "oo####oo"])
    for wounds in WOUNDS:
        for x, y, art in wounds:
            if (x, y) != (7, 12):
                draw(g, x, y, art)
    return g


def main():
    frames = []
    for level in range(5):
        frames += [face(level, look) for look in (0, -1, 1, "grin", "rage")]
    frames.append(dead())
    with open(ROOT / "src" / "platform" / "dc_face.h", "w", newline="\n") as f:
        f.write("/* Made by tools/build_vmu_face.py: the status bar's faces, in its order, a row a word with the\n"
                "   leftmost pixel in bit %d. */\n\n#define DC_FACE_W %d\n#define DC_FACE_H %d\n\n"
                "static const uint32_t dc_face[%d][DC_FACE_H] = {\n" % (W - 1, W, H, len(frames)))
        for g in frames:
            words = [int("".join("1" if c == "#" else "0" for c in row), 2) for row in g]
            f.write("    {\n")
            for i in range(0, H, 8):
                f.write("        " + " ".join("0x%06x," % w for w in words[i:i + 8]) + "\n")
            f.write("    },\n")
        f.write("};\n")
    if len(sys.argv) > 1:
        preview(frames, sys.argv[1])


def preview(frames, path):
    from PIL import Image, ImageDraw
    s, lcd_w, lcd_h = 4, 48, 32
    sheet = Image.new("RGB", (5 * (lcd_w * s + 8) + 8, 6 * (lcd_h * s + 8) + 8), (60, 60, 70))
    d = ImageDraw.Draw(sheet)
    for n, g in enumerate(frames):
        ox, oy = 8 + n % 5 * (lcd_w * s + 8), 8 + n // 5 * (lcd_h * s + 8)
        d.rectangle([ox, oy, ox + lcd_w * s - 1, oy + lcd_h * s - 1], fill=(160, 200, 130))
        for y, row in enumerate(g):
            for x, c in enumerate(row):
                if c == "#":
                    px, py = ox + (x + 12) * s, oy + (y + 1) * s
                    d.rectangle([px, py, px + s - 1, py + s - 1], fill=(20, 40, 40))
    sheet.save(path)


if __name__ == "__main__":
    main()
