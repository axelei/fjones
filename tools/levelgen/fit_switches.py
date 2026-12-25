"""Makes every switch's and button's picture show.

A picture is cut off where its wall ends, and many converted maps put a lever on a ledge 16
units high, where nothing of it is left. In order: where another part of the wall is tall
enough the picture is moved there; a small ledge with nothing on it is raised into a post, if
reach.py finds the player can still get everywhere they could; otherwise the switch goes to the
nearest solid wall of the room it was used from.

    python tools/levelgen/fit_switches.py [--write] data/maps/*.json
"""

import glob
import json
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402
import reach  # noqa: E402

SPECIAL = ("switch", "button", "walk", "rewalk", "shoot")
HEIGHT = {"switch": 29, "button": 28}  # of the pictures, dc_lever and dc_button
CUT = 5                                # this much of one may be cut off
REACH = 64                             # a picture is not moved to a wall that starts higher than this
POST = 64                              # a ledge is raised this far above the floor in front of it
BIG = 256                              # a ledge longer than this is a floor, not a post


def rings(s):
    return [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]


def inside(x, y, ring):
    c = False
    for i, p in enumerate(ring):
        x1, y1, (x2, y2) = p[0], p[1], ring[(i + 1) % len(ring)][:2]
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            c = not c
    return c


def sector_at(S, x, y, skip=None):
    for j, s in enumerate(S):
        if j != skip and sum(inside(x, y, r) for r in rings(s)) % 2:
            return j
    return None


def edges(s):
    for ring in rings(s):
        for i, p in enumerate(ring):
            yield p[:2], ring[(i + 1) % len(ring)][:2], (p[2] if len(p) > 2 else {})


def across(S, i, a, b):
    """The sector on the other side of sector i's edge a-b, or None."""
    mx, my = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = math.hypot(dx, dy)
    for side in (1, -1):
        j = sector_at(S, mx - side * dy / length * .5, my + side * dx / length * .5, i)
        if j is not None:
            return j
    return None


def spans(S, i, j):
    """The parts of the wall seen from sector i, as heights above its floor."""
    front = S[i]
    if j is None:
        found = [(0, front["ceil"] - front["floor"])]
    else:
        back, floor = S[j], front["floor"]
        upper = (0 if back.get("type") == "door" else back["ceil"] - floor, front["ceil"] - floor)
        found = [(0, back["floor"] - floor), upper]
    return [(low, high) for low, high in found if high > low]


def hidden(level):
    """(sector, neighbour, kind, attributes) of each switch whose picture does not show."""
    S = level["sectors"]
    for i, s in enumerate(S):
        for a, b, at in edges(s):
            if s["ceil"] <= s["floor"] and across(S, i, a, b) is None:
                continue  # inside a closed lift or block: it shows when that opens
            kind = "switch" if "switch" in at else "button" if "button" in at else None
            if not kind or ("decal" in at and at["decal"] is None):
                continue
            j = across(S, i, a, b)
            z, h = at.get("z", 48), HEIGHT[kind]
            seen = max([min(high, z + h / 2) - max(low, z - h / 2) for low, high in spans(S, i, j)] + [0])
            if seen < h - CUT:
                yield i, j, kind, at


def reachable(level):
    start = next(t for t in level["things"] if t["type"] == "player")
    M = reach.Map(level)
    return M.play(M.sector_at(start["x"], start["y"]), ("red", "yellow", "blue"))[0]


def raise_ledge(level, i, j, h):
    """Raises sector j into a post before sector i, if that does no harm."""
    S = level["sectors"]
    ledge = S[j]
    if any(k in ledge for k in ("type", "tag", "effect", "secret")) or ledge.get("holes"):
        return False
    xs, ys = [p[0] for p in ledge["poly"]], [p[1] for p in ledge["poly"]]
    if max(xs) - min(xs) > BIG or max(ys) - min(ys) > BIG:
        return False
    if any(inside(t["x"], t["y"], ledge["poly"]) for t in level["things"]):
        return False
    top = min(S[i]["floor"] + POST, ledge["ceil"], S[i]["ceil"])
    if top - S[i]["floor"] < h or top <= ledge["floor"]:
        return False
    before, floor = reachable(level), ledge["floor"]
    ledge["floor"] = top
    if before - {j} <= reachable(level):
        return True
    ledge["floor"] = floor
    return False


def to_wall(level, i, at):
    """Moves the switch of edge attributes `at` to the nearest solid wall of sector i."""
    S = level["sectors"]
    if S[i]["ceil"] - S[i]["floor"] < 56:
        return False
    old, found = None, []
    for ring in rings(S[i]):
        for n, p in enumerate(ring):
            q = ring[(n + 1) % len(ring)]
            mid = ((p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
            if len(p) > 2 and p[2] is at:
                old = mid
                continue
            attrs = p[2] if len(p) > 2 else {}
            if math.dist(p[:2], q[:2]) < 32 or any(k in attrs for k in SPECIAL):
                continue
            # solid all along: no sector beyond it anywhere
            if all(across(S, i, [p[0] + (q[0] - p[0]) * a, p[1] + (q[1] - p[1]) * a],
                          [p[0] + (q[0] - p[0]) * b, p[1] + (q[1] - p[1]) * b]) is None
                   for a, b in ((0, .2), (.4, .6), (.8, 1))):
                found.append((mid, p))
    if old is None or not found:
        return False
    point = min(found, key=lambda f: math.dist(f[0], old))[1]
    if len(point) < 3:
        point.append({})
    for key in SPECIAL + ("action", "lock", "decal"):
        if key in at:
            point[2][key] = at.pop(key)
    at.pop("z", None)
    point[2]["z"] = 40
    point[2].pop("decals", None)
    point[2].pop("x", None)
    return True


def fit(level):
    """Returns (pictures moved, ledges raised, switches moved to a wall, those left)."""
    S = level["sectors"]
    moved = raised = walled = 0
    for i, j, kind, at in list(hidden(level)):
        h = HEIGHT[kind]
        roomy = [(low, high) for low, high in spans(S, i, j) if high - low >= h and low <= REACH]
        if kind not in at:
            continue  # (the same attributes, seen twice)
        if roomy:
            low, high = roomy[0]
            want = max(48, low + 16) if low else 40
            at["z"] = int(max(low + (h + 1) // 2, min(want, high - (h + 1) // 2)))
            moved += 1
        elif j is not None and raise_ledge(level, i, j, h):
            at["z"] = 32
            at.pop("yoff", None)
            raised += 1
        elif to_wall(level, i, at):
            walled += 1
    return moved, raised, walled, list(hidden(level))


def main(args):
    write = "--write" in args
    for pattern in args:
        for name in sorted(glob.glob(pattern)):
            level = json.loads(Path(name).read_text(encoding="utf-8"))
            moved, raised, walled, left = fit(level)
            if write and (moved or raised or walled):
                mapfmt.write(name, level)
            for i, j, kind, at in left:
                print(f"{Path(name).stem}: left: {kind} {at[kind]} in sector {i}, z {at.get('z', 48)}, "
                      f"wall {spans(level['sectors'], i, j)} towards {j}")
            if moved or raised or walled:
                print(f"{Path(name).stem}: {moved} pictures moved, {raised} ledges raised, "
                      f"{walled} switches moved to a wall")


if __name__ == "__main__":
    main([a for a in sys.argv[1:]])
