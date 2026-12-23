#!/usr/bin/env python3
"""Turns deathmatch maps in Doom-format WADs (community WADs whose license lets their maps be reused)
into deathmatch arenas.

    python tools/levelgen/dm_from_wad.py WAD [MAP ...] [-o folder] [--wing N] [--report]

With no MAP, every map of the WAD is tried. A map is kept as it is (tools/wad2json.py: geometry, doors,
lifts, teleporters), with its textures swapped for a wing's, its deathmatch starts and pickups where they
lay, no monsters, keys or exits. Each result is checked: it has to build (mapbuild.py), have deathmatch
starts, the weapons and healing that make a fight, and everything has to be reachable from the first start.
Writes the JSON (named after the WAD and the map) and prints one line per map.
"""

import argparse
import json
import random
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))

import reach  # noqa: E402
import themes  # noqa: E402
import wad2json  # noqa: E402
import mapbuild  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402

WEAPONS = ("shotgun", "smg", "glauncher", "plasmagun")
PICKUPS = set(wad2json.ITEMS.values())


def convert(wad, mapname, wing=1, name=None):
    w = themes.WINGS[wing - 1]
    palette = dict(walls=w["walls"], floors=w["floors"], ceils=w["ceils"], sky=w["sky"],
                   props=[p[0] for p in w["props"] if p[0] not in ("tv", "micstand", "guitar", "drums", "palm")])
    report = Counter()
    level = wad2json.convert(wad, mapname, palette, name or mapname, report, bare=True, deathmatch=True)
    level.pop("_exits", None), level.pop("_items", None), level.pop("_monsters", None), level.pop("_keys", None)
    # Doom's decoration is dense: keep a share
    rnd = random.Random(len(level["sectors"]) * 31 + len(mapname))
    decor = [t for t in level["things"] if t["type"] not in ("player", "dmstart", "teleportdest", "barrel") and t["type"] not in PICKUPS]
    rnd.shuffle(decor)
    barrels = [t for t in level["things"] if t["type"] == "barrel"]
    rnd.shuffle(barrels)
    drop = {id(t) for t in decor[40:] + barrels[20:]}
    level["things"] = [t for t in level["things"] if id(t) not in drop]
    # teleporter lines need a destination in a sector of their tag; the others are plain walls
    M = reach.Map(level)
    good = set(M.dest_by_tag)
    for sec in level["sectors"]:
        for ring in [sec["poly"]] + sec.get("holes", []):
            for pt in ring:
                for k in wad2json.TELEPORT_KEYS:
                    if len(pt) > 2 and k in pt[2] and pt[2][k] not in good:
                        del pt[2][k]
    # A floor that hurts has to look like it: lava (slime is a mild green, and a custom flat says nothing)
    for sec in level["sectors"]:
        if sec.get("damage"):
            sec["floortex"] = "lava1"
    # Doom's deathmatch maps give ammunition mostly through the weapons themselves; here a weapon lying
    # somewhere comes with a pickup of its ammunition beside it (in the same sector)
    AMMO = {"shotgun": "shells", "smg": "clip", "glauncher": "grenades", "plasmagun": "plasmapack"}
    M = reach.Map(level)
    extra = []
    for t in level["things"]:
        if t["type"] in AMMO:
            si = M.sector_at(t["x"], t["y"])
            for dx, dy in ((24, 0), (-24, 0), (0, 24), (0, -24), (24, 24), (-24, -24)):
                if si is not None and M.sector_at(t["x"] + dx, t["y"] + dy) == si:
                    extra.append({"type": AMMO[t["type"]], "x": t["x"] + dx, "y": t["y"] + dy})
                    break
    level["things"] += extra
    return level, report


def check(level):
    """Problems that make a map poor for a fight; and the pickups and starts that can't be walked to
    (they are dropped from the level)."""
    problems = []
    M = reach.Map(level)
    player = next(t for t in level["things"] if t["type"] == "player")
    first = M.sector_at(player["x"], player["y"])
    if first is None:
        return ["the first start is outside the map"], 0
    seen, _ = M.play(first)
    kept, lost = [], 0
    for t in level["things"]:
        if t["type"] in ("dmstart", "player") or t["type"] in PICKUPS:
            si = M.sector_at(t["x"], t["y"])
            if si is None or si not in seen:
                lost += 1
                if t["type"] in ("dmstart", "player"):
                    continue
                continue
        kept.append(t)
    level["things"] = kept
    kinds = Counter(t["type"] for t in level["things"])
    if kinds["dmstart"] < 4:
        problems.append("%d starts" % kinds["dmstart"])
    if sum(kinds[k] for k in WEAPONS) < 2:
        problems.append("%d weapons" % sum(kinds[k] for k in WEAPONS))
    if not any(kinds[k] for k in ("turkey", "beer", "lifeforce", "armor", "megaarmor")):
        problems.append("no health or armour")
    return problems, lost


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wad")
    ap.add_argument("maps", nargs="*")
    ap.add_argument("-o", "--out", default=".")
    ap.add_argument("--wing", type=int, default=1)
    args = ap.parse_args()
    wad = wad2json.Wad(args.wad)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    data = HERE.parent.parent / "data"
    stem = Path(args.wad).stem.lower()
    for mapname in [m.upper() for m in args.maps] or wad.maps():
        raw = len(wad2json.records(wad.map_lumps(mapname)["SECTORS"], "<hh8s8shhh"))
        try:
            level, _ = convert(wad, mapname, args.wing, "%s %s" % (stem, mapname))
            problems, lost = check(level)
            path = out / ("%s_%s.json" % (stem, mapname.lower()))
            mapfmt.write(path, level)
            try:
                size = len(mapbuild.build(path, data))
            except mapbuild.MapError as e:
                problems.append("rejected: %s" % e)
                size = 0
        except (SystemExit, Exception) as e:
            print("%-12s %-6s FAILED %s" % (stem, mapname, e))
            continue
        kinds = Counter(t["type"] for t in level["things"])
        print("%-12s %-6s %4d of %4d sectors (%3d%%) %3d starts %3d pickups %d weapons, %d unreachable dropped, %6d bytes  %s" % (
            stem, mapname, len(level["sectors"]), raw, 100 * len(level["sectors"]) // max(raw, 1), kinds["dmstart"],
            sum(kinds[k] for k in PICKUPS), sum(kinds[k] for k in WEAPONS), lost, size,
            "ok" if not problems else "; ".join(problems)))


if __name__ == "__main__":
    main()
