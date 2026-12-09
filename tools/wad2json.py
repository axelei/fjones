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
    2023: "berserker", 2025: "boots",
    # keys
    5: "redcard", 13: "redcard", 6: "yellowcard", 38: "redcard", 39: "yellowcard", 40: "redcard",
    # decoration
    2035: "barrel", 34: "candles", 35: "candles", 48: "column", 30: "column", 31: "column", 32: "column",
    33: "column", 36: "column", 37: "column", 2028: "lamp", 85: "lamp", 86: "lamp", 55: "firebarrel",
    56: "firebarrel", 57: "firebarrel", 44: "firebarrel", 45: "firebarrel", 46: "firebarrel", 70: "firebarrel",
    10: "bones", 12: "bones", 15: "bones", 25: "skeleton", 26: "skeleton", 27: "skeleton", 28: "skullpole",
    29: "skullpole", 53: "skeleton", 54: "oak", 43: "deadtree", 42: "deadtree2", 41: "trashcan",
}
SOLID_NAMES = {"column", "barrel", "candles", "lamp", "firebarrel", "skeleton", "skullpole", "oak", "deadtree",
               "deadtree2", "trashcan"}

# line specials: door-like (the sector on the line's back side), keys by colour
DOOR_LINE = {1: None, 31: None, 117: None, 118: None, 26: "red", 27: "yellow", 28: "red", 32: "red", 33: "red",
             34: "yellow", 99: "red", 133: "red", 134: "red", 135: "red", 136: "yellow", 137: "yellow"}
# switch/button lines that open the doors of their tag
DOOR_SWITCH = {29, 63, 61, 103, 111, 112, 114, 115, 116, 90 - 90 + 90, 133, 134, 135, 136, 137, 99}
# walk-over lines that move doors: the door becomes an ordinary usable one
DOOR_WALK = {2, 3, 4, 16, 75, 76, 86, 90, 105, 106, 107, 108, 109, 110}
LIFT_ANY = {10, 21, 62, 88, 120, 121, 122, 123}
FLOOR_SWITCH_LOWER = {23, 60, 102, 19, 37, 38, 45}
TELEPORT = {39, 97, 125, 126}
EXIT_LINE = {11, 51}
EXIT_WALK = {52, 124}
SCROLL_LEFT = {48}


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

def convert(wad, mapname, palette, level_name, report):
    lumps = wad.map_lumps(mapname)
    verts = [(x, y) for x, y in records(lumps["VERTEXES"], "<hh")]
    sectors = records(lumps["SECTORS"], "<hh8s8shhh")
    sides = records(lumps["SIDEDEFS"], "<hh8s8s8sh")
    lines = records(lumps["LINEDEFS"], "<hhhhhhh")
    things = records(lumps["THINGS"], "<hhhhh")

    walls, floors, ceils = palette["walls"], palette["floors"], palette["ceils"]

    def wall_tex(name, salt=0):
        if name in ("-", "") or name.startswith("-"):
            return None
        fb = walls[zlib.crc32(name.encode()) % len(walls)]
        return pick(WALL_RULES, name, fb)

    def flat_tex(name, ceiling):
        pool = ceils if ceiling else floors
        return pick(FLAT_RULES, name, pool[zlib.crc32(name.encode()) % len(pool)])

    # line specials -> what each tagged / door sector becomes
    door_sectors = {}      # sector -> lock
    remote_doors = set()   # sectors opened from switches
    lift_sectors = set()
    floor_sectors = {}     # sector -> "lower"
    tele_tags = set()
    unhandled = Counter()
    tags_in_use = set()
    sec_of = lambda sd: sides[sd][5]
    tagged = defaultdict(list)
    for i, s in enumerate(sectors):
        if s[6]:
            tagged[s[6]].append(i)
    for v1, v2, flags, special, tag, right, left in lines:
        if not special:
            continue
        if special in DOOR_LINE and left != -1 and left < len(sides) and not tag:
            door_sectors[sec_of(left)] = DOOR_LINE[special]
        elif special in DOOR_LINE and tag:
            for s in tagged.get(tag, []):
                remote_doors.add(s)
                door_sectors.setdefault(s, DOOR_LINE[special])
            tags_in_use.add(tag)
        elif special in DOOR_SWITCH and tag:
            for s in tagged.get(tag, []):
                remote_doors.add(s)
                door_sectors.setdefault(s, DOOR_LINE.get(special))
            tags_in_use.add(tag)
        elif special in DOOR_WALK and tag:
            for s in tagged.get(tag, []):
                door_sectors.setdefault(s, None)
        elif special in LIFT_ANY and tag:
            lift_sectors.update(tagged.get(tag, []))
        elif special in FLOOR_SWITCH_LOWER and tag and right != -1:
            for s in tagged.get(tag, []):
                floor_sectors[s] = special
            tags_in_use.add(tag)
        elif special in TELEPORT or special in EXIT_LINE or special in EXIT_WALK or special in SCROLL_LEFT:
            pass
        else:
            unhandled[special] += 1
    for t in things:
        if t[3] == 14:
            tele_tags.add(None)

    # edges per sector
    sec_edges = defaultdict(list)
    for li, (v1, v2, flags, special, tag, right, left) in enumerate(lines):
        if v1 == v2 or right == -1:
            continue
        rs = sec_of(right)
        ls = sec_of(left) if left != -1 else None
        if rs == ls:
            continue   # a line with the same sector both sides: decoration, dropped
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
                if sd[0]:
                    attrs["xoff"] = max(-30000, min(30000, sd[0]))
                if sd[1]:
                    attrs["yoff"] = max(-30000, min(30000, sd[1]))
                if flags & 0x08:
                    attrs["unpeg_upper"] = True
                if flags & 0x10:
                    attrs["unpeg_lower"] = True
                if lspecial in TELEPORT and ltag:
                    attrs["teleport"] = ltag
                    tags_in_use.add(ltag)
                elif lspecial in SCROLL_LEFT:
                    attrs["scroll"] = [8, 0]
                elif lspecial and theirs == -1 and not flipped and ltag and lspecial in (DOOR_SWITCH | FLOOR_SWITCH_LOWER):
                    if any(s in remote_doors or s in floor_sectors for s in tagged.get(ltag, [])):
                        attrs["switch"] = ltag
                elif lspecial in EXIT_LINE and theirs == -1:
                    attrs["_exit"] = True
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
            lock = door_sectors.get(si)
            if si in door_sectors:
                nc = [c for c in neighbour_ceils(si) if c > floor_h]
                sec.update(type="door", ceil=min(nc) if nc else max(ceil_h, floor_h + 96))
                if si in remote_doors:
                    sec["remote"] = True
                if lock:
                    sec["lock"] = lock
                if tag:
                    sec["tag"] = tag
            elif si in lift_sectors:
                sec["type"] = "lift"
                if tag:
                    sec["tag"] = tag
            elif si in floor_sectors:
                lows = [f for f in neighbour_floors(si) if f < floor_h]
                sec.update(type="floor", to=min(lows) if lows else floor_h - 64, tag=tag)
            elif tag and tag in tags_in_use:
                sec["tag"] = tag
            else:
                for t in things:
                    pass
            if tag and "tag" not in sec and tag in {t[4] for t in lines if t[3] in TELEPORT}:
                sec["tag"] = tag
            sec["poly"] = [[p[0][0], p[0][1], p[1]] if p[1] else [p[0][0], p[0][1]] for p in polys[oi]]
            hs = []
            for hi in holes:
                if inside(polys[hi][0][0], outer):
                    hs.append([[p[0][0], p[0][1], p[1]] if p[1] else [p[0][0], p[0][1]] for p in polys[hi]])
            if hs:
                sec["holes"] = hs
            out_sectors.append(sec)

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
    skipped = Counter()
    for x, y, angle, typ, flags in things:
        if flags & 0x10 or not flags & 0x02:   # multiplayer only; not on medium
            continue
        if typ == 1:
            start = {"type": "player", "x": x, "y": y, "angle": angle}
            continue
        if typ == 14:
            s = sector_at(x, y)
            if s is not None and s.get("tag"):
                out_things.append({"type": "teleportdest", "x": x, "y": y, "angle": angle})
            else:
                # the destination's sector needs a tag for the line to find it
                if s is not None:
                    s["tag"] = next((t for t in tele_tags if t), None) or s.get("tag")
                skipped["teleport destination without a sector tag"] += 1
            continue
        if typ in (2, 3, 4, 11, 10 + 0 * 1) and typ != 10:
            continue
        ours = THINGS.get(typ)
        if not ours:
            skipped[typ] += 1
            continue
        if ours in ("bones",) or True:
            out_things.append({"type": ours, "x": x, "y": y, "angle": angle} if ours not in SOLID_NAMES | {"bones"}
                              and typ not in (2035,) and ours in (set(THINGS.values()) - SOLID_NAMES)
                              else {"type": ours, "x": x, "y": y})
    for s in out_sectors:
        pass
    # exit lines: an exit thing in front of the first marked wall of each
    for s in out_sectors:
        for ring in [s["poly"]] + s.get("holes", []):
            for i, p in enumerate(ring):
                if len(p) > 2 and p[2].pop("_exit", None):
                    q = ring[(i + 1) % len(ring)]
                    mx, my = (p[0] + q[0]) / 2, (p[1] + q[1]) / 2
                    ex, ey = q[0] - p[0], q[1] - p[1]
                    ln = math.hypot(ex, ey) or 1
                    # the sector is on the right of the edge: step that way
                    out_things.append({"type": "exit", "x": int(mx + ey / ln * 24), "y": int(my - ex / ln * 24)})
    for s in out_sectors:
        for ring in [s["poly"]] + s.get("holes", []):
            for p in ring:
                if len(p) > 2:
                    p[2].pop("_exit", None)
                    if not p[2]:
                        del p[2]
    if start is None:
        raise SystemExit(f"{mapname}: no player 1 start")
    if not any(t["type"] == "exit" for t in out_things):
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
            "sectors": out_sectors, "things": out_things}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wad")
    ap.add_argument("map", nargs="?")
    ap.add_argument("-o", "--out")
    ap.add_argument("--wing", type=int, default=1, help="look: which of the eight wings' textures to prefer")
    ap.add_argument("--name", default=None, help="the level's name")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    wad = Wad(args.wad)
    if args.list or not args.map:
        print(" ".join(wad.maps()))
        return
    sys.path.insert(0, str(Path(__file__).parent / "levelgen"))
    import themes
    w = themes.WINGS[args.wing - 1]
    palette = dict(walls=w["walls"], floors=w["floors"], ceils=w["ceils"], sky=w["sky"])
    report = Counter()
    level = convert(wad, args.map.upper(), palette, args.name or args.map.upper(), report)
    out = Path(args.out) if args.out else Path(args.map.lower() + ".json")
    out.write_text(json.dumps(level, separators=(",", ":")))
    print(f"{out}: {len(level['sectors'])} sectors, {len(level['things'])} things")
    for k, v in report.items():
        if v:
            print(f"  {k}: {v}")


if __name__ == "__main__":
    main()
