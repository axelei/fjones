#!/usr/bin/env python3
"""Lava means a floor that hurts: every damaging floor has the lava texture, and nothing
else has it, neither other floors nor ceilings.

    python tools/levelgen/lava.py            # every map in data/maps, in place
    python tools/levelgen/lava.py 3 dm01 -n  # only these, and only report

from_wad.py, dm_from_wad.py and generate.py do the same to new levels, and
check.playability_check reports whatever breaks the rule. Lava that hurts nobody gets the
commonest texture beside it. It changes nothing on a map that follows the rule already.
"""

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import mapfmt  # noqa: E402

LAVA = "lava1"
# what stands for lava when nothing beside it will do, and what never does: these mean something else
PLAIN = {"floortex": "dirt1", "ceiltex": "rustceil"}
SPECIAL = {LAVA, "telepad", "liftflr", "hotrock1", "sludge1", "slime1", "sky"}


def problems(level):
    """What breaks the rule: [(sector, "floortex" or "ceiltex")]."""
    out = []
    for i, s in enumerate(level["sectors"]):
        if bool(s.get("damage")) != (s["floortex"] == LAVA):
            out.append((i, "floortex"))
        if s["ceiltex"] == LAVA:
            out.append((i, "ceiltex"))
    return out


def fix(level):
    """Makes the level follow the rule. Returns [(sector, key, old texture, new texture)]."""
    todo = problems(level)
    if not todo:
        return []
    import reach
    secs, done = level["sectors"], []
    neigh = reach.Map(level).neigh

    def put(i, key, tex):
        done.append((i, key, secs[i][key], tex))
        secs[i][key] = tex

    left = []
    for i, key in todo:
        if key == "floortex" and secs[i].get("damage"):
            put(i, key, LAVA)
        else:
            left.append((i, key))
    while left:                              # from the rim of a patch inwards
        found = {}
        for i, key in left:
            near = Counter(secs[j][key] for j in sorted(neigh[i]) if secs[j][key] not in SPECIAL)
            if near:
                found[(i, key)] = max(sorted(near), key=near.get)
        if not found:
            found = {(i, key): PLAIN[key] for i, key in left}
        for (i, key), tex in found.items():
            put(i, key, tex)
        left = [x for x in left if x not in found]
    return done


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("maps", nargs="*", help="level numbers or file names without .json (default: all)")
    ap.add_argument("-n", action="store_true", help="only report")
    args = ap.parse_args()
    folder = HERE.parent.parent / "data" / "maps"
    names = ["level%02d" % int(m) if m.isdigit() else m for m in args.maps] or sorted(p.stem for p in folder.glob("*.json"))
    for name in names:
        path = folder / (name + ".json")
        level = json.loads(path.read_text(encoding="utf-8"))
        done = fix(level)
        if done and not args.n:
            mapfmt.write(path, level)
        for (key, old, new), n in sorted(Counter(d[1:] for d in done).items()):
            print("%s: %s %s -> %s, %d sectors" % (name, key, old, new, n))


if __name__ == "__main__":
    main()
