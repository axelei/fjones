#!/usr/bin/env python3
"""Builds the program icon from the hero's face.

    python tools/build_icon.py

Sources:
  art/icon/icon.png   128x128 portrait (PixelLab)
  art/icon/icon_256.png, icon_512.png
                      the same portrait drawn larger, for the large sizes
  art/faces/base.png  the 32x32 status bar face, for 32 and 16 (it reads
                      better that small); its flat background is removed

Writes res/fjones.ico (Windows, linked into the executable through
res/fjones.rc), res/fjones.icns (the macOS app bundle), Android's launcher icons, the pictures of the
PS3, PS4, PSP, Vita, Switch, 3DS and Wii in res/, and src/platform/gc_icon.h and dc_icon.h (the
GameCube's memory card screen and the Dreamcast's memory unit).

Every icon of the game is made from these portraits, never from another icon.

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


def portrait(bigs, n):
    """The portrait n pixels wide: as drawn if there is one of that size, else the
    next larger one reduced; past the largest, that one enlarged with sharp pixels."""
    for img in bigs:
        if img.width >= n:
            return img.copy() if img.width == n else img.resize((n, n), Image.LANCZOS)
    return bigs[-1].resize((n, n), Image.NEAREST)


def sized(bigs, small, n):
    return small.resize((n, n), Image.BOX) if n <= small.width else portrait(bigs, n)


def on(colour, img):
    """The picture over a flat background."""
    back = Image.new("RGBA", img.size, colour)
    back.alpha_composite(img)
    return back.convert("RGB")


def placed(size, colour, img, at):
    """The picture at a place of a flat background."""
    back = Image.new("RGBA", size, colour)
    back.alpha_composite(img, at)
    return back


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
    bigs = [Image.open(ROOT / "art/icon" / name).convert("RGBA")
            for name in ("icon.png", "icon_256.png", "icon_512.png")]
    big = bigs[0]
    small = without_background(Image.open(ROOT / "art/faces/base.png"))
    out = ROOT / "res"
    out.mkdir(exist_ok=True)

    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    ico = [sized(bigs, small, n) for n in ico_sizes]
    ico[-1].save(out / "fjones.ico", format="ICO",
                 sizes=[(n, n) for n in ico_sizes], append_images=ico[:-1])

    icns_sizes = [16, 32, 64, 128, 256, 512, 1024]
    icns = [sized(bigs, small, n) for n in icns_sizes]
    icns[-1].save(out / "fjones.icns", format="ICNS", append_images=icns[:-1])
    dark, night = (34, 22, 26, 255), (16, 16, 24, 255)
    for folder in ("ps4", "ps3", "vita", "wii"):
        (out / folder).mkdir(exist_ok=True)
    on(dark, portrait(bigs, 512)).save(out / "ps4" / "icon0.png")
    placed((320, 176), dark, portrait(bigs, 176), (72, 0)).convert("RGB").save(out / "ps3" / "ICON0.PNG")
    placed((144, 80), night, portrait(bigs, 80), (32, 0)).convert("RGB").save(out / "psp_icon0.png")
    placed((128, 128), night, portrait(bigs, 112), (8, 8)).convert("RGB").save(out / "vita" / "icon0.png")
    placed((840, 500), night, portrait(bigs, 300), (270, 100)).convert("RGB").save(out / "vita" / "bg0.png")
    on(dark, portrait(bigs, 256)).save(out / "switch_icon.jpg", quality=95, subsampling=0)
    on(night, portrait(bigs, 48)).save(out / "n3ds_icon.png")
    placed((128, 48), (24, 12, 20, 255), portrait(bigs, 48), (40, 0)).save(out / "wii" / "icon.png")
    for density, n in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
        portrait(bigs, n).save(ROOT / "android" / "res" / f"mipmap-{density}" / "ic_launcher.png")
    gamecube(big, ROOT / "src" / "platform" / "gc_icon.h")
    dreamcast(big, ROOT / "src" / "platform" / "dc_icon.h")
    print("wrote the Windows, macOS, Android and console icons")


if __name__ == "__main__":
    main()
