#!/usr/bin/env python3
"""Turns maps in Doom-format WADs (freely licensed community WADs) into our levels.

    python tools/levelgen/from_wad.py freedoom2.wad 7:MAP01 8:MAP02 ... [-o data/maps]

Each argument is LEVEL:MAPNAME: the Doom map becomes level LEVEL. The geometry, doors,
switches, lifts, teleporters and scrolling walls are kept (tools/wad2json.py), its
textures are swapped for the level's wing's, its decoration for our props; then
populate.py adds keycards, the exit, monsters, ammo, health, power-ups and treasure
for that level number, and plays the level out to repair what can't be finished.
"""

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))

import check  # noqa: E402
import decorate  # noqa: E402
import lava  # noqa: E402
import fit_switches  # noqa: E402
import populate  # noqa: E402
import themes  # noqa: E402
import wad2json  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402
sys.path.insert(0, str(HERE.parent))


def convert_one(wad, mapname, n, name=None, own_art=None):
    w = themes.wing(n)
    palette = dict(walls=w["walls"], floors=w["floors"], ceils=w["ceils"], sky=w["sky"],
                   props=[p[0] for p in w["props"] if p[0] not in ("tv", "micstand", "guitar", "drums", "palm")])
    report = Counter()
    level = wad2json.convert(wad, mapname, palette, name or "", report, bare=True, own_art=own_art)
    # Doom decoration is dense; keep a share, at most 80 pieces
    import random
    rnd = random.Random(len(level["sectors"]) * 31 + len(mapname))
    decor = [t for t in level["things"] if t["type"] not in ("player", "exit", "teleportdest", "barrel")]
    rnd.shuffle(decor)
    barrels = [t for t in level["things"] if t["type"] == "barrel"]
    rnd.shuffle(barrels)
    drop = {id(t) for t in decor[80:] + barrels[60:]}
    level["things"] = [t for t in level["things"] if id(t) not in drop]
    # teleporter lines need a destination in a sector of their tag; the others are plain walls
    import reach
    M = reach.Map(level)
    good = set(M.dest_by_tag)
    for sec in level["sectors"]:
        for ring in [sec["poly"]] + sec.get("holes", []):
            for pt in ring:
                for k in wad2json.TELEPORT_KEYS:
                    if len(pt) > 2 and k in pt[2] and pt[2][k] not in good:
                        del pt[2][k]
    # populate.py puts the exit where the map's own is (level["_exits"])
    level["things"] = [t for t in level["things"] if t["type"] != "exit"]
    return level, report


def run_one(level, n, mapname, out, pop=None):
    pop = pop or populate.populate(level, n)
    decorate.decorate(level, n)
    lava.fix(level)
    fit_switches.fit(level)
    req, sup = check.ammo_check(level)
    probs = check.geometry_check(level) + pop.problems + check.playability_check(level)
    mons = sum(1 for t in level["things"] if t["type"] in populate.MONSTERS)
    path = Path(out) / ("level%02d.json" % n)
    mapfmt.write(path, level)
    print("level%02d <- %-14s %4d sectors %4d things %3d monsters  health %5d / ammo %5d  %s" % (
        n, mapname, len(level["sectors"]), len(level["things"]), mons, req, sup,
        "ok" if not probs else "; ".join(probs[:3])))
    return bool(probs)


def auto(wads, first, count, out, max_sectors):
    """Takes the maps of the given WADs, drops the unsuitable (boss maps, too many
    sectors), puts the rest in order of size and makes them levels first..first+count-1."""
    cands = []
    for wp in wads:
        wad = wad2json.Wad(wp)
        for mapname in wad.maps():
            try:
                level, _ = convert_one(wad, mapname, 1)
            except (SystemExit, Exception) as e:   # no player start, a broken map
                print("skip %s %s: %s" % (Path(wp).name, mapname, e))
                continue
            ns = len(level["sectors"])
            if ns < 60 or ns > max_sectors:
                print("skip %s %s: %d sectors" % (Path(wp).name, mapname, ns))
                continue
            from populate import ring_area
            area = sum(ring_area(sec["poly"]) for sec in level["sectors"])
            cands.append((area, Path(wp).name, mapname, wad))
    cands.sort(key=lambda c: c[0])
    # spread over the levels: evenly across the size ranking
    if len(cands) < count:
        sys.exit("only %d usable maps for %d levels" % (len(cands), count))
    import mapbuild
    idx = [round(i * (len(cands) - 1) / (count - 1)) for i in range(count)] if count > 1 else [0]
    used = set()
    sys.path.insert(0, str(HERE))
    from build import NAMES
    bad = 0
    for k, want in enumerate(idx):
        n = first + k
        # the wanted map, or the nearest in size that the map builder accepts
        order = sorted((j for j in range(len(cands)) if j not in used), key=lambda j: abs(j - want))
        for j in order:
            area, wn, mapname, wad = cands[j]
            level, report = convert_one(wad, mapname, n, NAMES[n - 1])
            tmp = Path(out) / ("level%02d.json" % n)
            pop = populate.populate(level, n)
            mapfmt.write(tmp, level)
            try:
                mapbuild.build(tmp, HERE.parent.parent / "data")
            except mapbuild.MapError as e:
                print("  %s %s rejected: %s" % (wn, mapname, e))
                continue
            lava.fix(level)
            if len(level["sectors"]) < 50 or check.playability_check(level) or pop.problems:
                print("  %s %s dropped: %d sectors, %s" % (wn, mapname, len(level["sectors"]),
                                                          "; ".join((pop.problems + check.playability_check(level))[:2])))
                continue
            used.add(j)
            bad += run_one(level, n, "%s/%s" % (wn[:6], mapname), out, pop)
            break
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wad", nargs="+")
    ap.add_argument("--maps", nargs="*", help="LEVEL:MAPNAME (single WAD)")
    ap.add_argument("--auto", type=int, metavar="COUNT", help="choose COUNT maps by size from the WADs")
    ap.add_argument("--first", type=int, default=1)
    ap.add_argument("--max-sectors", type=int, default=1300)
    ap.add_argument("--own-textures", action="store_true",
                    help="use the WAD's own textures (only if its license lets them be reused)")
    ap.add_argument("-o", "--out", default=str(HERE.parent.parent / "data" / "maps"))
    args = ap.parse_args()
    if args.auto:
        return 1 if auto(args.wad, args.first, args.auto, args.out, args.max_sectors) else 0
    wad = wad2json.Wad(args.wad[0])
    sys.path.insert(0, str(HERE))
    from build import NAMES
    bad = 0
    for spec in args.maps:
        n, mapname = spec.split(":")
        n = int(n)
        own_art = HERE.parent.parent / "data" if args.own_textures else None
        level, report = convert_one(wad, mapname.upper(), n, NAMES[n - 1], own_art)
        bad += run_one(level, n, mapname, args.out)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
