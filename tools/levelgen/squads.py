#!/usr/bin/env python3
"""Zombies come in groups, and a group of nothing but zombies is no danger from far
away: some of each group are cops instead, who shoot. The same health and speed, so
the ammo and health balance does not move (a cop also drops a clip).

    python tools/levelgen/squads.py            # levels 2..32 in data/maps, in place
    python tools/levelgen/squads.py 3 8 -n     # only these, and only report

The same swap is made by populate.py and generate.py for new levels. The choice is
made from the level's number alone, so a regenerated level comes out the same each
time, but running this on a level that has had it already swaps some more: do it
once. The first level, which has no cops, is left as it is: they are met from the
second.
"""

import argparse
import json
import os
import random
import sys
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))

RADIUS = 512    # zombies this close, chained, are one group (8 tiles)
MIN_GROUP = 2   # a lone zombie is left alone
SHARE = 0.30    # about this share of a group become cops...
KEEP = 0.5      # ...but never more than this share of it: the rest stay zombies
FIRST_LEVEL = 2


def groups(things):
    zs = [t for t in things if t["type"] == "zombie"]
    seen, out = set(), []
    for i, z in enumerate(zs):
        if i in seen:
            continue
        seen.add(i)
        todo, grp = [i], []
        while todo:
            a = todo.pop()
            grp.append(zs[a])
            for j, b in enumerate(zs):
                if j not in seen and (zs[a]["x"] - b["x"]) ** 2 + (zs[a]["y"] - b["y"]) ** 2 <= RADIUS ** 2:
                    seen.add(j)
                    todo.append(j)
        out.append(grp)
    return out


def mix_cops(things, n):
    """Turns some zombies of each group into cops, in place; returns how many."""
    if n < FIRST_LEVEL:
        return 0
    rng = random.Random(0xC0B5 + n)
    swapped = 0
    for grp in groups(things):
        if len(grp) < MIN_GROUP:
            continue
        k = min(int(len(grp) * KEEP), max(1, round(len(grp) * SHARE + rng.random() - 0.5)))
        for t in rng.sample(grp, k):
            t["type"] = "cop"
            swapped += 1
    return swapped


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("levels", nargs="*", type=int)
    ap.add_argument("-n", "--dry-run", action="store_true")
    ap.add_argument("-d", "--dir", default=os.path.join(HERE, "..", "..", "data", "maps"))
    args = ap.parse_args()
    for n in args.levels or range(FIRST_LEVEL, 33):
        path = os.path.join(args.dir, "level%02d.json" % n)
        with open(path, encoding="utf-8") as f:
            level = json.load(f)
        zs = sum(1 for t in level["things"] if t["type"] == "zombie")
        gs = [len(g) for g in groups(level["things"])]
        k = mix_cops(level["things"], n)
        print("level%02d: %3d zombies in %2d groups (%d of %d+), %2d turned into cops" % (
            n, zs, len(gs), sum(1 for g in gs if g >= MIN_GROUP), MIN_GROUP, k))
        if k and not args.dry_run:
            with open(path, "w", newline="\n", encoding="utf-8") as f:
                f.write(mapfmt.dumps(level))


if __name__ == "__main__":
    sys.exit(main())
