#!/usr/bin/env python3
"""Tops up the health pickups of the existing levels to what check.turkeys_for says.

The levels in data/maps have had fixes by hand and in-place passes since they were made, so
making them again would undo those; this adds turkeys to the finished level files instead
(as squads.py swaps zombies for cops in place), the way populate.py would have: in rooms the
player can get to, weighted by the monster health in each, away from walls and other things,
never in a secret, a closet, a moving sector or on a floor that hurts.

    python tools/levelgen/heal.py            # levels 9..32 in data/maps, in place
    python tools/levelgen/heal.py 16 17 -n   # only these, and only report

It is safe to run twice: a level that has its turkeys gets no more.
"""

import argparse
import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import check  # noqa: E402
import reach  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402

MAPS = os.path.join(HERE, "..", "..", "data", "maps")
EDGE = 24         # clear of the walls
APART = 40        # clear of other things
KEYS = {"redcard": "red", "yellowcard": "yellow", "bluecard": "blue"}


def dist_to_edges(sector, x, y):
    best = 1e9
    for ring in [sector["poly"]] + [h if isinstance(h, list) else h["poly"] for h in sector.get("holes", [])]:
        n = len(ring)
        for i in range(n):
            ax, ay = ring[i][0], ring[i][1]
            bx, by = ring[(i + 1) % n][0], ring[(i + 1) % n][1]
            dx, dy = bx - ax, by - ay
            l2 = dx * dx + dy * dy
            t = 0.0 if not l2 else max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / l2))
            best = min(best, math.hypot(x - ax - t * dx, y - ay - t * dy))
    return best


def top_up(level, n, rng):
    """Adds turkeys to a level dict; returns (had, wanted, added)."""
    M = reach.Map(level)
    S = level["sectors"]
    things = level["things"]
    player = next(t for t in things if t["type"] == "player")
    start = M.sector_at(player["x"], player["y"])
    cards = {}
    for t in things:
        if t["type"] in KEYS:
            cards.setdefault(KEYS[t["type"]], []).extend(M.takers(t["x"], t["y"]))
    seen, _, _ = M.solve(start, cards)

    def open_floor(si):
        s = S[si]
        return (si in seen and not s.get("secret") and not s.get("closet") and not s.get("damage")
                and not s.get("type") and not s.get("tag") and s["ceil"] - s["floor"] >= 64
                and not s.get("water"))

    monsters = [t for t in things if t["type"] in check.HEALTH and t["type"] != "demon"]
    wanted = check.turkeys_for(sum(check.HEALTH[t["type"]] for t in monsters), n)
    had = sum(1 for t in things if t["type"] == "turkey" and not (
        M.sector_at(t["x"], t["y"]) is not None and S[M.sector_at(t["x"], t["y"])].get("secret")))
    # where the health is needed: the sectors with monsters in (or beside) them
    weight = {}
    for t in monsters:
        si = M.sector_at(t["x"], t["y"])
        if si is None:
            continue
        for j in [si] + sorted(M.neigh[si]):
            if open_floor(j):
                weight[j] = weight.get(j, 0) + check.HEALTH[t["type"]] * (1.0 if j == si else 0.3)
    rooms = [si for si in range(len(S)) if open_floor(si)]
    pool = list(weight) or rooms
    wts = [weight.get(si, 1) + 20 for si in pool]
    added = 0
    for _ in range(max(0, wanted - had)):
        for _try in range(400):
            si = rng.choices(pool, wts)[0]
            s = S[si]
            xs = [p[0] for p in s["poly"]]
            ys = [p[1] for p in s["poly"]]
            x = rng.randint(min(xs), max(xs))
            y = rng.randint(min(ys), max(ys))
            if M.sector_at(x, y) != si or dist_to_edges(s, x, y) < EDGE:
                continue
            if any(abs(t["x"] - x) < APART and abs(t["y"] - y) < APART for t in things):
                continue
            things.append({"type": "turkey", "x": x, "y": y})
            added += 1
            break
    return had, wanted, added


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("levels", nargs="*", type=int)
    ap.add_argument("-n", "--dry", action="store_true", help="only report")
    args = ap.parse_args()
    for n in args.levels or range(check.LATE_LEVEL, 33):
        path = os.path.join(MAPS, "level%02d.json" % n)
        with open(path) as f:
            level = json.load(f)
        rng = random.Random(7000 + n)
        had, wanted, added = top_up(level, n, rng)
        problems = check.playability_check(level)
        print("level %2d: %2d turkeys, %2d wanted, %2d added%s" % (
            n, had, wanted, added, "  !! " + "; ".join(problems) if problems else ""))
        if added and not args.dry and not problems:
            with open(path, "w", newline="\n") as f:
                f.write(mapfmt.dumps(level))
    return 0


if __name__ == "__main__":
    sys.exit(main())
