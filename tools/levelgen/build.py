"""Builds one level: layout -> floors and passages -> gates, keys, secrets ->
sectors -> things -> JSON for tools/mapbuild.py."""

import random
from collections import deque

from grid import TILE
from noise import Perlin
from layout import make_layout, block_tiles
import themes
import check

# things that block the way (decoration): never allowed to wall anything off
SOLID_DECOR = {"lamp", "lamppulse", "column", "barrel", "firebarrel", "firebarrelpulse", "candles", "candlespulse",
               "cage", "coffin", "skeleton", "skullpole", "tombstone", "gravecross", "trashcan", "garbage", "micstand",
               "tv", "cone", "hydrant", "plant", "crate", "tires", "guitar", "newsbox", "flamingo", "drums", "cooler",
               "deadtree", "deadtree2", "oak", "palm"}

MONSTERS = {"zombie", "cop", "dog", "gazer", "cyborg", "cyborgred", "beast", "beastgrey", "goblin",
            "goblinred", "charger", "turret", "turretsmg", "turretgren", "demon"}

NAMES = ["Outpost Gate", "Rewind Video", "Slice of Heaven", "Suds and Duds", "Insert Coin", "Skee-Ball Alley",
         "Pizza Palace", "High Score", "The Atrium", "Food Court", "Department Store", "The Escalators",
         "Studio Lot", "Sitcom Set", "Control Room", "Green Screen", "Cubicle Farm", "Server Room", "Dial-Up",
         "IPO Day", "Warehouse Party", "Glow Sticks", "Black Light", "Bass Drop", "Drive-In", "Midnight Matinee",
         "Wave Pool", "Waterslide", "Bunker Door", "Mainframe Hall", "Countdown", "The Core"]


# --- helpers ----------------------------------------------------------------

def other(e, a):
    return e.b if e.a is a else e.a


def bfs(start, skip_edge=None):
    """Distances from start over live edges (optionally without one)."""
    dist = {start: 0}
    q = deque([start])
    while q:
        a = q.popleft()
        for e in a.edges:
            if e is skip_edge:
                continue
            b = other(e, a)
            if b not in dist:
                dist[b] = dist[a] + 1
                q.append(b)
    return dist


def path_edges(start, goal):
    """Shortest chain of (edge, from, to) from start to goal."""
    prev = {start: None}
    q = deque([start])
    while q:
        a = q.popleft()
        for e in a.edges:
            b = other(e, a)
            if b not in prev:
                prev[b] = (a, e)
                q.append(b)
    out, cur = [], goal
    while prev[cur] is not None:
        a, e = prev[cur]
        out.append((e, a, cur))
        cur = a
    out.reverse()
    return out


def straight(path, k):
    if k <= 0 or k >= len(path) - 1:
        return False
    (x0, y0), (x1, y1), (x2, y2) = path[k - 1], path[k], path[k + 1]
    return (x1 - x0, y1 - y0) == (x2 - x1, y2 - y1)


class Builder:
    def __init__(self, n, seed=None):
        self.n = n
        self.P = themes.level_params(n)
        self.W = themes.wing(n)
        self.rng = random.Random(seed if seed is not None else 7919 * n + 13)
        self.tag = 0
        self.things = []
        self.marks = {}          # region id -> [(a, b, attrs)]: unit edges (tile corners) with attributes
        self.used = set()        # tiles with something on them
        self.gates = []
        self.secrets = []
        self.pools = []          # (area, region)
        self.noise = Perlin(7919 * n + 5)

    # --- the pipeline -------------------------------------------------------

    def run(self):
        P = self.P
        lay = make_layout(self.rng, (P["w"], P["h"]), P)
        self.lay = lay
        self.grid = lay.grid
        self.areas = lay.areas
        self.decorate_rooms()
        self.pick_start_exit()
        self.assign_floors()
        self.build_passages()
        self.place_gates()
        self.make_crushers()
        self.make_secrets()
        self.emit_sectors()
        self.place_things()
        self.clear_blockers()
        self.problems = self.verify()
        return self.to_json()

    def verify(self):
        """Flood the grid from the start: with every door shut that needs a key
        or a switch, the exit must be out of reach, and every key and switch
        within; with them open, everything is reachable."""
        g = self.grid
        shut = {}   # region id -> gate index
        for i, gt in enumerate(self.gates):
            e = gt["edge"]
            shut[e.regions[e.door_index].id] = i
        secret = {r.id for r in g.regions.values() if r.kind in ("secret", "secretdoor")}

        def flood(blocked):
            sx, sy = self.start.centroid_tile()
            seen, stack = {(sx, sy)}, [(sx, sy)]
            while stack:
                x, y = stack.pop()
                for nb in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if nb in seen:
                        continue
                    c = g.at(*nb)
                    if c == 0 or c in secret or c in blocked:
                        continue
                    seen.add(nb)
                    stack.append(nb)
            return seen

        out = []
        full = flood(set())
        for a in self.areas:
            if a.centroid_tile() not in full:
                out.append("area %d unreachable" % a.idx)
        if self.exit.centroid_tile() not in full:
            out.append("exit unreachable")
        # gates in order along the path: the exit is behind all of them
        closed = flood(set(shut))
        if shut and self.exit.centroid_tile() in closed:
            out.append("exit reachable with every gate shut")
        for i, gt in enumerate(self.gates):
            others = {rid for rid, j in shut.items() if j > i}
            reach = flood({rid for rid in shut if rid not in {r for r, j in shut.items() if j < i}} - set())
            # what is reachable while this gate and all later ones are shut and earlier ones open
            reach = flood({rid for rid, j in shut.items() if j >= i})
            if gt["area"].centroid_tile() not in reach:
                out.append("gate %d (%s): its key or switch is out of reach" % (i, gt["kind"]))
        return out

    # --- room decoration: pillars and platforms ----------------------------------

    def decorate_rooms(self):
        rng, g, P = self.rng, self.grid, self.P
        for a in self.areas:
            a.pillars = set()
            a.platform = []
            a.pool = set()
            a.terraces = []
            if a.shape == "arena":
                continue
            if a.kind == "room" and len(a.tiles) > 110 and rng.random() < P["partitions"]:
                self.partition(a)
            if len(a.tiles) > 40 and (a.kind == "cave" or rng.random() < P["terraces"]):
                self.make_terraces(a)
            if a.kind != "room" or len(a.tiles) < 60:
                continue
            x0, y0, x1, y1 = a.bbox
            inner = {t for t in a.tiles
                     if all((t[0] + dx, t[1] + dy) in a.tiles for dx in range(-2, 3) for dy in range(-2, 3))}
            if rng.random() < P["pillars"] and len(inner) > 20:
                style = rng.choice(("grid", "pair", "block"))
                cand = sorted(inner)
                if style == "grid":
                    step = rng.choice((4, 5))
                    for (x, y) in cand:
                        if (x - x0) % step == step // 2 and (y - y0) % step == step // 2:
                            self.add_pillar(a, x, y, 1)
                elif style == "pair":
                    cx, cy = a.center
                    for (x, y) in cand:
                        if y == cy and abs(x - cx) in (3, 4) and all((x + i, y + j) in inner for i in (0, 1) for j in (0, 1)):
                            self.add_pillar(a, x, y, 2)
                else:
                    x, y = rng.choice(cand)
                    self.add_pillar(a, x, y, 2)
            inner3 = {t for t in inner if all((t[0] + dx, t[1] + dy) in a.tiles
                                              for dx in range(-3, 4) for dy in range(-3, 4))}
            if self.n >= 10 and not a.terraces and len(inner3) > 12 and rng.random() < min(0.3, 0.05 + 0.01 * self.n):
                self.make_pool(a, inner3)
            if rng.random() < P["platforms"] and len(inner) > 30 and a not in [p[0] for p in self.pools] and not a.terraces:
                x, y = rng.choice(sorted(inner))
                w, h = rng.randint(3, 6), rng.randint(3, 5)
                tiles = [(i, j) for i in range(x, x + w) for j in range(y, y + h)
                         if (i, j) in inner and (i, j) not in a.pillars]
                if len(tiles) >= 6:
                    a.platform = tiles
                    a.platform_region = g.new_region("platform")
                    g.paint(a.platform_region, tiles)

    def make_terraces(self, a):
        """Noise-shaped steps of 16 inside a room, up and down, away from its edges."""
        g, rng = self.grid, self.rng
        r = 3 if a.kind == "cave" else 2
        scale = rng.choice((5.0, 7.0, 9.0))
        ox, oy = rng.uniform(0, 100), rng.uniform(0, 100)
        lvl = {}
        for t in a.tiles:
            if all((t[0] + dx, t[1] + dy) in a.tiles for dx in range(-r, r + 1) for dy in range(-r, r + 1)):
                v = self.noise.fbm(t[0] / scale + ox, t[1] / scale + oy, 3)
                lvl[t] = (3 if v > 0.42 else 2 if v > 0.24 else 1 if v > 0.07 else
                          0 if v > -0.1 else -1 if v > -0.3 else -2)
        for _ in range(8):
            changed = False
            for t in list(lvl):
                nbs = [lvl.get((t[0] + dx, t[1] + dy), 0) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))]
                lo, hi = max(nbs) - 1, min(nbs) + 1
                v = min(max(lvl[t], lo), hi)
                if v != lvl[t]:
                    lvl[t] = v
                    changed = True
            if not changed:
                break
        a.terraces = []
        for k in (-2, -1, 1, 2, 3):
            tiles = [t for t, v in lvl.items() if v == k]
            if len(tiles) >= 3:
                reg = g.new_region("terrace")
                reg.chamfer = 0
                reg.level = k
                g.paint(reg, tiles)
                a.terraces.append(reg)
        if a.terraces:
            a.height = max(a.height, 192)

    def partition(self, a):
        """Interior walls with doorways: a big room becomes a few connected chambers."""
        g, rng = self.grid, self.rng
        for _ in range(rng.randint(1, 3)):
            x0, y0, x1, y1 = a.bbox
            vertical = (x1 - x0) >= (y1 - y0) if rng.random() < 0.7 else rng.random() < 0.5
            if (vertical and x1 - x0 < 12) or (not vertical and y1 - y0 < 12):
                continue
            c = rng.randint(x0 + 4, x1 - 5) if vertical else rng.randint(y0 + 4, y1 - 5)
            line = [t for t in a.tiles if (t[0] if vertical else t[1]) == c]
            if len(line) < 8:
                continue
            line.sort(key=lambda t: t[1] if vertical else t[0])
            keep = set()
            for k in range(rng.randint(1, 2)):
                s = rng.randint(0, max(0, len(line) - 3))
                keep |= set(line[s:s + 3])
            for t in line:   # never wall off a corridor's mouth
                if any(g.at(t[0] + dx, t[1] + dy) not in (0, a.region.id) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    keep.add(t)
            cut = [t for t in line if t not in keep]
            rest = a.tiles - set(cut)
            if len(self.pieces_of(rest)) != 1:
                continue
            for t in cut:
                g.cells[t[1]][t[0]] = 0
            a.tiles = rest

    @staticmethod
    def pieces_of(tiles):
        left, out = set(tiles), []
        while left:
            s = left.pop()
            comp, st = {s}, [s]
            while st:
                x, y = st.pop()
                for nb in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if nb in left:
                        left.discard(nb)
                        comp.add(nb)
                        st.append(nb)
            out.append(comp)
        return out

    def make_pool(self, a, inner3):
        """A pool of lava or sludge in the middle of a room: it hurts to walk through."""
        rng, g = self.rng, self.grid
        x, y = rng.choice(sorted(inner3))
        want = rng.randint(6, 30)
        tiles, frontier = {(x, y)}, [(x, y)]
        while frontier and len(tiles) < want:
            cx, cy = frontier.pop(rng.randrange(len(frontier)))
            for nb in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                if nb in inner3 and nb not in tiles and len(tiles) < want:
                    tiles.add(nb)
                    frontier.append(nb)
        r = g.new_region("pool")
        r.chamfer = 0
        g.paint(r, tiles)
        a.pool = tiles
        self.pools.append((a, r))

    def add_pillar(self, a, x, y, size):
        tiles = [(x + i, y + j) for i in range(size) for j in range(size)]
        if any(t not in a.tiles for t in tiles):
            return
        for t in tiles:
            self.grid.cells[t[1]][t[0]] = 0
            a.pillars.add(t)
            a.tiles.discard(t)

    # --- start, exit, floors ----------------------------------------------------

    def pick_start_exit(self):
        d0 = bfs(self.areas[0])
        a = max(d0, key=lambda k: (d0[k], k.idx))
        d1 = bfs(a)
        b = max(d1, key=lambda k: (d1[k], k.idx))
        if self.n == themes.NUM_LEVELS:
            b = next(k for k in self.areas if k.shape == "arena")
            d2 = bfs(b)
            a = max(d2, key=lambda k: (d2[k], k.idx))
        self.start, self.exit = a, b

    def assign_floors(self):
        rng, P, wing = self.rng, self.P, self.W
        for a in self.areas:
            a.floor = None
            a.height = rng.choice((128, 128, 160, 192))
            a.light = rng.randint(*wing["light"])
            a.wall = rng.choice(wing["walls"])
            a.floortex = rng.choice(wing["floors"])
            a.ceiltex = rng.choice(wing["ceils"])
        self.start.floor = 0
        q = deque([self.start])
        while q:
            a = q.popleft()
            for e in a.edges:
                if not e.tree:
                    continue
                b = other(e, a)
                if b.floor is not None:
                    continue
                choices = [0, 0]
                if P["relief"]:
                    choices += [d for d in (-P["relief"], -32, -16, 16, 32, P["relief"]) if d and abs(d) <= P["relief"]] * 2
                b.floor = a.floor + rng.choice(choices)
                q.append(b)
        for a in self.areas:
            if a.floor is None:
                a.floor = 0

    # --- passages ---------------------------------------------------------------

    def drop_edge(self, e):
        g = self.grid
        ids = {r.id for r in e.regions}
        for t in e.tiles:
            if g.cells[t[1]][t[0]] in ids:
                g.cells[t[1]][t[0]] = 0
        e.a.edges.remove(e)
        e.b.edges.remove(e)
        self.lay.edges.remove(e)

    def build_passages(self):
        """Each corridor's kind from its floors and length."""
        W = self.W
        for e in list(self.lay.edges):
            a, b = e.a, e.b
            d = b.floor - a.floor
            L = len(e.path)
            nsteps = abs(d) // 16
            e.kind = "open"
            if d != 0:
                if abs(d) <= 64 and L >= nsteps + 3:
                    e.kind = "stairs"
                elif L >= 3:
                    e.kind = "lift"
                else:
                    self.drop_edge(e)
                    continue
            e.floortex = self.rng.choice(W["floors"])
            e.door_index = None
            e.door_kind = None
            e.lock = None
            e.switch_tag = None
            e.fl = [a.floor] * L
            e.piece_kind = ["corridor"] * L
            flat_end = L - 1
            if e.kind == "stairs":
                s = 1 if d > 0 else -1
                for j in range(1, nsteps + 1):
                    i = L - nsteps - 1 + j
                    e.fl[i] = a.floor + s * 16 * j
                    e.piece_kind[i] = "step"
                flat_end = L - nsteps - 1
            elif e.kind == "lift":
                k = max(1, min(L - 2, L // 2))
                for i in range(k + 1, L):
                    e.fl[i] = b.floor
                e.fl[k] = max(a.floor, b.floor)
                e.piece_kind[k] = "lift"
                flat_end = 0
            e.door_candidates = [i for i in range(1, flat_end) if straight(e.path, i)]
        self.paint_edges()

    def paint_edges(self):
        g = self.grid
        for e in self.lay.edges:
            ids = {r.id for r in e.regions}
            for t in e.tiles:
                if g.cells[t[1]][t[0]] in ids:
                    g.cells[t[1]][t[0]] = 0
            seen = set()
            e.regions = []
            for i, p in enumerate(e.path):
                tiles = [t for t in block_tiles([p]) if t not in seen]
                seen |= set(tiles)
                r = self.corridor_region(e, i)
                g.paint(r, tiles)
                e.regions.append(r)

    def corridor_region(self, e, i):
        a, b, W = e.a, e.b, self.W
        f = e.fl[i]
        kind = e.piece_kind[i]
        r = self.grid.new_region(kind)
        corr_h = 96 + 32 * (self.n >= 12) + 32 * (self.n >= 22)
        top = max(a.floor, b.floor) if kind == "lift" else max(f, min(a.floor, b.floor))
        at = dict(floor=f, ceil=(f if kind == "step" else top) + corr_h, floortex=e.floortex,
                  ceiltex=self.rng.choice(W["ceils"]), wall=W["corridor"],
                  light=max(60, (a.light + b.light) // 2 - (10 if W["light"][0] >= 160 else 25)))
        if kind == "step":
            at["lower"] = "step1"
            at["ceil"] = max(a.floor, b.floor) + corr_h
        if kind == "lift":
            at.update(type="lift", floortex="liftflr", lower="lift1", wall="brick1")
        r.attrs = at
        return r

    # --- gates, keys, switches ---------------------------------------------------

    def new_tag(self):
        self.tag += 1
        return self.tag

    def place_gates(self):
        P, rng = self.P, self.rng
        pe = path_edges(self.start, self.exit)
        bridges = []
        for idx, (e, a, b) in enumerate(pe):
            if not e.door_candidates:
                continue
            if self.exit in bfs(self.start, skip_edge=e):
                continue
            bridges.append((idx, e, a, b))
        gates = []
        if P["red"]:
            gates.append("red")
        if P["yellow"]:
            gates.append("yellow")
        gates += ["switch"] * P["switches"]
        chosen, used = [], set()
        for gi, kind in enumerate(gates):
            target = (gi + 1) / (len(gates) + 1) * len(pe)
            cands = [c for c in bridges if c[1] not in used]
            if not cands:
                break
            c = min(cands, key=lambda c: abs(c[0] - target))
            used.add(c[1])
            chosen.append((c, kind))
        chosen.sort(key=lambda t: t[0][0])
        for (idx, e, a, b), kind in chosen:
            side = bfs(self.start, skip_edge=e)
            e.door_index = rng.choice(e.door_candidates)
            e.door_kind = kind
            tag = None
            if kind == "switch":
                tag = self.new_tag()
                e.switch_tag = tag
            else:
                e.lock = kind
            far = sorted(side, key=lambda x: (-side[x], x.idx))
            where = far[rng.randint(0, min(2, len(far) - 1))]
            self.gates.append(dict(edge=e, kind=kind, area=where, tag=tag))
        for e in self.lay.edges:
            if e.door_index is None and e.door_candidates and rng.random() < 0.35:
                e.door_index = rng.choice(e.door_candidates)
                e.door_kind = "plain"

    def make_crushers(self):
        """Ceilings that come down in the corridors, from level 14 on."""
        if self.n < 14:
            return
        want = 1 + (self.n - 14) // 4
        c = []
        for e in self.lay.edges:
            for i in e.door_candidates:
                if e.door_index is not None and abs(i - e.door_index) < 2:
                    continue
                if e.piece_kind[i] == "corridor":
                    c.append((e, i))
        self.rng.shuffle(c)
        done = set()
        for e, i in c:
            if len(done) >= want:
                break
            if e in done:
                continue
            done.add(e)
            r = e.regions[i]
            f = e.fl[i]
            r.attrs.update(type="ceiling", cycle=True, tag=self.new_tag(), to=f + 8)

    # --- secrets ---------------------------------------------------------------

    def make_secrets(self):
        rng, g, P = self.rng, self.grid, self.P
        want = P["secrets"]
        tries = 0
        areas = [a for a in self.areas if a is not self.start and len(a.tiles) > 20]
        while len(self.secrets) < want and tries < 600 and areas:
            tries += 1
            a = rng.choice(areas)
            t = rng.choice(sorted(a.tiles))
            dx, dy = rng.choice(((1, 0), (-1, 0), (0, 1), (0, -1)))
            D = (t[0] + dx, t[1] + dy)
            if not g.inside(*D) or g.at(*D) != 0:
                continue
            w, depth = rng.choice(((3, 2), (4, 3), (3, 3), (5, 3)))
            if dx:
                rx0 = D[0] + 1 if dx > 0 else D[0] - depth
                ry0 = D[1] - w // 2
                R = [(rx0 + i, ry0 + j) for i in range(depth) for j in range(w)]
            else:
                ry0 = D[1] + 1 if dy > 0 else D[1] - depth
                rx0 = D[0] - w // 2
                R = [(rx0 + i, ry0 + j) for i in range(w) for j in range(depth)]
            inR = set(R) | {D}
            ok = all(0 < x < g.w - 1 and 0 < y < g.h - 1 and g.cells[y][x] == 0 for x, y in inR)
            if not ok:
                continue
            for (x, y) in R:
                for nb in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if nb not in inR and g.at(*nb) != 0:
                        ok = False
            for nb in ((D[0] + 1, D[1]), (D[0] - 1, D[1]), (D[0], D[1] + 1), (D[0], D[1] - 1)):
                if nb not in inR and nb != t and g.at(*nb) != 0:
                    ok = False
            if not ok:
                continue
            kind = "breakable" if (len(self.secrets) % 3 == 2 and a.kind == "room") else "hidden"
            door = g.new_region("secretdoor")
            door.attrs = dict(type="door", floor=a.floor, ceil=a.floor + 96, light=a.light, wall=a.wall,
                              upper=a.wall, floortex=a.floortex, ceiltex=a.ceiltex)
            door.attrs["breakable" if kind == "breakable" else "hidden"] = True
            g.paint(door, [D])
            room = g.new_region("secret")
            room.attrs = dict(floor=a.floor, ceil=a.floor + 96, light=min(255, a.light + 30), wall=a.wall,
                              floortex=a.floortex, ceiltex=a.ceiltex, secret=True)
            g.paint(room, R)
            self.secrets.append(dict(area=a, tiles=R, kind=kind, door=D, wall_tile=t))
            if kind == "breakable":
                self.mark(a.region.id, t, D, dict(decals=dict(pic="crack1", z=40)))
            elif rng.random() < 0.3:
                self.mark(a.region.id, t, D, dict(decals=dict(pic=rng.choice(("vent1", "stain1")), z=50)))

    def mark(self, rid, tile, beyond, attrs):
        """Attributes on the unit edge between `tile` (in region rid) and `beyond`."""
        (x, y), (bx, by) = tile, beyond
        if bx != x:
            ex = max(x, bx)
            a, b = (ex, y), (ex, y + 1)
        else:
            ey = max(y, by)
            a, b = (x, ey), (x + 1, ey)
        self.marks.setdefault(rid, []).append((a, b, attrs))

    def has_mark(self, rid, t, nb):
        (x, y), (bx, by) = t, nb
        if bx != x:
            ex = max(x, bx)
            a, b = (ex, y), (ex, y + 1)
        else:
            ey = max(y, by)
            a, b = (x, ey), (x + 1, ey)
        return any((m[0], m[1]) == (a, b) for m in self.marks.get(rid, []))

    # --- sectors -----------------------------------------------------------------

    def emit_sectors(self):
        g, rng = self.grid, self.rng
        self.cut_polys = {}
        for a in self.areas:
            a.region.attrs = dict(floor=a.floor, ceil=a.floor + a.height, floortex=a.floortex,
                                  ceiltex=a.ceiltex, wall=a.wall, light=a.light)
            if a.platform:
                at = dict(a.region.attrs)
                at["floor"] += 16
                at["floortex"] = rng.choice(self.W["floors"])
                at["lower"] = "step1"
                a.platform_region.attrs = at
        for a in self.areas:
            for r in getattr(a, "terraces", []):
                at = dict(a.region.attrs)
                at.update(floor=a.floor + 16 * r.level, lower="step1")
                r.attrs = at
        for a, r in self.pools:
            lava = self.W["name"] in ("rave warehouse", "core") or rng.random() < 0.4
            r.attrs = dict(a.region.attrs)
            r.attrs.update(floor=a.floor - 8, floortex="lava1" if lava else "sludge1", damage=5 if self.n < 20 else 10,
                           lower="step1")
        self.apply_doors()
        sectors = []
        rt = g.region_tiles()
        for rid, tiles in rt.items():
            region = g.regions[rid]
            for comp in g.components(rid, tiles):
                loops = g.outline(comp, rid)
                polys = []
                for loop in loops:
                    pts = g.chamfered(loop, rid, region.chamfer) if region.chamfer else loop
                    polys.append(self.poly_json(pts, rid))
                s = {k: v for k, v in region.attrs.items() if v is not None}
                s["poly"] = polys[0]
                if len(polys) > 1:
                    s["holes"] = polys[1:]
                sectors.append(s)
                if region.chamfer:
                    self.cut_polys.setdefault(rid, []).append(polys[0])
        self.sectors = sectors

    def apply_doors(self):
        for e in self.lay.edges:
            if e.door_index is None:
                continue
            r = e.regions[e.door_index]
            at = r.attrs
            at["type"] = "door"
            at["wall"] = "doortrak"
            at["upper"] = "door1"
            at.pop("lower", None)
            if e.door_kind in ("red", "yellow"):
                at["lock"] = e.door_kind
            elif e.door_kind == "switch":
                at["remote"] = True
                at["tag"] = e.switch_tag

    def poly_json(self, pts, rid):
        """Tile-corner points -> map-unit points, splitting edges where marked."""
        marks = self.marks.get(rid, [])
        out = []
        n = len(pts)
        for i in range(n):
            p, q = pts[i], pts[(i + 1) % n]
            out.append([int(round(p[0] * TILE)), int(round(p[1] * TILE))])
            if not marks:
                continue
            hits = []
            for (a, b, attrs) in marks:
                if self.on_edge(a, b, p, q):
                    da = abs(a[0] - p[0]) + abs(a[1] - p[1])
                    db = abs(b[0] - p[0]) + abs(b[1] - p[1])
                    if da > db:
                        a, b, da = b, a, db
                    hits.append((da, a, b, attrs))
            hits.sort(key=lambda h: h[0])
            for _, a, b, attrs in hits:
                if tuple(a) != tuple(p):
                    out.append([int(round(a[0] * TILE)), int(round(a[1] * TILE)), dict(attrs)])
                else:
                    out[-1] = out[-1][:2] + [dict(attrs)]
                if tuple(b) != tuple(q):
                    out.append([int(round(b[0] * TILE)), int(round(b[1] * TILE))])
        return out

    @staticmethod
    def on_edge(a, b, p, q):
        def between(v, lo, hi):
            return min(lo, hi) - 1e-9 <= v <= max(lo, hi) + 1e-9
        if p[0] == q[0] == a[0] == b[0]:
            return between(a[1], p[1], q[1]) and between(b[1], p[1], q[1])
        if p[1] == q[1] == a[1] == b[1]:
            return between(a[0], p[0], q[0]) and between(b[0], p[0], q[0])
        return False

    # --- things -------------------------------------------------------------------

    def tile_pos(self, t, jitter=0):
        x = t[0] * TILE + TILE // 2
        y = t[1] * TILE + TILE // 2
        if jitter:
            x += self.rng.randint(-jitter, jitter)
            y += self.rng.randint(-jitter, jitter)
        return x, y

    def fits(self, a, t):
        """Is the tile's whole square inside the (corner-cut) room outline?"""
        polys = self.cut_polys.get(a.region.id)
        if not polys:
            return True
        for dx in (6, 58):
            for dy in (6, 58):
                x, y = t[0] * TILE + dx, t[1] * TILE + dy
                if not any(check.point_in_poly(x, y, p) for p in polys):
                    return False
        return True

    def free_tiles(self, a, margin=0):
        out = []
        for t in a.tiles:
            if t in self.used or t in a.pillars or t in a.pool:
                continue
            if a.region.chamfer and not self.fits(a, t):
                continue
            if margin and not all((t[0] + dx, t[1] + dy) in a.tiles for dx in range(-margin, margin + 1)
                                  for dy in range(-margin, margin + 1)):
                continue
            out.append(t)
        out.sort()
        return out

    def put(self, kind, a, margin=0, angle=None, jitter=0, tile=None):
        if tile is None:
            c = self.free_tiles(a, margin) or self.free_tiles(a)
            if not c:
                return None
            tile = self.rng.choice(c)
        self.used.add(tile)
        x, y = self.tile_pos(tile, jitter)
        th = dict(type=kind, x=x, y=y, _area=a)
        if angle is not None or kind in MONSTERS:
            th["angle"] = angle if angle is not None else self.rng.choice((0, 90, 180, 270))
        self.things.append(th)
        return th

    def reserve_mouths(self):
        """Nothing solid within two tiles of where a corridor enters a room."""
        for e in self.lay.edges:
            for area, piece in ((e.a, e.regions[0]), (e.b, e.regions[-1])):
                for (x, y) in self.grid.tiles_of(piece.id):
                    for dx in range(-3, 4):
                        for dy in range(-3, 4):
                            t = (x + dx, y + dy)
                            if t in area.tiles:
                                self.used.add(t)

    def clear_blockers(self):
        """Solid things must never cut a room or a doorway off: flood the grid with
        their tiles blocked, and take away the ones along the border of what
        cannot be reached, until everything can."""
        g = self.grid
        secret = {r.id for r in g.regions.values() if r.kind in ("secret", "secretdoor")}
        passable = {k for k in g.regions if k not in secret}
        for _ in range(300):
            solid = {}
            for th in self.things:
                if th["type"] in SOLID_DECOR:
                    solid[(th["x"] // TILE, th["y"] // TILE)] = th
            sx, sy = self.start.centroid_tile()
            seen, stack = {(sx, sy)}, [(sx, sy)]
            while stack:
                x, y = stack.pop()
                for nb in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if nb in seen or nb in solid or g.at(*nb) not in passable:
                        continue
                    seen.add(nb)
                    stack.append(nb)
            need = [t for t in (th for th in self.things if th["type"] not in SOLID_DECOR and not th.get("_secret"))
                    if (t["x"] // TILE, t["y"] // TILE) not in seen]
            lost = {(t["x"] // TILE, t["y"] // TILE) for t in need}
            for a in self.areas:
                if a.centroid_tile() not in seen:
                    lost.add(a.centroid_tile())
            if not lost:
                return
            best = None
            for (x, y), th in solid.items():
                ring = [(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)]
                if any(r in seen for r in ring) and any(g.at(*r) in passable and r not in seen for r in ring):
                    d = min(abs(x - lx) + abs(y - ly) for lx, ly in lost)
                    if best is None or d < best[0]:
                        best = (d, th)
            if best is None:
                return
            self.things = [t for t in self.things if t is not best[1]]

    def place_things(self):
        rng, P, n, areas = self.rng, self.P, self.n, self.areas
        d_start = bfs(self.start)
        self.reserve_mouths()
        cx = self.start.centroid_tile()
        self.used.add(cx)
        px, py = self.tile_pos(cx)
        self.things.append(dict(type="player", x=px, y=py, angle=90, _area=self.start))
        if self.n == themes.NUM_LEVELS:
            self.place_boss()
        else:
            self.put("exit", self.exit, margin=1)
        for gt in self.gates:
            if gt["kind"] in ("red", "yellow"):
                self.put(gt["kind"] + "card", gt["area"], margin=1)
            else:
                self.add_button(gt)
        weights = themes.monster_weights(n)
        names = [w[0] for w in weights]
        wts = [w[1] for w in weights]
        pool = [a for a in areas if a is not self.start and a.shape != "arena"]
        total_tiles = sum(len(a.tiles) for a in pool) or 1
        monsters = []
        for a in pool:
            k = P["monsters"] * len(a.tiles) / total_tiles
            k = int(k) + (1 if rng.random() < k - int(k) else 0)
            if a is self.exit and self.n != themes.NUM_LEVELS:
                k += 1
            for _ in range(k):
                th = self.put(rng.choices(names, wts)[0], a, margin=1, jitter=8)
                if th:
                    monsters.append(th)
        self.monsters = monsters
        self.place_pickups(monsters, d_start)
        self.place_decor()
        self.place_secret_contents()
        if self.n == themes.NUM_LEVELS:
            self.put_boss_armor(d_start)
            self.put_start_arsenal()
        self.place_coop_starts()

    def place_coop_starts(self):
        """The starts of players 2 to 4 (co-op), on the free floor nearest the first player's: done last,
        and without the random stream, so nothing else about a level changes."""
        cx = self.start.centroid_tile()
        free = sorted(self.free_tiles(self.start), key=lambda t: ((t[0] - cx[0]) ** 2 + (t[1] - cx[1]) ** 2, t))
        for kind, t in zip(("player2", "player3", "player4"), free):
            self.used.add(t)
            x, y = self.tile_pos(t)
            self.things.append(dict(type=kind, x=x, y=y, angle=90, _area=self.start))

    def put_start_arsenal(self):
        """The last level opens with every weapon, and ammo for each, around the start:
        whatever was missed on the way there."""
        a = self.start
        sx, sy = a.centroid_tile()
        player = next(t for t in self.things if t["type"] == "player")
        px, py = player["x"] // TILE, player["y"] // TILE
        # any empty floor will do: pickups block nobody, so doorways needn't be kept clear
        taken = {(t["x"] // TILE, t["y"] // TILE) for t in self.things}
        floor = [t for t in a.tiles if t not in taken and t not in a.pillars and t not in a.pool
                 and (not a.region.chamfer or self.fits(a, t))]
        near = sorted((t for t in floor if max(abs(t[0] - px), abs(t[1] - py)) >= 2),
                      key=lambda t: ((t[0] - px) ** 2 + (t[1] - py) ** 2, (t[0] - sx) ** 2 + (t[1] - sy) ** 2, t))
        kit = ["shotgun", "smg", "plasmagun", "glauncher",
               "shells", "clip", "plasmapack", "grenades", "shells", "clip", "plasmapack", "grenades"]
        for kind in kit:
            if not near:
                break
            self.put(kind, a, tile=near.pop(0))

    def put_boss_armor(self, d_start):
        """Heavy armour in the last room before the demon's (placed after everything
        else, so it doesn't move anything)."""
        before = sorted((other(e, self.boss_area) for e in self.boss_area.edges),
                        key=lambda a: d_start.get(a, 99))
        for a in before + [self.boss_area]:
            if self.put("megaarmor", a, margin=1):
                return

    def place_boss(self):
        """The demon waits in the middle of the arena. Killing it ends the game."""
        a = self.exit
        t = a.centroid_tile()
        self.used.add(t)
        x, y = self.tile_pos(t)
        self.things.append(dict(type="demon", x=x, y=y, angle=270, _area=a))
        self.boss_area = a
        # a ring of columns round it, and the ammo for it: plasma and grenades in and round the arena
        for dx, dy in ((-5, -5), (5, -5), (-5, 5), (5, 5)):
            u = (t[0] + dx, t[1] + dy)
            if u in a.tiles and u not in self.used:
                self.put("column", a, tile=u)
        for _ in range(40):
            self.put("plasmapack", a, jitter=10)
        for _ in range(12):
            self.put("grenades", a, jitter=10)
        for _ in range(8):
            self.put("turkey", a, jitter=10)

    def add_button(self, gt):
        a, g = gt["area"], self.grid
        c = []
        for t in sorted(a.tiles):
            if t in self.used:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nb = (t[0] + dx, t[1] + dy)
                if g.at(*nb) == 0 and not self.has_mark(a.region.id, t, nb):
                    c.append((t, nb))
        if not c:
            return
        t, nb = self.rng.choice(c)
        self.mark(a.region.id, t, nb, dict(switch=gt["tag"]))
        self.used.add(t)

    def place_pickups(self, monsters, d_start):
        rng, n, areas = self.rng, self.n, self.areas
        health = {}
        for m in monsters:
            health[m["_area"]] = health.get(m["_area"], 0) + check.HEALTH[m["type"]]
        total = sum(health.values())
        near = sorted((a for a in areas if a is not self.start), key=lambda a: d_start.get(a, 99))
        near = near[:max(2, len(areas) // 4)] or [self.start]
        for w, lv in themes.WEAPON_LEVEL.items():
            if lv <= n and w != "pistol":
                self.put_hidden(w, rng.choice(near))
        types = ["clip", "shells"]
        if n >= themes.WEAPON_LEVEL["smg"]:
            types.append("clip")
        if n >= themes.WEAPON_LEVEL["plasmagun"]:
            types.append("plasmapack")
        if n >= themes.WEAPON_LEVEL["glauncher"]:
            types.append("grenades")
        supply = check.supply_damage(self.things)
        need = total * 2.3 + 150
        wa = list(health) or [self.exit]
        ww = [health.get(a, 1) + 20 for a in wa]
        guard = 0
        while supply < need and guard < 4000:
            guard += 1
            kind = rng.choice(types)
            th = self.put(kind, rng.choices(wa, ww)[0], jitter=10)
            if th:
                supply += check.YIELD[kind]
        # health is scarce, as in the converted maps (the boss's arena has its own)
        minions = sum(check.HEALTH[m["type"]] for m in monsters if m["type"] != "demon")
        for _ in range(check.turkeys_for(minions, n)):
            self.put("turkey", rng.choices(wa, ww)[0], jitter=10)
        for _ in range(max(1, min(20, len(areas) // 6))):
            self.put("beer", rng.choice(areas), jitter=10)
        if self.secrets:  # the treasure is in them (place_secret_contents): small change only
            for _ in range(max(2, len(areas) // 8)):
                self.put(rng.choice(("bills", "coins")), rng.choice(areas), jitter=10)
        else:
            for _ in range(max(3, len(areas) // 2)):
                kind = rng.choice(("bills", "coins", "moneybag", "goldbar", "bills", "coins"))
                if kind in ("moneybag", "goldbar"):
                    self.put_hidden(kind, self.remote_area())
                else:
                    self.put(kind, rng.choice(areas), jitter=10)
        if self.pools:
            self.put_boots()
        if n >= 4 and n % 3 == 1:
            self.put_hidden("lifeforce", self.remote_area())

    def put_boots(self):
        """Asbestos boots only beside a hazard: in a pool's own area, a few tiles from it."""
        a, r = self.rng.choice(self.pools)
        pool = set(self.grid.tiles_of(r.id))
        reach_tiles = check.BOOTS_RANGE // 64 - 1
        close = sorted(t for t in self.free_tiles(a) if t not in pool
                       and any(abs(t[0] - u[0]) + abs(t[1] - u[1]) <= reach_tiles for u in pool))
        if close:
            self.put("boots", a, tile=self.rng.choice(close), jitter=6)

    def remote_area(self):
        """A dead end, or failing that any room off the main route."""
        ends = [a for a in self.areas if len(a.edges) == 1 and a is not self.start and a is not self.exit]
        return self.rng.choice(ends or [a for a in self.areas if a is not self.start])

    def put_hidden(self, kind, a):
        """Somewhere not in plain sight: a corner, behind a pillar, up on a terrace or down in a pit."""
        terr = set()
        for r in a.terraces:
            terr |= set(self.grid.tiles_of(r.id))
        score = {}
        for t in self.free_tiles(a):
            around = sum(1 for dx in (-1, 0, 1) for dy in (-1, 0, 1)
                         if (t[0] + dx, t[1] + dy) not in a.tiles)
            score[t] = around + (4 if t in terr else 0)
        if not score:
            return self.put(kind, a)
        best = max(score.values())
        pick = self.rng.choice([t for t, s in score.items() if s >= best - 1])
        return self.put(kind, a, tile=pick, jitter=6)

    def place_decor(self):
        rng, W, g = self.rng, self.W, self.grid
        names = [p[0] for p in W["props"]]
        wts = [p[1] for p in W["props"]]
        for a in self.areas:
            k = len(a.tiles) // 28
            if a is self.start:
                k = max(0, k - 1)
            for _ in range(k):
                self.put(rng.choices(names, wts)[0], a)
            if len(a.tiles) > 40:
                lamp = "lamppulse" if rng.random() < 0.12 else "lamp"
                for _ in range(rng.randint(1, 3)):
                    self.put(lamp, a)
        for a in self.areas:
            tiles = sorted(a.tiles)
            for _ in range(rng.randint(0, 2) + len(a.tiles) // 120):
                t = rng.choice(tiles)
                dx, dy = rng.choice(((1, 0), (-1, 0), (0, 1), (0, -1)))
                nb = (t[0] + dx, t[1] + dy)
                if g.at(*nb) == 0 and not self.has_mark(a.region.id, t, nb):
                    self.mark(a.region.id, t, nb, dict(decals=dict(pic=rng.choice(W["decals"]), z=rng.choice((40, 56, 64)))))

    def place_secret_contents(self):
        rng = self.rng
        for i, s in enumerate(self.secrets):
            R = sorted(s["tiles"])
            rng.shuffle(R)
            if s["kind"] == "breakable":
                a, t = s["area"], s["wall_tile"]
                c = [u for u in self.free_tiles(a) if abs(u[0] - t[0]) + abs(u[1] - t[1]) in (2, 3)]
                if c:
                    self.put("barrel", a, tile=c[0])
            first = rng.choice(["turkey", "shells", "clip"] +
                               (["lifeforce"] if i % 4 == 0 else []) + (["berserker"] if i % 5 == 1 else []))
            picks = [first, rng.choice(("goldbar", "moneybag"))] + rng.choices(
                ["goldbar", "moneybag", "coins", "bills"], k=min(4, 2 + len(R) // 6))
            for kind, tile in zip(picks, R):
                x, y = self.tile_pos(tile)
                self.things.append(dict(type=kind, x=x, y=y, _secret=True))

    # --- output --------------------------------------------------------------------

    def to_json(self):
        things = [{k: v for k, v in t.items() if not k.startswith("_")} for t in self.things]
        return {
            "name": NAMES[self.n - 1],
            "sky": self.W["sky"],
            "defaults": {"floortex": "floor1", "ceiltex": "ceil1", "wall": "concrete1", "light": 160},
            "sectors": self.sectors,
            "things": things,
        }
