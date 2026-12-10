"""Monsters must fit where they stand: this game's are wider than some of the places a
converted map had them, and one overlapping a wall, a prop or another monster never moves.
unstick() nudges each such monster to the nearest spot where it fits."""

import math
import re
from collections import defaultdict
from pathlib import Path

import reach
import themes

STEP = 24           # what the engine lets anything step up
CELL = 128
SEARCH = 160        # how far a monster may be moved


def _thing_table():
    """name -> (radius, height, solid), read from the engine's own table."""
    src = (Path(__file__).resolve().parents[2] / "src" / "p_mobj.c").read_text(encoding="utf-8")
    table = {}
    # the older entries list their fields in order: name, sprite, radius, height, flags
    for name, radius, height, flags in re.findall(
            r'\{ "(\w+)",\s+(?:"\w+"|NULL),\s+(\d+),\s+(\d+),\s+([^,]+),', src):
        table[name] = (int(radius), int(height), "MF_SOLID" in flags)
    for chunk in src.split('.name = "')[1:]:
        name = chunk[:chunk.index('"')]
        radius = re.search(r"\.radius = (\d+)", chunk)
        height = re.search(r"\.height = (\d+)", chunk)
        if radius:
            table[name] = (int(radius.group(1)), int(height.group(1)) if height else 16, "MF_SOLID" in chunk)
    return table


THINGS = _thing_table()


class Walls:
    def __init__(self, level):
        self.secs = level["sectors"]
        self.map = reach.Map(level)
        flagged = set()                      # edge pieces marked impassable
        for s in self.secs:
            for ring in [s["poly"]] + s.get("holes", []):
                for i, p in enumerate(ring):
                    at = p[2] if len(p) > 2 else {}
                    if at.get("block") or at.get("blockmonsters"):
                        q = ring[(i + 1) % len(ring)]
                        pts = self.map.split((p[0], p[1]), (q[0], q[1]))
                        flagged.update(zip(pts, pts[1:]))
        self.cells = defaultdict(list)       # cell -> (a, b, sector, sector behind or None, flagged)
        directed = self.map.directed
        for (a, b), si in directed.items():
            self._add(a, b, si, directed.get((b, a)), (a, b) in flagged or (b, a) in flagged)
        for line in level.get("lines", []):
            if line.get("block") or line.get("blockmonsters"):
                self._add(tuple(line["a"]), tuple(line["b"]), None, None, True)

    def _add(self, a, b, front, back, flagged):
        for cx in range(int(min(a[0], b[0])) // CELL, int(max(a[0], b[0])) // CELL + 1):
            for cy in range(int(min(a[1], b[1])) // CELL, int(max(a[1], b[1])) // CELL + 1):
                self.cells[(cx, cy)].append((a, b, front, back, flagged))

    def near(self, x0, y0, x1, y1):
        for cx in range(int(x0) // CELL, int(x1) // CELL + 1):
            for cy in range(int(y0) // CELL, int(y1) // CELL + 1):
                yield from self.cells.get((cx, cy), ())

    def solid(self, front, back, flagged, floor, height):
        """Is this line a wall to a monster of this height standing at `floor`?"""
        if flagged or back is None:
            return True
        f, b = self.secs[front], self.secs[back]
        if front != back and ("door" in str(f.get("type")) or "door" in str(b.get("type"))):
            return True
        bottom, top = max(f["floor"], b["floor"]), min(f["ceil"], b["ceil"])
        return top - bottom < height or bottom - floor > STEP

    def clear(self, x, y, radius, height):
        """The sector at x, y if a body of this size standing there touches no wall."""
        si = self.map.sector_at(x, y)
        if si is None:
            return None
        s = self.secs[si]
        if s["ceil"] - s["floor"] < height:
            return None
        box = (x - radius, y - radius, x + radius, y + radius)
        for a, b, front, back, flagged in self.near(*box):
            if _crosses_box(a, b, box) and self.solid(front, back, flagged, s["floor"], height):
                return None
        return si

    def way(self, x, y, tx, ty, floor, height):
        """Nothing solid between the two points."""
        for a, b, front, back, flagged in self.near(min(x, tx), min(y, ty), max(x, tx), max(y, ty)):
            if _segments_cross((x, y), (tx, ty), a, b) and self.solid(front, back, flagged, floor, height):
                return False
        return True


def _crosses_box(a, b, box):
    """Does the segment pass through the inside of the box (touching its edge doesn't count)?"""
    t0, t1 = 0.0, 1.0
    for axis in (0, 1):
        lo, hi = box[axis], box[axis + 2]
        start, d = a[axis], b[axis] - a[axis]
        if d == 0:
            if not lo < start < hi:
                return False
            continue
        u, v = (lo - start) / d, (hi - start) / d
        t0, t1 = max(t0, min(u, v)), min(t1, max(u, v))
        if t0 >= t1:
            return False
    return True


def _segments_cross(p, q, a, b):
    def side(o, u, v):
        return (u[0] - o[0]) * (v[1] - o[1]) - (u[1] - o[1]) * (v[0] - o[0])
    return side(p, q, a) * side(p, q, b) < 0 and side(a, b, p) * side(a, b, q) < 0


def unstick(level, monsters):
    """Moves each monster in `monsters` (turrets excepted, they never walk) that overlaps a
    wall or a solid thing. Returns (moved, removed, problems): one with nowhere to go is
    removed, unless its death opens something, which is a problem."""
    walls = Walls(level)
    walkers = [t for t in level["things"] if t["type"] in monsters and not t["type"].startswith("turret")]
    ids = {id(t) for t in walkers}
    placed = defaultdict(list)               # cell -> (x, y, radius) of solid things

    def occupy(x, y, radius):
        placed[(int(x) // CELL, int(y) // CELL)].append((x, y, radius))

    def free(x, y, radius):
        cx, cy = int(x) // CELL, int(y) // CELL
        return not any(abs(x - ox) < radius + r and abs(y - oy) < radius + r
                       for i in (-1, 0, 1) for j in (-1, 0, 1) for ox, oy, r in placed.get((cx + i, cy + j), ()))

    for t in level["things"]:
        radius, _, solid = THINGS.get(t["type"], (0, 0, False))
        if id(t) not in ids and (solid or t["type"] in ("player", "teleportdest")):
            occupy(t["x"], t["y"], radius or 16)
    moved, dropped, problems = 0, [], []
    # those whose death opens something choose first
    for t in sorted(walkers, key=lambda t: not t.get("tag")):
        radius, height, _ = THINGS[t["type"]]
        x, y = t["x"], t["y"]
        home = walls.map.sector_at(x, y)
        if walls.clear(x, y, radius, height) is not None and free(x, y, radius):
            occupy(x, y, radius)
            continue
        spot = None
        if home is not None:
            floor = level["sectors"][home]["floor"]
            for dist in range(4, SEARCH + 1, 4):
                for k in range(24):
                    a = k * math.pi / 12
                    tx, ty = round(x + dist * math.cos(a)), round(y + dist * math.sin(a))
                    si = walls.clear(tx, ty, radius, height)
                    if si is None or abs(level["sectors"][si]["floor"] - floor) > STEP:
                        continue
                    if free(tx, ty, radius) and walls.way(x, y, tx, ty, floor, height):
                        spot = (tx, ty)
                        break
                if spot:
                    break
        if spot:
            t["x"], t["y"] = spot
            occupy(*spot, radius)
            moved += 1
        elif t.get("tag"):
            problems.append("no room for the %s at %d,%d whose death opens something" % (t["type"], x, y))
        else:
            dropped.append(id(t))
    gone = set(dropped)
    level["things"] = [t for t in level["things"] if id(t) not in gone]
    return moved, len(gone), problems


START_SIGHT = 1536      # a monster this close to the start, and seeing it, is moved
START_AWAY = 640        # to a spot at least this far from it, out of sight
WALK = 32               # grid of the search for such a spot
WALK_MOST = 1500        # spots tried


def _sees(walls, x, y, px, py):
    """Is there a line of sight from x, y to the player at px, py (or just beside)? Only
    walls and doors count, so it errs towards "yes"."""
    for ox, oy in ((0, 0), (24, 0), (-24, 0), (0, 24), (0, -24)):
        tx, ty = px + ox, py + oy
        for a, b, front, back, _ in walls.near(min(x, tx), min(y, ty), max(x, tx), max(y, ty)):
            if not _segments_cross((x, y), (tx, ty), a, b):
                continue
            if back is None:
                break
            f, k = walls.secs[front], walls.secs[back]
            if front != back and ("door" in str(f.get("type")) or "door" in str(k.get("type"))):
                break
            if min(f["ceil"], k["ceil"]) <= max(f["floor"], k["floor"]):
                break
        else:
            return True
    return False


def calm_start(level, monsters):
    """Nobody has the player in sight when the level begins: a monster that would is walked
    to the nearest spot out of sight, or, with nowhere to go (a turret, one whose death
    opens something), turned away. Returns (moved, turned)."""
    walls = Walls(level)
    player = next(t for t in level["things"] if t["type"] == "player")
    px, py = player["x"], player["y"]
    bodies = [(t, THINGS.get(t["type"], (0, 0, False))) for t in level["things"]]
    bodies = [(t, r or 16) for t, (r, _, solid) in bodies
              if solid or t["type"] in monsters or t["type"] in ("player", "teleportdest")]

    def free(me, x, y, radius):
        return not any(t is not me and abs(x - t["x"]) < radius + r and abs(y - t["y"]) < radius + r
                       for t, r in bodies)

    moved = turned = 0
    for t in level["things"]:
        if t["type"] not in monsters:
            continue
        x, y = t["x"], t["y"]
        if math.hypot(x - px, y - py) > START_SIGHT or not _sees(walls, x, y, px, py):
            continue
        spot = None
        home = walls.map.sector_at(x, y)
        if home is not None and not t.get("tag") and not t["type"].startswith("turret"):
            radius, height, _ = THINGS[t["type"]]
            queue, seen = [(x, y, level["sectors"][home]["floor"])], {(0, 0)}
            for cx, cy, floor in queue:                  # breadth first: the nearest wins
                if (math.hypot(cx - px, cy - py) >= START_AWAY and free(t, cx, cy, radius)
                        and not _sees(walls, cx, cy, px, py)):
                    spot = (cx, cy)
                    break
                if len(queue) >= WALK_MOST:
                    continue
                for dx, dy in ((WALK, 0), (-WALK, 0), (0, WALK), (0, -WALK)):
                    nx, ny = cx + dx, cy + dy
                    key = ((nx - x) // WALK, (ny - y) // WALK)
                    if key in seen:
                        continue
                    si = walls.clear(nx, ny, radius, height)
                    if si is None or abs(level["sectors"][si]["floor"] - floor) > STEP:
                        continue
                    if not walls.way(cx, cy, nx, ny, floor, height):
                        continue
                    seen.add(key)
                    queue.append((nx, ny, level["sectors"][si]["floor"]))
        if spot:
            t["x"], t["y"] = spot
            moved += 1
        else:
            turned += 1
        # either way it starts with its back to the player
        t["angle"] = round(math.degrees(math.atan2(t["y"] - py, t["x"] - px)) / 45) * 45 % 360
    return moved, turned


def ensure_weapons(level, n):
    """Every weapon met by level n lies somewhere in it, in the open, so one missed earlier
    can be picked up later. One the level lacks goes in the room nearest the start with
    space for it. Returns the names added."""
    walls = Walls(level)
    M = walls.map
    secs = level["sectors"]
    player = next(t for t in level["things"] if t["type"] == "player")
    start = M.sector_at(player["x"], player["y"])
    keys = {}
    for t in level["things"]:
        if t["type"].endswith("card"):
            keys.setdefault(t["type"][:-4], []).append(M.sector_at(t["x"], t["y"]))
    seen = M.solve(start, keys)[0]
    steps, queue = {start: 0}, [start]
    for a in queue:
        for b in list(M.neigh[a]) + list(M.tele_links.get(a, ())):
            if b in seen and b not in steps:
                steps[b] = steps[a] + 1
                queue.append(b)

    def spot():
        for si in queue[1:] + queue[:1]:             # the start's own room only as a last resort
            s = secs[si]
            if s.get("type") or s.get("secret") or s.get("damage") or s.get("floortex") == "telepad":
                continue
            x0, y0, x1, y1 = M.bbox[si]
            cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
            grid = [(x, y) for x in range(x0 + 24, x1 - 23, 16) for y in range(y0 + 24, y1 - 23, 16)]
            for x, y in sorted(grid, key=lambda p: (p[0] - cx) ** 2 + (p[1] - cy) ** 2):
                if walls.clear(x, y, 24, 56) != si:
                    continue
                if all(abs(x - t["x"]) >= 48 or abs(y - t["y"]) >= 48 for t in level["things"]):
                    return x, y
        return None

    added = []
    for weapon, first in themes.WEAPON_LEVEL.items():
        if weapon == "pistol" or n < first:
            continue
        have = (M.sector_at(t["x"], t["y"]) for t in level["things"] if t["type"] == weapon)
        if any(si in seen and not secs[si].get("secret") for si in have):
            continue
        at = spot()
        if at:
            level["things"].append({"type": weapon, "x": at[0], "y": at[1]})
            added.append(weapon)
    return added
