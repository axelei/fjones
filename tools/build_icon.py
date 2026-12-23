#!/usr/bin/env python3
"""Builds the program icon from the hero's face.

    python tools/build_icon.py

Sources:
  art/icon/icon.png   128x128 portrait (PixelLab), for 48 pixels and up
  art/faces/base.png  the 32x32 status bar face, for 32 and 16 (it reads
                      better that small); its flat background is removed

Writes res/fjones.ico (Windows, linked into the executable through
res/fjones.rc), res/fjones.icns (the macOS app bundle), res/ps4/icon0.png, res/ps3/ICON0.PNG and
src/platform/gc_icon.h and dc_icon.h (the GameCube's memory card screen
and the Dreamcast's memory unit). Large sizes are
whole-number pixel enlargements, so the pixels stay sharp.

Every icon of the game is made from art/icon/icon.png, never from another icon.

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


def on(colour, img):
    """The picture over a flat background."""
    back = Image.new("RGBA", img.size, colour)
    back.alpha_composite(img)
    return back.convert("RGB")


def gamecube(big, path):
    """32x32 in the console's RGB5A3 (opaque here), in its tiles of 4x4."""
    im = on((34, 22, 26, 255), big).resize((32, 32), Image.LANCZOS)
    words = []
    for ty in range(0, 32, 4):
        for tx in range(0, 32, 4):
            for y in range(ty, ty + 4):
                for x in range(tx, tx + 4):
                    r, g, b = im.getpixel((x, y))
                    words.append(0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3)
    with open(path, "w", newline="\n") as f:
        f.write("/* Made by tools/build_icon.py from art/icon/icon.png. */\n\n"
                "static const uint16_t gc_icon[32 * 32] = {\n")
        for i in range(0, len(words), 12):
            f.write("    " + " ".join("0x%04x," % w for w in words[i:i + 12]) + "\n")
        f.write("};\n")


def dreamcast(big, path):
    """The memory unit's file icon: 32x32 in 16 colours, two pixels a byte, the palette in ARGB4444."""
    im = on((34, 22, 26, 255), big).resize((32, 32), Image.LANCZOS)
    im = im.quantize(16, method=Image.MEDIANCUT, dither=Image.Dither.NONE)
    pal = (im.getpalette() + [0] * 48)[:48]
    words = [0xf000 | (pal[i] >> 4) << 8 | (pal[i + 1] >> 4) << 4 | pal[i + 2] >> 4 for i in range(0, 48, 3)]
    px = list(im.tobytes())
    data = [px[i] << 4 | px[i + 1] for i in range(0, len(px), 2)]
    with open(path, "w", newline="\n") as f:
        f.write("/* Made by tools/build_icon.py from art/icon/icon.png. */\n\n"
                "static const uint16_t dc_icon_palette[16] = {\n")
        for i in range(0, 16, 8):
            f.write("    " + " ".join("0x%04x," % w for w in words[i:i + 8]) + "\n")
        f.write("};\n\nstatic const uint8_t dc_icon[32 * 32 / 2] = {\n")
        for i in range(0, len(data), 16):
            f.write("    " + " ".join("0x%02x," % b for b in data[i:i + 16]) + "\n")
        f.write("};\n")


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
    (out / "ps4").mkdir(exist_ok=True)
    on((34, 22, 26, 255), big).resize((512, 512), Image.NEAREST).save(out / "ps4" / "icon0.png")
    (out / "ps3").mkdir(exist_ok=True)
    wide = Image.new("RGBA", (320, 176), (34, 22, 26, 255))
    wide.alpha_composite(big.resize((176, 176), Image.LANCZOS), (72, 0))
    wide.convert("RGB").save(out / "ps3" / "ICON0.PNG")
    gamecube(big, ROOT / "src" / "platform" / "gc_icon.h")
    dreamcast(big, ROOT / "src" / "platform" / "dc_icon.h")
    print("wrote the Windows, macOS, PS3, PS4, GameCube and Dreamcast icons")


if __name__ == "__main__":
    main()
