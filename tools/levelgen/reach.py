"""Reachability on a finished level JSON (sectors as polygons): which sectors the
player can get to from the start, with keycards, switches and teleporters taken
into account. Used on converted maps, which have no grid behind them.

The model: sectors are nodes; two sectors that share an edge are joined if the
step between their floors is at most 24 and the opening is at least 56 high; doors
need their keycard (or their switch, if remote), lifts and moving floors count as
passable when they would be at one of their two heights, teleporter lines send
whoever crosses them from their own sector to the sector holding the destination.
"""

import math
from collections import defaultdict

STEP = 24
PLAYER_H = 56
MIN_OPENING = 34


def point_in_ring(x, y, ring):
    inside = False
    n = len(ring)
    for i in range(n):
        x1, y1 = ring[i][0], ring[i][1]
        x2, y2 = ring[(i + 1) % n][0], ring[(i + 1) % n][1]
        if (y1 > y) != (y2 > y) and x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
            inside = not inside
    return inside


class Map:
    CELL = 512

    def __init__(self, level):
        self.level = level
        self.hidden_ok = True      # hidden doors count as ways through unless this is cleared
        self.secs = level["sectors"]
        self.bbox = []
        self.cells = defaultdict(list)
        for si, s in enumerate(self.secs):
            xs = [p[0] for p in s["poly"]]
            ys = [p[1] for p in s["poly"]]
            bb = (min(xs), min(ys), max(xs), max(ys))
            self.bbox.append(bb)
            for cx in range(bb[0] // self.CELL, bb[2] // self.CELL + 1):
                for cy in range(bb[1] // self.CELL, bb[3] // self.CELL + 1):
                    self.cells[(cx, cy)].append(si)
        self.build_graph()

    # --- locating things ------------------------------------------------------------

    def sector_at(self, x, y):
        for si in self.cells.get((int(x) // self.CELL, int(y) // self.CELL), []):
            x0, y0, x1, y1 = self.bbox[si]
            if not (x0 <= x <= x1 and y0 <= y <= y1):
                continue
            s = self.secs[si]
            if point_in_ring(x, y, s["poly"]) and not any(point_in_ring(x, y, h) for h in s.get("holes", [])):
                return si
        return None

    # --- the graph -----------------------------------------------------------------------

    def build_graph(self):
        secs = self.secs
        verts = defaultdict(list)    # cell -> vertices
        allv = set()
        for s in secs:
            for ring in [s["poly"]] + s.get("holes", []):
                for p in ring:
                    allv.add((p[0], p[1]))
        for v in allv:
            verts[(v[0] // 256, v[1] // 256)].append(v)

        def split(p, q):
            """The vertices on the segment p-q, in order, ends included."""
            pts = [p, q]
            x0, x1 = sorted((p[0], q[0]))
            y0, y1 = sorted((p[1], q[1]))
            for cx in range(x0 // 256, x1 // 256 + 1):
                for cy in range(y0 // 256, y1 // 256 + 1):
                    for v in verts.get((cx, cy), ()):
                        if v == p or v == q:
                            continue
                        if not (x0 <= v[0] <= x1 and y0 <= v[1] <= y1):
                            continue
                        if (q[0] - p[0]) * (v[1] - p[1]) - (q[1] - p[1]) * (v[0] - p[0]) == 0:
                            pts.append(v)
            d = lambda v: (v[0] - p[0]) ** 2 + (v[1] - p[1]) ** 2
            pts = sorted(set(pts), key=d)
            return pts

        self.split = split
        directed = {}
        self.switch_sectors = defaultdict(set)   # tag -> sectors with such a switch
        self.teleport_edges = []                 # (sector, tag, from, to)
        teleporting = set()                      # edge pieces that send you off instead
        walk_edges = []                          # (tag, sector, from, to)
        blocked = set()                          # edge pieces nobody walks across
        for si, s in enumerate(secs):
            for ring in [s["poly"]] + s.get("holes", []):
                n = len(ring)
                for i in range(n):
                    p, q = (ring[i][0], ring[i][1]), (ring[(i + 1) % n][0], ring[(i + 1) % n][1])
                    at = ring[i][2] if len(ring[i]) > 2 else {}
                    pts = split(p, q)
                    for a, b in zip(pts, pts[1:]):
                        directed[(a, b)] = si
                    for kind in ("switch", "button", "shoot"):
                        if kind in at:
                            self.switch_sectors[at[kind]].add(si)
                    for kind in ("walk", "rewalk"):
                        if kind in at:
                            walk_edges.append((at[kind], si, p, q))
                    if "teleport" in at:
                        self.teleport_edges.append((si, at["teleport"], p, q))
                        teleporting.update(zip(pts, pts[1:]))
                    if at.get("block"):
                        blocked.update(zip(pts, pts[1:]))
        self.directed = directed
        # lines inside a room that set something off, and monsters whose death does
        for fl in self.level.get("lines", []):
            a, b = fl["a"], fl["b"]
            si = self.sector_at((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
            if si is None:
                continue
            for kind in ("walk", "rewalk", "shoot"):
                if kind in fl:
                    self.switch_sectors[fl[kind]].add(si)
            if "teleport" in fl:
                self.teleport_edges.append((si, fl["teleport"], tuple(a), tuple(b)))
        for t in self.level.get("_monsters", []) + self.level["things"]:
            if t.get("tag"):
                si = self.sector_at(t["x"], t["y"])
                if si is not None:
                    self.switch_sectors[t["tag"]].add(si)
        # a walk-over line can be crossed from either side
        for tag, si, p, q in walk_edges:
            self.switch_sectors[tag].add(si)
            across = directed.get((q, p))
            if across is not None:
                self.switch_sectors[tag].add(across)
        self.neigh = defaultdict(set)
        self.width = defaultdict(float)      # (sector, sector) -> length of the opening between them
        for (a, b), si in directed.items():
            sj = directed.get((b, a))
            if sj is not None and sj != si and (a, b) not in blocked and (b, a) not in blocked:
                self.neigh[si].add(sj)
                self.neigh[sj].add(si)
                if (a, b) not in teleporting:
                    self.width[(si, sj)] += math.hypot(b[0] - a[0], b[1] - a[1])
        # teleport destinations
        self.dest_by_tag = defaultdict(set)
        for t in self.level["things"]:
            if t["type"] == "teleportdest":
                si = self.sector_at(t["x"], t["y"])
                if si is not None and secs[si].get("tag"):
                    self.dest_by_tag[secs[si]["tag"]].add(si)
        self.tele_links = defaultdict(set)
        for si, tag, p, q in self.teleport_edges:
            targets = self.dest_by_tag.get(tag, set())
            if targets:
                self.tele_links[si] |= targets

    # --- passability -----------------------------------------------------------------------

    def floors(self, si, tags=None):
        """The heights the sector's floor can be at, (low, high). With `tags` (the switches
        thrown so far) a lift or moving floor only worked by a switch stays at its own
        height until its tag is in it; without, every height counts."""
        s = self.secs[si]
        f = s["floor"]
        if tags is not None and s.get("tag") not in tags:
            if s.get("type") == "floor" or (s.get("type") == "lift" and s.get("remote")):
                return (f, f)
        if s.get("type") == "lift":
            lows = [self.secs[j]["floor"] for j in self.neigh[si]]
            return (min([f] + lows), f)
        if s.get("type") == "floor":
            return (min(f, s.get("to", f)), max(f, s.get("to", f)))
        return (f, f)

    def can_step(self, a, b, tags=None):
        sa, sb = self.secs[a], self.secs[b]
        if self.width.get((a, b), 0) < MIN_OPENING:
            return False                      # a gap the player (32 wide) can't squeeze through
        la, ha = self.floors(a, tags)
        lb, hb = self.floors(b, tags)
        ca, cb = sa["ceil"], sb["ceil"]
        # some pair of heights lets the player across
        for fa in (la, ha):
            for fb in (lb, hb):
                if fb - fa <= STEP and min(ca, cb) - max(fa, fb) >= PLAYER_H:   # stepping down is always allowed
                    return True
        return False

    def passable(self, a, b, keys, tags):
        """Can the player go from sector a to the next one, b, with these keys and switches?"""
        sb = self.secs[b]
        if sb.get("type") == "door":
            if sb.get("remote"):
                if sb.get("tag") not in tags:     # only its switch works it: its lock is moot
                    return False
            elif sb.get("lock") and sb["lock"] not in keys:
                return False
            if sb.get("breakable"):
                return False
            if sb.get("hidden") and not self.hidden_ok:
                return False
        if b in self.tele_links.get(a, ()):
            return True
        return self.can_step(a, b, tags)

    def reach(self, start, keys=(), tags=()):
        """Sectors reachable from `start` with these keycards and switches thrown."""
        keys, tags = set(keys), set(tags)
        seen = {start}
        stack = [start]
        while stack:
            a = stack.pop()
            for b in list(self.neigh[a]) + list(self.tele_links.get(a, ())):
                if b not in seen and self.passable(a, b, keys, tags):
                    seen.add(b)
                    stack.append(b)
        return seen

    def play(self, start, keys=()):
        """Reachable sectors and the switches thrown, with these cards held."""
        tags = set()
        while True:
            seen = self.reach(start, keys, tags)
            more = {t for t, ss in self.switch_sectors.items() if any(si in seen for si in ss)}
            if more <= tags:
                return seen, tags
            tags |= more

    def trapped(self, start, keys=(), tags=()):
        """Sectors the player can walk into but never back out of to the start's area."""
        keys, tags = set(keys), set(tags)
        fwd = self.reach(start, keys, tags)
        back = defaultdict(list)
        for a in fwd:
            for b in list(self.neigh[a]) + list(self.tele_links.get(a, ())):
                if b in fwd and self.passable(a, b, keys, tags):
                    back[b].append(a)
        ok = {start}
        stack = [start]
        while stack:
            b = stack.pop()
            for a in back[b]:
                if a not in ok:
                    ok.add(a)
                    stack.append(a)
        return fwd - ok, ok

    def solve(self, start, key_sectors):
        """Plays the level out: grabs every key in reach, throws every switch in reach,
        until nothing new. key_sectors: {colour: [sectors holding one]}. Returns
        (reachable sectors, keys, tags)."""
        keys, tags = set(), set()
        while True:
            seen = self.reach(start, keys, tags)
            nk = {c for c, ss in key_sectors.items() if any(s in seen for s in ss)}
            nt = {t for t, ss in self.switch_sectors.items() if any(s in seen for s in ss)}
            if nk == keys and nt == tags:
                return seen, keys, tags
            keys, tags = nk, nt
