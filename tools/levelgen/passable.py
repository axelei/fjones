"""Do the objects of a level leave every way open?

Around each object that is new or changed, a flood fill on a 4-unit grid, with the
player's real box (32 wide) against walls, ledges and solid objects, compares the
places that can be walked between before and after. decorate.py uses it to take
back any object that would close a way.
"""

import math
from collections import deque

import reach

HALF = 160          # the window looked at around each object
STEP = 4
PLAYER = 16


def rings_of(sector):
    return [sector["poly"]] + [h if isinstance(h, list) else h["poly"]
                               for h in sector.get("holes", [])]


def walls_of(level, M):
    """Segments the player's box may not cross."""
    out = []
    S = level["sectors"]
    for sec in S:
        for ring in rings_of(sec):
            for i, p in enumerate(ring):
                q = ring[(i + 1) % len(ring)]
                dx, dy = q[0] - p[0], q[1] - p[1]
                length = math.hypot(dx, dy)
                if not length:
                    continue
                nx, ny = -dy / length * 2, dx / length * 2
                at = p[2] if len(p) > 2 else {}
                pieces = int(length // 16) + 1
                for k in range(pieces):
                    a = (p[0] + dx * k / pieces, p[1] + dy * k / pieces)
                    b = (p[0] + dx * (k + 1) / pieces, p[1] + dy * (k + 1) / pieces)
                    mx, my = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
                    s1, s2 = M.sector_at(mx + nx, my + ny), M.sector_at(mx - nx, my - ny)
                    if s1 is None or s2 is None or at.get("block"):
                        out.append((a, b))
                        continue
                    u, v = S[s1], S[s2]
                    if u.get("type") or v.get("type") or u.get("tag") or v.get("tag"):
                        continue    # doors, lifts and moving floors open the way
                    if abs(u["floor"] - v["floor"]) > 24 or \
                       min(u["ceil"], v["ceil"]) - max(u["floor"], v["floor"]) < 56:
                        out.append((a, b))
    for l in level.get("lines", []):
        if l.get("block"):
            out.append((l["a"], l["b"]))
    return out


def crosses_box(a, b, x, y, h):
    """Does the segment a-b pass through the open square of half-size h at (x, y)?"""
    t0, t1 = 0.0, 1.0
    for start, delta, centre in ((a[0], b[0] - a[0], x), (a[1], b[1] - a[1], y)):
        lo, hi = centre - h + 0.01, centre + h - 0.01
        if delta == 0:
            if not lo < start < hi:
                return False
            continue
        u, v = (lo - start) / delta, (hi - start) / delta
        if u > v:
            u, v = v, u
        t0, t1 = max(t0, u), min(t1, v)
        if t0 > t1:
            return False
    return True


def blocked_grid(cx, cy, walls, n):
    grid = bytearray(n * n)
    x0, y0 = cx - HALF, cy - HALF
    for a, b in walls:
        i0 = max(0, int((min(a[0], b[0]) - PLAYER - x0) // STEP))
        i1 = min(n - 1, int((max(a[0], b[0]) + PLAYER - x0) // STEP) + 1)
        j0 = max(0, int((min(a[1], b[1]) - PLAYER - y0) // STEP))
        j1 = min(n - 1, int((max(a[1], b[1]) + PLAYER - y0) // STEP) + 1)
        for j in range(j0, j1 + 1):
            for i in range(i0, i1 + 1):
                if not grid[j * n + i] and crosses_box(a, b, x0 + i * STEP, y0 + j * STEP, PLAYER):
                    grid[j * n + i] = 1
    return grid


def add_things(grid, cx, cy, things, solid, n):
    x0, y0 = cx - HALF, cy - HALF
    for t in things:
        span = solid[t["type"]] + PLAYER
        i0 = max(0, int((t["x"] - span - x0) // STEP))
        i1 = min(n - 1, int((t["x"] + span - x0) // STEP) + 1)
        j0 = max(0, int((t["y"] - span - y0) // STEP))
        j1 = min(n - 1, int((t["y"] + span - y0) // STEP) + 1)
        for j in range(j0, j1 + 1):
            for i in range(i0, i1 + 1):
                if abs(x0 + i * STEP - t["x"]) < span and abs(y0 + j * STEP - t["y"]) < span:
                    grid[j * n + i] = 1


def label(grid, n):
    lab = [0] * (n * n)
    k = 0
    for s in range(n * n):
        if grid[s] or lab[s]:
            continue
        k += 1
        lab[s] = k
        q = deque([s])
        while q:
            c = q.popleft()
            i, j = c % n, c // n
            for d, ok in ((c - 1, i > 0), (c + 1, i < n - 1), (c - n, j > 0), (c + n, j < n - 1)):
                if ok and not grid[d] and not lab[d]:
                    lab[d] = k
                    q.append(d)
    return lab


def blocking(old_things, new, solid, pickups):
    """The objects of `new` that weren't in old_things and that part two places
    which were connected before."""
    M = reach.Map(new)
    walls = walls_of(new, M)
    before = [t for t in old_things if t["type"] in solid]
    after = [t for t in new["things"] if t["type"] in solid]
    was = {(t["x"], t["y"], t["type"]) for t in before}
    changed = [t for t in after if (t["x"], t["y"], t["type"]) not in was]
    n = 2 * HALF // STEP + 1
    problems = []
    for obj in changed:
        cx, cy = obj["x"], obj["y"]
        near = lambda t: abs(t["x"] - cx) < HALF + 40 and abs(t["y"] - cy) < HALF + 40
        local = [(a, b) for a, b in walls
                 if min(a[0], b[0]) < cx + HALF + 16 and max(a[0], b[0]) > cx - HALF - 16
                 and min(a[1], b[1]) < cy + HALF + 16 and max(a[1], b[1]) > cy - HALF - 16]
        base = blocked_grid(cx, cy, local, n)
        g0, g1 = bytearray(base), bytearray(base)
        add_things(g0, cx, cy, filter(near, before), solid, n)
        add_things(g1, cx, cy, filter(near, after), solid, n)
        l0, l1 = label(g0, n), label(g1, n)
        # the places that matter: the window's rim (ways through) and pickups
        spots = [i for i in range(n)] + [n * (n - 1) + i for i in range(n)] + \
                [n * j for j in range(n)] + [n * j + n - 1 for j in range(n)]
        for t in new["things"]:
            if t["type"] in pickups and near(t):
                i, j = round((t["x"] - cx + HALF) / STEP), round((t["y"] - cy + HALF) / STEP)
                if 0 <= i < n and 0 <= j < n:
                    spots.append(j * n + i)
        # only ground inside the map counts
        joined = {}
        for s in spots:
            if l0[s] and l1[s] and M.sector_at(cx - HALF + (s % n) * STEP, cy - HALF + (s // n) * STEP) is not None:
                joined.setdefault(l0[s], set()).add(l1[s])
        if any(len(v) > 1 for v in joined.values()):
            problems.append(obj)
    return problems
