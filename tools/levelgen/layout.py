"""Layouts: the shape of a level on the tile grid.

`make_layout` splits the map by BSP into cells, draws one area (room, cave
blob, hall...) in each, and joins neighbouring areas with corridors that are
routed round everything else. The corridors form a spanning tree plus extra
loops, so every area can be reached and the level is not a single path. Each
corridor is an *edge* of the area graph: gameplay later turns it into an open
passage, a door, stairs or a lift (floors follow from those), and may lock it.
"""

import heapq
import math

from grid import Grid, TILE
from noise import Perlin


class Area:
    def __init__(self, idx, rect):
        self.idx = idx
        self.rect = rect            # BSP cell (x0, y0, x1, y1), tiles, upper bound excluded
        self.region = None
        self.tiles = set()
        self.shape = "rect"
        self.floor = 0
        self.height = 128
        self.outdoor = False
        self.edges = []             # Edge objects touching this area
        self.kind = "room"          # "room", "cave", "hall", "hub"

    @property
    def bbox(self):
        xs = [t[0] for t in self.tiles]
        ys = [t[1] for t in self.tiles]
        return min(xs), min(ys), max(xs) + 1, max(ys) + 1

    @property
    def center(self):
        x0, y0, x1, y1 = self.bbox
        return (x0 + x1) // 2, (y0 + y1) // 2

    def centroid_tile(self):
        """A tile of the area near its middle."""
        cx, cy = self.center
        return min(self.tiles, key=lambda t: (t[0] - cx) ** 2 + (t[1] - cy) ** 2)


class Edge:
    def __init__(self, a, b, path, tiles):
        self.a, self.b = a, b         # Area objects
        self.path = path              # centreline tiles, from a towards b
        self.tiles = tiles            # every tile of the corridor
        self.kind = "open"            # "open", "door", "stairs", "lift"
        self.lock = None              # "red", "yellow" for a keycard door
        self.delta = 0                # floor of b minus floor of a
        self.tree = False
        self.regions = []             # regions drawn for it
        self.slabs = []               # (start index, length) of the door/stairs/lift on the path
        self.switch_tag = None        # a door opened by a switch: its tag


class Layout:
    def __init__(self, grid, areas, edges):
        self.grid, self.areas, self.edges = grid, areas, edges
        self.start = None
        self.exit = None


# --- BSP ------------------------------------------------------------------

def bsp_leaves(rng, x0, y0, x1, y1, lo, hi):
    w, h = x1 - x0, y1 - y0
    can_x, can_y = w >= 2 * lo, h >= 2 * lo
    limit = hi * rng.uniform(0.55, 1.15)
    want = w > limit or h > limit or (rng.random() < 0.55 and (can_x or can_y))
    if not want or not (can_x or can_y):
        return [(x0, y0, x1, y1)]
    if can_x and can_y:
        vertical = w > h * 1.25 or (h <= w * 1.25 and rng.random() < 0.5)
    else:
        vertical = can_x
    if vertical:
        cut = x0 + rng.randint(max(lo, int(w * 0.25)), min(w - lo, int(w * 0.75) + 1))
        return bsp_leaves(rng, x0, y0, cut, y1, lo, hi) + bsp_leaves(rng, cut, y0, x1, y1, lo, hi)
    cut = y0 + rng.randint(max(lo, int(h * 0.25)), min(h - lo, int(h * 0.75) + 1))
    return bsp_leaves(rng, x0, y0, x1, cut, lo, hi) + bsp_leaves(rng, x0, cut, x1, y1, lo, hi)


def touching(a, b, min_overlap=5):
    ax0, ay0, ax1, ay1 = a
    bx0, by0, bx1, by1 = b
    if ax1 == bx0 or bx1 == ax0:
        return min(ay1, by1) - max(ay0, by0) >= min_overlap
    if ay1 == by0 or by1 == ay0:
        return min(ax1, bx1) - max(ax0, bx0) >= min_overlap
    return False


# --- areas ----------------------------------------------------------------

def shape_tiles(rng, noise, rect, shape, margin):
    x0, y0, x1, y1 = rect
    ix0, iy0, ix1, iy1 = x0 + margin, y0 + margin, x1 - margin, y1 - margin
    w, h = ix1 - ix0, iy1 - iy0
    # Sometimes not the whole cell.
    if shape in ("rect", "L", "cross", "octagon") and w > 9 and rng.random() < 0.8:
        ix0 += rng.randint(0, (w - 7) // 2)
        ix1 -= rng.randint(0, (w - 7) // 2)
    if shape in ("rect", "L", "cross", "octagon") and h > 9 and rng.random() < 0.8:
        iy0 += rng.randint(0, (h - 7) // 2)
        iy1 -= rng.randint(0, (h - 7) // 2)
    w, h = ix1 - ix0, iy1 - iy0
    tiles = {(x, y) for y in range(iy0, iy1) for x in range(ix0, ix1)}
    if shape == "L" and w >= 10 and h >= 10:
        bw, bh = rng.randint(w * 35 // 100, w * 50 // 100), rng.randint(h * 35 // 100, h * 50 // 100)
        cx = ix0 if rng.random() < 0.5 else ix1 - bw
        cy = iy0 if rng.random() < 0.5 else iy1 - bh
        tiles -= {(x, y) for y in range(cy, cy + bh) for x in range(cx, cx + bw)}
    elif shape == "cross" and w >= 12 and h >= 12:
        bw, bh = w * 35 // 100, h * 35 // 100
        for cx in (ix0, ix1 - bw):
            for cy in (iy0, iy1 - bh):
                tiles -= {(x, y) for y in range(cy, cy + bh) for x in range(cx, cx + bw)}
    elif shape == "blob":
        ox, oy = rng.uniform(0, 500), rng.uniform(0, 500)
        mx, my = (ix0 + ix1) / 2, (iy0 + iy1) / 2
        rx, ry = w / 2, h / 2
        tiles = set()
        for y in range(iy0, iy1):
            for x in range(ix0, ix1):
                d = math.hypot((x + 0.5 - mx) / rx, (y + 0.5 - my) / ry)
                v = noise.warped((x + ox) / 7.0, (y + oy) / 7.0, 1.2, 3) * 0.55 - (d ** 2) * 0.9 + 0.55
                if v > 0:
                    tiles.add((x, y))
        tiles = keep_biggest(tiles)
        # a blob needs some body: fall back to an octagon if it came out small
        if len(tiles) < 0.3 * w * h:
            return shape_tiles(rng, noise, rect, "rect", margin)[0], "rect"
    return tiles, shape


def keep_biggest(tiles):
    left, best = set(tiles), set()
    while left:
        start = next(iter(left))
        comp, stack = {start}, [start]
        left.discard(start)
        while stack:
            x, y = stack.pop()
            for n in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if n in left:
                    left.discard(n)
                    comp.add(n)
                    stack.append(n)
        if len(comp) > len(best):
            best = comp
    return best


# --- corridors ------------------------------------------------------------

def route(grid, a, b, owner, width_ok):
    """A* over the tile grid from tiles beside area a to tiles beside area b
    through free (solid) tiles; returns the centreline or None. Each step
    claims a 2x2 block that must be free, and keep one tile clear of other
    regions."""
    goal_x, goal_y = b.centroid_tile()

    def free_block(x, y):
        for dx in (0, 1):
            for dy in (0, 1):
                if not grid.inside(x + dx, y + dy) or grid.cells[y + dy][x + dx] != 0:
                    return False
        # clearance: no foreign region within one tile of the block
        for dx in range(-1, 3):
            for dy in range(-1, 3):
                if 0 <= dx <= 1 and 0 <= dy <= 1:
                    continue
                c = grid.at(x + dx, y + dy)
                if c and c not in (a.region.id, b.region.id):
                    return False
        return True

    def beside(area, x, y):
        rid = area.region.id
        for d in (0, 1):
            if (grid.at(x - 1, y + d) == rid or grid.at(x + 2, y + d) == rid or
                    grid.at(x + d, y - 1) == rid or grid.at(x + d, y + 2) == rid):
                return True
        return False

    # Seed the search from blocks touching area a's edge.
    starts, seen_start = [], set()
    for (tx, ty) in a.tiles:
        for sx, sy in ((tx + 1, ty - 1), (tx + 1, ty), (tx - 2, ty - 1), (tx - 2, ty),
                       (tx - 1, ty + 1), (tx, ty + 1), (tx - 1, ty - 2), (tx, ty - 2)):
            if (sx, sy) not in seen_start:
                seen_start.add((sx, sy))
                if free_block(sx, sy) and beside(a, sx, sy):
                    starts.append((sx, sy))
    if not starts:
        return None
    heap, best, came = [], {}, {}
    for s in starts:
        h = abs(s[0] - goal_x) + abs(s[1] - goal_y)
        best[(s, None)] = 0
        heapq.heappush(heap, (h, 0, s, None))
    end = None
    while heap:
        f, g, cur, d = heapq.heappop(heap)
        if best.get((cur, d), 1e9) < g:
            continue
        if beside(b, cur[0], cur[1]):
            end = (cur, d)
            break
        for nd, (dx, dy) in enumerate(((1, 0), (-1, 0), (0, 1), (0, -1))):
            n = (cur[0] + dx, cur[1] + dy)
            if not free_block(*n):
                continue
            cost = g + 1 + (0 if d is None or d == nd else 4)
            if cost < best.get((n, nd), 1e9):
                best[(n, nd)] = cost
                came[(n, nd)] = (cur, d)
                heapq.heappush(heap, (cost + abs(n[0] - goal_x) + abs(n[1] - goal_y), cost, n, nd))
    if end is None:
        return None
    path = []
    key = end
    while key[0] is not None:
        path.append(key[0])
        key = came.get(key, (None, None))
    path.reverse()
    return path


def block_tiles(path):
    tiles = set()
    for x, y in path:
        tiles |= {(x, y), (x + 1, y), (x, y + 1), (x + 1, y + 1)}
    return tiles


# --- the whole layout ------------------------------------------------------

def make_layout(rng, size, params):
    """size: (W, H) in tiles. params: dict from themes.level_params."""
    W, H = size
    noise = Perlin(rng.randint(0, 1 << 30))
    grid = Grid(W, H)
    lo, hi = params["cell_min"], params["cell_max"]
    if params.get("arena"):   # the finale: small rooms on the left, the arena filling the right
        aw = params["arena"]
        leaves = bsp_leaves(rng, 1, 1, aw, H - 1, lo, hi) + [(aw, 1, W - 1, H - 1)]
    else:
        leaves = bsp_leaves(rng, 1, 1, W - 1, H - 1, lo, hi)
    areas = []
    for i, rect in enumerate(leaves):
        a = Area(i, rect)
        shape = rng.choices(list(params["shapes"]), list(params["shapes"].values()))[0]
        if params.get("arena") and i == len(leaves) - 1:
            shape = "arena"
        tiles, shape = shape_tiles(rng, noise, rect, shape, params["margin"])
        a.tiles, a.shape = tiles, shape
        a.kind = "cave" if shape == "blob" else "room"
        a.region = grid.new_region("room")
        if shape == "octagon":
            a.region.chamfer = 192
        elif shape == "arena":
            a.region.chamfer = 256
        elif shape == "blob":
            a.region.chamfer = 32
        elif rng.random() < params["chamfer_chance"]:
            a.region.chamfer = rng.choice((64, 96, 128))
        grid.paint(a.region, tiles)
        areas.append(a)

    # Candidate links between neighbouring cells.
    cand = []
    for i in range(len(areas)):
        for j in range(i + 1, len(areas)):
            if touching(areas[i].rect, areas[j].rect):
                cand.append((rng.random(), i, j))
    cand.sort()
    parent = list(range(len(areas)))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    edges, extra = [], []
    for _, i, j in cand:
        if find(i) != find(j):
            parent[find(i)] = find(j)
            extra.append((i, j, True))
        else:
            extra.append((i, j, False))
    tree_links = [(i, j) for i, j, t in extra if t]
    loop_links = [(i, j) for i, j, t in extra if not t]
    rng.shuffle(loop_links)
    loop_links = loop_links[:int(len(loop_links) * params["loops"])]

    def carve(i, j, tree):
        a, b = areas[i], areas[j]
        path = route(grid, a, b, None, None)
        if path is None:
            return False
        tiles = block_tiles(path)
        corridor = grid.new_region("corridor")
        grid.paint(corridor, tiles)
        e = Edge(a, b, path, tiles)
        e.tree = tree
        e.regions = [corridor]
        a.edges.append(e)
        b.edges.append(e)
        edges.append(e)
        return True

    failed = []
    for i, j in tree_links:
        if not carve(i, j, True):
            failed.append((i, j))
    for i, j in loop_links:
        carve(i, j, False)

    # Areas cut off because a tree link could not be routed: drop them if they
    # are not connected to the biggest group (their tiles go back to rock).
    comp = connected(areas)
    if len(comp) < len(areas):
        keep = set(comp)
        for a in areas:
            if a not in keep:
                for x, y in a.tiles:
                    grid.cells[y][x] = 0
        areas = [a for a in areas if a in keep]
        edges = [e for e in edges if e.a in keep and e.b in keep]
        for k, a in enumerate(areas):
            a.idx = k
    return Layout(grid, areas, edges)


def connected(areas):
    """The biggest group of areas joined by edges."""
    seen, best = set(), []
    for a in areas:
        if a in seen:
            continue
        group, stack = [], [a]
        seen.add(a)
        while stack:
            cur = stack.pop()
            group.append(cur)
            for e in cur.edges:
                other = e.b if e.a is cur else e.a
                if other not in seen:
                    seen.add(other)
                    stack.append(other)
        if len(group) > len(best):
            best = group
    return best
