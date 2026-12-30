"""Reachability on a finished level JSON (sectors as polygons): which sectors the
player can get to from the start, with keycards, switches and teleporters taken
into account. Used on converted maps, which have no grid behind them.

The model: sectors are nodes; two sectors that share an edge are joined if the
step between their floors is at most 24 and the opening is at least 56 high; doors
need their keycard (or their switch, if remote), lifts and moving floors count as
passable when they would be at any height something can send them to, teleporter
lines send whoever crosses them from their own sector to the sector holding the
destination.

A "trigger" is (tag, action, lock): what a switch or line does, as in mapbuild.py
(action None: by the sector's own type). The ones "thrown" so far are a set of those.
"""

import math
from collections import defaultdict
from itertools import combinations

STEP = 24
PLAYER_H = 56
USE_RANGE = 60       # a switch is used from this far at most (the engine's USERANGE is 64)
SHOT_RANGE = 512     # how far back a switch that is shot is looked for
MIN_OPENING = 32     # the player is 32 wide, and the engine lets a box through a gap of exactly that
# what shuts something for good (until another trigger of its tag opens it again)
CLOSING = ("door_close", "ceiling_floor")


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
        self.switch_sectors = defaultdict(set)   # trigger -> sectors it can be set off from
        self.teleport_edges = []                 # (sector, tag, from, to)
        self.monster_teleports = []              # (sector, tag)
        teleporting = set()                      # edge pieces that send you off instead
        walk_edges = []                          # (trigger, sector, from, to)
        use_edges = []                           # (trigger, sector, from, to, how far away)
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
                            trig = (at[kind], at.get("action"), at.get("lock"))
                            self.switch_sectors[trig].add(si)
                            use_edges.append((trig, si, p, q, SHOT_RANGE if kind == "shoot" else USE_RANGE))
                    for kind in ("walk", "rewalk"):
                        if kind in at:
                            walk_edges.append(((at[kind], at.get("action"), None), si, p, q))
                    for kind in ("monsterteleport", "monsterteleport_once"):
                        if kind in at:
                            self.monster_teleports.append((si, at[kind]))
                    if "teleport" in at:
                        self.teleport_edges.append((si, at["teleport"], p, q))
                        teleporting.update(zip(pts, pts[1:]))
                    if at.get("block"):
                        blocked.update(zip(pts, pts[1:]))
        self.directed = directed
        self.walk_edges = walk_edges
        # where each trigger is, for reports
        self.trigger_at = defaultdict(list)
        for kind in ("switch", "button", "shoot", "walk", "rewalk"):
            for si, s in enumerate(secs):
                for ring in [s["poly"]] + s.get("holes", []):
                    for i, pt in enumerate(ring):
                        if len(pt) > 2 and kind in pt[2]:
                            q = ring[(i + 1) % len(ring)]
                            self.trigger_at[(pt[2][kind], pt[2].get("action"), pt[2].get("lock") if kind != "walk" else None)].append(
                                ((pt[0] + q[0]) // 2, (pt[1] + q[1]) // 2))
        # lines inside a room that set something off, and monsters whose death does
        for fl in self.level.get("lines", []):
            a, b = fl["a"], fl["b"]
            si = self.sector_at((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
            if si is None:
                continue
            for kind in ("walk", "rewalk", "shoot"):
                if kind in fl:
                    self.switch_sectors[(fl[kind], fl.get("action"), None)].add(si)
            for kind in ("monsterteleport", "monsterteleport_once"):
                if kind in fl:
                    self.monster_teleports.append((si, fl[kind]))
            if "teleport" in fl:
                self.teleport_edges.append((si, fl["teleport"], tuple(a), tuple(b)))
        for t in self.level.get("_monsters", []) + self.level["things"]:
            if t.get("tag"):
                si = self.sector_at(t["x"], t["y"])
                if si is not None:
                    self.switch_sectors[(t["tag"], None, None)].add(si)
        # a switch is used from a little way off: from the floor in front of its niche
        for trig, si, p, q, far in use_edges:
            self.switch_sectors[trig] |= self.in_front(si, p, q, far)
        # a walk-over line can be crossed from either side
        for trig, si, p, q in walk_edges:
            self.switch_sectors[trig].add(si)
            across = directed.get((q, p))
            if across is not None:
                self.switch_sectors[trig].add(across)
        self.by_tag = defaultdict(list)          # tag -> its triggers
        for trig in self.switch_sectors:
            self.by_tag[trig[0]].append(trig)
        self.neigh = defaultdict(set)
        for (a, b), si in directed.items():
            sj = directed.get((b, a))
            if sj is not None and sj != si and (a, b) not in blocked and (b, a) not in blocked:
                self.neigh[si].add(sj)
                self.neigh[sj].add(si)
        self.width = self.openings(blocked, teleporting)
        # teleport destinations
        self.dest_by_tag = defaultdict(set)
        for t in self.level["things"]:
            if t["type"] == "teleportdest":
                si = self.sector_at(t["x"], t["y"])
                if si is not None and secs[si].get("tag"):
                    self.dest_by_tag[secs[si]["tag"]].add(si)
        self.tele_links = defaultdict(set)
        self.tele_over = defaultdict(set)        # (from, to) -> the sectors past its lines
        for si, tag, p, q in self.teleport_edges:
            targets = self.dest_by_tag.get(tag, set())
            if targets:
                self.tele_links[si] |= targets
                # what has to be stepped onto to cross the line (None: a line inside the room)
                pts = split(p, q)
                over = {directed.get((b, a)) for a, b in zip(pts, pts[1:])}
                for t in targets:
                    self.tele_over[(si, t)] |= over

    def openings(self, blocked, teleporting):
        """{(a, b): the widest way from sector a into b}: the longest unbroken stretch of a's
        outline that leads to b, counting alongside it any floor no higher than b's (a gap
        or a drop is walked over) that never moves. Two slits with a wall or a gate between
        them don't add up."""
        width = defaultdict(float)
        secs = self.secs
        for si, s in enumerate(secs):
            for ring in [s["poly"]] + s.get("holes", []):
                pieces = []                  # (sector across or None, length), round the ring
                for i in range(len(ring)):
                    p, q = ring[i], ring[(i + 1) % len(ring)]
                    pts = self.split((p[0], p[1]), (q[0], q[1]))
                    for a, b in zip(pts, pts[1:]):
                        j = self.directed.get((b, a))
                        if j == si or (a, b) in blocked or (b, a) in blocked or (a, b) in teleporting:
                            j = None
                        pieces.append((j, math.hypot(b[0] - a[0], b[1] - a[1])))
                for target in {j for j, _ in pieces if j is not None}:
                    floor = secs[target]["floor"]
                    def alongside(j):
                        if j is None:
                            return False
                        if j == target:
                            return True
                        o = secs[j]
                        return (not self.moves(j) and o["floor"] - floor <= STEP
                                and o["ceil"] - max(o["floor"], floor) >= PLAYER_H)
                    n = len(pieces)
                    # start counting after a break, so a stretch across the ring's end stays whole
                    first = next((k + 1 for k in range(n) if not alongside(pieces[k][0])), 0)
                    run, reaches = 0.0, False
                    for k in range(first, first + n):
                        j, length = pieces[k % n]
                        if alongside(j):
                            run += length
                            reaches = reaches or j == target
                        else:
                            run, reaches = 0.0, False
                        if reaches:
                            width[(si, target)] = max(width[(si, target)], run)
        # what is wide enough one way is wide enough back
        for (a, b), w in list(width.items()):
            width[(a, b)] = width[(b, a)] = max(w, width.get((b, a), 0))
        return width

    def in_front(self, si, p, q, far):
        """The sectors up to `far` units out from the edge p-q of sector si, as long as
        there is an opening all the way."""
        dx, dy = q[0] - p[0], q[1] - p[1]
        length = math.hypot(dx, dy)
        if not length:
            return set()
        nx, ny = -dy / length, dx / length
        if self.sector_at((p[0] + q[0]) / 2 + 2 * nx, (p[1] + q[1]) / 2 + 2 * ny) != si:
            nx, ny = -nx, -ny
        out = set()
        for along in (0.25, 0.5, 0.75):
            x, y = p[0] + along * dx, p[1] + along * dy
            last = si
            for d in range(2, far + 1, 6):
                j = self.sector_at(x + d * nx, y + d * ny)
                if j is None:
                    break
                a, b = self.secs[last], self.secs[j]
                if j != last and min(a["ceil"], b["ceil"]) <= max(a["floor"], b["floor"]):
                    break
                out.add(j)
                last = j
        return out

    def takers(self, x, y):
        """The sectors a card at x, y can be taken from: its own, and any beside it no
        more than a step above or below (the engine wants the player level with it)."""
        si = self.sector_at(x, y)
        if si is None:
            return []
        out = [si]
        top = self.secs[si]["floor"]
        for dx, dy in ((30, 0), (-30, 0), (0, 30), (0, -30), (22, 22), (-22, 22), (22, -22), (-22, -22)):
            j = self.sector_at(x + dx, y + dy)
            if j is not None and j not in out and j in self.neigh[si] and abs(top - self.secs[j]["floor"]) <= STEP:
                out.append(j)
        return out

    # --- passability -----------------------------------------------------------------------

    def actions(self, si, thrown=None):
        """What has been set off on sector si (all there is, if thrown is None): action
        names without "_fast", None for "by the sector's type"."""
        tag = self.secs[si].get("tag")
        if not tag:
            return []
        return [t[1][:-5] if t[1] and t[1].endswith("_fast") else t[1]
                for t in self.by_tag.get(tag, ()) if thrown is None or t in thrown]

    def moves(self, si):
        """Is this a sector whose floor or ceiling something can move?"""
        return bool(self.secs[si].get("type")) or any(
            not (a or "").startswith("light") for a in self.actions(si))

    def heights(self, si, thrown=None):
        """The heights the sector's floor can be at."""
        s = self.secs[si]
        f = s["floor"]
        out = {f}
        acts = self.actions(si, thrown)
        if s.get("type") not in ("lift", "floor") and not acts:
            return out
        around = [self.secs[j]["floor"] for j in self.neigh[si]]
        if s.get("type") == "lift" and (not s.get("remote") or None in acts):
            out.add(min(around + [f]))
        if s.get("type") == "floor" and None in acts:
            out.add(s.get("to", f))
        for a in acts:
            if a in ("lift", "floor_lowest"):
                out.add(min(around + [f]))
            elif a == "floor_highest" and around:
                out.add(max(around))
            elif a == "floor_turbo" and around:
                out.add(max(around) + 8)
            elif a == "floor_next":
                higher = [h for h in around if h > f]
                if higher:
                    out.add(min(higher))
            elif a in ("floor_ceiling", "floor_crush"):
                ceils = [self.secs[j]["ceil"] for j in self.neigh[si] if self.secs[j]["ceil"] > f]
                top = min(ceils + [s["ceil"]]) - (8 if a == "floor_crush" else 0)
                if top > f:
                    out.add(top)
            elif a in ("floor_up24", "floor_up32", "floor_up512"):
                out.add(min(s["ceil"], f + int(a[8:])))
            elif a == "floor_to" and "to" in s:
                out.add(s["to"])
            elif a == "platform_start" and around:
                out |= {min(around + [f]), min(max(around + [f]), s["ceil"])}
        return out

    def ceilings(self, si, thrown=None):
        """The heights its ceiling can be at (a door counts as open: see passable)."""
        s = self.secs[si]
        out = {s["ceil"]}
        if s.get("type") == "door":
            return out
        for a in self.actions(si, thrown):
            if a == "ceiling_highest":
                out.add(max([self.secs[j]["ceil"] for j in self.neigh[si]] + [s["ceil"]]))
            elif a in ("door", "door_open"):
                ceils = [self.secs[j]["ceil"] for j in self.neigh[si] if self.secs[j]["ceil"] > s["floor"]]
                if ceils:
                    out.add(min(ceils))
        return out

    def floors(self, si, thrown=None):
        """(lowest, highest) the floor can be."""
        h = self.heights(si, thrown)
        return (min(h), max(h))

    def can_step(self, a, b, thrown=None):
        if self.width.get((a, b), 0) < MIN_OPENING:
            return False                      # a gap the player (32 wide) can't squeeze through
        cas, cbs = self.ceilings(a, thrown), self.ceilings(b, thrown)
        # A floor that moves passes every height on the way, and can be stepped on or off
        # at any of them: is there a moment when the player gets across? (Stepping down
        # is always allowed.)
        fas, fbs = self.heights(a, thrown), self.heights(b, thrown)
        low_a, low_b = min(fas), min(fbs)
        return low_b - max(fas) <= STEP and min(max(cas), max(cbs)) - max(low_a, low_b) >= PLAYER_H

    def opened(self, si, thrown):
        """Has something been set off that opens the door sector si?"""
        return any(a in (None, "door", "door_open", "ceiling_highest") for a in self.actions(si, thrown))

    def passable(self, a, b, keys, thrown):
        """Can the player go from sector a to the next one, b, with these keys and triggers?"""
        sb = self.secs[b]
        if sb.get("type") == "door" and not self.opened(b, thrown):
            if sb.get("remote") or sb.get("breakable"):
                return False
            if sb.get("lock") and sb["lock"] not in keys:
                return False
        if sb.get("type") == "door" and sb.get("hidden") and not self.hidden_ok:
            return False
        if b in self.tele_links.get(a, ()) and any(
                o is None or min(self.heights(o, thrown)) - max(self.heights(a, thrown)) <= STEP
                for o in self.tele_over[(a, b)]):
            return True                       # (a pad on a ledge too high to step on sends nobody)
        return self.can_step(a, b, thrown)

    def reach(self, start, keys=(), thrown=()):
        """Sectors reachable from `start` with these keycards and triggers set off."""
        keys, thrown = set(keys), set(thrown)
        seen = {start}
        stack = [start]
        while stack:
            a = stack.pop()
            for b in list(self.neigh[a]) + list(self.tele_links.get(a, ())):
                if b not in seen and self.passable(a, b, keys, thrown):
                    seen.add(b)
                    stack.append(b)
        return seen

    def pulled(self, seen, keys):
        """The triggers that can be set off from the sectors seen, with these cards."""
        return {t for t, ss in self.switch_sectors.items()
                if (t[2] is None or t[2] in keys) and any(si in seen for si in ss)}

    def locks(self):
        """The colours something in the level needs."""
        return ({s["lock"] for s in self.secs if s.get("lock")}
                | {t[2] for t in self.switch_sectors if t[2]})

    def play(self, start, keys=(), thrown=()):
        """Reachable sectors and the triggers set off, with these cards held (and these
        triggers already set off)."""
        thrown = set(thrown)
        while True:
            seen = self.reach(start, keys, thrown)
            more = self.pulled(seen, set(keys))
            if more <= thrown:
                return seen, thrown
            thrown |= more

    def trapped(self, start, keys=(), thrown=()):
        """Sectors the player can walk into but never back out of to the start's area."""
        keys, thrown = set(keys), set(thrown)
        fwd = self.reach(start, keys, thrown)
        back = defaultdict(list)
        for a in fwd:
            for b in list(self.neigh[a]) + list(self.tele_links.get(a, ())):
                if b in fwd and self.passable(a, b, keys, thrown):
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

    def holds(self, si):
        """Can the player be down in sector si: is there room for their box (32x32) with
        no part of it resting on higher ground? A slot narrower than that is walked over."""
        secs = self.secs
        floor = secs[si]["floor"]
        walls = []
        for (a, b), s in self.directed.items():
            other = self.directed.get((b, a))
            if other is None or secs[other]["floor"] > floor + STEP:
                walls.append((a, b))

        def touches(a, b, x, y, r=15.9):
            t0, t1 = 0.0, 1.0
            for p, d, c in ((a[0], b[0] - a[0], x), (a[1], b[1] - a[1], y)):
                if d == 0:
                    if not c - r <= p <= c + r:
                        return False
                    continue
                u, v = (c - r - p) / d, (c + r - p) / d
                t0, t1 = max(t0, min(u, v)), min(t1, max(u, v))
                if t0 > t1:
                    return False
            return True

        xs = [p[0] for p in secs[si]["poly"]]
        ys = [p[1] for p in secs[si]["poly"]]
        return any(self.sector_at(x, y) == si and not any(touches(a, b, x, y) for a, b in walls)
                   for x in range(int(min(xs)), int(max(xs)) + 1, 2)
                   for y in range(int(min(ys)), int(max(ys)) + 1, 2))

    def strandings(self, start, keys, exits):
        """Places the player can get into before setting off something, with no way on to
        the exit from there: a one-way way in (a teleporter, a drop) to where the only
        switch for the way out is outside.

        For each tag in turn, its triggers are taken as not set off yet and all the others
        as set off. A walk-over line not set off yet has not been crossed either, so the
        way there doesn't go over one. Returns {tag: [sectors]}."""
        keys, exits = set(keys), set(exits)
        out = {}
        for tag in sorted({t[0] for t in self.switch_sectors}):
            lines = set()
            for trig, _, p, q in self.walk_edges:
                if trig[0] == tag:
                    for a, b in zip(self.split(p, q), self.split(p, q)[1:]):
                        s, t = self.directed.get((a, b)), self.directed.get((b, a))
                        if s is not None and t is not None:
                            lines.add((s, t))
            cut = [(a, b) for s, t in lines for a, b in ((s, t), (t, s)) if b in self.neigh[a]]
            for a, b in cut:
                self.neigh[a].discard(b)
            thrown = set()
            while True:
                seen = self.reach(start, keys, thrown)
                more = {t for t in self.pulled(seen, keys) if t[0] != tag}
                if more <= thrown:
                    break
                thrown |= more
            for a, b in cut:
                self.neigh[a].add(b)
            good, bad = set(), []
            for r in sorted(seen):
                if r in good:
                    continue
                seen2, thrown2 = self.play(r, keys, thrown)
                if not exits & seen2:
                    bad.append(r)
                    continue
                # whoever can walk to r can finish too
                good.add(r)
                stack = [r]
                while stack:
                    b = stack.pop()
                    for a in seen:
                        if (a not in good and (b in self.neigh[a] or b in self.tele_links.get(a, ()))
                                and self.passable(a, b, keys, thrown)):
                            good.add(a)
                            stack.append(a)
            # (a set of sectors none of which the player fits in is no place to be stuck)
            if any(self.holds(r) for r in bad):
                out[tag] = bad
        return out

    def lock_ins(self, start, keys, exits):
        """Ways to be shut in: a trigger that closes something for good (a door whose only
        switches are out of reach from the other side) which the player can set off, and
        after which the exit can't be reached from where they stand.

        The triggers set off before count as still set off, except the ones of the closed
        thing's own tag: they have to be set off again from where the player is. Taking
        everything else as done is generous, so what is reported is a real trap.
        Returns [(trigger, sector the player is in, x, y)]."""
        keys = set(keys)
        seen, thrown = self.play(start, keys)
        out = []
        for trig, ss in self.switch_sectors.items():
            base = (trig[1] or "")
            base = base[:-5] if base.endswith("_fast") else base
            if base not in CLOSING or (trig[2] and trig[2] not in keys):
                continue
            tag = trig[0]
            if not any(s.get("tag") == tag for s in self.secs):
                continue
            after = {t for t in thrown if t[0] != tag}
            for r in sorted(ss & seen):
                seen2, _ = self.play(r, keys, after)
                if not any(e in seen2 for e in exits):
                    where = self.trigger_at.get(trig) or [(0, 0)]
                    out.append((trig, r, where[0][0], where[0][1]))
        return out

    def card_traps(self, start, key_sectors, exits):
        """Places the player can get into before having every card, with no way on from there
        to the exit or to a card still missing: a teleporter to behind a locked door.
        Returns {cards held: [sectors]}."""
        out = {}
        exits = set(exits)
        for n in range(len(key_sectors)):
            for held in combinations(sorted(key_sectors), n):
                seen, keys, thrown = self.solve(start, {c: key_sectors[c] for c in held})
                if keys != set(held):
                    continue                  # (these can't be had without another first)
                goals = exits.union(*(ss for c, ss in key_sectors.items() if c not in keys))
                good = set()
                for r in sorted(seen):
                    if r not in good and goals & self.play(r, keys, thrown)[0]:
                        # whoever can get to r can go on too
                        good.add(r)
                        stack = [r]
                        while stack:
                            b = stack.pop()
                            for a in seen:
                                if (a not in good and (b in self.neigh[a] or b in self.tele_links.get(a, ()))
                                        and self.passable(a, b, keys, thrown)):
                                    good.add(a)
                                    stack.append(a)
                bad = [r for r in sorted(seen - good) if self.holds(r)]
                if bad:
                    out[held] = bad
        return out

    def solve(self, start, key_sectors):
        """Plays the level out: grabs every key in reach, sets off everything in reach,
        until nothing new. key_sectors: {colour: [sectors holding one]}. Returns
        (reachable sectors, keys, triggers)."""
        keys, thrown = set(), set()
        while True:
            seen = self.reach(start, keys, thrown)
            nk = keys | {c for c, ss in key_sectors.items() if any(s in seen for s in ss)}
            nt = thrown | self.pulled(seen, nk)
            if nk == keys and nt == thrown:
                return seen, keys, thrown
            keys, thrown = nk, nt
