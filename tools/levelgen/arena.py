"""Deathmatch arenas: small maps for fighting, with no monsters, no exit and no keys.

    python tools/levelgen/arena.py [-o folder] [numbers ...]      # writes dm01.json .. dm06.json

Each arena is a few rectangles (a hall, a ring, a cross ...) with steps between them, pillars and crates as holes,
weapons, ammunition, health and armour spread over it, and 24 `dmstart`s (where players start again), picked as
far from each other as the floor allows. Everything is deterministic: the same numbers give the same maps.
A check follows each one: every start and pickup can be walked to from every other, and nothing is stuck in a wall.
"""
import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import themes  # noqa: E402

STEP = 24        # the most a player climbs (src: MAXSTEP)
HEIGHT = 64      # clearance a player needs
NUM_STARTS = 24


class Arena:
    def __init__(self, name, wing, sky=None):
        self.name = name
        self.wing = themes.WINGS[wing]
        self.sky = sky or self.wing["sky"]
        self.rects = []      # dict(x0 y0 x1 y1 floor ceil floortex ceiltex light wall)
        self.holes = []      # (x0, y0, x1, y1, texture, rect index)
        self.features = []   # (x, y) where the best things go, best first
        self.extra = []      # things placed by hand
        self.rng = random.Random(name)

    # --- building ---------------------------------------------------------------------------------------
    def room(self, x0, y0, x1, y1, floor=0, ceil=256, light=None, floortex=None, ceiltex=None, wall=None):
        w = self.wing
        r = dict(x0=min(x0, x1), y0=min(y0, y1), x1=max(x0, x1), y1=max(y0, y1), floor=floor, ceil=ceil,
                 floortex=floortex or w["floors"][0], ceiltex=ceiltex or w["ceils"][0],
                 light=light if light is not None else (w["light"][0] + w["light"][1]) // 2,
                 wall=wall or w["walls"][0])
        self.rects.append(r)
        return len(self.rects) - 1

    def stairs(self, x0, y0, x1, y1, direction, floor_from, floor_to, ceil=256, **kw):
        """Steps filling the box, rising from floor_from to floor_to along `direction` ('+x', '-x', '+y', '-y')."""
        n = max(1, abs(floor_to - floor_from) // 16)
        horiz = direction[1] == "x"
        span = (x1 - x0) if horiz else (y1 - y0)
        sign = 1 if direction[0] == "+" else -1
        for i in range(n):
            a = span * i // n
            b = span * (i + 1) // n
            f = floor_from + (floor_to - floor_from) * (i + 1) // n
            if horiz:
                if sign > 0:
                    self.room(x0 + a, y0, x0 + b, y1, floor=f, ceil=ceil, **kw)
                else:
                    self.room(x1 - b, y0, x1 - a, y1, floor=f, ceil=ceil, **kw)
            else:
                if sign > 0:
                    self.room(x0, y0 + a, x1, y0 + b, floor=f, ceil=ceil, **kw)
                else:
                    self.room(x0, y1 - b, x1, y1 - a, floor=f, ceil=ceil, **kw)

    def pillar(self, cx, cy, w, d=None, tex=None):
        d = d or w
        self.holes.append((cx - w // 2, cy - d // 2, cx + w // 2, cy + d // 2, tex or self.wing["accent"][0]))

    # --- what is where ---------------------------------------------------------------------------------------
    def rect_at(self, x, y):
        for i, r in enumerate(self.rects):
            if r["x0"] <= x < r["x1"] and r["y0"] <= y < r["y1"]:
                return i
        return None

    def solid_at(self, x, y, margin=0):
        for (x0, y0, x1, y1, _t) in self.holes:
            if x0 - margin < x < x1 + margin and y0 - margin < y < y1 + margin:
                return True
        return False

    def walkable(self, x, y, clearance=24):
        """Floor a player can stand on with `clearance` all round: inside the rooms, not near a wall or a pillar."""
        i = self.rect_at(x, y)
        if i is None or self.solid_at(x, y, clearance):
            return False
        f = self.rects[i]["floor"]
        for k in range(8):
            a = math.pi * k / 4
            px, py = x + clearance * math.cos(a), y + clearance * math.sin(a)
            j = self.rect_at(px, py)
            if j is None or self.solid_at(px, py):
                return False
            if abs(self.rects[j]["floor"] - f) > STEP or self.rects[j]["ceil"] - max(self.rects[j]["floor"], f) < HEIGHT:
                return False
        return self.rects[i]["ceil"] - f >= HEIGHT

    def spots(self, step=32):
        xs = [r["x0"] for r in self.rects] + [r["x1"] for r in self.rects]
        ys = [r["y0"] for r in self.rects] + [r["y1"] for r in self.rects]
        out = []
        for x in range(min(xs) + step // 2, max(xs), step):
            for y in range(min(ys) + step // 2, max(ys), step):
                if self.walkable(x, y):
                    out.append((x, y))
        return out

    def farthest(self, candidates, n, apart=0, avoid=()):
        """n points far from each other (and from `avoid`), the first the one nearest the middle."""
        if not candidates:
            return []
        chosen = []
        cx = sum(x for x, _ in candidates) / len(candidates)
        cy = sum(y for _, y in candidates) / len(candidates)
        pts = list(avoid)
        first = min(candidates, key=lambda p: ((p[0] - cx) ** 2 + (p[1] - cy) ** 2, p))
        if not pts:
            chosen.append(first)
            pts.append(first)
        while len(chosen) < n:
            best, best_d = None, -1
            for p in candidates:
                d = min((p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2 for q in pts) if pts else 1
                if d > best_d or (d == best_d and p < best):
                    best, best_d = p, d
            if best is None or best_d < apart * apart:
                break
            chosen.append(best)
            pts.append(best)
        return chosen

    # --- walking ------------------------------------------------------------------------------------------------
    def reachable(self, start):
        """The rooms a player can get to from `start` on foot: steps up to 24, drops any height (it is only a fall),
        and the way through at least 64 high and 48 wide."""
        seen = {start}
        todo = [start]
        while todo:
            a = todo.pop()
            A = self.rects[a]
            for b, B in enumerate(self.rects):
                if b in seen:
                    continue
                if self.joined(A, B) and B["floor"] - A["floor"] <= STEP:
                    seen.add(b)
                    todo.append(b)
        return seen

    def joined(self, A, B):
        """The two share an edge at least 48 long, with room to go through."""
        def overlap(a0, a1, b0, b1):
            return min(a1, b1) - max(a0, b0)
        if A["x1"] == B["x0"] or B["x1"] == A["x0"]:
            if overlap(A["y0"], A["y1"], B["y0"], B["y1"]) < 48:
                return False
        elif A["y1"] == B["y0"] or B["y1"] == A["y0"]:
            if overlap(A["x0"], A["x1"], B["x0"], B["x1"]) < 48:
                return False
        else:
            return False
        return min(A["ceil"], B["ceil"]) - max(A["floor"], B["floor"]) >= HEIGHT

    # --- the map -------------------------------------------------------------------------------------------------
    def build(self):
        w = self.wing
        sectors = []
        hole_in = {}
        for (x0, y0, x1, y1, tex) in self.holes:
            i = self.rect_at((x0 + x1) // 2, (y0 + y1) // 2)
            hole_in.setdefault(i, []).append(dict(poly=[[x0, y0], [x0, y1], [x1, y1], [x1, y0]], wall=tex))
        for i, r in enumerate(self.rects):
            s = dict(floor=r["floor"], ceil=r["ceil"], floortex=r["floortex"], ceiltex=r["ceiltex"], light=r["light"],
                     wall=r["wall"], poly=[[r["x0"], r["y0"]], [r["x1"], r["y0"]], [r["x1"], r["y1"]], [r["x0"], r["y1"]]])
            if i in hole_in:
                s["holes"] = hole_in[i]
            sectors.append(s)
        spots = self.spots()
        start_room = self.rect_at(*spots[0])
        reach = self.reachable(start_room)
        spots = [p for p in spots if self.rect_at(*p) in reach]
        starts = self.farthest(spots, NUM_STARTS, apart=96)
        things = []
        cx = sum(p[0] for p in starts) / len(starts)
        cy = sum(p[1] for p in starts) / len(starts)
        for (x, y) in starts:
            ang = int(math.degrees(math.atan2(cy - y, cx - x))) % 360
            things.append(dict(type="dmstart", x=x, y=y, angle=ang))
        things.append(dict(type="player", x=starts[0][0], y=starts[0][1], angle=things[0]["angle"]))
        # the best things on the features (reachable ones), the rest spread over the floor
        feats = [p for p in self.features if self.rect_at(*p) in reach and self.walkable(*p, clearance=16)]
        self.problems = []
        if len(feats) < len(self.features):
            self.problems.append("%d features are not reachable or not clear" % (len(self.features) - len(feats)))
        best = ["plasmagun", "glauncher", "megaarmor", "lifeforce", "smg", "shotgun", "armor", "berserker", "armor",
                "boots"]
        used = []
        for kind, (x, y) in zip(best, feats):
            things.append(dict(type=kind, x=x, y=y))
            used.append((x, y))
        rest = [p for p in spots if all((p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2 >= 96 * 96 for q in used)]
        kinds = (["clip"] * 5 + ["shells"] * 5 + ["grenades"] * 3 + ["plasmapack"] * 3 + ["turkey"] * 8 + ["beer"] * 2)
        if len(feats) < len(best):
            kinds = best[len(feats):] + kinds
        for kind, (x, y) in zip(kinds, self.farthest(rest, len(kinds), apart=128, avoid=used)):
            things.append(dict(type=kind, x=x, y=y))
        things += self.extra
        for t in things:
            if t["type"] != "dmstart" and t["type"] != "player":
                if not self.walkable(t["x"], t["y"], clearance=8):
                    self.problems.append("%s at %d,%d is not on clear floor" % (t["type"], t["x"], t["y"]))
        return dict(name=self.name, sky=self.sky,
                    defaults=dict(floortex=w["floors"][0], ceiltex=w["ceils"][0], wall=w["walls"][0], light=160),
                    sectors=sectors, things=things)


# --- the six arenas -----------------------------------------------------------------------------------------------

def pit():
    """A square hall with a raised middle you climb by steps from every side, and a pillar in each corner."""
    a = Arena("The Pit", 1)
    wl = a.wing
    c, b = 192, 96     # half the platform, the width of its steps
    e = c + b
    a.room(-512, -512, 512, -e, ceil=288, light=150, floortex=wl["floors"][1])
    a.room(-512, e, 512, 512, ceil=288, light=150, floortex=wl["floors"][1])
    a.room(-512, -e, -e, e, ceil=288, light=150, floortex=wl["floors"][1])
    a.room(e, -e, 512, e, ceil=288, light=150, floortex=wl["floors"][1])
    kw = dict(ceil=288, light=170, floortex=wl["floors"][2])
    a.stairs(-c, -e, c, -c, "+y", 0, 48, **kw)
    a.stairs(-c, c, c, e, "-y", 0, 48, **kw)
    a.stairs(-e, -c, -c, c, "+x", 0, 48, **kw)
    a.stairs(c, -c, e, c, "-x", 0, 48, **kw)
    for sx in (-1, 1):
        for sy in (-1, 1):
            a.room(min(sx * c, sx * e), min(sy * c, sy * e), max(sx * c, sx * e), max(sy * c, sy * e), ceil=288,
                   light=150, floortex=wl["floors"][1])
            a.pillar(sx * 384, sy * 384, 64)
    a.room(-c, -c, c, c, floor=48, ceil=336, light=205, floortex=wl["floors"][2])
    a.features = [(0, 0), (0, 96), (0, -96), (96, 0), (-96, 0), (460, 460), (-460, -460), (460, -460), (-460, 460)]
    return a


def cross():
    """A plaza and four arms ending in alcoves, the arms low and dark, the plaza high and bright."""
    a = Arena("The Crossing", 5)
    wl = a.wing
    a.room(-256, -256, 256, 256, ceil=320, light=190, floortex=wl["floors"][1])
    for (dx, dy) in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        lo, hi = (256, 768) if dx + dy > 0 else (-768, -256)
        end = (768, 960) if dx + dy > 0 else (-960, -768)
        direction = ("+" if dx + dy > 0 else "-") + ("x" if dx else "y")
        if dx:
            a.room(lo, -128, hi, 128, ceil=176, light=110)
            a.stairs(end[0], -160, end[1], 160, direction, 0, 32, ceil=208, light=130, floortex=wl["floors"][2])
            a.pillar((lo + hi) // 2, 0, 48)
        else:
            a.room(-128, lo, 128, hi, ceil=176, light=110)
            a.stairs(-160, end[0], 160, end[1], direction, 0, 32, ceil=208, light=130, floortex=wl["floors"][2])
            a.pillar(0, (lo + hi) // 2, 48)
    a.pillar(0, 0, 96, tex=wl["accent"][1])
    a.features = [(0, 160), (0, -160), (900, 0), (-900, 0), (0, 900), (0, -900), (160, 0), (-160, 0)]
    return a


def ring():
    """A ring corridor round a sunken chamber, with a gate in the middle of each side."""
    a = Arena("The Ring", 3)
    wl = a.wing
    L, M, C = 640, 320, 192   # outer edge, inner edge of the ring, half the chamber
    a.room(-L, -L, L, -M, ceil=224, light=190)
    a.room(-L, M, L, L, ceil=224, light=190)
    a.room(-L, -M, -M, M, ceil=224, light=190)
    a.room(M, -M, L, M, ceil=224, light=190)
    kw = dict(floor=-16, ceil=224, light=170, floortex=wl["floors"][1])
    a.room(-64, -M, 64, -C, **kw)      # a gate on each side: one step down from the ring, one more into the chamber
    a.room(-64, C, 64, M, **kw)
    a.room(-M, -64, -C, 64, **kw)
    a.room(C, -64, M, 64, **kw)
    a.room(-C, -C, C, C, floor=-32, ceil=256, light=210, floortex=wl["floors"][2])
    for sx in (-1, 1):
        for sy in (-1, 1):
            a.pillar(sx * 96, sy * 96, 48)
            a.pillar(sx * 480, sy * 480, 64)
    a.features = [(0, 0), (0, 144), (0, -144), (144, 0), (-144, 0), (480, 0), (-480, 0), (0, 480), (0, -480)]
    return a


def balcony():
    """A tall hall with a balcony on three sides, a flight of stairs up on each side, and a drop to jump down."""
    a = Arena("The Balcony", 2)
    wl = a.wing
    up = dict(floor=96, ceil=448, light=190, floortex=wl["floors"][1])
    a.room(-416, -384, 416, 384, ceil=448, light=170, floortex=wl["floors"][0])
    for sx in (-1, 1):
        x0, x1 = (-512, -416) if sx < 0 else (416, 512)
        a.stairs(x0, -384, x1, -96, "+y", 0, 96, ceil=448, light=150, floortex=wl["floors"][2])
        a.room(x0, -96, x1, 384, ceil=448, light=170, floortex=wl["floors"][0])
        a.room(min(sx * 512, sx * 672), -384, max(sx * 512, sx * 672), 384, **up)
    a.room(-672, 384, 672, 544, **up)
    a.pillar(-256, 0, 64)
    a.pillar(256, 0, 64)
    a.pillar(0, -192, 64, tex=wl["accent"][0])
    a.features = [(0, 480), (-600, 0), (600, 0), (0, 0), (-600, 480), (600, 480), (0, -300), (-300, 300), (300, 300)]
    return a


def warehouse():
    """Crates in rows, aisles between them, a loading dock along the back, low light."""
    a = Arena("The Warehouse", 6)
    wl = a.wing
    a.room(-576, -448, 576, 352, ceil=288, light=95, floortex=wl["floors"][0])
    a.room(-576, 352, 576, 480, floor=16, ceil=288, light=120, floortex=wl["floors"][2])
    for ix in (-384, -128, 128, 384):
        for iy in (-256, 0, 256):
            a.pillar(ix, iy, 128, 96, tex=wl["accent"][1] if (ix + iy) % 256 == 0 else wl["walls"][2])
    a.features = [(0, 416), (-448, 416), (448, 416), (0, -384), (-256, 128), (256, 128), (-256, -128), (256, -128), (0, 128)]
    return a


def courtyard():
    """Open to the sky: a paved square with low walls to hide behind and a block in the middle."""
    a = Arena("The Courtyard", 7, sky="sky4")
    wl = a.wing
    S = 704
    a.room(-S, -S, S, S, ceil=640, ceiltex="sky", light=215, floortex=wl["floors"][0], wall=wl["walls"][0])
    a.pillar(0, 0, 192, tex=wl["accent"][1])
    for sx in (-1, 1):
        for sy in (-1, 1):
            a.pillar(sx * 352, sy * 160, 224, 48)
            a.pillar(sx * 160, sy * 352, 48, 224)
            a.pillar(sx * 560, sy * 560, 96)
    a.features = [(0, 288), (0, -288), (288, 0), (-288, 0), (600, 0), (-600, 0), (0, 600), (0, -600)]
    return a


ARENAS = [pit, cross, ring, balcony, warehouse, courtyard]


def check(a, level):
    problems = list(a.problems)
    starts = [t for t in level["things"] if t["type"] == "dmstart"]
    if len(starts) < 16:
        problems.append("only %d starts" % len(starts))
    kinds = {t["type"] for t in level["things"]}
    for need in ("shotgun", "smg", "plasmagun", "glauncher", "armor", "turkey", "clip", "shells"):
        if need not in kinds:
            problems.append("no %s" % need)
    return problems


def main():
    out = os.path.join(HERE, "..", "..", "data", "maps")
    args = sys.argv[1:]
    if "-o" in args:
        i = args.index("-o")
        out = args[i + 1]
        del args[i:i + 2]
    nums = [int(x) for x in args] or list(range(1, len(ARENAS) + 1))
    os.makedirs(out, exist_ok=True)
    bad = 0
    for n in nums:
        a = ARENAS[n - 1]()
        level = a.build()
        problems = check(a, level)
        path = os.path.join(out, "dm%02d.json" % n)
        with open(path, "w", newline="\n") as f:
            json.dump(level, f, separators=(",", ":"))
        print("dm%02d %-16s %3d sectors %3d things %s" % (n, level["name"], len(level["sectors"]), len(level["things"]),
                                                       "ok" if not problems else "PROBLEMS"))
        for p in problems:
            print("   ", p)
        bad += bool(problems)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
