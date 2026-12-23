"""Adds the co-op starts (player2..player4) to level maps that lack them, next to the first player's start.

    python tools/add_coop_starts.py [data/maps/level*.json ...]

Changes nothing else in a map: the things are appended at the end. A start is a free spot (no other thing
within 40 units, plain floor of the same height and ceiling around it and all the way from the first start: no door, lift, trigger or
hazard; what lies between at another height may be a wall), nearest to the first start.
Levels that already have starts are left alone. tools/levelgen does the same for new levels
(Builder.place_coop_starts)."""
import glob
import json
import os
import sys
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[0]))
import mapfmt  # noqa: E402


def within(ring, x, y):
    c = False
    for i, p in enumerate(ring):
        q = ring[(i + 1) % len(ring)]
        if (p[1] > y) != (q[1] > y) and x < p[0] + (y - p[1]) * (q[0] - p[0]) / (q[1] - p[1]):
            c = not c
    return c


def sector_at(sectors, x, y):
    for si, s in enumerate(sectors):
        holes = [h["poly"] if isinstance(h, dict) else h for h in s.get("holes", [])]
        if within(s["poly"], x, y) and not any(within(h, x, y) for h in holes):
            return si
    return None


def patch(level):
    things = level["things"]
    if any(t["type"] in ("player2", "player3", "player4") for t in things):
        return 0
    first = next(t for t in things if t["type"] == "player")
    sec = sector_at(level["sectors"], first["x"], first["y"])
    if sec is None:
        return 0
    start_floor, start_ceil = level["sectors"][sec]["floor"], level["sectors"][sec]["ceil"]
    # plain floor only: no doors or lifts (type, lower, upper, to), no triggers or closets, nothing that hurts
    odd = ("damage", "type", "tag", "closet", "secret", "hidden", "lock", "remote", "water", "to", "lower", "upper",
           "cycle", "scroll")

    def plain(x, y):
        si = sector_at(level["sectors"], x, y)
        if si is None:
            return False
        s = level["sectors"][si]
        if si == sec:  # (the first player stands in it: whatever it is, it will do)
            return "damage" not in s
        return (not any(k in s for k in odd) and s["floor"] == start_floor and
                s["ceil"] == start_ceil)

    spots = []
    for dx in range(-384, 385, 32):
        for dy in range(-384, 385, 32):
            x, y = first["x"] + dx, first["y"] + dy
            if (dx, dy) == (0, 0):
                continue
            if not all(plain(x + ox, y + oy) for ox, oy in ((0, 0), (20, 0), (-20, 0), (0, 20), (0, -20))):
                continue
            steps = max(abs(dx), abs(dy)) // 16
            if not all(plain(first["x"] + dx * k // steps, first["y"] + dy * k // steps) for k in range(1, steps)):
                continue # (something other than plain floor between: a wall, a door, a drop)
            if any(abs(t["x"] - x) < 40 and abs(t["y"] - y) < 40 for t in things):
                continue
            spots.append((dx * dx + dy * dy, dx, dy))
    spots.sort()
    chosen = []
    for _, dx, dy in spots:  # keep the starts apart from each other
        if all(abs(dx - ox) >= 40 or abs(dy - oy) >= 40 for ox, oy in chosen):
            chosen.append((dx, dy))
        if len(chosen) == 3:
            break
    for kind, (dx, dy) in zip(("player2", "player3", "player4"), chosen):
        things.append(dict(type=kind, x=first["x"] + dx, y=first["y"] + dy, angle=first.get("angle", 90)))
    return len(chosen)


def main():
    paths = sys.argv[1:] or sorted(glob.glob(os.path.join(os.path.dirname(__file__), "..", "data", "maps", "level*.json")))
    for p in paths:
        with open(p, newline="", encoding="utf-8") as f:
            level = json.loads(f.read())
        n = patch(level)
        if n:
            with open(p, "w", newline="\n", encoding="utf-8") as f:
                f.write(mapfmt.dumps(level))
        print("%s: %s" % (os.path.basename(p), "%d starts added" % n if n else "left alone"))


if __name__ == "__main__":
    main()
