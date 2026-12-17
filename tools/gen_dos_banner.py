#!/usr/bin/env python3
"""Writes src/platform/dos_banner.c: the title in the "Colossal" figlet font.

    pip install pyfiglet
    python tools/gen_dos_banner.py

The DOS exit screen (plat_goodbye) prints these lines in colour. Two lines of
text, each under 80 columns; the second has the J's tail below the rest.
"""
from pathlib import Path
import pyfiglet

OUT = Path(__file__).resolve().parent.parent / "src" / "platform" / "dos_banner.c"
TEXT = ["FRANKIE", "JONES 3D"]


def lines(text):
    rows = pyfiglet.Figlet(font="colossal", width=200).renderText(text).split("\n")
    rows = [r.rstrip() for r in rows]
    while rows and not rows[-1]:
        rows.pop()
    return rows


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    out = ['#include "dos_banner.h"', "",
           "/* Made by tools/gen_dos_banner.py (figlet's Colossal font): do not edit. */", ""]
    for i, text in enumerate(TEXT):
        rows = lines(text)
        assert max(len(r) for r in rows) < 80, text
        out.append(f"static const char *const banner{i}[] = {{")
        out += [f"    {cstr(r)}," for r in rows]
        out += ["};", ""]
    out += ["const char *const *dos_banner(int which, int *rows)", "{",
            "    static const char *const *const all[] = { banner0, banner1 };",
            "    static const int count[] = { sizeof banner0 / sizeof banner0[0],",
            "                                 sizeof banner1 / sizeof banner1[0] };",
            "    *rows = count[which];", "    return all[which];", "}", ""]
    OUT.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
