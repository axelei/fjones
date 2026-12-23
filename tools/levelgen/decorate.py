"""Gives a finished level its looks: pictures on the walls and a mix of objects.

Run by the generators on every level they write, and by hand on maps already made:

    python tools/levelgen/decorate.py [--maps data/maps] [--out DIR] [LEVEL...]

Walls get decals, away from switches and other things that matter. Scenery objects
are swapped for others of the level's theme, never for one that would leave less
room to get past, and a level with little scenery gets some more against its walls,
with room to walk past each piece. A last test walks round every one (passable.py)
and takes back any that would close a way. Monsters, pickups, barrels and the
geometry stay as they were. The same level always comes out the same, and a second
run changes nothing.
"""

import argparse
import json
import math
import random
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import passable  # noqa: E402
import reach  # noqa: E402
import themes  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402

# Wall pictures: name -> (width, height).
DECALS = {"arrow1": (26, 37), "blood1": (34, 35), "blood2": (23, 37), "bullets1": (32, 32),
          "fusebox1": (26, 36), "graffiti1": (37, 29), "graffiti2": (37, 27),
          "hazard1": (36, 32), "oil1": (34, 35), "poster1": (27, 35), "rust1": (37, 38),
          "scorch1": (35, 38), "skull1": (28, 32), "stain1": (34, 40),
          "stain2": (35, 37), "vent1": (34, 34)}
# Not here: the cracks (crack1, crack2, smash1) mean a wall that can be blown open
# and are kept for those, handprint gives a secret away, exitsign1 marks the exit,
# and lever and button are switches.

# Scenery: name -> (radius, height), as in src/p_mobj.c.
PROPS = {"column": (12, 64), "trashcan": (9, 34), "garbage": (14, 36), "cage": (16, 44),
         "coffin": (14, 60), "micstand": (8, 56), "tv": (10, 30), "cone": (6, 24),
         "hydrant": (7, 30), "plant": (13, 44), "crate": (15, 40), "tires": (9, 36),
         "guitar": (7, 44), "newsbox": (9, 46), "flamingo": (10, 48), "drums": (18, 40),
         "cooler": (11, 52), "deadtree": (16, 108), "deadtree2": (16, 111), "oak": (16, 121),
         "palm": (16, 121), "skeleton": (12, 30), "bones": (10, 16), "skullpole": (7, 56),
         "tombstone": (12, 36), "gravecross": (12, 44)}
PASSABLE = {"bones"}
PICKUPS = {"turkey", "beer", "clip", "shells", "shotgun", "redcard", "yellowcard", "bluecard",
           "grenades", "smg", "plasmagun", "plasmapack", "glauncher", "berserker", "armor",
           "megaarmor", "boots", "lifeforce", "bills", "coins", "moneybag", "goldbar"}
TREES = {"deadtree", "deadtree2", "oak", "palm"}        # only under the sky

# Light sources swap among themselves, so a room stays as bright.
LIGHTS = {"lamp": (12, 56), "candles": (11, 52), "firebarrel": (9, 44)}
PULSING = {"lamp": "lamppulse", "candles": "candlespulse", "firebarrel": "firebarrelpulse"}

# Per wing: wall pictures, indoor scenery, outdoor scenery, light sources.
LOOKS = {
    "strip mall": (
        "poster1 graffiti1 graffiti2 stain1 stain2 vent1 bullets1 arrow1",
        "trashcan newsbox plant cooler crate cone tv tires column garbage",
        "oak hydrant newsbox trashcan cone tires deadtree",
        "lamp"),
    "arcade": (
        "poster1 graffiti1 graffiti2 vent1 fusebox1 stain2 arrow1",
        "tv column plant cooler crate micstand guitar drums trashcan",
        "palm trashcan newsbox cone hydrant",
        "lamp"),
    "shopping mall": (
        "poster1 stain1 stain2 vent1 blood2 bullets1 arrow1",
        "plant column flamingo newsbox trashcan cooler tv crate",
        "palm oak plant flamingo hydrant",
        "lamp"),
    "tv studio": (
        "poster1 fusebox1 vent1 hazard1 arrow1 scorch1 graffiti2",
        "tv micstand guitar drums column cone cage crate cooler",
        "palm cone tires crate",
        "lamp"),
    "dot-com office": (
        "poster1 vent1 fusebox1 stain1 stain2 bullets1 blood1 arrow1",
        "plant cooler tv trashcan crate column newsbox garbage",
        "oak hydrant newsbox trashcan",
        "lamp"),
    "rave warehouse": (
        "graffiti1 graffiti2 skull1 vent1 oil1 scorch1 blood2 poster1",
        "drums guitar micstand crate tires cage garbage skullpole tv bones",
        "deadtree tires garbage cage skullpole",
        "firebarrel candles lamp"),
    "drive-in": (
        "poster1 stain2 graffiti1 graffiti2 rust1 oil1 bullets1 arrow1",
        "cone tires flamingo garbage newsbox trashcan hydrant plant crate",
        "palm oak deadtree flamingo hydrant tires garbage cone",
        "lamp firebarrel"),
    "core": (
        "hazard1 fusebox1 vent1 scorch1 blood1 blood2 skull1 rust1 bullets1 oil1",
        "column crate skeleton cage skullpole bones coffin tombstone gravecross",
        "deadtree deadtree2 tombstone gravecross skullpole bones",
        "candles firebarrel lamp"),
}

SPACING = 300           # map units between two decals, at least
DECALS_PER_LEVEL = 90
PICTURES_PER_LEVEL = 7  # kinds in one level: each one takes memory
PROPS_PER_LEVEL = 7
ROOM_TO_PASS = 38       # between a grown object and a wall, for the player
SCENERY_PER_LEVEL = 40  # a level with less gets topped up towards this
ADDED_GAP = 40          # free room around an added object, for the player to pass
ADDED_APART = 192       # between two added objects
BUSY = ("switch", "button", "shoot", "teleport", "mid", "illusory", "scroll", "decals",
        "walk", "rewalk", "monsterteleport", "monsterteleport_once")


def rings_of(sector):
    return [sector["poly"]] + [h if isinstance(h, list) else h["poly"]
                               for h in sector.get("holes", [])]


def edge_distance(x, y, sector):
    best = float("inf")
    for ring in rings_of(sector):
        for i, p in enumerate(ring):
            q = ring[(i + 1) % len(ring)]
            dx, dy = q[0] - p[0], q[1] - p[1]
            l2 = dx * dx + dy * dy
            t = 0 if not l2 else max(0, min(1, ((x - p[0]) * dx + (y - p[1]) * dy) / l2))
            best = min(best, math.hypot(x - p[0] - t * dx, y - p[1] - t * dy))
    return best


def wall_spots(level, M, rnd):
    """Places on solid walls where a decal fits: (point dict, x, mid, room height)."""
    spots = []
    for si, sec in enumerate(level["sectors"]):
        if sec.get("type") or sec.get("secret"):
            continue
        room = sec["ceil"] - sec["floor"]
        if room < 56:
            continue
        for ring in rings_of(sec):
            for i, p in enumerate(ring):
                at = p[2] if len(p) > 2 else {}
                if any(k in at for k in BUSY):
                    continue
                q = ring[(i + 1) % len(ring)]
                dx, dy = q[0] - p[0], q[1] - p[1]
                length = math.hypot(dx, dy)
                if length < 48:
                    continue
                ux, uy = dx / length, dy / length
                mx, my = (p[0] + q[0]) / 2, (p[1] + q[1]) / 2
                # the normal that points out of the sector
                nx, ny = -uy, ux
                if M.sector_at(mx + nx * 2, my + ny * 2) == si:
                    nx, ny = -nx, -ny
                # does p lie at the left end, seen facing the wall?
                from_p = ux * ny - uy * nx > 0
                n = max(1, int(length // SPACING))
                for k in range(n):
                    along = length * (k + rnd.uniform(0.3, 0.7)) / n
                    along = max(24.0, min(length - 24.0, along))
                    # solid all the way across the widest picture
                    solid = True
                    for off in (-20, 0, 20):
                        wx = p[0] + ux * (along + off)
                        wy = p[1] + uy * (along + off)
                        if M.sector_at(wx + nx * 2, wy + ny * 2) is not None or \
                           M.sector_at(wx - nx * 2, wy - ny * 2) != si:
                            solid = False
                            break
                    if solid:
                        x = along if from_p else length - along
                        spots.append((p, int(round(x)), (p[0] + ux * along, p[1] + uy * along),
                                      room, length))
    return spots


def decals_of(point):
    found = point[2].get("decals", []) if len(point) > 2 else []
    return [found] if isinstance(found, dict) else found


def add_decals(level, M, pictures, rnd):
    taken = []
    have = 0
    for sec in level["sectors"]:
        for ring in rings_of(sec):
            for i, p in enumerate(ring):
                for d in decals_of(p):
                    q = ring[(i + 1) % len(ring)]
                    taken.append(((p[0] + q[0]) / 2, (p[1] + q[1]) / 2))
                    have += d["pic"] in DECALS
    spots = wall_spots(level, M, rnd)
    rnd.shuffle(spots)
    bag, added = [], 0
    for p, x, where, room, length in spots:
        if have + added >= DECALS_PER_LEVEL:
            break
        if len(p) > 2 and "decals" in p[2]:
            continue
        if any(math.hypot(where[0] - a, where[1] - b) < SPACING for a, b in taken):
            continue
        if not bag:
            bag = list(pictures)
            rnd.shuffle(bag)
        pic = bag.pop()
        w, h = DECALS[pic]
        if w + 8 > length or h + 12 > room:
            continue
        low, high = h // 2 + 6, min(80, room - h // 2 - 4)
        if low > high:
            continue
        z = max(low, min(high, rnd.randint(42, 60)))
        if len(p) < 3:
            p.append({})
        p[2]["decals"] = {"pic": pic, "x": x, "z": z}
        taken.append(where)
        added += 1
    return added


def fits(name, size, thing, old_radius, sector, others):
    radius, height = size
    sky = sector.get("ceiltex") == "sky"
    if name in TREES and not sky:
        return False
    if not sky and height > sector["ceil"] - sector["floor"]:
        return False
    if name in PASSABLE or radius <= old_radius:
        return True
    if edge_distance(thing["x"], thing["y"], sector) < radius + ROOM_TO_PASS:
        return False
    return all(math.hypot(thing["x"] - o["x"], thing["y"] - o["y"]) >= radius + 16 + ROOM_TO_PASS
               for o in others if o is not thing)


def swap_props(level, M, indoor, outdoor, lights, rnd):
    """Things of one kind in one room change together, so rows and pairs still match."""
    solid = [t for t in level["things"]
             if t["type"] in PROPS or t["type"] in LIGHTS or t["type"] == "barrel"]
    groups = {}
    for t in level["things"]:
        kind = t["type"]
        light = kind in LIGHTS or kind in PULSING.values()
        if kind not in PROPS and not light:
            continue
        si = M.sector_at(t["x"], t["y"])
        if si is not None:
            groups.setdefault((si, kind), []).append(t)
    changed = 0
    uses = {}
    for (si, kind), things in sorted(groups.items()):
        sec = level["sectors"][si]
        pulse = kind in PULSING.values()
        base = next((k for k, v in PULSING.items() if v == kind), kind)
        if base in LIGHTS:
            table, pool = LIGHTS, lights
        else:
            table, pool = PROPS, outdoor if sec.get("ceiltex") == "sky" else indoor
        old = table[base][0]
        choices = [c for c in pool
                   if all(fits(c, table[c], t, old, sec, solid) for t in things)]
        if not choices:
            continue
        # the least seen so far, so that all of them turn up
        rnd.shuffle(choices)
        new = min(choices, key=lambda c: uses.get(c, 0))
        uses[new] = uses.get(new, 0) + len(things)
        new = PULSING[new] if pulse else new
        for t in things:
            changed += t["type"] != new
            t["type"] = new
    return changed


def line_distance(x, y, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    l2 = dx * dx + dy * dy
    t = 0 if not l2 else max(0, min(1, ((x - a[0]) * dx + (y - a[1]) * dy) / l2))
    return math.hypot(x - a[0] - t * dx, y - a[1] - t * dy)


def real_edges(level, M):
    """The edges that stand in the way, as (a, b, wall): walls, steps, doors and
    fences. The seams between two parts of one floor are left out. `wall` is true
    for a bare solid wall, one that something may stand against."""
    def plain(s):
        return not any(s.get(k) for k in ("type", "tag", "damage"))

    found = []
    for sec in level["sectors"]:
        for ring in rings_of(sec):
            for i, p in enumerate(ring):
                q = ring[(i + 1) % len(ring)]
                dx, dy = q[0] - p[0], q[1] - p[1]
                length = math.hypot(dx, dy)
                if not length:
                    continue
                nx, ny = -dy / length * 2, dx / length * 2
                at = p[2] if len(p) > 2 else {}
                busy = any(k in at for k in BUSY if k != "decals") or "block" in at
                seam, wall = not busy, not busy and plain(sec)
                # looked at every few units: a long edge may have several neighbours
                steps = int(length // 24) + 1
                for k in range(steps):
                    x, y = p[0] + dx * (k + 0.5) / steps, p[1] + dy * (k + 0.5) / steps
                    a, b = M.sector_at(x + nx, y + ny), M.sector_at(x - nx, y - ny)
                    if a is None or b is None:
                        seam = False
                    else:
                        wall = False
                        a, b = level["sectors"][a], level["sectors"][b]
                        seam = seam and plain(a) and plain(b) and a["floor"] == b["floor"] \
                            and a["ceil"] == b["ceil"]
                if not seam:
                    found.append((p, q, wall))
    for l in level.get("lines", []):
        found.append((l["a"], l["b"], False))
    return found


def off_line(point, a, b):
    """How far point is from the endless line through a and b."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    return abs(dx * (point[1] - a[1]) - dy * (point[0] - a[0])) / math.hypot(dx, dy)


def add_props(level, M, indoor, outdoor, rnd):
    """Tops the scenery up with pieces standing against walls, where there is
    still room to walk past on every other side."""
    things = level["things"]
    wanted = SCENERY_PER_LEVEL - sum(1 for t in things if t["type"] in PROPS)
    if wanted <= 0:
        return 0
    start = next(t for t in things if t["type"] == "player")
    edges = real_edges(level, M)
    CELL = 256
    cells = {}
    for e in edges:
        a, b = e[0], e[1]
        for cx in range(int(min(a[0], b[0]) - 128) // CELL, int(max(a[0], b[0]) + 128) // CELL + 1):
            for cy in range(int(min(a[1], b[1]) - 128) // CELL, int(max(a[1], b[1]) + 128) // CELL + 1):
                cells.setdefault((cx, cy), []).append(e)
    spots = []
    for a, b, wall in edges:
        if not wall:
            continue
        length = math.hypot(b[0] - a[0], b[1] - a[1])
        for along in range(24, int(length) - 23, 32):
            spots.append((a, b, along / length))
    rnd.shuffle(spots)
    placed, uses = [], {}
    for a, b, f in spots:
        if len(placed) >= wanted:
            break
        px, py = a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f
        length = math.hypot(b[0] - a[0], b[1] - a[1])
        nx, ny = -(b[1] - a[1]) / length, (b[0] - a[0]) / length
        if M.sector_at(px + nx * 2, py + ny * 2) is None:
            nx, ny = -nx, -ny
        si = M.sector_at(px + nx * 2, py + ny * 2)
        if si is None:
            continue
        sec = level["sectors"][si]
        if any(sec.get(k) for k in ("type", "secret", "tag", "damage", "scroll")):
            continue
        sky = sec.get("ceiltex") == "sky"
        choices = [c for c in (outdoor if sky else indoor)
                   if (sky or c not in TREES) and (sky or PROPS[c][1] <= sec["ceil"] - sec["floor"])]
        rnd.shuffle(choices)
        choices.sort(key=lambda c: uses.get(c, 0))
        for new in choices:
            radius = PROPS[new][0]
            x, y = round(px + nx * (radius + 4)), round(py + ny * (radius + 4))
            if M.sector_at(x, y) != si:
                continue
            if any(math.hypot(x - u, y - v) < ADDED_APART for u, v in placed) \
                    or math.hypot(x - start["x"], y - start["y"]) < 160 \
                    or any(math.hypot(x - t["x"], y - t["y"]) < 80 for t in things):
                continue
            # clear all round, except of the wall it stands against
            blocked = False
            for c, d, other_wall in cells.get((x // CELL, y // CELL), []):
                if other_wall and off_line(c, a, b) < 1 and off_line(d, a, b) < 1:
                    continue
                if line_distance(x, y, c, d) < radius + ADDED_GAP:
                    blocked = True
                    break
            if blocked:
                continue
            uses[new] = uses.get(new, 0) + 1
            things.append({"type": new, "x": x, "y": y})
            placed.append((x, y))
            break
    return len(placed)


def keep_ways_open(level, original, were):
    """Takes back every change that would close a way: a swapped object returns to
    what it was (`were`, by id), an added one is removed. Returns how many."""
    solid = {k: v[0] for k, v in PROPS.items() if k not in PASSABLE}
    for k, v in LIGHTS.items():
        solid[k] = solid[PULSING[k]] = v[0]
    taken_back = 0
    while True:
        bad = passable.blocking(original, level, solid, PICKUPS)
        if not bad:
            return taken_back
        for t in bad:
            if id(t) in were:
                t["type"] = were[id(t)]
            else:
                level["things"].remove(t)
        taken_back += len(bad)


def decorate(level, n):
    """Decorates level number n in place; returns (decals added, objects changed,
    objects added)."""
    if level.get("decorated"):
        return 0, 0, 0
    rnd = random.Random(7000 + n)
    walls, indoor, outdoor, lights = (s.split() for s in LOOKS[themes.wing(n)["name"]])
    # each level takes its own few from the wing's, so neighbours differ
    pictures = rnd.sample(walls, min(PICTURES_PER_LEVEL, len(walls)))
    inside = rnd.sample(indoor, min(PROPS_PER_LEVEL, len(indoor)))
    # at least one small one, which fits wherever something stood before
    if not any(PROPS[p][0] <= 9 for p in inside):
        inside.append(next(p for p in indoor + ["cone"] if PROPS[p][0] <= 9))
    M = reach.Map(level)
    original = [dict(t) for t in level["things"]]
    were = {id(t): t["type"] for t in level["things"]}
    changed = swap_props(level, M, inside, outdoor, lights, rnd)
    extra = add_props(level, M, inside, outdoor, rnd)
    keep_ways_open(level, original, were)
    added = add_decals(level, M, pictures, rnd)
    changed = sum(1 for t in level["things"] if id(t) in were and t["type"] != were[id(t)])
    extra = sum(1 for t in level["things"] if id(t) not in were)
    level["decorated"] = True
    return added, changed, extra


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("levels", nargs="*", type=int, help="level numbers (default: all)")
    ap.add_argument("--maps", default=str(HERE.parent.parent / "data" / "maps"))
    ap.add_argument("--out", help="write here instead of over the maps")
    args = ap.parse_args()
    out = Path(args.out or args.maps)
    out.mkdir(parents=True, exist_ok=True)
    for n in args.levels or range(1, 33):
        name = "level%02d.json" % n
        level = json.loads((Path(args.maps) / name).read_text())
        added, changed, extra = decorate(level, n)
        mapfmt.write(out / name, level)
        kinds = {t["type"] for t in level["things"]
                 if t["type"] in PROPS or t["type"] in LIGHTS or t["type"] in PULSING.values()}
        print("level%02d: %3d decals, %3d objects changed, %3d added, %2d kinds of object"
              % (n, added, changed, extra, len(kinds)))


if __name__ == "__main__":
    main()
