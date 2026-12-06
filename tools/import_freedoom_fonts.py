#!/usr/bin/env python3
"""Imports the Freedoom fonts into data/fonts/ (run once; the results are
committed and can then be edited by hand).

    python tools/import_freedoom_fonts.py [--force]

medium  "Denex" by Brett Harrell, Freedoom's menu font (graphics/text/
        fontchars/fontNNN.png), 15 pixels tall, ASCII 33-126.
small   Freedoom's HUD font (graphics/stcfnNNN.png), 7 pixels tall,
        ASCII 33-96 and 123-125.

Both are under Freedoom's BSD license; see CREDITS.txt. Files are fetched
from a pinned Freedoom commit. Each glyph is written as data/fonts/<font>/
uXXXX.png (XXXX = the character's code in hex), padded to the font's full
cell height: `ascent` empty rows above the capitals (room for accents),
then the capitals, then `descent` rows below (cedillas). Existing glyphs
are kept unless --force is given, so hand edits survive a rerun.
"""

import json
import sys
import urllib.request
from pathlib import Path

import mkpak

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "data" / "fonts"
FREEDOOM = "https://raw.githubusercontent.com/freedoom/freedoom/8fd368816761bd005dc77621cf874bb23a738e67/"

FONT_SPECS = {
    "medium": {
        "url": "graphics/text/fontchars/font{:03d}.png",
        "codes": range(33, 127),
        "meta": {"cap": 15, "ascent": 4, "descent": 3, "spacing": -1,
                 "space": 7, "tint": "chrome"},
    },
    "small": {
        "url": "graphics/stcfn{:03d}.png",
        "codes": [c for c in range(33, 126) if c <= 96 or c >= 123],
        "meta": {"cap": 7, "ascent": 3, "descent": 2, "spacing": 0,
                 "space": 4, "tint": "red"},
    },
}


def fetch(url):
    with urllib.request.urlopen(url, timeout=30) as r:
        return r.read()


def glyph_path(font, code):
    return FONTS / font / f"u{code:04x}.png"


def main(argv):
    force = "--force" in argv[1:]
    for font, spec in FONT_SPECS.items():
        meta = spec["meta"]
        out = FONTS / font
        out.mkdir(parents=True, exist_ok=True)
        (out / "font.json").write_text(json.dumps(meta, indent=4) + "\n")
        written = 0
        for code in spec["codes"]:
            path = glyph_path(font, code)
            if path.exists() and not force:
                continue
            tmp = out / f".download.png"
            tmp.write_bytes(fetch(FREEDOOM + spec["url"].format(code)))
            png = mkpak.read_png(tmp)
            tmp.unlink()
            if png.height != meta["cap"]:
                sys.exit(f"{font} {code}: expected height {meta['cap']}, got {png.height}")
            empty = [(0, 0, 0, 0)] * png.width
            rgba = (empty * meta["ascent"] + list(png.rgba) + empty * meta["descent"])
            height = meta["ascent"] + png.height + meta["descent"]
            mkpak.write_png(path, png.width, height, rgba)
            written += 1
        print(f"{font}: {written} glyphs written to {out}")


if __name__ == "__main__":
    main(sys.argv)
