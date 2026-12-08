#!/usr/bin/env python3
"""Builds the program icon from the hero's face.

    python tools/build_icon.py

Sources:
  art/icon/icon.png   128x128 portrait (PixelLab), for 48 pixels and up
  art/faces/base.png  the 32x32 status bar face, for 32 and 16 (it reads
                      better that small); its flat background is removed

Writes res/fjones.ico (Windows, linked into the executable through
res/fjones.rc) and res/fjones.icns (the macOS app bundle). Large sizes are
whole-number pixel enlargements, so the pixels stay sharp.

Needs Pillow.
"""

from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent


def without_background(img):
    """Makes the colour at the corners transparent where it touches the edge."""
    img = img.convert("RGBA")
    w, h = img.size
    px = img.load()
    bg = px[0, 0]
    todo = [(x, y) for x in range(w) for y in (0, h - 1)] + \
           [(x, y) for y in range(h) for x in (0, w - 1)]
    seen = set()
    while todo:
        x, y = todo.pop()
        if (x, y) in seen or not (0 <= x < w and 0 <= y < h) or px[x, y] != bg:
            continue
        seen.add((x, y))
        px[x, y] = (0, 0, 0, 0)
        todo += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
    return img


def sized(big, small, n):
    if n <= small.width:
        return small.resize((n, n), Image.BOX)
    if n % big.width == 0:
        return big.resize((n, n), Image.NEAREST)
    return big.resize((n, n), Image.BOX if n < big.width else Image.NEAREST)


def main():
    big = Image.open(ROOT / "art/icon/icon.png").convert("RGBA")
    small = without_background(Image.open(ROOT / "art/faces/base.png"))
    out = ROOT / "res"
    out.mkdir(exist_ok=True)

    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    ico = [sized(big, small, n) for n in ico_sizes]
    ico[-1].save(out / "fjones.ico", format="ICO",
                 sizes=[(n, n) for n in ico_sizes], append_images=ico[:-1])

    icns_sizes = [16, 32, 64, 128, 256, 512, 1024]
    icns = [sized(big, small, n) for n in icns_sizes]
    icns[-1].save(out / "fjones.icns", format="ICNS", append_images=icns[:-1])
    print("wrote", out / "fjones.ico", "and", out / "fjones.icns")


if __name__ == "__main__":
    main()
