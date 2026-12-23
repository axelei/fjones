#!/usr/bin/env python3
"""Converts a Doom-format map (a WAD such as Freedoom's) to a level JSON for mapbuild.py.

    python tools/wad2json.py freedoom2.wad MAP05 -o data/maps/level05.json [--wing 3] [--level 5]
    python tools/wad2json.py freedoom2.wad --list

The geometry is kept as it is: sectors become polygons (outer loops with
holes), heights, light, damage floors, pulsing lights and secrets carry
over, and so do the doors, keycards, switches, lifts, teleporters and
scrolling walls: every line type that moves something keeps what it does and
the key it needs (see "line types" below). Textures and flats are swapped for
the nearest of ours, Doom's monsters and pickups for ours. The few line types
we don't have are left out and listed at the end.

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
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[0]))
import mapfmt  # noqa: E402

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

# --- line types ----------------------------------------------------------------------
# Doors opened by hand: they work the sector behind the line, whatever its tag.
MANUAL_DOOR = {1: None, 31: None, 117: None, 118: None, 26: "blue", 27: "yellow", 28: "red", 32: "blue",
               33: "red", 34: "yellow"}

# Everything else works the sectors of its tag. What sets it off: a "switch" (once) or
# "button" (again and again) the player uses, a line walked over ("walk" once, "rewalk"
# every time), or "shoot". What it does: the actions of mapbuild.py.
# action: (switch, button, walk, rewalk, shoot) line types
_TABLE = {
    "door":             ((29,), (63,), (4,), (90,), ()),
    "door_fast":        ((111,), (114,), (108,), (105,), ()),
    "door_open":        ((103,), (61,), (2,), (86,), (46,)),
    "door_open_fast":   ((112,), (115,), (109,), (106,), ()),
    "door_close":       ((50,), (42,), (3,), (75,), ()),
    "door_close_fast":  ((113,), (116,), (110,), (107,), ()),
    "door_awhile":      ((175,), (196,), (16,), (76,), ()),
    "lift":             ((21,), (62,), (10,), (88,), ()),
    "lift_fast":        ((122,), (123,), (121,), (120,), ()),
    "floor_lowest":     ((23,), (60,), (38, 37), (82, 84), ()),
    "floor_highest":    ((102,), (45,), (19,), (83,), ()),
    "floor_turbo_fast": ((71,), (70,), (36,), (98,), ()),
    "floor_next":       ((18, 20), (69, 68, 176), (119, 22), (128, 95), (47,)),
    "floor_next_fast":  ((131,), (132,), (130,), (129,), ()),
    "floor_ceiling":    ((101,), (64,), (5,), (91,), (24,)),
    "floor_crush":      ((55,), (65,), (56,), (94,), ()),
    "floor_up24":       ((15,), (66,), (58, 59), (92, 93), ()),
    "floor_up32":       ((14,), (67,), (), (), ()),
    "floor_up512":      ((140,), (178,), (), (), ()),
    "ceiling_highest":  ((), (166,), (40,), (151,), ()),
    "ceiling_floor":    ((41,), (43,), (), (), ()),
    "ceiling_crush":    ((), (), (44,), (72,), ()),
    "crusher_start":    ((49,), (), (6, 25, 141), (73, 77), ()),
    "crusher_stop":     ((), (), (57,), (74,), ()),
    "platform_start":   ((), (), (53,), (87,), ()),
    "platform_stop":    ((), (), (54,), (89,), ()),
    "light_off":        ((), (139,), (35,), (79,), ()),
    "light_on":         ((), (138,), (13,), (81,), ()),
    "light_brightest":  ((), (), (12,), (80,), ()),
    "light_darkest":    ((), (), (104,), (), ()),
    "floor_prev":       ((221,), (222,), (219,), (220,), ()),
    "donut":            ((9,), (), (), (), ()),
    "teleport":         ((209,), (210,), (), (), ()),   # Boom: silent, from a switch
}
TRIGGER_KEYS = ("switch", "button", "walk", "rewalk", "shoot")
ACTIONS = {n: (trigger, action, None) for action, by_trigger in _TABLE.items()
           for trigger, numbers in zip(TRIGGER_KEYS, by_trigger) for n in numbers}
# switches that need a card
ACTIONS.update({n: (trigger, "door_open_fast", lock) for n, trigger, lock in (
    (133, "switch", "blue"), (135, "switch", "red"), (137, "switch", "yellow"),
    (99, "button", "blue"), (134, "button", "red"), (136, "button", "yellow"))})
# stair builders: (what sets them off, the height of a step)
STAIRS = {7: ("switch", 8), 127: ("switch", 16), 8: ("walk", 8), 100: ("walk", 16)}
TELEPORT = {39, 97}
MONSTER_TELEPORT = {125: "monsterteleport_once", 126: "monsterteleport"}
TELEPORT_KEYS = ("teleport", "monsterteleport", "monsterteleport_once")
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
# What a middle texture on a two-sided line is, by name: a real barrier ("solid": made to
# block whether or not the map's author ticked "impassable"), meant to be walked through
# ("keep"), or neither (a poster, a laser, a waterfall: no fence is drawn). A line the map
# does mark impassable is a fence whatever the texture. tools/levelgen/fences.py does the
# same for levels already made.
FENCE_KEEP = re.compile(r"VINE|IVY|MOSS|WEB|WIRES")
FENCE_SOLID = re.compile(r"BAR|SPACE|CAGE|JAIL|CHAIN|FENC|WIRE|MESH|NET|GRAT|GRIL|BRNSMAL|BRNBIG|LATT|"
                         r"VENT|MID|RAIL|METALRAI|BANIST|BROWNP[67]|ADEL_S04|DBP_C103|WINDOW|COMPWIN|STEPTOP")


def fence_kind(name):
    name = name.upper()
    if FENCE_KEEP.search(name):
        return "keep"
    return "solid" if FENCE_SOLID.search(name) else "remove"


EXIT_LINE = {11, 51}
EXIT_WALK = {52, 124}
SCROLL = {48: [8, 0], 85: [-8, 0]}


def line_type(special):
    """What a Doom (or Boom) line type does: ("door", lock) opened by hand,
    ("action", trigger, action, lock), ("stairs", trigger, step), or None."""
    if special in MANUAL_DOOR:
        return ("door", MANUAL_DOOR[special])
    if special in ACTIONS:
        return ("action",) + ACTIONS[special]
    if special in STAIRS:
        return ("stairs",) + STAIRS[special]
    if special < 0x2F80 or special >= 0x8000:
        return None
    # Boom's generalized types, put together from bits
    how = ("walk", "rewalk", "switch", "button", "shoot", "shoot", None, None)[special & 7]
    quick = "_fast" if (special >> 3) & 3 >= 2 else ""
    if 0x3C00 <= special < 0x4000:                        # door
        if how is None:
            return ("door", None)
        action = ("door", "door_open", "door_awhile", "door_close")[(special >> 5) & 3]
        return ("action", how, action + quick, None)
    if 0x3800 <= special < 0x3C00:                        # locked door
        which = (special >> 6) & 7
        lock = {1: "red", 4: "red", 2: "blue", 5: "blue", 3: "yellow", 6: "yellow"}.get(which, "red")
        if how is None:
            return ("door", lock)
        return ("action", how, ("door", "door_open")[(special >> 5) & 1] + quick, lock)
    if how is None:
        return None
    if 0x3400 <= special < 0x3800:
        return ("action", how, "lift" + quick, None)
    if 0x3000 <= special < 0x3400:
        return ("stairs", how, (4, 8, 16, 24)[(special >> 6) & 3])
    if special < 0x3000:
        return ("action", how, "crusher_start", None)
    up = bool(special & 0x40)
    if 0x6000 <= special < 0x8000:                        # floor
        target = (special >> 7) & 7
        action = ("floor_highest", "floor_lowest", "floor_next", "floor_ceiling", "floor_ceiling",
                  "floor_next" if up else "floor_prev", "floor_up24" if up else "floor_lowest",
                  "floor_up32" if up else "floor_lowest")[target]
        return ("action", how, action + quick, None)
    return ("action", how, ("ceiling_highest" if up else "ceiling_floor") + quick, None)


# Boom: silent teleports, walked over; teleports from line to line (True: coming out turned
# round); and the "transfers", which give the tagged sectors something of the line's
SILENT_TELEPORT = {207, 208}
LINE_TELEPORT = {243: False, 244: False, 262: True, 263: True, 264: True, 265: True, 266: False, 267: False}
# ...those of them that only monsters use, once or again and again; and the silent ones to a pad
MONSTER_LINE_TELEPORT = {264: "once", 265: "again", 266: "once", 267: "again"}
MONSTER_SILENT = {268: "monsterteleport_once", 269: "monsterteleport"}
TRANSFERS = {223: "friction", 224: "wind", 225: "current", 226: "push", 242: "water", 260: "translucent",
             271: "sky"}
# Doom's line flags that are only flags
LINE_FLAGS = ((0x20, "secretline"), (0x40, "soundblock"), (0x80, "nomap"), (0x100, "premapped"))


def sector_effects(special):
    """What a sector special does, as sector keys (Boom's generalized bits too)."""
    out = {}
    base = special & 31 if special >= 32 else special
    damage = {4: 10, 5: 10, 7: 5, 11: 20, 16: 20}.get(base, 0)
    if special >= 32:
        damage = damage or (0, 5, 10, 20)[(special >> 5) & 3]
    if damage:
        out["damage"] = damage
    fx = {1: "blink", 2: "strobe_fast", 3: "strobe_slow", 4: "strobe_fast", 12: "sync_slow", 13: "sync_fast",
          17: "fire"}.get(base)
    if fx:
        out["effect"] = fx
    if base == 8:
        out["pulse"] = 24
    if base == 9 or special >= 32 and special & 128:
        out["secret"] = True
    for number, key in ((10, "close30"), (11, "endhurt"), (14, "open300")):
        if base == number:
            out[key] = True
    return out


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

def convert(wad, mapname, palette, level_name, report, bare=False, own_art=None, deathmatch=False):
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

    # line types -> what each door, lift and tagged sector becomes
    door_sectors = {}      # sector -> lock
    hand_doors = set()     # opened by using them; the other doors only by switches and triggers
    lifts = set()          # sectors a lift line works
    others = set()         # sectors something else moves
    death_floors = {}      # sector -> where its floor goes when the monsters die
    stairs = {}            # sector -> (height it rises to, the trigger's tag)
    conveyors = {}         # sector -> scroll [x, y]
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
        kind = line_type(special)
        if kind and kind[0] == "door":
            if left != -1 and left < len(sides):
                si = sec_of(left)
                hand_doors.add(si)
                door_sectors[si] = kind[1] or door_sectors.get(si)
        elif kind and kind[0] == "action" and tag:
            tags_in_use.add(tag)
            action = kind[2]
            for si in tagged.get(tag, []):
                if action.startswith("door"):
                    if sectors[si][1] <= sectors[si][0]:       # shut: a door; open ones just close
                        door_sectors.setdefault(si, None)
                elif action.startswith("lift"):
                    lifts.add(si)
                elif not action.startswith("light") and action != "teleport":
                    others.add(si)
        elif kind and kind[0] == "stairs" and tag:
            build_stairs(tag, kind[2])
            tags_in_use.add(tag)
        elif special in CONVEYORS and tag:
            dx, dy = verts[v2][0] - verts[v1][0], verts[v2][1] - verts[v1][1]
            for si in tagged.get(tag, []):
                conveyors[si] = [max(-127, min(127, int(dx / 4))), max(-127, min(127, int(dy / 4)))]
        elif special in TELEPORT or special in MONSTER_TELEPORT or special in EXIT_LINE or special in EXIT_WALK \
                or special in SCROLL or special in SILENT_TELEPORT or special in LINE_TELEPORT or special in MONSTER_SILENT \
                or special in TRANSFERS:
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
                    door_sectors.setdefault(s, None)
                else:
                    death_floors.setdefault(s, DEATH_MOVES[(mapname, tag)])

    def grate(name, flags=1):
        """Our fence picture for a middle texture, or None for no fence. `flags` are the
        line's: with "impassable" set it is a fence whatever the texture is."""
        if name in ("-", ""):
            return None
        if not flags & 0x01 and fence_kind(name) == "remove":
            return None
        return pick(GRATE_RULES, name, "mid_bars")

    def blocks(name, flags):
        """Does the fence stop the player and the monsters, or only the monsters?"""
        return bool(flags & 0x01) or fence_kind(name) == "solid"

    free = []              # lines inside one sector that still do something

    # Boom's transfers: what the tagged sectors (or lines) get from the line
    given = defaultdict(dict)     # sector -> keys
    see_through, linetags, pushers = set(), {}, []
    for li, (v1, v2, flags, special, tag, right, left) in enumerate(lines):
        if special in LINE_TELEPORT and tag:
            linetags.update({i: tag for i, l in enumerate(lines) if i != li and l[4] == tag and not l[3]})
        what = TRANSFERS.get(special)
        if not what or right == -1:
            continue
        if what == "translucent":
            see_through.update([li] if not tag else [i for i, l in enumerate(lines) if l[4] == tag])
            continue
        dx, dy = verts[v2][0] - verts[v1][0], verts[v2][1] - verts[v1][1]
        control = sectors[sec_of(right)]
        for si in tagged.get(tag, []):
            if what == "friction":
                given[si]["friction"] = max(1, min(65535, int(0x1EB8 * math.hypot(dx, dy) / 0x80) + 0xD000))
            elif what in ("wind", "current"):
                given[si][what] = [max(-127, min(127, int(dx / 8))), max(-127, min(127, int(dy / 8)))]
            elif what == "push":
                pushers.append((si, int(math.hypot(dx, dy))))
            elif what == "water" and control[0] > sectors[si][0]:
                given[si]["water"] = control[0]       # (only the surface above the floor: shallow water)
            elif what == "sky" and name8(sides[right][2]) in own_walls:
                given[si]["sky"] = own_walls[name8(sides[right][2])]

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
            kind = line_type(special)
            if kind and kind[0] != "door" and kind[1] in ("walk", "rewalk", "shoot") and tag:
                fl[kind[1]] = tag
                fl["action"] = kind[2] if kind[0] == "action" else "floor_to"
            elif special in TELEPORT and tag:
                fl["teleport"] = tag
            elif special in MONSTER_TELEPORT and tag:
                fl[MONSTER_TELEPORT[special]] = tag
            mid = grate(name8(sides[right][4]), flags)
            if mid:
                fl["mid"] = mid
                if blocks(name8(sides[right][4]), flags):
                    fl["block"] = True
                elif flags & 0x02:
                    fl["blockmonsters"] = True
            elif flags & 0x01:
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

    def neighbour_floors(si):
        return [sectors[sec_of(t)][0] for (_, _, (li, m, t, _)) in sec_edges[si] if t != -1]

    def death_target(si, where, floor_h, ceil_h):
        """Where a floor goes when the monsters die, or None if it would not move."""
        if where == "lowest":
            lows = [f for f in neighbour_floors(si) if f < floor_h]
            return min(lows) if lows else floor_h - 64
        to = floor_h + int(where[2:])
        return to if to <= ceil_h else None

    def switch_height(mine, theirs):
        """Where a switch's picture goes on a two-sided line: the middle of the step or of
        the wall above the opening, over the floor on this side; None if there is neither."""
        floor, ceil = sectors[mine][0], sectors[mine][1]
        back_floor, back_ceil = sectors[theirs][0], sectors[theirs][1]
        if theirs in door_sectors:
            back_ceil = back_floor
        step = min(back_floor, ceil) - floor
        if step >= 16:
            return min(48, step // 2)
        bottom = max(back_ceil, floor)
        if ceil - bottom >= 16:
            return bottom - floor + min(48, (ceil - bottom) // 2)
        return None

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
                    if grate(tex_mid, flags):
                        attrs["mid"] = grate(tex_mid, flags)
                        if blocks(tex_mid, flags):
                            attrs["block"] = True
                        elif flags & 0x02:
                            attrs["blockmonsters"] = True
                    elif flags & 0x01:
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
                for bit, key in LINE_FLAGS:
                    if flags & bit:
                        attrs[key] = True
                if li in see_through:
                    attrs["translucent"] = True
                if li in linetags:
                    attrs["linetag"] = linetags[li]
                if lspecial in SILENT_TELEPORT and ltag and not flipped:
                    attrs.update(teleport=ltag, silent=True)
                    tags_in_use.add(ltag)
                elif lspecial in LINE_TELEPORT and ltag and not flipped:
                    attrs["tolines"] = ltag
                    if LINE_TELEPORT[lspecial]:
                        attrs["reversed"] = True
                    if lspecial in MONSTER_LINE_TELEPORT:
                        attrs["monsters"] = MONSTER_LINE_TELEPORT[lspecial]
                elif lspecial in MONSTER_SILENT and ltag and not flipped:
                    attrs[MONSTER_SILENT[lspecial]] = ltag
                    attrs["silent"] = True
                    tags_in_use.add(ltag)
                kind = line_type(lspecial)
                if lspecial in TELEPORT and ltag:
                    if not flipped:                  # it works from the front side only
                        attrs["teleport"] = ltag
                        tags_in_use.add(ltag)
                elif lspecial in MONSTER_TELEPORT and ltag:
                    if not flipped:
                        attrs[MONSTER_TELEPORT[lspecial]] = ltag
                        tags_in_use.add(ltag)
                elif lspecial in SCROLL:
                    attrs["scroll"] = SCROLL[lspecial]
                elif kind and kind[0] != "door" and ltag and not flipped:
                    how = kind[1]
                    moves = tagged.get(ltag) or any(t == ltag for _, t in stairs.values())
                    # a line walked over has to be an open one
                    if moves and (theirs != -1 or how not in ("walk", "rewalk")):
                        attrs[how] = ltag
                        attrs["action"] = kind[2] if kind[0] == "action" else "floor_to"
                        if kind[0] == "action" and kind[3]:
                            attrs["lock"] = kind[3]
                        if how in ("switch", "button") and theirs != -1:
                            # on a ledge or a window: a picture if the map painted a switch
                            # there, or if what it works is somewhere else
                            ms, ts = sec_of(mine), sec_of(theirs)
                            painted = any(t.startswith("SW") for t in (tex_hi, tex_lo, tex_mid))
                            elsewhere = ms not in tagged.get(ltag, []) and ts not in tagged.get(ltag, [])
                            z = switch_height(ms, ts) if painted or elsewhere else None
                            if z is None:
                                attrs["decal"] = None
                            else:
                                attrs["z"] = z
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
        effects = sector_effects(special)
        for oi in outers:
            outer = [p[0] for p in polys[oi]]
            sec = {"_doom": si, "floor": floor_h, "ceil": ceil_h,
                   "floortex": flat_tex(name8(fl), False),
                   "light": max(0, min(255, light))}
            ct = flat_tex(name8(cl), True)
            sec["ceiltex"] = ct
            sec.update(effects)
            sec.update(given.get(si, {}))
            if si in conveyors and conveyors[si] != [0, 0]:
                sec["scroll"] = conveyors[si]
            death = death_floors.get(si)
            if si in door_sectors:
                nc = [c for c in neighbour_ceils(si) if c > floor_h]
                sec.update(type="door", ceil=min(nc) if nc else max(ceil_h, floor_h + 96))
                if si not in hand_doors:
                    sec["remote"] = True
                if door_sectors[si] and si in hand_doors:
                    sec["lock"] = door_sectors[si]
                if tag:
                    sec["tag"] = tag
            elif death and death_target(si, death, floor_h, ceil_h) is not None:
                sec.update(type="floor", to=death_target(si, death, floor_h, ceil_h), tag=tag)
            elif si in stairs and stairs[si][0] <= ceil_h:
                sec.update(to=stairs[si][0], tag=stairs[si][1])
            else:
                if si in lifts and si not in others:
                    sec["type"] = "lift"              # can also be used from beside it
                if tag and tag in tags_in_use:
                    sec["tag"] = tag
            if tag and "tag" not in sec and tag in {t[4] for t in lines
                                                   if t[3] in TELEPORT or t[3] in MONSTER_TELEPORT or t[3] in SILENT_TELEPORT or t[3] in MONSTER_SILENT or t[3] in (209, 210)}:
                sec["tag"] = tag
            if len(outers) > 1:                     # drawn in pieces: a noise in one is heard in all
                sec["sound"] = si + 1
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
                    for k in TRIGGER_KEYS + TELEPORT_KEYS:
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
    for si, strength in pushers:                  # Boom's point pushers and pullers
        for x, y, angle, typ, flags in things:
            if typ in (5001, 5002):
                s = sector_at(x, y)
                if s and s["_doom"] == si:
                    out_things.append({"type": "pusher" if typ == 5001 else "puller", "x": x, "y": y,
                                       "tag": max(1, min(65535, strength))})
    for x, y, angle, typ, flags in things:
        if deathmatch:
            # a deathmatch map: everything that is there on some skill, multiplayer-only things too;
            # the deathmatch starts stay, monsters and keys go; the pickups lie where they lay
            if not flags & 0x07:
                continue
            if typ == 1:
                start = {"type": "player", "x": x, "y": y, "angle": angle}
            elif typ == 11:
                out_things.append({"type": "dmstart", "x": x, "y": y, "angle": angle})
            elif typ == 14:
                out_things.append({"type": "teleportdest", "x": x, "y": y, "angle": angle})
            elif typ == BARREL:
                out_things.append({"type": "barrel", "x": x, "y": y})
            elif typ in ITEMS and ITEMS[typ] not in ("bills",):
                out_things.append({"type": ITEMS[typ], "x": x, "y": y})
            elif typ in DECOR and props:
                out_things.append({"type": props[typ % len(props)], "x": x, "y": y})
            elif typ not in DECOR and typ not in THINGS and typ not in ITEMS and typ not in (2, 3, 4):
                skipped[typ] += 1
            continue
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
                if flags & 0x08:                      # Doom's "ambush": deaf
                    m["deaf"] = True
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
        if typ in MONSTER_IDS and flags & 0x08:
            th["deaf"] = True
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
    mapfmt.write(out, level)
    print(f"{out}: {len(level['sectors'])} sectors, {len(level['things'])} things")
    for k, v in report.items():
        if v:
            print(f"  {k}: {v}")


if __name__ == "__main__":
    main()
