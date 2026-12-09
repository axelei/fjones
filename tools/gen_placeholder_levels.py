#!/usr/bin/env python3
"""Generates placeholder levels into data/maps/.

    python tools/gen_placeholder_levels.py [--first N] [--last N]

Writes level02.json .. level16.json by default (level01 is hand-made).
Each level is a grid of rooms joined along a random spanning tree, so every
room is reachable. A connection is a door, an open corridor, stairs or a
lift depending on the height difference between the rooms. The player
starts in one room and the exit stands in the room farthest from it. From
level 3 a door on the way needs the red keycard, from level 7 another one
the yellow card; the cards lie where they can be reached first. Levels
grow with their number, from 2x2 to 5x4 rooms. A fixed seed per level makes
reruns identical.

These are scaffolding to play through the level sequence; replace them with
real maps (same names) at any time.

Secrets: from level 2 each level has a few secret closets (see
add_secrets): small rooms built outside the map's border rooms, behind a
door that looks like the wall or a wall that only a blast brings down, with
treasure and sometimes more inside. They come from a random generator of
their own, so adding them left the rest of each level as it was.

Turrets (room_turrets) likewise: one at most per room, from level 3, and
so do chargers, from level 4.
"""

import argparse
import json
import random
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAPS = ROOT / "data" / "maps"

CELL = 512      # grid spacing; rooms are 256-384 square inside each cell
BAND = 128      # connector width
STEP = 16       # stair step height

NAMES = [
    "Outpost Gate", "Supply Depot", "Coolant Works", "Old Barracks",
    "Signal Tower", "Flooded Annex", "Machine Halls", "The Quarry",
    "Relay Station", "Cargo Lifts", "Archive Vaults", "Reactor Ring",
    "Sunken Yard", "Command Deck", "Black Gate", "The Core",
]

THEMES = [
    {"wall": "tech1", "floortex": "floor1", "ceiltex": "ceil1"},
    {"wall": "metal1", "floortex": "floor2", "ceiltex": "ceil2"},
    {"wall": "stone1", "floortex": "floor1", "ceiltex": "ceil2"},
    {"wall": "wood1", "floortex": "dirt1", "ceiltex": "ceil2"},
]
OUTDOOR = {"wall": "brick1", "floortex": "grass1", "ceiltex": "sky"}


def rect(x0, y0, x1, y1):
    return [[x0, y0], [x0, y1], [x1, y1], [x1, y0]]


class Room:
    def __init__(self, cell, rng, floor):
        self.cell = cell
        self.cx = cell[0] * CELL + CELL // 2
        self.cy = cell[1] * CELL + CELL // 2
        self.w = rng.choice((256, 320, 384))
        self.h = rng.choice((256, 320, 384))
        self.x0, self.x1 = self.cx - self.w // 2, self.cx + self.w // 2
        self.y0, self.y1 = self.cy - self.h // 2, self.cy + self.h // 2
        self.floor = floor
        self.outdoor = rng.random() < 0.25
        if self.outdoor:
            self.theme = OUTDOOR
            self.ceil = floor + 256
            self.light = 224
        else:
            self.theme = rng.choice(THEMES)
            self.ceil = floor + rng.choice((128, 160, 192))
            self.light = rng.choice(range(112, 225, 16))
        big = min(self.w, self.h) >= 320
        self.pillar = big and rng.random() < 0.4
        self.feature = (min(self.w, self.h) // 2 - 80) // 16 * 16  # corner feature size
        self.platform = self.feature >= 48 and rng.random() < 0.35
        self.pit = self.feature >= 48 and rng.random() < 0.3
        self.crack = None  # side of a breakable secret wall (rect edge index)


def build_level(n, rng):
    cols, rows = min(5, 2 + n // 4), min(4, 2 + n // 6)
    cells = [(c, r) for c in range(cols) for r in range(rows)]

    # Random depth-first spanning tree over the grid.
    start = rng.choice(cells)
    parent, order, stack = {start: None}, [start], [start]
    while stack:
        cur = stack[-1]
        free = [(cur[0] + dx, cur[1] + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))]
        free = [c for c in free if 0 <= c[0] < cols and 0 <= c[1] < rows and c not in parent]
        if not free:
            stack.pop()
            continue
        nxt = rng.choice(free)
        parent[nxt] = cur
        order.append(nxt)
        stack.append(nxt)

    # Heights and connection kinds; later levels use more stairs and lifts.
    weights = {"door": 4, "open": 3, "stairs": 2 + n // 4, "lift": 1 + n // 5}
    rooms, links = {start: Room(start, rng, 0)}, []
    for cell in order[1:]:
        kind = rng.choices(list(weights), list(weights.values()))[0]
        base = rooms[parent[cell]].floor
        if kind == "stairs":
            delta = STEP * rng.randint(1, 4) * rng.choice((1, -1))
        elif kind == "lift":
            delta = rng.choice((96, 128, 160)) * rng.choice((1, -1))
        else:
            delta = 0
        rooms[cell] = Room(cell, rng, base + delta)
        links.append([parent[cell], cell, kind, None])  # a, b, kind, lock

    depth = {start: 0}
    for cell in order[1:]:
        depth[cell] = depth[parent[cell]] + 1
    goal = max(order, key=lambda c: depth[c])
    cards = place_locks(n, rng, order, parent, links, start, goal)

    secrets = plan_secrets(n, rooms, cols, rows, random.Random(7000 + n))
    sectors = []
    for room in rooms.values():
        sectors += room_sectors(room)
    for room, side, kind in secrets:
        sectors += secret_sectors(room, side, kind)
    for a, b, kind, lock in links:
        sectors += connector_sectors(rooms[a], rooms[b], kind, lock)
    # The player looks across the start room towards its first exit.
    first = next(link[1] for link in links if link[0] == start)
    facing = (first[0] - start[0], first[1] - start[1])
    # One shotgun per level, somewhere on the way (gives shells if owned).
    shotgun = rng.choice([c for c in order if c not in (start, goal)] or [goal])
    things = []
    # Zombies come from their own generator, so adding them left the rest of
    # each level as it was.
    zrng = random.Random(5000 + n)
    for cell, room in rooms.items():
        things += room_things(room, rng, facing if cell == start else None, cell == goal)
        if cell != start:
            things += room_zombies(room, zrng, n)
        if cell == shotgun:
            things.append({"type": "shotgun", "x": room.cx - 80, "y": room.cy + 80})
        for color, card_cell in cards.items():
            if cell == card_cell:
                things.append({"type": f"{color}card", "x": room.cx, "y": room.cy + 96})

    trng = random.Random(8000 + n)
    for cell, room in rooms.items():
        if cell not in (start, goal):
            things += room_turrets(room, trng, n)
    crng = random.Random(9000 + n)
    for cell, room in rooms.items():
        if cell not in (start, goal) and n >= 4 and crng.random() < min(0.4, 0.1 + 0.03 * n):
            things.append({"type": "charger", "x": room.cx + 96, "y": room.cy + 96,
                           "angle": crng.choice((0, 90, 180, 270))})
    srng = random.Random(7500 + n)
    for room, side, kind in secrets:
        things += secret_things(room, side, kind, n, srng)

    return {
        "name": NAMES[n - 1] if n <= len(NAMES) else f"Sector {n:02d}",
        # Four skies through the game, a day passing: levels 1-4 day,
        # 5-8 afternoon, 9-12 sunset, 13-16 night.
        "sky": f"sky{min(4, (n - 1) // 4 + 1)}",
        "sectors": sectors,
        "things": things,
    }


# Outward directions of a room's sides, with the index of that side's edge in
# rect() and the grid test for it being on the map's border.
SIDES = {"W": (-1, 0, 0), "N": (0, 1, 1), "E": (1, 0, 2), "S": (0, -1, 3)}
CLOSET_DEPTH = 112
CLOSET_WIDTH = 96
DOOR_WIDTH = 64
SLAB = 32


def plan_secrets(n, rooms, cols, rows, rng):
    """Picks (room, side, kind) for this level's secrets. Only sides on the
    map's border are used: nothing is built there, so a closet fits. One
    secret from level 2, more later; kind is "hidden" (a door that looks
    like the wall) or "breakable" (a wall to blow up), both when there are
    two or more."""
    count = 1 + (n >= 5) + (n >= 9) + (n >= 13)
    spots = []
    for cell, room in rooms.items():
        for side, (dx, dy, _) in SIDES.items():
            border = {"W": cell[0] == 0, "E": cell[0] == cols - 1,
                      "S": cell[1] == 0, "N": cell[1] == rows - 1}[side]
            if border:
                spots.append((room, side))
    rng.shuffle(spots)
    kinds = ["hidden", "breakable"] * 2
    rng.shuffle(kinds)
    if count >= 2:
        kinds[:2] = ["hidden", "breakable"]
    picked, used = [], set()
    for room, side in spots:
        if len(picked) == min(count, len(spots)):
            break
        if room.cell in used:  # one secret to a room
            continue
        used.add(room.cell)
        kind = kinds[len(picked)]
        if kind == "breakable":
            room.crack = SIDES[side][2]
        picked.append((room, side, kind))
    return picked


def local_rect(room, side, u0, u1, v0, v1):
    """A rectangle given along the side's outward direction (u, from the
    room's middle) and across it (v, from the middle of that side)."""
    dx, dy, _ = SIDES[side]
    pts = [(room.cx + dx * u - dy * v, room.cy + dy * u + dx * v)
           for u, v in ((u0, v0), (u0, v1), (u1, v1), (u1, v0))]
    return [[int(x), int(y)] for x, y in pts]


def secret_sectors(room, side, kind):
    dx, dy, _ = SIDES[side]
    half = (room.w if dx else room.h) // 2
    theme = room.theme if not room.outdoor else {"wall": "stone1", "floortex": "floor2",
                                                  "ceiltex": "ceil2"}
    door = {"floortex": "floor2", "ceiltex": "ceil2", "wall": room.theme["wall"],
            "light": room.light, "floor": room.floor, "ceil": room.floor + 96,
            "type": "door", "upper": room.theme["wall"],
            "poly": local_rect(room, side, half, half + SLAB, -DOOR_WIDTH // 2, DOOR_WIDTH // 2)}
    door[kind] = True
    closet = {**theme, "floor": room.floor, "ceil": room.floor + 96,
              "light": min(255, room.light + 40), "secret": True,
              "poly": local_rect(room, side, half + SLAB, half + SLAB + CLOSET_DEPTH,
                                 -CLOSET_WIDTH // 2, CLOSET_WIDTH // 2)}
    return [door, closet]


def secret_things(room, side, kind, n, rng):
    """Treasure for the closet, now and then something more; a barrel by
    the wall if it has to be blown up."""
    dx, dy, _ = SIDES[side]
    half = (room.w if dx else room.h) // 2

    def at(u, v):
        return {"x": room.cx + dx * u - dy * v, "y": room.cy + dy * u + dx * v}

    deep = half + SLAB + CLOSET_DEPTH
    loot = ["coins", "bills", "moneybag", "goldbar"]
    top = min(len(loot), 2 + n // 5)
    things = [{"type": rng.choice(loot[:top]), **at(deep - 28, v)} for v in (-24, 0, 24)]
    extra = rng.choice(["turkey", "clip", "shells", "grenades"] +
                       (["plasmapack"] if n >= 8 else []))
    things.append({"type": extra, **at(deep - 64, 0)})
    if kind == "breakable":
        things.append({"type": "barrel", **at(half - 40, 48)})
    return things


def place_locks(n, rng, order, parent, links, start, goal):
    """Locks doors on the way to the exit and places their keycards.

    From level 3 one door on the start-to-exit path needs the red card; from
    level 7 a later one needs the yellow card too. Each card goes where it
    can be reached without passing its own lock: the red card before the
    red door, the yellow one between the red and yellow doors. Rooms off
    the main path are preferred, so finding a card means exploring.
    Returns {color: cell}.
    """
    wanted = 2 if n >= 7 else 1 if n >= 3 else 0
    path = [goal]
    while path[-1] != start:
        path.append(parent[path[-1]])
    path.reverse()
    link_of = {link[1]: link for link in links}
    # Doors, or same-height corridors that can become doors.
    lockable = [link_of[c] for c in path[1:] if link_of[c][2] in ("door", "open")]
    if wanted > len(lockable):
        wanted = len(lockable)
    if not wanted:
        return {}
    chosen = sorted(rng.sample(range(len(lockable)), wanted))

    children = {}
    for c in order[1:]:
        children.setdefault(parent[c], []).append(c)

    def subtree(cell):
        out, stack = set(), [cell]
        while stack:
            c = stack.pop()
            out.add(c)
            stack += children.get(c, [])
        return out

    on_path = set(path)
    cards, behind_prev = {}, set(order)  # rooms reachable before this lock
    for color, idx in zip(("red", "yellow"), chosen):
        link = lockable[idx]
        link[2], link[3] = "door", color
        behind = subtree(link[1])
        region = [c for c in order if c in behind_prev and c not in behind]
        side = [c for c in region if c not in on_path and c != start]
        cards[color] = rng.choice(side or [c for c in region if c != start] or region)
        behind_prev = behind
    return cards


def room_sectors(room):
    t, x0, y0, x1, y1 = room.theme, room.x0, room.y0, room.x1, room.y1
    base = {"floor": room.floor, "ceil": room.ceil, "light": room.light, **t}
    holes, extra = [], []
    if room.pillar:
        s = 32 if not room.outdoor else 48
        holes.append({"poly": rect(room.cx - s, room.cy - s, room.cx + s, room.cy + s),
                      "wall": "stone1"})
    f = room.feature
    if room.platform:  # south-west corner, one step up
        poly = rect(x0 + 32, y0 + 32, x0 + 32 + f, y0 + 32 + f)
        holes.append(poly)
        extra.append({**base, "floor": room.floor + 24, "floortex": "floor2",
                      "lower": "step1", "poly": poly})
    if room.pit:  # north-east corner, one step down
        poly = rect(x1 - 32 - f, y1 - 32 - f, x1 - 32, y1 - 32)
        holes.append(poly)
        extra.append({**base, "floor": room.floor - 24, "floortex": "slime1",
                      "lower": "metal1", "light": min(255, room.light + 32), "poly": poly})
    poly = rect(x0, y0, x1, y1)
    if room.crack is not None:  # a crack where the wall can be blown up
        poly[room.crack] = poly[room.crack] + [{"decals": {"pic": "crack1", "z": 40}}]
    main = {**base, "poly": poly}
    if holes:
        main["holes"] = holes
    return [main] + extra


def connector_sectors(a, b, kind, lock=None):
    """Sectors filling the gap between two neighbouring rooms. A locked
    door gets its colored textures from the map builder."""
    if a.cell[0] > b.cell[0] or a.cell[1] > b.cell[1]:
        a, b = b, a  # a is left of / below b
    horizontal = a.cell[1] == b.cell[1]
    start = a.x1 if horizontal else a.y1
    length = (b.x0 if horizontal else b.y0) - start
    mid = a.cy if horizontal else a.cx

    def piece(s0, s1, **props):
        if horizontal:
            poly = rect(start + s0, mid - BAND // 2, start + s1, mid + BAND // 2)
        else:
            poly = rect(mid - BAND // 2, start + s0, mid + BAND // 2, start + s1)
        return {"floortex": "floor2", "ceiltex": "ceil2", "wall": "metal1",
                "light": (a.light + b.light) // 2, **props, "poly": poly}

    floor = a.floor
    if kind == "open":
        return [piece(0, length, floor=floor, ceil=floor + 128)]
    if kind == "door":
        h = length // 2
        return [piece(0, h - 16, floor=floor, ceil=floor + 128),
                piece(h - 16, h + 16, type="door", floor=floor, ceil=floor + 112,
                      **({"lock": lock} if lock else {"upper": "door1", "wall": "doortrak"})),
                piece(h + 16, length, floor=floor, ceil=floor + 128)]
    low, high = min(a.floor, b.floor), max(a.floor, b.floor)
    if kind == "lift":
        return [piece(0, length, type="lift", floor=high, ceil=high + 128,
                      floortex="liftflr", lower="lift1")]
    # Stairs: steps of STEP from a's floor to b's floor.
    steps = (high - low) // STEP
    direction = 1 if b.floor > a.floor else -1
    out = []
    for i in range(steps + 1):
        s0, s1 = length * i // (steps + 1), length * (i + 1) // (steps + 1)
        out.append(piece(s0, s1, floor=a.floor + direction * STEP * i, ceil=high + 128,
                         wall="stone1", lower="step1"))
    return out


def room_things(room, rng, start_facing, is_goal):
    """start_facing: (dx, dy) grid direction the player should look, or None
    if this is not the start room."""
    things = []
    is_start = start_facing is not None
    spot = (room.cx, room.cy - 80) if room.pillar else (room.cx, room.cy)
    if is_start:
        dx, dy = start_facing
        # Stand near the opposite wall, beside the pillar's line of sight.
        side = 72 if room.pillar else 0
        x = room.cx - dx * (room.w // 2 - 48) + dy * side
        y = room.cy - dy * (room.h // 2 - 48) + dx * side
        angle = {(1, 0): 0, (0, 1): 90, (-1, 0): 180, (0, -1): 270}[start_facing]
        things.append({"type": "player", "x": x, "y": y, "angle": angle})
    if is_goal:
        things.append({"type": "exit", "x": spot[0], "y": spot[1]})
    if rng.random() < 0.6:
        things.append({"type": "lamp", "x": room.x0 + 24, "y": room.y1 - 24})
    if rng.random() < 0.6:
        things.append({"type": "lamp", "x": room.x1 - 24, "y": room.y0 + 24})
    if rng.random() < 0.4:
        things.append({"type": "barrel", "x": room.x1 - 16, "y": room.y1 - 16})
    if rng.random() < 0.3:
        things.append({"type": "barrel", "x": room.x0 + 16, "y": room.y0 + 16})
    if room.platform and rng.random() < 0.5:
        c = room.feature // 2 + 32
        things.append({"type": "turkey", "x": room.x0 + c, "y": room.y0 + c})
    elif rng.random() < 0.2 and not is_start and not is_goal:
        things.append({"type": "turkey", "x": room.cx + 64, "y": room.cy + 64})
    if not is_start and rng.random() < 0.3:
        things.append({"type": "clip", "x": room.cx + 80, "y": room.cy - 80})
    if not is_start and rng.random() < 0.2:
        things.append({"type": "shells", "x": room.cx - 80, "y": room.cy - 80})
    return things


# Spots clear of the pillar, the corner features and the other things.
ZOMBIE_SPOTS = ((96, 16), (-96, -16), (16, -104))


def room_zombies(room, rng, n):
    """Zombies for a room other than the start: more, the further in."""
    zombies = []
    chance = min(0.9, 0.35 + 0.04 * n)
    for dx, dy in ZOMBIE_SPOTS:
        if rng.random() < chance:
            zombies.append({"type": "zombie", "x": room.cx + dx, "y": room.cy + dy,
                            "angle": rng.choice((0, 90, 180, 270))})
        chance /= 2
    return zombies


def room_turrets(room, rng, n):
    """Maybe one turret in a room other than the start or the exit, on a
    wall (off the middle of it, where secret doors are), facing into the
    room: a pistol one from level 3, a submachine-gun one from level 6 and
    a grenade one from level 10."""
    kinds = ["turret"] * (n >= 3) + ["turretsmg"] * (n >= 6) + ["turretgren"] * (n >= 10)
    if not kinds or rng.random() >= min(0.5, 0.15 + 0.03 * n):
        return []
    kind = rng.choice(kinds[-2:])  # the newer kinds more often
    x, y, angle = rng.choice([
        (room.cx + 80, room.y1 - 24, 270), (room.cx - 80, room.y0 + 24, 90),
        (room.x0 + 24, room.cy + 80, 0), (room.x1 - 24, room.cy - 80, 180)])
    return [{"type": kind, "x": x, "y": y, "angle": angle}]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--first", type=int, default=2)
    ap.add_argument("--last", type=int, default=16)
    args = ap.parse_args()
    MAPS.mkdir(parents=True, exist_ok=True)
    for n in range(args.first, args.last + 1):
        level = build_level(n, random.Random(1000 + n))
        path = MAPS / f"level{n:02d}.json"
        path.write_text(json.dumps(level, indent=1) + "\n")
        print(f"{path.name}: {level['name']}, {len(level['sectors'])} sectors, "
              f"{len(level['things'])} things")


if __name__ == "__main__":
    main()
