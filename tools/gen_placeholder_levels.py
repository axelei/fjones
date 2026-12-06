#!/usr/bin/env python3
"""Generates placeholder levels into data/maps/.

    python tools/gen_placeholder_levels.py [--first N] [--last N]

Writes level02.json .. level16.json by default (level01 is hand-made).
Each level is a grid of rooms joined along a random spanning tree, so every
room is reachable. A connection is a door, an open corridor, stairs or a
lift depending on the height difference between the rooms. The player
starts in one room and the exit stands in the room farthest from it. Levels
grow with their number, from 2x2 to 5x4 rooms. A fixed seed per level makes
reruns identical.

These are scaffolding to play through the level sequence; replace them with
real maps (same names) at any time.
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
        links.append((parent[cell], cell, kind))

    sectors = []
    for room in rooms.values():
        sectors += room_sectors(room)
    for a, b, kind in links:
        sectors += connector_sectors(rooms[a], rooms[b], kind)

    depth = {start: 0}
    for cell in order[1:]:
        depth[cell] = depth[parent[cell]] + 1
    goal = max(order, key=lambda c: depth[c])
    # The player looks across the start room towards its first exit.
    first = next(b for a, b, _ in links if a == start)
    facing = (first[0] - start[0], first[1] - start[1])
    things = []
    for cell, room in rooms.items():
        things += room_things(room, rng, facing if cell == start else None, cell == goal)

    return {
        "name": NAMES[n - 1] if n <= len(NAMES) else f"Sector {n:02d}",
        "sky": "sky1",
        "sectors": sectors,
        "things": things,
    }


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
    main = {**base, "poly": rect(x0, y0, x1, y1)}
    if holes:
        main["holes"] = holes
    return [main] + extra


def connector_sectors(a, b, kind):
    """Sectors filling the gap between two neighbouring rooms."""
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
                      upper="door1", wall="doortrak"),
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
        things.append({"type": "medkit", "x": room.x0 + c, "y": room.y0 + c})
    elif rng.random() < 0.2 and not is_start and not is_goal:
        things.append({"type": "medkit", "x": room.cx + 64, "y": room.cy + 64})
    return things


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
