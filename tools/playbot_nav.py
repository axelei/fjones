"""Walking routes for the play-test bot: between two waypoints (doorways, switches, pickups)
a path on a fine grid, with the player's real width (a 32-wide box) against the walls and the
ledges too high to step, and against the solid scenery, as the engine's collision has them.

The grid is only the part of the level the leg runs through (the sectors the two ends are
in, and their common neighbours), in the state the level is in at that point (the keycards
held and the switches thrown), so a door that is shut at that point is a wall.
"""

import heapq
import math
import os
import re
from collections import defaultdict

CELL = 8
CLEAR = 17            # the player's radius (16), and a unit of room
SRC = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "p_mobj.c")
MONSTERS = {"zombie", "cop", "dog", "gazer", "cyborg", "cyborgred", "beast", "beastgrey", "goblin", "goblinred",
            "charger", "turret", "turretsmg", "turretgren", "demon", "player", "exit"}


def solid_things():
    """{name: radius} of the scenery the player can't walk through, read from the engine's table."""
    out = {}
    text = open(SRC, encoding="utf-8").read()
    for m in re.finditer(r'\{\s*"(\w+)",\s*(?:"\w+"|NULL),\s*(\d+),\s*(\d+),\s*([^,]*MF_SOLID[^,]*),', text):
        out[m.group(1)] = int(m.group(2))
    for m in re.finditer(r'\{\s*\.name = "(\w+)"[^\n]*?\.radius = (\d+)[^\n]*?\.flags = ([^,\n]*MF_SOLID[^,\n]*)', text):
        out[m.group(1)] = int(m.group(2))
    for name in MONSTERS:
        out.pop(name, None)
    return out


def seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    t = 0.0 if not l2 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / l2))
    return math.hypot(px - ax - t * dx, py - ay - t * dy)


class Nav:
    def __init__(self, M, level):
        self.M = M
        self.level = level
        radii = solid_things()
        self.things = [(t["x"], t["y"], radii[t["type"]]) for t in level["things"] if t["type"] in radii]
        self.hard = set()                      # edge pieces marked as blocking (grates, bars)
        for si, s in enumerate(M.secs):
            for ring in [s["poly"]] + s.get("holes", []):
                n = len(ring)
                for i in range(n):
                    at = ring[i][2] if len(ring[i]) > 2 else {}
                    if at.get("block"):
                        p, q = (ring[i][0], ring[i][1]), (ring[(i + 1) % n][0], ring[(i + 1) % n][1])
                        pts = M.split(p, q)
                        self.hard.update(zip(pts, pts[1:]))
                        self.hard.update(zip(pts[1:], pts))
        self.by_sector = defaultdict(list)     # sector -> [(a, b, neighbour or None, hard)]
        for (a, b), si in M.directed.items():
            self.by_sector[si].append((a, b, M.directed.get((b, a)), (a, b) in self.hard))

    def allowed(self, sa, sb):
        M = self.M
        out = {sa, sb}
        out |= M.neigh[sa] & M.neigh[sb]
        return out

    def leg(self, a, b, sa, sb, state):
        """A walk with room to spare if there is one, else a squeeze (the engine lets the box
        through a gap of exactly its own width)."""
        return self.leg_at(a, b, sa, sb, state, 8, 17) or self.leg_at(a, b, sa, sb, state, 4, 15.6) \
            or self.leg_at(a, b, sa, sb, state, 2, 15.95)

    def leg_at(self, a, b, sa, sb, state, CELL, CLEAR):
        """Points to walk from a to b (both (x, y)), or None if the player can't fit through.
        sa, sb: the sectors they are in."""
        M = self.M
        keys, thrown = set(state[0]), set(state[1])
        allowed = self.allowed(sa, sb)
        # walls: the edges of the allowed sectors that the player can't step across
        walls = []
        pad = 200
        x0, x1 = min(a[0], b[0]) - pad, max(a[0], b[0]) + pad
        y0, y1 = min(a[1], b[1]) - pad, max(a[1], b[1]) + pad
        for si in allowed:
            for p, q, other, hard in self.by_sector[si]:
                if max(p[0], q[0]) < x0 or min(p[0], q[0]) > x1 or max(p[1], q[1]) < y0 or min(p[1], q[1]) > y1:
                    continue
                if other is not None and other != si and not hard:
                    if M.passable(si, other, keys, thrown) or M.passable(other, si, keys, thrown):
                        continue
                walls.append((p[0], p[1], q[0], q[1]))
        obst = [(x, y, r) for x, y, r in self.things if x0 <= x <= x1 and y0 <= y <= y1]
        cache = {}

        def free(cx, cy):
            k = (cx, cy)
            v = cache.get(k)
            if v is None:
                x, y = cx * CELL, cy * CELL
                v = M.sector_at(x, y) in allowed
                if v:
                    for ax, ay, bx, by in walls:
                        if seg_dist(x, y, ax, ay, bx, by) < CLEAR:
                            v = False
                            break
                if v:
                    for ox, oy, r in obst:
                        if math.hypot(x - ox, y - oy) < r + CLEAR:
                            v = False
                            break
                cache[k] = v
            return v

        def snap(p):
            cx, cy = round(p[0] / CELL), round(p[1] / CELL)
            for rad in range(0, 8):
                best = None
                for dx in range(-rad, rad + 1):
                    for dy in range(-rad, rad + 1):
                        if max(abs(dx), abs(dy)) != rad or not free(cx + dx, cy + dy):
                            continue
                        d = (cx + dx) * CELL - p[0], (cy + dy) * CELL - p[1]
                        d = d[0] * d[0] + d[1] * d[1]
                        if best is None or d < best[0]:
                            best = (d, cx + dx, cy + dy)
                if best:
                    return best[1], best[2]
            return None

        hurt_cache = {}

        def hurts(cx, cy):
            k = (cx, cy)
            v = hurt_cache.get(k)
            if v is None:
                si = M.sector_at(cx * CELL, cy * CELL)
                v = si is not None and M.secs[si].get("damage", 0) > 0
                hurt_cache[k] = v
            return v

        s, g = snap(a), snap(b)
        if s is None or g is None:
            return None
        if s == g:
            return [b]
        # A*
        open_ = [(0.0, 0.0, s, None)]
        came = {}
        best = {s: 0.0}
        moves = [(1, 0, 1), (-1, 0, 1), (0, 1, 1), (0, -1, 1), (1, 1, 1.4143), (1, -1, 1.4143),
                 (-1, 1, 1.4143), (-1, -1, 1.4143)]
        steps = 0
        while open_:
            f, gc, cur, par = heapq.heappop(open_)
            if cur in came:
                continue
            came[cur] = par
            if cur == g:
                break
            steps += 1
            if steps > 90000:
                return None
            for dx, dy, cost in moves:
                nx = (cur[0] + dx, cur[1] + dy)
                if nx in came or not free(*nx):
                    continue
                if dx and dy and not (free(cur[0] + dx, cur[1]) and free(cur[0], cur[1] + dy)):
                    continue
                ng = gc + cost + (40 if hurts(*nx) else 0)   # round the sludge if there is a way
                if ng < best.get(nx, 1e18):
                    best[nx] = ng
                    h = math.hypot(g[0] - nx[0], g[1] - nx[1])
                    heapq.heappush(open_, (ng + h, ng, nx, cur))
        if g not in came:
            return None
        path = []
        c = g
        while c is not None:
            path.append(c)
            c = came[c]
        path.reverse()

        def clear_line(p, q):
            n = int(max(abs(q[0] - p[0]), abs(q[1] - p[1])) * 2) + 1
            for i in range(n + 1):
                x = p[0] + (q[0] - p[0]) * i / n
                y = p[1] + (q[1] - p[1]) * i / n
                if not (free(math.floor(x + 0.5), math.floor(y + 0.5)) and free(math.floor(x), math.floor(y))
                        and free(math.ceil(x), math.ceil(y))):
                    return False
            return True

        # string pulling: the furthest point in a straight, clear line each time
        out = []
        i = 0
        while i < len(path) - 1:
            j = len(path) - 1
            while j > i + 1 and not clear_line(path[i], path[j]):
                j -= 1
            out.append((path[j][0] * CELL, path[j][1] * CELL))
            i = j
        out.append(b)
        return out
