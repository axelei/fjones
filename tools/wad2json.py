#!/usr/bin/env python3
"""Converts a Doom-format map (a WAD such as Freedoom's) to a level JSON for mapbuild.py.

    python tools/wad2json.py freedoom2.wad MAP05 -o data/maps/level05.json [--wing 3] [--level 5]
    python tools/wad2json.py freedoom2.wad --list

The geometry is kept as it is: sectors become polygons (outer loops with
holes), heights, light, damage floors, pulsing lights and secrets carry
over, and so do the doors, keycards, switches, lifts, teleporters and
scrolling walls (Doom line specials 1, 26-34, 29, 63..., see SPECIAL below).
Textures and flats are swapped for the nearest of ours, Doom's monsters and
pickups for ours. What can't be converted (walk-over traps, stair builders,
crushers, ...) is left out and listed at the end, so each map needs a look.

Only map data that is free to reuse should be converted: Freedoom's is
BSD-licensed (keep its COPYING and credit the authors in CREDITS.txt).
The original Doom, Doom II and their shareware maps are not free.
"""

import argparse
import json
import math
import re
import struct
import sys
import zlib
from collections import Counter, defaultdict
from pathlib import Path

# --- WAD reading -------------------------------------------------------------


class Wad:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        n, off = struct.unpack_from("<ii", self.data, 4)
        self.lumps = []
        for i in range(n):
            o, s, name = struct.unpack_from("<ii8s", self.data, off + 16 * i)
            self.lumps.append((name.rstrip(b"\0").decode("ascii", "replace"), o, s))

    def maps(self):
        return [n for n, _, _ in self.lumps if re.fullmatch(r"MAP\d\d|E\dM\d", n)]

    def map_lumps(self, name):
        names = [n for n, _, _ in self.lumps]
        i = names.index(name)
        out = {}
        for n, o, s in self.lumps[i + 1:i + 12]:
            if n in ("THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SECTORS"):
                out[n] = self.data[o:o + s]
            elif n in ("SEGS", "SSECTORS", "NODES", "REJECT", "BLOCKMAP", "BEHAVIOR"):
                continue
            else:
                break
        return out


def records(buf, fmt):
    size = struct.calcsize(fmt)
    return [struct.unpack_from(fmt, buf, i * size) for i in range(len(buf) // size)]


def name8(b):
    return b.rstrip(b"\0").decode("ascii", "replace").upper()


# --- what Doom's things and specials become -------------------------------------

THINGS = {
    # monsters
    3004: "zombie", 9: "cop", 3001: "goblin", 3002: "dog", 58: "dog", 3006: "gazer", 3005: "gazer", 71: "gazer",
    3003: "beast", 69: "beast", 65: "cyborg", 66: "charger", 67: "beastgrey", 68: "turretgren", 64: "cyborgred",
    84: "cyborgred", 16: "beastgrey", 7: "beastgrey",
    # weapons and ammo
    2001: "shotgun", 2002: "smg", 2003: "glauncher", 2004: "plasmagun", 2006: "plasmagun", 2007: "clip",
    2008: "shells", 2010: "grenades", 2047: "plasmapack", 17: "plasmapack", 2048: "clip", 2049: "shells",
    2046: "grenades", 8: "clip",
    # health and powerups
    2011: "turkey", 2012: "turkey", 2013: "lifeforce", 83: "lifeforce", 2014: "beer", 2015: "beer",
    2023: "berserker", 2025: "boots", 2018: "armor", 2019: "megaarmor",
    # keys
    5: "bluecard", 13: "redcard", 6: "yellowcard", 38: "redcard", 39: "yellowcard", 40: "bluecard",
    # decoration
    2035: "barrel", 34: "candles", 35: "candles", 48: "column", 30: "column", 31: "column", 32: "column",
    33: "column", 36: "column", 37: "column", 2028: "lamp", 85: "lamp", 86: "lamp", 55: "firebarrel",
    56: "firebarrel", 57: "firebarrel", 44: "firebarrel", 45: "firebarrel", 46: "firebarrel", 70: "firebarrel",
    10: "bones", 12: "bones", 15: "bones", 25: "skeleton", 26: "skeleton", 27: "skeleton", 28: "skullpole",
    29: "skullpole", 53: "skeleton", 54: "oak", 43: "deadtree", 42: "deadtree2", 41: "trashcan",
}
# Doom's pickups and ours that stand where they lay (level["_items"], when converting
# bare): health bonus and armour bonus (the shard) a beer, stimpack and medikit a turkey,
# the two armours our two; the gadgets become treasure.
ITEMS = {
    2014: "beer", 2011: "turkey", 2012: "turkey", 2013: "lifeforce", 83: "lifeforce", 2023: "berserker",
    2025: "boots",
    2015: "beer", 2018: "armor", 2019: "megaarmor", 2022: "bills", 2024: "bills", 2026: "bills", 2045: "bills",
    2007: "clip", 2048: "clip", 8: "clip", 2008: "shells", 2049: "shells", 2010: "grenades", 2046: "grenades",
    2047: "plasmapack", 17: "plasmapack",
    2001: "shotgun", 82: "shotgun", 2002: "smg", 2003: "glauncher", 2004: "plasmagun", 2006: "plasmagun",
}
# Doom's decoration (not monsters or pickups): replaced by our own props when converting bare
DECOR = {2028, 85, 86, 34, 35, 48, 30, 31, 32, 33, 36, 37, 41, 42, 43, 44, 45, 46, 47, 53, 54, 55, 56, 57, 70,
         10, 12, 15, 24, 25, 26, 27, 28, 29, 2035, 72, 63, 59, 60, 61, 62, 49, 50, 51, 52, 73, 74, 75, 76, 77, 78, 79, 80, 81}
SOLID_NAMES = {"column", "barrel", "candles", "lamp", "firebarrel", "skeleton", "skullpole", "oak", "deadtree",
               "deadtree2", "trashcan"}

# line specials: door-like (the sector on the line's back side), keys by colour
DOOR_LINE = {1: None, 31: None, 117: None, 118: None, 26: "blue", 27: "yellow", 28: "red", 32: "blue", 33: "red",
             34: "yellow", 99: "blue", 133: "blue", 134: "red", 135: "red", 136: "yellow", 137: "yellow"}
# of those, the ones opened by hand: Doom ignores their tag
MANUAL_DOOR = {1, 26, 27, 28, 31, 32, 33, 34, 117, 118}
# switch/button lines that open the doors of their tag
DOOR_SWITCH = {29, 63, 61, 103, 111, 112, 114, 115, 116, 133, 134, 135, 136, 137, 99}
# walk-over lines that move doors: the door becomes an ordinary usable one
DOOR_WALK = {2, 3, 4, 16, 75, 76, 86, 90, 105, 106, 107, 108, 109, 110}
LIFT_ANY = {10, 21, 62, 88, 120, 121, 122, 123}
# moving floors: special -> (what sets it off, where the floor goes). Where: down to the
# "lowest" or "highest" neighbour floor ("turbo": 8 above the highest), up to the "next"
# higher floor, to the lowest neighbour "ceiling" ("crush": 8 under it), or "up24"/"up32".
FLOORS = {}
for _how, _to, _specials in (
        ("switch", "lowest", (23, 60)), ("switch", "highest", (102, 45)), ("switch", "turbo", (71, 70)),
        ("switch", "next", (18, 69, 20, 68, 131, 132, 140, 176, 177, 178)), ("switch", "ceiling", (101, 64)),
        ("switch", "crush", (55, 65)), ("switch", "up24", (15, 66)), ("switch", "up32", (14, 67)),
        ("walk", "lowest", (38, 37)), ("walk", "highest", (19,)), ("walk", "turbo", (36,)),
        ("walk", "next", (119, 130, 22)), ("walk", "ceiling", (5,)), ("walk", "crush", (56,)),
        ("walk", "up24", (58, 59)),
        ("rewalk", "lowest", (82, 84)), ("rewalk", "highest", (83,)), ("rewalk", "turbo", (98,)),
        ("rewalk", "next", (128, 129, 95)), ("rewalk", "ceiling", (91,)), ("rewalk", "crush", (94,)),
        ("rewalk", "up24", (92, 93)),
        ("shoot", "ceiling", (24,)), ("shoot", "next", (47,))):
    FLOORS.update({n: (_how, _to) for n in _specials})
# crushers, set off by a switch or by walking over a line
CRUSHERS = {49: "switch", 6: "walk", 25: "walk", 141: "walk", 73: "rewalk", 77: "rewalk"}
# stair builders: (what sets them off, the height of a step)
STAIRS = {7: ("switch", 8), 127: ("switch", 16), 8: ("walk", 8), 100: ("walk", 16)}
SHOOT_DOORS = {46}
# platforms that, once set off, go up and down for good
PLATFORMS = {53: "walk", 87: "rewalk"}
# Boom's conveyors: the tagged floors slide along the line, a quarter of its length
# in eighths of a unit a tic
CONVEYORS = {251, 252, 253}
# monsters whose death moves sectors on the maps that have such an ending:
# map -> {monster: tag}, and what the sectors of each tag then do
DEATHS = {"MAP07": {67: 666, 68: 667}, "MAP32": {72: 666}, "E1M8": {3003: 666}, "E4M6": {16: 666},
          "E4M8": {7: 666}}
DEATH_MOVES = {("MAP07", 666): "lowest", ("MAP07", 667): "up64", ("MAP32", 666): "door",
               ("E1M8", 666): "lowest", ("E4M6", 666): "door", ("E4M8", 666): "lowest"}
MONSTER_IDS = {3004, 9, 3001, 3002, 58, 3006, 3005, 71, 3003, 69, 65, 66, 67, 68, 64, 84, 16, 7, 72}
KEY_IDS = {5: "blue", 40: "blue", 13: "red", 38: "red", 6: "yellow", 39: "yellow"}
BARREL = 2035
# see-through textures on open lines, by name -> our grates (data/sprites/mid_*.png)
GRATE_RULES = [(r"VINE|IVY|MOSS|WEB", "mid_vine"), (r"RAIL|FENCE[0-9]*L|BANIST", "mid_rail"),
               (r"BAR|SPACE|CAGE|JAIL", "mid_bars"), (r"CHAIN|FENCE|WIRE|MESH|NET", "mid_chain"),
               (r"GRAT|GRIL|BRNSMAL|LATT|VENT|MID", "mid_grate")]
# what sets each special off: a "switch" wall, crossing a line ("walk" once, "rewalk"
# every time) or shooting it. Doors and lifts so opened can also still be used.
TRIGGERED = {n: "switch" for n in DOOR_SWITCH | {21, 62, 122, 123}}
TRIGGERED.update({2: "walk", 4: "walk", 108: "walk", 109: "walk", 86: "rewalk", 90: "rewalk", 105: "rewalk",
                  106: "rewalk", 10: "walk", 121: "walk", 88: "rewalk", 120: "rewalk"})
TRIGGERED.update({n: how for n, (how, _) in FLOORS.items()})
TRIGGERED.update({n: how for n, (how, _) in STAIRS.items()})
TRIGGERED.update(CRUSHERS)
TRIGGERED.update({n: "shoot" for n in SHOOT_DOORS})
TRIGGERED.update(PLATFORMS)
TRIGGER_KEYS = ("switch", "button", "walk", "rewalk", "shoot")
TELEPORT = {39, 97}       # 125 and 126 move monsters only: never the player
EXIT_LINE = {11, 51}
EXIT_WALK = {52, 124}
SCROLL_LEFT = {48}


def boom_equivalent(special, tag):
    """Boom's generalized line types folded onto the vanilla ones we know."""
    if 0x3C00 <= special < 0x4000:        # generalized door
        trig = special & 7
        if tag == 0 or trig in (6, 7):    # pushed by hand, whatever the tag
            return 1
        return 2 if trig in (0, 1) else 63
    if 0x3800 <= special < 0x3C00:        # generalized locked door
        lock = (special >> 6) & 7
        colour = 27 if lock in (3, 5) else 28
        return colour if tag == 0 or special & 7 in (6, 7) else 133
    if 0x3400 <= special < 0x3800 and tag:  # generalized lift
        return 62
    if 0x6000 <= special < 0x8000 and tag:  # generalized floor mover: a lift is closest
        return 62
    return special


def sector_effects(special):
    """(damage, pulse, secret) from a Doom sector special."""
    damage = {4: 10, 5: 10, 7: 5, 11: 20, 16: 20}.get(special, 0)
    pulse = {1: 16, 2: 24, 3: 24, 8: 24, 12: 24, 13: 24, 17: 16}.get(special, 0)
    return damage, pulse, special == 9


# --- textures --------------------------------------------------------------------

WALL_RULES = [
    (r"^SW[12]", "tech1"), (r"^DOORRED|^DOORBLU|^M_RDOOR|^REDOPEN", "doorred"), (r"^DOORYEL|^M_YDOOR|^YELMETAL", "dooryel"),
    (r"^DOORTRAK|^DOORSTOP", "doortrak"),
    (r"DOOR|^BIGDOOR|^ZDOOR|^ZELDOOR|^EXITDOOR", "door1"), (r"^STEP", "step1"), (r"^MARB|MARBLE", "marble1"),
    (r"^CRATE|^CRAT", "crates1"), (r"WOOD|^A-MYWOOD|^PANBOOK", "wood1"), (r"^COMP|^COMPUTE|^AQCOMP", "computer1"),
    (r"^LITE|^TEKLITE|^AQLITE", "neon1"), (r"^STAR|^TEK|^PANEL|^SPACEW|^MODWALL|^AQPANL|^AQSECT|^AQTRIM|^SHAWN|^MOD", "tech1"),
    (r"^BRICK|^BIGBRIK|^BRN|^BROWN|^BRONZE|^A-BR|^AQBRIK|^A-PBR|^BSTONE|^REDWALL|^ROCKRED", "brick1"),
    (r"^PIPE|^SUPPORT|^AQPIPE|^AQSUPP|^SLOPPY|^EGSUPRT", "pipes1"),
    (r"^METAL|^SILVER|^SKINMET|^AQMETL|^BTNT|^GRAYWARN|^GRAYDANG|^TY", "metal1"),
    (r"^CEMENT|^GRAY|^AQCONC|^A-CONC|^STUCCO|^LONGWALL|^ASPHALT|^BIGWALL", "concrete1"),
    (r"^TANROCK|^AROCK|^ROCK|^CAVERN|^A-.*ROCK|^A-ROCK|^A-MOS|^A-MUD|^SP_ROCK|^AQDIRT", "cave1"),
    (r"^STONE|^GSTONE|^GST|^ASHWALL|^BLAKWAL|^SKIN|^SK|^ICK|^ZZZ|^SP_FACE|^DBRAIN|^SLAD|^FIRE|^SKUL|^STONW|^ESPI", "stone1"),
]
FLAT_RULES = [
    (r"^F_SKY", "sky"), (r"^NUKAGE|^SLIME[0-9]{2}", "slime1"), (r"^LAVA", "lava1"), (r"^BLOOD", "hotrock1"),
    (r"^FWATER|^SWATER|^AQF", "sludge1"), (r"^GRASS", "grass1"), (r"^RROCK|^GRNROCK|^SFLR|^DIRT", "dirt1"),
    (r"^TLITE|^GRNLITE|^CEIL1_2|^CEIL3_4|^CEIL4_1", "lightpnl"), (r"^FCGRATE|^GATE", "grate1"),
    (r"^STEP", "concflr"),
]


def pick(rules, name, fallback):
    for pat, ours in rules:
        if re.search(pat, name):
            return ours
    return fallback


def game_palette(data_dir):
    """Our palette, for a WAD that doesn't bring one."""
    return (data_dir / "palette.pal").read_bytes()[:768]


# --- geometry ----------------------------------------------------------------------

def signed_area(loop):
    s = 0
    for i in range(len(loop)):
        x1, y1 = loop[i]
        x2, y2 = loop[(i + 1) % len(loop)]
        s += x1 * y2 - x2 * y1
    return s / 2


def inside(pt, loop):
    x, y = pt
    c = False
    for i in range(len(loop)):
        x1, y1 = loop[i]
        x2, y2 = loop[(i + 1) % len(loop)]
        if (y1 > y) != (y2 > y) and x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
            c = not c
    return c


def trace_loops(edges, verts):
    """edges: [(a, b, key)], vertex indices; returns (loops of (a, b, key) lists, broken)."""
    out = defaultdict(list)
    for e in edges:
        out[e[0]].append(e)
    used, loops, broken = set(), [], False
    for start in edges:
        if id(start) in used:
            continue
        loop, e = [], start
        while True:
            used.add(id(e))
            loop.append(e)
            b = e[1]
            cands = [c for c in out[b] if id(c) not in used]
            if not cands:
                break
            if len(cands) > 1:
                dx, dy = verts[b][0] - verts[e[0]][0], verts[b][1] - verts[e[0]][1]

                def turn(c):
                    ex, ey = verts[c[1]][0] - verts[b][0], verts[c[1]][1] - verts[b][1]
                    return math.atan2(dx * ey - dy * ex, dx * ex + dy * ey)
                e = min(cands, key=turn)
            else:
                e = cands[0]
            if e is start:
                break
        if loop[-1][1] == loop[0][0] and len(loop) >= 3:
            loops.append(loop)
        else:
            broken = True
    return loops, broken


# --- the conversion -------------------------------------------------------------------

def convert(wad, mapname, palette, level_name, report, bare=False, own_art=None):
    """own_art: a data directory; the WAD's own textures and floors that the map uses
    are written there and used (tools/wadtex.py; check the WAD's license first)."""
    lumps = wad.map_lumps(mapname)
    verts = [(x, y) for x, y in records(lumps["VERTEXES"], "<hh")]
    sectors = records(lumps["SECTORS"], "<hh8s8shhh")
    sides = records(lumps["SIDEDEFS"], "<hh8s8s8sh")
    lines = records(lumps["LINEDEFS"], "<hhhhhhh")
    things = records(lumps["THINGS"], "<hhhhh")

    walls, floors, ceils = palette["walls"], palette["floors"], palette["ceils"]
    props = palette.get("props", [])

    own_walls, own_flats = {}, {}
    if own_art:
        import wadtex
        wall_use = Counter(name8(sd[i]) for sd in sides for i in (2, 3, 4))
        # (see-through middle textures are grates, ours: only walls and steps count)
        for line in lines:
            if line[6] != -1:
                for sd in (line[5], line[6]):
                    if sd != -1:
                        wall_use.subtract([name8(sides[sd][4])])
        flat_use = Counter(name8(s[i]) for s in sectors for i in (2, 3))
        own_walls, own_flats = wadtex.convert(wad, +wall_use, flat_use, own_art, game_palette(own_art))
        report["own textures"] = len(own_walls)
        report["own floors"] = len(own_flats)

    def wall_tex(name, salt=0):
        if name in ("-", "") or name.startswith("-"):
            return None
        if name in own_walls:
            return own_walls[name]
        fb = walls[zlib.crc32(name.encode()) % len(walls)]
        return pick(WALL_RULES, name, fb)

    def flat_tex(name, ceiling):
        pool = ceils if ceiling else floors
        if name in own_flats:
            return own_flats[name]
        if not ceiling and name.upper().startswith("F_SKY"):
            return floors[0]       # no sky underfoot
        return pick(FLAT_RULES, name, pool[zlib.crc32(name.encode()) % len(pool)])

    # line specials -> what each tagged / door sector becomes
    door_sectors = {}      # sector -> lock
    remote_doors = set()   # sectors opened from switches
    hand_doors = set()     # sectors also (or only) opened by using them
    face_doors = {}        # sectors whose own face is a switch -> lock
    lift_sectors = set()
    floor_sectors = {}     # sector -> where its floor goes (see FLOORS)
    stairs = {}            # sector -> (height it rises to, the trigger's tag)
    crushers = set()
    platforms = set()
    conveyors = {}         # sector -> scroll [x, y]
    tele_tags = set()
    unhandled = Counter()
    tags_in_use = set()
    sec_of = lambda sd: sides[sd][5]
    tagged = defaultdict(list)
    for i, s in enumerate(sectors):
        if s[6]:
            tagged[s[6]].append(i)
    def build_stairs(tag, step):
        """From each tagged sector on through the neighbours with the same floor picture,
        each (across a line facing away from the last) a step higher than the one before."""
        for first in tagged.get(tag, []):
            si, height = first, sectors[first][0] + step
            while si is not None and si not in stairs:
                stairs[si] = (height, tag)
                height += step
                nxt = None
                for line in lines:
                    right, left = line[5], line[6]
                    if right == -1 or left == -1 or sides[right][5] != si:
                        continue
                    other = sides[left][5]
                    if other != si and other not in stairs and sectors[other][2] == sectors[si][2]:
                        nxt = other
                        break
                si = nxt

    for v1, v2, flags, special, tag, right, left in lines:
        if not special:
            continue
        special = boom_equivalent(special, tag)
        # a switch on a door's own face: pressing the door opens it, from that side in
        # Doom, from either side here (our switches are solid walls only)
        if special in DOOR_SWITCH - {116} and tag and right != -1 and left != -1:
            for s in (sec_of(right), sec_of(left)):
                if s in tagged.get(tag, []):
                    face_doors[s] = DOOR_LINE.get(special) or face_doors.get(s)
        if special in MANUAL_DOOR:
            if left != -1 and left < len(sides):
                s = sec_of(left)
                hand_doors.add(s)
                door_sectors[s] = DOOR_LINE[special] or door_sectors.get(s)
        elif special in SHOOT_DOORS and tag:
            for s in tagged.get(tag, []):
                remote_doors.add(s)
                door_sectors.setdefault(s, None)
            tags_in_use.add(tag)
        elif special in DOOR_LINE and tag:
            for s in tagged.get(tag, []):
                remote_doors.add(s)
                door_sectors.setdefault(s, None)   # a switch works it: no card needed
            tags_in_use.add(tag)
        elif special in DOOR_SWITCH and tag:
            for s in tagged.get(tag, []):
                remote_doors.add(s)
                door_sectors.setdefault(s, None)
            tags_in_use.add(tag)
        elif special in DOOR_WALK and tag:
            for s in tagged.get(tag, []):
                door_sectors.setdefault(s, None)
        elif special in LIFT_ANY and tag:
            lift_sectors.update(tagged.get(tag, []))
            tags_in_use.add(tag)
        elif special in FLOORS and tag and right != -1:
            for s in tagged.get(tag, []):
                floor_sectors.setdefault(s, FLOORS[special][1])
            tags_in_use.add(tag)
        elif special in CRUSHERS and tag:
            crushers.update(tagged.get(tag, []))
            tags_in_use.add(tag)
        elif special in STAIRS and tag:
            build_stairs(tag, STAIRS[special][1])
            tags_in_use.add(tag)
        elif special in PLATFORMS and tag:
            platforms.update(tagged.get(tag, []))
            tags_in_use.add(tag)
        elif special in CONVEYORS and tag:
            dx, dy = verts[v2][0] - verts[v1][0], verts[v2][1] - verts[v1][1]
            for s in tagged.get(tag, []):
                conveyors[s] = [max(-127, min(127, int(dx / 4))), max(-127, min(127, int(dy / 4)))]
        elif special in TELEPORT or special in EXIT_LINE or special in EXIT_WALK or special in SCROLL_LEFT:
            pass
        else:
            unhandled[special] += 1
    # endings set off by killing certain monsters
    deaths = {}
    present = {t[3] for t in things if t[4] & 0x02 and not t[4] & 0x10}
    for monster, tag in DEATHS.get(mapname, {}).items():
        if monster in present and tagged.get(tag):
            deaths[monster] = tag
            tags_in_use.add(tag)
            for s in tagged[tag]:
                if DEATH_MOVES[(mapname, tag)] == "door":
                    remote_doors.add(s)
                    door_sectors.setdefault(s, None)
                else:
                    floor_sectors.setdefault(s, DEATH_MOVES[(mapname, tag)])

    for s, lock in face_doors.items():
        hand_doors.add(s)
        door_sectors[s] = lock or door_sectors.get(s)
    remote_doors -= hand_doors   # a switch that also works them still does

    def grate(name):
        if name in ("-", ""):
            return None
        return pick(GRATE_RULES, name, "mid_bars")

    free = []              # lines inside one sector that still do something

    # edges per sector
    sec_edges = defaultdict(list)
    for li, (v1, v2, flags, special, tag, right, left) in enumerate(lines):
        if v1 == v2 or right == -1:
            continue
        rs = sec_of(right)
        ls = sec_of(left) if left != -1 else None
        if rs == ls:
            # no edge of a room: kept apart if it is a trigger, a teleporter, a grate or a fence
            fl = {"a": list(verts[v1]), "b": list(verts[v2])}
            if TRIGGERED.get(special) in ("walk", "rewalk", "shoot") and tag:
                fl[TRIGGERED[special]] = tag
            elif special in TELEPORT and tag:
                fl["teleport"] = tag
            mid = grate(name8(sides[right][4]))
            if mid:
                fl["mid"] = mid
            if flags & 0x01:
                fl["block"] = True
            elif flags & 0x02:
                fl["blockmonsters"] = True
            if len(fl) > 2:
                free.append(fl)
            continue
        sec_edges[rs].append((v1, v2, (li, right, left, False)))
        if ls is not None:
            sec_edges[ls].append((v2, v1, (li, left, right, True)))

    def neighbour_ceils(si):
        out = []
        for (_, _, (li, mine, theirs, _)) in sec_edges[si]:
            if theirs != -1:
                out.append(sectors[sec_of(theirs)][1])
        return out

    def raise_target(si, floor_h):
        """The higher floor along most of the sector's border (not a sliver's)."""
        run = defaultdict(float)
        for (a, b, (li, m, t, _)) in sec_edges[si]:
            if t != -1 and sectors[sec_of(t)][0] > floor_h:
                run[sectors[sec_of(t)][0]] += math.hypot(verts[b][0] - verts[a][0], verts[b][1] - verts[a][1])
        return max(run, key=lambda f: (run[f], -f)) if run else None

    def neighbour_floors(si):
        return [sectors[sec_of(t)][0] for (_, _, (li, m, t, _)) in sec_edges[si] if t != -1]

    def floor_target(si, where, floor_h, ceil_h):
        """Where a moving floor goes, or None if it would not move."""
        around = neighbour_floors(si)
        lows = [f for f in around if f < floor_h]
        if where in ("lowest", "highest", "turbo"):
            if where != "lowest" and around:
                top = max(around) + (8 if where == "turbo" else 0)
                if top < floor_h:
                    return top
            return min(lows) if lows else floor_h - 64
        if where == "next":
            to = raise_target(si, floor_h)
        elif where.startswith("up"):
            to = floor_h + int(where[2:])
        else:
            ceils = [c for c in neighbour_ceils(si) if c > floor_h]
            to = min(ceils + [ceil_h]) - (8 if where == "crush" else 0)
        return to if to is not None and floor_h < to <= ceil_h else None

    out_sectors, dropped = [], []
    tele_dest_sectors = set()
    for t in things:
        if t[3] == 14:
            tele_dest_sectors.add(t)
    # which sector each thing is in (for teleport destinations): filled below with the polygons

    for si in sorted(sec_edges):
        floor_h, ceil_h, fl, cl, light, special, tag = sectors[si]
        loops, broken = trace_loops(sec_edges[si], verts)
        if broken or not loops:
            dropped.append(si)
            report["broken sectors"] += 1
            continue
        polys = []
        for loop in loops:
            pts = []
            for (a, b, (li, mine, theirs, flipped)) in loop:
                v1, v2, flags, lspecial, ltag, right, left = lines[li]
                sd = sides[mine]
                attrs = {}
                tex_hi, tex_lo, tex_mid = name8(sd[2]), name8(sd[3]), name8(sd[4])
                if theirs == -1:
                    t = wall_tex(tex_mid)
                    if t:
                        attrs["tex"] = t
                else:
                    for key, nm in (("upper", tex_hi), ("lower", tex_lo)):
                        t = wall_tex(nm)
                        if t:
                            attrs[key] = t
                    if grate(tex_mid):
                        attrs["mid"] = grate(tex_mid)
                    if flags & 0x01:
                        attrs["block"] = True
                    elif flags & 0x02:
                        attrs["blockmonsters"] = True
                if sd[0]:
                    attrs["xoff"] = max(-30000, min(30000, sd[0]))
                if sd[1]:
                    attrs["yoff"] = max(-30000, min(30000, sd[1]))
                if flags & 0x08:
                    attrs["unpeg_upper"] = True
                if flags & 0x10:
                    attrs["unpeg_lower"] = True
                if lspecial in TELEPORT and ltag:
                    if not flipped:                  # it works from the front side only
                        attrs["teleport"] = ltag
                        tags_in_use.add(ltag)
                elif lspecial in SCROLL_LEFT:
                    attrs["scroll"] = [8, 0]
                elif lspecial in TRIGGERED and ltag and not flipped:
                    how = TRIGGERED[lspecial]
                    moves = lspecial in STAIRS or any(
                        s in door_sectors or s in lift_sectors or s in floor_sectors or s in crushers
                        or s in platforms for s in tagged.get(ltag, []))
                    # switches are solid walls, walk-over lines open ones
                    fits = theirs == -1 if how == "switch" else how == "shoot" or theirs != -1
                    if moves and fits:
                        attrs[how] = ltag
                if lspecial in (EXIT_LINE | EXIT_WALK) and not flipped:
                    attrs["_exit"] = lspecial
                pts.append((verts[a], attrs))
            polys.append(pts)
        areas = [signed_area([p[0] for p in pts]) for pts in polys]
        outers = [i for i, a in enumerate(areas) if a < 0]
        holes = [i for i, a in enumerate(areas) if a > 0]
        if not outers:
            report["sectors with no outer loop"] += 1
            continue
        sp_damage, sp_pulse, sp_secret = sector_effects(special)
        for oi in outers:
            outer = [p[0] for p in polys[oi]]
            sec = {"_doom": si, "floor": floor_h, "ceil": ceil_h,
                   "floortex": flat_tex(name8(fl), False),
                   "light": max(0, min(255, light))}
            ct = flat_tex(name8(cl), True)
            sec["ceiltex"] = ct
            if sp_damage:
                sec["damage"] = sp_damage
            if sp_pulse:
                sec["pulse"] = sp_pulse
            if sp_secret:
                sec["secret"] = True
            if si in conveyors and conveyors[si] != [0, 0]:
                sec["scroll"] = conveyors[si]
            around = neighbour_floors(si) + [floor_h]
            lock = door_sectors.get(si)
            if si in door_sectors:
                nc = [c for c in neighbour_ceils(si) if c > floor_h]
                sec.update(type="door", ceil=min(nc) if nc else max(ceil_h, floor_h + 96))
                if si in remote_doors:
                    sec["remote"] = True
                if si in face_doors:
                    sec["_face"] = True      # for populate.py: not a secret door
                if lock:
                    sec["lock"] = lock
                if tag:
                    sec["tag"] = tag
            elif si in lift_sectors:
                sec["type"] = "lift"
                if tag:
                    sec["tag"] = tag
            elif si in stairs and stairs[si][0] <= ceil_h:
                sec.update(type="floor", to=stairs[si][0], tag=stairs[si][1])
            elif si in floor_sectors and floor_target(si, floor_sectors[si], floor_h, ceil_h) is not None:
                sec.update(type="floor", to=floor_target(si, floor_sectors[si], floor_h, ceil_h), tag=tag)
            elif si in platforms and min(around) < min(max(around), ceil_h):
                low, high = min(around), min(max(around), ceil_h)
                sec.update(type="floor", to=low if floor_h > low else high, tag=tag, cycle=True, remote=True)
            elif si in crushers and ceil_h > floor_h + 8:
                sec.update(type="ceiling", to=floor_h + 8, tag=tag, cycle=True, remote=True)
            elif tag and tag in tags_in_use:
                sec["tag"] = tag
            else:
                for t in things:
                    pass
            if tag and "tag" not in sec and tag in {t[4] for t in lines if t[3] in TELEPORT}:
                sec["tag"] = tag
            if special == 11:                       # a floor that ends the level
                sec["_end"] = True
            sec["poly"] = [[p[0][0], p[0][1], p[1]] if p[1] else [p[0][0], p[0][1]] for p in polys[oi]]
            hs = []
            for hi in holes:
                if inside(polys[hi][0][0], outer):
                    hs.append([[p[0][0], p[0][1], p[1]] if p[1] else [p[0][0], p[0][1]] for p in polys[hi]])
            if hs:
                sec["holes"] = hs
            out_sectors.append(sec)

    # a switch or teleporter line whose sectors were all dropped is a plain wall
    live = {s.get("tag") for s in out_sectors if s.get("tag")}
    for s in out_sectors:
        for ring in [s["poly"]] + s.get("holes", []):
            for p in ring:
                if len(p) > 2:
                    for k in TRIGGER_KEYS + ("teleport",):
                        if k in p[2] and p[2][k] not in live:
                            del p[2][k]

    # exits placed on switch walls / walk-over lines (an exit thing next to the wall)
    out_things = []
    kept_tags = {s.get("tag") for s in out_sectors if s.get("tag")}

    def sector_at(x, y):
        for s in out_sectors:
            if inside((x, y), [(p[0], p[1]) for p in s["poly"]]) and not any(
                    inside((x, y), [(p[0], p[1]) for p in h]) for h in s.get("holes", [])):
                return s
        return None

    start = None
    items = []
    monsters, keys = [], []
    skipped = Counter()
    for x, y, angle, typ, flags in things:
        if flags & 0x10 or not flags & 0x02:   # multiplayer only; not on medium
            continue
        if typ == 1:
            start = {"type": "player", "x": x, "y": y, "angle": angle}
            continue
        if typ in (2, 3, 4, 11):
            continue
        if typ == 14:
            out_things.append({"type": "teleportdest", "x": x, "y": y, "angle": angle})
            continue
        if bare:
            # decoration stays, swapped for our props (barrels stay barrels); pickups,
            # monsters and keys are noted for populate.py
            if typ == BARREL:
                out_things.append({"type": "barrel", "x": x, "y": y})
                continue
            if typ in MONSTER_IDS:
                m = {"type": THINGS.get(typ, "zombie"), "x": x, "y": y, "angle": angle}
                if typ in deaths:
                    m["tag"] = deaths[typ]
                monsters.append(m)
                continue
            if typ in KEY_IDS:
                keys.append({"color": KEY_IDS[typ], "x": x, "y": y})
                continue
            if typ in ITEMS:
                items.append({"type": ITEMS[typ], "x": x, "y": y})
            if typ in DECOR and props:
                out_things.append({"type": props[typ % len(props)], "x": x, "y": y})
            elif typ not in DECOR and typ not in THINGS and typ not in ITEMS:
                skipped[typ] += 1
            continue
        ours = THINGS.get(typ)
        if not ours:
            skipped[typ] += 1
            continue
        th = {"type": ours, "x": x, "y": y}
        if ours not in SOLID_NAMES and ours != "bones":
            th["angle"] = angle
        out_things.append(th)
    # where the map itself ends: in front of each exit switch, on each exit line, and
    # in the sectors whose floor ends the level. (x, y) is on the line's front side,
    # (bx, by) behind it.
    exits = []
    for s in out_sectors:
        for ring in [s["poly"]] + s.get("holes", []):
            for i, p in enumerate(ring):
                special = p[2].pop("_exit", None) if len(p) > 2 else None
                if special:
                    q = ring[(i + 1) % len(ring)]
                    mx, my = (p[0] + q[0]) / 2, (p[1] + q[1]) / 2
                    ex, ey = q[0] - p[0], q[1] - p[1]
                    ln = math.hypot(ex, ey) or 1
                    # the sector is on the right of the edge: step that way
                    dx, dy = ey / ln * 24, -ex / ln * 24
                    exits.append({"x": int(mx + dx), "y": int(my + dy), "bx": int(mx - dx), "by": int(my - dy),
                                  "walk": special in EXIT_WALK, "secret": special in (51, 124)})
    for s in out_sectors:
        if s.pop("_end", None):
            xs = [p[0] for p in s["poly"]]
            ys = [p[1] for p in s["poly"]]
            x, y = sum(xs) // len(xs), sum(ys) // len(ys)
            if sector_at(x, y) is s:
                exits.append({"x": x, "y": y, "bx": x, "by": y, "walk": True, "secret": False})
    if not bare:
        out_things += [{"type": "exit", "x": e["x"], "y": e["y"]} for e in exits if not e["walk"]]
    for s in out_sectors:
        for ring in [s["poly"]] + s.get("holes", []):
            for p in ring:
                if len(p) > 2:
                    p[2].pop("_exit", None)
                    if not p[2]:
                        del p[2]
    if start is None:
        raise SystemExit(f"{mapname}: no player 1 start")
    if not bare and not any(t["type"] == "exit" for t in out_things):
        # an exit in the middle of the room farthest from the start
        far = max(out_sectors, key=lambda s: math.hypot(s["poly"][0][0] - start["x"], s["poly"][0][1] - start["y"]))
        xs = [p[0] for p in far["poly"]]
        ys = [p[1] for p in far["poly"]]
        out_things.append({"type": "exit", "x": sum(xs) // len(xs), "y": sum(ys) // len(ys)})
        report["exit placed by hand"] += 1
    out_things.insert(0, start)
    for s in out_sectors:
        s.pop("_doom", None)
    report["unconverted line specials"] = dict(unhandled)
    report["things without an equivalent"] = dict(skipped)
    return {"name": level_name, "sky": palette["sky"],
            "defaults": {"floortex": "floor1", "ceiltex": "ceil1", "wall": "concrete1", "light": 160},
            "sectors": out_sectors, "things": out_things, **({"lines": free} if free else {}),
            **({"_exits": exits, "_items": items, "_monsters": monsters, "_keys": keys} if bare else {})}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wad")
    ap.add_argument("map", nargs="?")
    ap.add_argument("-o", "--out")
    ap.add_argument("--wing", type=int, default=1, help="look: which of the eight wings' textures to prefer")
    ap.add_argument("--name", default=None, help="the level's name")
    ap.add_argument("--bare", action="store_true", help="no monsters, pickups or keys: only geometry, specials and decoration")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    wad = Wad(args.wad)
    if args.list or not args.map:
        print(" ".join(wad.maps()))
        return
    sys.path.insert(0, str(Path(__file__).parent / "levelgen"))
    import themes
    w = themes.WINGS[args.wing - 1]
    palette = dict(walls=w["walls"], floors=w["floors"], ceils=w["ceils"], sky=w["sky"],
                   props=[p[0] for p in w["props"] if p[0] not in ("tv", "micstand", "guitar", "drums")])
    report = Counter()
    level = convert(wad, args.map.upper(), palette, args.name or args.map.upper(), report, args.bare)
    out = Path(args.out) if args.out else Path(args.map.lower() + ".json")
    out.write_text(json.dumps(level, separators=(",", ":")))
    print(f"{out}: {len(level['sectors'])} sectors, {len(level['things'])} things")
    for k, v in report.items():
        if v:
            print(f"  {k}: {v}")


if __name__ == "__main__":
    main()
