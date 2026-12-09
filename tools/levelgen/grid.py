"""The tile grid a level is drawn on, and how its regions become polygons.

The map is a grid of TILE x TILE units. Every tile belongs to a region (an id;
0 is solid rock). A region is one kind of floor: a room, a corridor, a door,
one step of a stair... and becomes one sector per 4-connected piece, whose
outline is traced round its tiles. Convex and concave corners of the outline
may be cut diagonally (`chamfer`), which gives rooms and caves their look
without any diagonal logic elsewhere.
"""

TILE = 64


class Region:
    def __init__(self, rid, kind, **attrs):
        self.id = rid
        self.kind = kind          # "room", "corridor", "door", "stairs", "lift", "platform", ...
        self.attrs = attrs        # sector fields for the JSON: floor, ceil, light, floortex, ...
        self.chamfer = 0          # corner cut, in map units (0: square corners)

    def __repr__(self):
        return f"Region({self.id}, {self.kind})"


class Grid:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.cells = [[0] * w for _ in range(h)]
        self.regions = {}
        self._next = 1

    def new_region(self, kind, **attrs):
        r = Region(self._next, kind, **attrs)
        self.regions[r.id] = r
        self._next += 1
        return r

    def inside(self, x, y):
        return 0 <= x < self.w and 0 <= y < self.h

    def at(self, x, y):
        return self.cells[y][x] if self.inside(x, y) else 0

    def paint(self, region, tiles):
        for x, y in tiles:
            self.cells[y][x] = region.id

    def rect(self, x0, y0, x1, y1):
        """Tiles of [x0, x1) x [y0, y1)."""
        return [(x, y) for y in range(y0, y1) for x in range(x0, x1)]

    def tiles_of(self, rid):
        return [(x, y) for y in range(self.h) for x in range(self.w) if self.cells[y][x] == rid]

    # --- outlines -------------------------------------------------------

    def region_tiles(self):
        """{region id: [tiles]} for every painted tile, in one pass."""
        out = {}
        for y in range(self.h):
            row = self.cells[y]
            for x in range(self.w):
                if row[x]:
                    out.setdefault(row[x], []).append((x, y))
        return out

    def components(self, rid, tiles=None):
        """4-connected pieces of a region, each a set of tiles."""
        seen, out = set(), []
        for (x, y) in (tiles if tiles is not None else self.tiles_of(rid)):
            if True:
                if (x, y) in seen:
                    continue
                comp, stack = set(), [(x, y)]
                seen.add((x, y))
                while stack:
                    cx, cy = stack.pop()
                    comp.add((cx, cy))
                    for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                        if (nx, ny) not in seen and self.at(nx, ny) == rid:
                            seen.add((nx, ny))
                            stack.append((nx, ny))
                out.append(comp)
        return out

    def outline(self, comp, rid):
        """Loops (lists of tile-corner points) round a piece: the first is
        the outside (counter-clockwise), the others holes (clockwise). A
        point stays wherever the region across the edge changes."""
        out_edges = {}  # start vertex -> [(end vertex, region across)]
        for x, y in comp:
            n = self.at(x, y - 1)
            if n != rid:
                out_edges.setdefault((x, y), []).append(((x + 1, y), n))
            n = self.at(x + 1, y)
            if n != rid:
                out_edges.setdefault((x + 1, y), []).append(((x + 1, y + 1), n))
            n = self.at(x, y + 1)
            if n != rid:
                out_edges.setdefault((x + 1, y + 1), []).append(((x, y + 1), n))
            n = self.at(x - 1, y)
            if n != rid:
                out_edges.setdefault((x, y + 1), []).append(((x, y), n))
        loops = []
        while out_edges:
            start = next(iter(out_edges))
            pts, nbs, cur, prev = [start], [], start, None
            while True:
                nexts = out_edges[cur]
                if len(nexts) == 1 or prev is None:
                    nxt = nexts[0]
                else:  # a pinch: keep to the left, so each loop stays simple
                    dx, dy = cur[0] - prev[0], cur[1] - prev[1]
                    nxt = max(nexts, key=lambda q: dx * (q[0][1] - cur[1]) - dy * (q[0][0] - cur[0]))
                nexts.remove(nxt)
                if not nexts:
                    del out_edges[cur]
                nbs.append(nxt[1])
                prev, cur = cur, nxt[0]
                if cur == start:
                    break
                pts.append(cur)
            loops.append(simplify(pts, nbs))
        loops.sort(key=lambda l: -area2(l))
        return loops

    def chamfered(self, loop, rid, cut):
        """The loop with each corner cut diagonally by `cut` map units, except
        where another region touches it (those corners must stay square so
        the neighbours' edges meet)."""
        c = cut / TILE
        n = len(loop)
        out = []
        for i in range(n):
            p, v, q = loop[i - 1], loop[i], loop[(i + 1) % n]
            lp = abs(v[0] - p[0]) + abs(v[1] - p[1])
            lq = abs(q[0] - v[0]) + abs(q[1] - v[1])
            vx, vy = v
            near = {self.at(vx - 1, vy - 1), self.at(vx, vy - 1), self.at(vx - 1, vy), self.at(vx, vy)}
            if near - {0, rid}:
                out.append(v)
                continue
            d = min(c, lp / 2, lq / 2)
            if d <= 0:
                out.append(v)
                continue
            ux, uy = _sign(p[0] - v[0]), _sign(p[1] - v[1])
            wx, wy = _sign(q[0] - v[0]), _sign(q[1] - v[1])
            out.append((vx + ux * d, vy + uy * d))
            out.append((vx + wx * d, vy + wy * d))
        # drop repeated points
        clean = []
        for pt in out:
            if not clean or clean[-1] != pt:
                clean.append(pt)
        if len(clean) > 1 and clean[0] == clean[-1]:
            clean.pop()
        return clean


def _sign(v):
    return (v > 0) - (v < 0)


def area2(loop):
    """Twice the signed area (positive: counter-clockwise)."""
    s = 0
    for i in range(len(loop)):
        x1, y1 = loop[i]
        x2, y2 = loop[(i + 1) % len(loop)]
        s += x1 * y2 - x2 * y1
    return s


def simplify(loop, nbs):
    """Drops the points in the middle of straight runs with one neighbour."""
    n = len(loop)
    out = []
    for i in range(n):
        p, v, q = loop[i - 1], loop[i], loop[(i + 1) % n]
        straight = (v[0] - p[0]) * (q[1] - v[1]) - (v[1] - p[1]) * (q[0] - v[0]) == 0
        if not straight or nbs[i - 1] != nbs[i]:
            out.append(v)
    return out
