#!/usr/bin/env python3
"""Generates data/maps/levelNN.json.

    python tools/levelgen/generate.py            # every level 1..32 into data/maps
    python tools/levelgen/generate.py 5 12       # only these
    python tools/levelgen/generate.py 5 -o out   # somewhere else
    python tools/levelgen/generate.py 5 --preview   # also previews/levelNN.png

Each level is made from its number alone (fixed seed), so reruns give the
same maps. See tools/levelgen/themes.py for the curve of sizes, monsters and
gates, and build.py for how a level is put together.
"""

import argparse
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import build  # noqa: E402
import check  # noqa: E402
import decorate  # noqa: E402
import lava  # noqa: E402
import squads  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("levels", nargs="*", type=int)
    ap.add_argument("-o", "--out", default=os.path.join(HERE, "..", "..", "data", "maps"))
    ap.add_argument("--preview", action="store_true")
    ap.add_argument("--seed", type=int, default=None)
    args = ap.parse_args()
    levels = args.levels or list(range(1, 33))
    os.makedirs(args.out, exist_ok=True)
    bad = 0
    for n in levels:
        t0 = time.time()
        b = build.Builder(n, args.seed)
        level = b.run()
        squads.mix_cops(level["things"], n)
        decorate.decorate(level, n)
        lava.fix(level)
        req, sup = check.ammo_check(level)
        problems = check.geometry_check(level) + b.problems
        mons = sum(1 for t in level["things"] if t["type"] in build.MONSTERS)
        status = "ok"
        if sup < req:
            status = "AMMO SHORT"
            bad += 1
        if problems:
            status = "GEOMETRY"
            bad += 1
        path = os.path.join(args.out, "level%02d.json" % n)
        with open(path, "w", newline="\n") as f:
            f.write(mapfmt.dumps(level))
        print("level%02d %-18s %4d sectors %4d things %3d monsters  health %5d / ammo %5d  %s  (%.1fs)" % (
            n, level["name"], len(level["sectors"]), len(level["things"]), mons, req, sup, status,
            time.time() - t0))
        for p in problems[:3]:
            print("   ", p)
        if args.preview:
            subprocess.call([sys.executable, os.path.join(HERE, "..", "levelpreview.py"), path])
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
