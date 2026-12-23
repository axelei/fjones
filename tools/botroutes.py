"""Writes the "bots" section of a map: the waypoints and links the deathmatch bots go by.

    python tools/botroutes.py data/maps/dm*.json        (or your own levels)

    "bots": {"points": [[x, y], ...],
             "links": [[from, to], [from, to, "lift"], [from, to, "tele"], ...]}

A link goes one way (a drop has no way back) and is a straight walk, but for "tele": there the
walk to `from` goes through a teleporter and `to` is where it comes out. "lift" and "door" say
that one may have to be used on the way. The section can be edited by hand, or written by hand
altogether: the game only reads the points and the links. mkpak.py packs it next to the map.

The work is done on the level's geometry: a flood with the player's box on a 16-unit grid,
reduced to a point every few steps and at everything worth picking up.
"""

import glob
import heapq
import json
import math
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / "levelgen"))
import mapfmt  # noqa: E402
import passable  # noqa: E402
import reach  # noqa: E402
from populate import MONSTERS  # noqa: E402

CELL = 16
HALF = 15.9      # the player's box
STEP = 24
HEIGHT = 56
SPACING = 11     # cells: nowhere walkable is further than this from a point


def thing_table():
    """(solid: name -> radius, pickups) from the game's own table."""
    src = (Path(__file__).resolve().parents[1] / "src" / "p_mobj.c").read_text(encoding="utf-8")
    solid, pickups = {}, set()
    for m in re.finditer(r'\{ *"(\w+)", *(?:"\w+"|NULL), *(\d+), *\d+, *([A-Z_| ]+), *(PICKUP_\w+)', src):
        name, radius, flags, pickup = m.groups()
        if "MF_SOLID" in flags:
            solid[name] = int(radius)
        if pickup != "PICKUP_NONE":
            pickups.add(name)
    for m in re.finditer(r'\.name = "(\w+)"[^}]*?\.radius = (\d+)[^}]*?\.flags = ([A-Z_| ]+)', src):
        if "MF_SOLID" in m.group(3):
            solid[m.group(1)] = int(m.group(2))
    for name in list(solid):
        if name == "player" or name in MONSTERS:
            del solid[name]
    return solid, pickups


class Grid:
    def __init__(self, level):
        self.level = level
        self.map = M = reach.Map(level)
        self.secs = S = level["sectors"]
        self.walls = {}      # bucket -> (a, b, s1, s2, blocks)
        self.teleports = []  # (a, b, tag, from sector or None for either side)
        seen = set()
        for si, sec in enumerate(S):
            for ring in passable.rings_of(sec):
                for i, p in enumerate(ring):
                    q = ring[(i + 1) % len(ring)]
                    at = p[2] if len(p) > 2 else {}
                    a, b = (p[0], p[1]), (q[0], q[1])
                    if "teleport" in at:
                        self.teleports.append((a, b, at["teleport"], si))
                    for u, v in zip(M.split(a, b), M.split(a, b)[1:]):
                        other = M.directed.get((v, u))
                        key = frozenset((u, v))
                        if key in seen and not at.get("block"):
                            continue
                        seen.add(key)
                        self.add_wall(u, v, si, other, other is None or bool(at.get("block")))
        for line in level.get("lines", []):
            a, b = tuple(line["a"]), tuple(line["b"])
            if "teleport" in line:
                self.teleports.append((a, b, line["teleport"], None))
            if line.get("block"):
                self.add_wall(a, b, None, None, True)
        self.floors = [self.floor_of(i) for i in range(len(S))]
        xs = [p[0] for s in S for p in s["poly"]]
        ys = [p[1] for s in S for p in s["poly"]]
        self.x0, self.y0 = min(xs), min(ys)
        self.w = (max(xs) - self.x0) // CELL + 1
        self.h = (max(ys) - self.y0) // CELL + 1

    def add_wall(self, a, b, s1, s2, blocks):
        for cx in range(min(a[0], b[0]) // 128 - 1, max(a[0], b[0]) // 128 + 2):
            for cy in range(min(a[1], b[1]) // 128 - 1, max(a[1], b[1]) // 128 + 2):
                self.walls.setdefault((cx, cy), []).append((a, b, s1, s2, blocks))

    def floor_of(self, i):
        """(the floor heights it can be walked at, the ceiling)."""
        s, S = self.secs[i], self.secs
        around = [S[j] for j in self.map.neigh[i]]
        floor, ceil = s["floor"], s["ceil"]
        levels = (floor,)
        if s.get("type") == "lift":
            low = min([o["floor"] for o in around] + [floor])
            levels = (low, floor) if low < floor else (floor,)
        elif s.get("type") == "door" and around:
            ceil = max(ceil, min(o["ceil"] for o in around) - 4)
        return levels, ceil

    def pos(self, c):
        return (self.x0 + c[0] * CELL + CELL // 2, self.y0 + c[1] * CELL + CELL // 2)

    def cell(self, x, y):
        return (int(x - self.x0) // CELL, int(y - self.y0) // CELL)

    def stand(self, x, y):
        """What a player's box at (x, y) stands on: (floors, ceiling, lift?, door?, sector), or None."""
        here = self.map.sector_at(x, y)
        if here is None:
            return None
        under = {here}
        for a, b, s1, s2, blocks in self.walls.get((int(x) // 128, int(y) // 128), ()):
            if passable.crosses_box(a, b, x, y, HALF):
                if blocks:
                    return None
                under.update((s1, s2))
        if any(self.secs[i].get("damage") for i in under):
            return None
        floors = [self.floors[i][0] for i in under]
        levels = tuple(sorted({max(f[0] for f in floors), max(f[-1] for f in floors)}))
        ceil = min(self.floors[i][1] for i in under)
        if ceil - levels[0] < HEIGHT:
            return None
        kinds = {self.secs[i].get("type") for i in under}
        return levels, ceil, "lift" in kinds, "door" in kinds, here

    def flood(self, solid):
        self.cells = {}
        blocked = set()
        for t in self.level["things"]:
            r = solid.get(t["type"])
            if r is None:
                continue
            reach_ = r + 16
            for cx in range(-4, 5):
                for cy in range(-4, 5):
                    c = self.cell(t["x"] + cx * CELL, t["y"] + cy * CELL)
                    x, y = self.pos(c)
                    if abs(x - t["x"]) < reach_ and abs(y - t["y"]) < reach_:
                        blocked.add(c)
        for i in range(self.w):
            for j in range(self.h):
                if (i, j) not in blocked:
                    s = self.stand(*self.pos((i, j)))
                    if s:
                        self.cells[(i, j)] = s
        dests = {}
        for t in self.level["things"]:
            if t["type"] == "teleportdest":
                si = self.map.sector_at(t["x"], t["y"])
                if si is not None and self.secs[si].get("tag"):
                    dests[self.secs[si]["tag"]] = self.near(t["x"], t["y"])
        self.moves = {c: {} for c in self.cells}   # c -> {to: (cost, teleport via or None)}
        self.back = {c: {} for c in self.cells}
        for c in self.cells:
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    d = (c[0] + dx, c[1] + dy)
                    if (dx or dy) and self.can_step(c, d):
                        to, via = d, None
                        a, b = self.pos(c), self.pos(d)
                        for p, q, tag, side in self.teleports:
                            if (side is None or self.cells[c][4] == side) and crosses(a, b, p, q) and dests.get(tag):
                                to, via = dests[tag], d
                        cost = 1.414 if dx and dy else 1.0
                        self.moves[c][to] = (cost, via)
                        self.back[to][c] = (cost, via)

    def can_step(self, c, d):
        u, v = self.cells.get(c), self.cells.get(d)
        if not u or not v:
            return False
        if c[0] != d[0] and c[1] != d[1]:  # no cutting of corners
            if not (self.can_step(c, (d[0], c[1])) and self.can_step(c, (c[0], d[1]))):
                return False
        ceil = min(u[1], v[1])
        return any(b - a <= STEP and ceil - max(a, b) >= HEIGHT for a in u[0] for b in v[0])

    def near(self, x, y):
        """The walkable cell at or next to (x, y)."""
        c = self.cell(x, y)
        best = None
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                d = (c[0] + dx, c[1] + dy)
                if d in self.cells:
                    px, py = self.pos(d)
                    k = math.hypot(px - x, py - y)
                    if best is None or k < best[0]:
                        best = (k, d)
        return best and best[1]

    def straight(self, a, b):
        """Can one walk straight from cell a to cell b?"""
        (ax, ay), (bx, by) = self.pos(a), self.pos(b)
        n = int(math.hypot(bx - ax, by - ay) // 6) + 1
        last = a
        for k in range(1, n + 1):
            c = self.cell(ax + (bx - ax) * k / n, ay + (by - ay) * k / n)
            if c != last:
                move = self.moves[last].get(c)
                if not move or move[1]:
                    return False
                last = c
        return True


def crosses(a, b, p, q):
    def side(o, u, v):
        return (u[0] - o[0]) * (v[1] - o[1]) - (u[1] - o[1]) * (v[0] - o[0])
    return side(a, b, p) * side(a, b, q) <= 0 and side(p, q, a) * side(p, q, b) < 0


def spread(edges, seeds):
    """Every cell's nearest seed along `edges`: {cell: (distance, seed, parent)}."""
    out = {}
    todo = [(0.0, s, s, None) for s in seeds]
    heapq.heapify(todo)
    while todo:
        d, c, seed, parent = heapq.heappop(todo)
        if c in out:
            continue
        out[c] = (d, seed, parent)
        for n, (cost, _) in edges[c].items():
            if n not in out:
                heapq.heappush(todo, (d + cost, n, seed, c))
    return out


def routes(level):
    solid, pickups = thing_table()
    G = Grid(level)
    G.flood(solid)
    starts = [G.near(t["x"], t["y"]) for t in level["things"] if t["type"] == "dmstart"]
    starts = [s for s in starts if s]
    if not starts:
        starts = [G.near(t["x"], t["y"]) for t in level["things"] if t["type"] == "player"]
    # the part of the level one can both get to and come back from
    home = max((set(spread(G.moves, [s])) & set(spread(G.back, [s])) for s in starts), key=len)
    for c in G.cells:
        G.moves[c] = {n: m for n, m in G.moves[c].items() if n in home} if c in home else {}
        G.back[c] = {n: m for n, m in G.back[c].items() if n in home} if c in home else {}

    seeds = []
    for t in level["things"]:
        if t["type"] in pickups or t["type"] == "dmstart":
            c = G.near(t["x"], t["y"])
            if c in home and all(max(abs(c[0] - s[0]), abs(c[1] - s[1])) > 1 for s in seeds):
                seeds.append(c)
    dist = {c: d for c, (d, _, _) in spread(G.moves, seeds).items()}
    for c in sorted(home):
        if dist.get(c, 1e9) > SPACING:
            seeds.append(c)
            todo = [(0.0, c)]
            while todo:
                d, u = heapq.heappop(todo)
                if d >= dist.get(u, 1e9):
                    continue
                dist[u] = d
                for n, (cost, _) in G.moves[u].items():
                    heapq.heappush(todo, (d + cost, n))

    fwd, rev = spread(G.moves, seeds), spread(G.back, seeds)
    best = {}
    for u in home:
        for v, (cost, via) in G.moves[u].items():
            if u not in fwd or v not in rev:
                continue
            a, b = fwd[u][1], rev[v][1]
            if a != b:
                total = fwd[u][0] + cost + rev[v][0]
                if (a, b) not in best or total < best[(a, b)][0]:
                    best[(a, b)] = (total, u, v)

    points, index, links = [], {}, {}

    def point(c):
        for dx in (0, -1, 1):
            for dy in (0, -1, 1):
                k = index.get((c[0] + dx, c[1] + dy))
                if k is not None and ((dx, dy) == (0, 0) or
                                      G.cells[c][0] == G.cells[(c[0] + dx, c[1] + dy)][0]):
                    return k
        index[c] = len(points)
        points.append(list(G.pos(c)))
        return index[c]

    def walk(path):
        """A path of cells, cut into straight links."""
        i = 0
        while i < len(path) - 1:
            j = len(path) - 1
            while j > i + 1 and not G.straight(path[i], path[j]):
                j -= 1
            a, b = point(path[i]), point(path[j])
            if a != b:
                used = [G.cells[c] for c in path[i:j + 1]]
                kind = "lift" if any(s[2] for s in used) else "door" if any(s[3] for s in used) else None
                links[(a, b)] = kind
            i = j

    for total, u, v in sorted(best.values()):
        first = [u]
        while fwd[first[-1]][2] is not None:
            first.append(fwd[first[-1]][2])
        first.reverse()
        second = [v]
        while rev[second[-1]][2] is not None:
            second.append(rev[second[-1]][2])
        via = G.moves[u][v][1]
        path = first + second
        jumps = [(k, G.moves[path[k]][path[k + 1]][1]) for k in range(len(path) - 1)
                 if G.moves[path[k]][path[k + 1]][1]]
        del via
        start = 0
        for k, pad in jumps:
            walk(path[start:k + 1])
            a, p, b = point(path[k]), point(pad), point(path[k + 1])
            links[(p, b)] = "tele"
            if a != p:
                links[(a, p)] = None
            start = k + 1
        walk(path[start:])

    keep = largest_part(len(points), links)
    new = {old: i for i, old in enumerate(keep)}
    out = [[new[a], new[b]] + ([k] if k else []) for (a, b), k in sorted(links.items()) if a in new and b in new]
    return {"points": [points[i] for i in keep], "links": out}


def largest_part(n, links):
    """The most points that can all reach one another."""
    ways, back = {}, {}
    for a, b in links:
        ways.setdefault(a, []).append(b)
        back.setdefault(b, []).append(a)

    def reached(edges, start):
        seen, todo = {start}, [start]
        while todo:
            for m in edges.get(todo.pop(), []):
                if m not in seen:
                    seen.add(m)
                    todo.append(m)
        return seen

    best, left = set(), set(range(n))
    while len(left) > len(best):
        start = min(left)
        part = reached(ways, start) & reached(back, start)
        left -= part
        if len(part) > len(best):
            best = part
    return sorted(best)


def check(section, level):
    """Can every point be reached from the first, and get back?"""
    for turned in (False, True):
        ways = {}
        for l in section["links"]:
            a, b = (l[1], l[0]) if turned else (l[0], l[1])
            ways.setdefault(a, []).append(b)
        seen, todo = {0}, [0]
        while todo:
            for n in ways.get(todo.pop(), []):
                if n not in seen:
                    seen.add(n)
                    todo.append(n)
        if len(seen) != len(section["points"]):
            return "%d of %d points %s the first" % (len(section["points"]) - len(seen), len(section["points"]),
                                                     "can't get back to" if turned else "can't be reached from")
    return "all points connected"


def main(patterns):
    for pattern in patterns:
        for name in sorted(glob.glob(pattern)):
            path = Path(name)
            level = json.loads(path.read_text(encoding="utf-8"))
            level.pop("bots", None)
            level["bots"] = routes(level)
            mapfmt.write(path, level)
            print("%s: %d points, %d links, %s" % (path.name, len(level["bots"]["points"]),
                                                   len(level["bots"]["links"]), check(level["bots"], level)))


if __name__ == "__main__":
    main(sys.argv[1:])
