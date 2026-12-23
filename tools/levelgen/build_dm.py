#!/usr/bin/env python3
"""Makes the deathmatch maps data/maps/dm01.json .. dm08.json from community deathmatch WADs.

    python tools/levelgen/build_dm.py [--archive C:/dev/wad-archive/dm] [-o data/maps]

The WADs (Doomkid's Deathmatch! and Doomkid's Deathmatch 2!, whose readmes let the maps be used as a base
with credit; see CREDITS.txt) are not part of this repository: --archive is a folder with each one unpacked
as <folder>/files/*.wad. The conversion is tools/levelgen/dm_from_wad.py. Each map gets a wing's textures
(the look) and borrows the music of one of that wing's levels (src/game.c: dm_theme).
"""
import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))

import dm_from_wad  # noqa: E402
import mapbuild  # noqa: E402
import wad2json  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402

# number, folder, WAD, map, wing (1-8), name shown in the game
MAPS = [
    (1, "dk_dm_2", "DK_DM_2.wad", "MAP15", 2, "Doomkid: Compact Duel"),
    (2, "dk_dm_13", "DK_DM_13.wad", "MAP01", 1, "Doomkid: Courtyard"),
    (3, "dk_dm_2", "DK_DM_2.wad", "MAP10", 8, "Doomkid: Fire Cross"),
    (4, "dk_dm_13", "DK_DM_13.wad", "MAP13", 4, "Doomkid: Four Towers"),
    (5, "dk_dm_2", "DK_DM_2.wad", "MAP04", 6, "Doomkid: Spiral"),
    (6, "dk_dm_13", "DK_DM_13.wad", "MAP03", 7, "Doomkid: Rotunda"),
    (7, "dk_dm_2", "DK_DM_2.wad", "MAP12", 5, "Doomkid: Warehouse"),
    (8, "dk_dm_2", "DK_DM_2.wad", "MAP14", 3, "Doomkid: Grand Ring"),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--archive", default="C:/dev/wad-archive/dm")
    ap.add_argument("-o", "--out", default=str(HERE.parent.parent / "data" / "maps"))
    args = ap.parse_args()
    bad = 0
    for n, folder, wadname, mapname, wing, name in MAPS:
        wad = wad2json.Wad(Path(args.archive) / folder / "files" / wadname)
        level, _ = dm_from_wad.convert(wad, mapname, wing, name)
        problems, lost = dm_from_wad.check(level)
        path = Path(args.out) / ("dm%02d.json" % n)
        mapfmt.write(path, level)
        try:
            mapbuild.build(path, HERE.parent.parent / "data")
        except mapbuild.MapError as e:
            problems.append("rejected: %s" % e)
        starts = sum(1 for t in level["things"] if t["type"] == "dmstart")
        print("dm%02d <- %-8s %-6s wing %d  %3d sectors %2d starts %3d things, %d unreachable dropped  %s" % (
            n, folder, mapname, wing, len(level["sectors"]), starts, len(level["things"]), lost,
            "ok" if not problems else "; ".join(problems)))
        bad += bool(problems)
    return bad


if __name__ == "__main__":
    sys.exit(main())
