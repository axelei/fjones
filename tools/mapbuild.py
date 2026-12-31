"""Builds binary maps (.map) from JSON level sources.

A level is a list of sectors, each a polygon (plus optional holes) with
integer map-unit coordinates:

    {
      "name": "Outpost Gate",                 # shown in game, max 31 chars
      "sky": "sky1",                          # texture for "sky" ceilings
      "defaults": {"wall": "tech1", "floortex": "floor1", ...},
      "sectors": [
        {"floor": 0, "ceil": 128, "floortex": "floor1", "ceiltex": "ceil1",
         "light": 192, "wall": "tech1", "upper": "...", "lower": "...",
         "type": "door" | "lift" | "floor" | "ceiling",   # optional
         "tag": 3, "remote": true, "to": 64,  # optional, see below
         "poly": [[x, y], [x, y, {"tex": "door1"}], ...],
         "holes": [[[x, y], ...], {"poly": [...], "wall": "stone1"}]}
      ],
      "things": [{"type": "player", "x": 0, "y": 0, "angle": 90}, ...]
    }

The builder works out the lines: an edge shared by two sectors becomes a
two-sided line, any other edge a solid wall. Vertices lying on another
sector's edge split that edge, so neighbours need not repeat each other's
vertices. Winding order does not matter.

Wall textures, for the side facing into sector S:
  - solid wall: the edge's "tex", else S's "wall";
  - upper/lower part of a two-sided line towards neighbour N: the edge's
    "upper"/"lower", else N's, else S's, else N's "wall", else S's "wall".
    So a step's riser comes from the step sector and a door's face from the
    door sector.
Edge attributes (third element of a polygon point, applying to the edge
starting there) may also give "xoff", "yoff", "unpeg_upper", "unpeg_lower".

Decals: pictures drawn over a wall (cracks, stains, signs, switches), an
edge attribute "decals": [{"pic": "crack1", "x": 32, "z": 64}, ...] (or one
such object). "pic" is data/sprites/dc<pic>.png (tools/shortnames.py); "x" is where its centre
is along the edge, from the edge's left end as seen facing the wall
(default: the middle); "z" is the height of its centre above that side's
floor (default 48), so it moves with a moving floor. A decal is cut off
where the wall it is on ends: on a two-sided line it shows only on the
upper and lower walls, never in the opening.

Switches and buttons: an edge with "switch": TAG or "button": TAG
moves every sector with "tag": TAG when the player uses it, from the side of
the sector whose edge names it. It may be a solid wall or a shared edge (a
ledge, a window, a door's face), where the picture shows on the upper or
lower wall; "decal": null leaves it without one. A switch works
once and stays on; a button springs back after a second and can be used
again. It is drawn as a decal on the wall: "decal" (default "lever" for a
switch, "button" for a button) at "x" and "z" as above, and its "2"
version (dclever2) while it is on. The wall under it keeps its own
texture. (Older maps name textures with a switch painted on, such as
"swtech": those are drawn as the plain wall, "tech1".)
What the tagged sector does:
  - door: opens; from a switch it stays open, from a button it closes again
    after a while as a door does. Its lock does not matter;
  - lift: lowers, waits and rises, as when used;
  - floor: its floor moves to "to", and back the next time;
  - ceiling: its ceiling moves to "to", and back the next time.
A door or lift with "remote": true opens only from a switch or button;
floors and ceilings only ever move from one.

Triggers: an edge attribute "walk": TAG fires the first time the player crosses the
line, "rewalk": TAG every time (both ignored where the edge is a solid wall), and "shoot": TAG
the first time the player shoots it. They move the tag's sectors as a switch does, but a
floor or ceiling goes to "to" and stays there; a door opened by "rewalk" closes again.
A sector with "cycle": true and "remote": true (a crusher) waits until a switch or
trigger sets it off.

Actions: next to "switch", "button", "walk", "rewalk" or "shoot", an edge may say
"action": what it does to the tagged sectors, whatever their type. One of
  door, door_open, door_close, door_awhile, lift, floor_lowest, floor_highest,
  floor_turbo, floor_next, floor_ceiling, floor_crush, floor_up24, floor_up32,
  floor_up512, floor_to, ceiling_highest, ceiling_floor, ceiling_crush,
  crusher_start, crusher_stop, platform_start, platform_stop, light_off, light_on,
  light_brightest, light_darkest
(see ACTIONS in this file and the list in src/level.h), with "_fast" added for the
quick kind. Without "action" it goes by each sector's own type, as above. "lock":
"red", "yellow" or "blue" on a switch or button: it needs that keycard. A plain
sector with "to": H has that as its target for the action "floor_to".

Monster teleporters: "monsterteleport": TAG (or "monsterteleport_once": TAG, for the
first monster only) is a teleporter line only monsters use. A sector with
"closet": true holds monsters waiting to use one: they stay put until they hear
the player, from any distance. A monster thing with "deaf": true isn't moved by a
shot alone: after hearing one it still waits until it sees the player. Sectors with the same "sound": N (any number above 0)
hear each other's noise although they don't touch.

Grates and fences: an edge attribute "mid": "midNAME" (data/sprites/midNAME.png, with
holes) on a shared edge hangs that picture across the opening, seen from the side that has
the attribute. "block": true on a shared edge stops the player and the monsters (not
shots), "blockmonsters": true only the monsters.

More edge attributes, all true or absent: "soundblock" (a noise crosses one such line, not
two), "secretline" (a solid wall on the automap; monsters don't open it), "nomap" (never on
the map), "premapped" (on it from the start), "translucent" (its "mid" picture is see-through).
A teleport edge may also have "silent": true (no flash or sound; you keep the way you were
heading), and "tolines": TAG instead of "teleport" sends to the other edge with that
"linetag": TAG ("reversed": true to come out turned round; "monsters": "once" or "again" for
one only monsters use). "silent" works on monster teleports too, and a switch or button
with "action": "teleport" sends the player to the pad.

More sector keys: "effect" (a moving light: blink, strobe_fast, strobe_slow, sync_slow,
sync_fast, fire), "endhurt" (a damaging floor that ends the level when the player is nearly
dead), "close30" / "open300" (works like a door 30 s / 5 min into the level), "water": Z
(shallow water with its surface at Z), "friction": 16.16 share of speed kept each tic (more
than 59392 is ice, less is mud), "wind": [x, y] or "current": [x, y] (pushes what is in it, or
what stands on its floor), "sky": the texture over this sector where its ceiling is sky.
An "exit" thing with "tag": N goes on to level N (a secret exit).

Lines inside a room: the map's "lines" is a list of {"a": [x, y], "b": [x, y], ...}, lines
that don't bound a sector, with any of "walk", "rewalk", "shoot", "teleport", "mid",
"block" and "blockmonsters". One outside every sector, or whose tag no sector has and
that does nothing else, is left out.

Death events: a monster thing with "tag": N; when every monster with that tag is dead,
the sectors with tag N move as for a trigger.

Scrolling and teleporters: an edge attribute "scroll": [x, y] makes the wall's
texture slide, in eighths of a unit a tic (the texture moves along the wall for x, up
or down for y); a sector's "scroll": [x, y] slides its floor texture and carries
whatever stands on it along (a conveyor), the same units. "teleport": TAG on an edge
(solid or two-sided) sends whoever crosses it, from the side of the sector whose edge
names it, to the "teleportdest" thing in the
sector with that tag, facing the way the thing does.

Illusory walls: an edge attribute "illusory": true (on either side of an edge shared by two
plain sectors a step apart at most) makes a wall that can be walked through. It is drawn,
shot at, listed on the map and blocks sight as a solid wall (the texture is the edge's
"tex" on each side, else the sector's "wall"), but the player and the monsters pass.
Put it on the edge between a room and a secret area, with the secret sector's
"secret": true, for a secret found by walking into the wall.

Secrets: a sector with "secret": true is a secret area. The first time the
player steps into it the game announces it, and the intermission shows the
percentage found. Two ways in that don't look like a way in:
  - a door with "hidden": true: give it the neighbouring wall's texture as
    its "upper" (and "wall" for its tracks) and it passes for a wall; the
    map shows it as one too until it has been opened. It opens when used;
  - a door with "breakable": true: a wall that a blast (barrel, grenade,
    plasma) brings down, and nothing else opens. Put a decal such as
    "crack1" on it so that a careful eye can tell. It can't be used, and is
    drawn as a wall on the map until it is down.

Sector types: "door" starts closed and opens to its "ceil"; "lift" starts
at its "floor" and lowers to "low" (default: its lowest neighbour floor);
"floor" and "ceiling" start at "floor" and "ceil" and move to "to".
Solid walls of a door sector (its tracks) are lower-unpegged so they stay
put while the door moves. A door with "lock": "red", "yellow" or "blue" only opens
for a player holding that keycard; unless the sector says otherwise its
face ("upper") and tracks ("wall") get the matching colored textures
(doorred/trakred, dooryel/trakyel).

Binary format (little-endian), counts in header order:

    header      "FJMP", u32 version, u32 count[10] (names, vertices, sectors,
                sides, lines, segs, subsectors, nodes, things, decals),
                u32 sky name,
                char level_name[32] (UTF-8, NUL-padded)
    names       char[32] each: texture, flat and thing type names
    vertices    i32 x, i32 y (16.16 fixed point)
    sectors     (version 9 adds, last in each sector, u16: the next sector of its "sound" ring,
                0xFFFF none) (version 7 adds i8 scroll x, y at the end of each sector and side: the
                floor, or the wall's texture, moves that many eighths of a unit a tic)
                i16 floor, i16 ceil, i16 alt, u16 floor flat, u16 ceil flat
                (0xFFFF = sky), u8 light, u8 type: low 4 bits the kind
                (0 normal, 1 door, 2 lift, 3 floor, 4 ceiling), high 4 bits
                the lock (0 none, 1 red, 2 yellow, 3 blue), u16 tag, u8 flags
                (bit 0 remote, 1 secret, 2 breakable, 3 hidden, 5 cycle, 6 monster closet), u8 pulse (the light
                swings this many levels either way; 0 steady), u8 damage (health lost
                a second by whatever stands on the floor; 0 harmless). alt is the door's open ceiling, the
                lift's low floor, or where a floor or ceiling moves to
    sides       i16 xoff, i16 yoff, u16 upper, u16 lower, u16 mid
                (0xFFFF = none), u16 sector
    lines       u16 v1, u16 v2, u16 flags, u16 side[2] (0xFFFF = none),
                u16 special (0 none, 1 switch, 2 button, 3 teleport, 4 illusory,
                5 walk-over trigger, 6 repeating walk-over trigger, 7 shot trigger, 8 monster
                teleport, 9 monster teleport used once), u16 tag,
                u16 "on" texture name (0xFFFF = none), u8 action (0 by the sector's type,
                else its place in ACTIONS; bit 7 fast), u8 lock (version 9)
    segs        u16 v1, u16 v2, u16 line, u16 side, u32 angle (BAM),
                i32 offset along the line (16.16)
    subsectors  u16 seg count, u16 first seg
    nodes       i32 x, y, dx, dy (16.16), i16 bbox[2][4] (top, bottom,
                left, right; front child then back), u16 child[2]
                (bit 15 set = subsector). The root is the last node.
    things      i16 x, i16 y, u16 angle (degrees; top bit: deaf), u16 type name
    decals      u16 side, u16 line, u16 picture name, u16 "on" picture name
                (0xFFFF = none: only a switch's decal has one), i16 x, i16 z
                (the centre: along the side from its start, and above the
                side's floor). Sorted by side.
"""

import json
import math
import struct
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from shortnames import short  # noqa: E402

MAGIC = b"FJMP"
VERSION = 10
NONE = 0xFFFF
# Partition lines tried per BSP node; more segs than this are sampled.
MAX_CANDIDATES = 48
SUBSECTOR = 0x8000
# A mod's maps may use the game's own pictures: its entry names (tools/mkmod.py).
GAME = set()
COMPILED = {"textures": ".tex", "flats": ".flt", "sprites": ".spr"}

ML_BLOCKING = 1
ML_BLOCKMONSTERS = 2
ML_TWOSIDED = 4
ML_DONTPEGTOP = 8
ML_DONTPEGBOTTOM = 16
ML_DONTDRAW = 32
ML_SOUNDBLOCK = 64
ML_SECRET = 128
ML_TRANSLUCENT = 512
ML_PREMAPPED = 1024

LIGHT_FX = {None: 0, "blink": 1, "strobe_fast": 2, "strobe_slow": 3, "sync_slow": 4, "sync_fast": 5, "fire": 6}
# line attributes that are only flags
LINE_FLAGS = (("soundblock", ML_SOUNDBLOCK), ("secretline", ML_SECRET), ("nomap", ML_DONTDRAW),
              ("translucent", ML_TRANSLUCENT), ("premapped", ML_PREMAPPED))

SECTOR_TYPES = {None: 0, "door": 1, "lift": 2, "floor": 3, "ceiling": 4}
SPECIALS = {"switch": (1, "lever"), "button": (2, "button")}  # kind, default decal
# wall textures with a switch or button painted on: the plain wall under it
SWITCH_WALLS = {kind + name: wall for kind in ("sw", "bt") for name, wall in
                (("brick", "brick1"), ("conc", "concret1"), ("metal", "metal1"), ("stone", "stone1"),
                 ("tech", "tech1"))}
TRIGGERS = {"walk": 5, "rewalk": 6, "shoot": 7}
TELEPORTS = {"teleport": 3, "monsterteleport": 8, "monsterteleport_once": 9}
# what a switch or trigger does, in the order of src/level.h's ACT_*; 0: by the sector's type
ACTIONS = (None, "door", "door_open", "door_close", "door_awhile", "lift", "floor_lowest", "floor_highest",
           "floor_turbo", "floor_next", "floor_ceiling", "floor_crush", "floor_up24", "floor_up32",
           "floor_up512", "floor_to", "ceiling_highest", "ceiling_floor", "ceiling_crush", "crusher_start",
           "crusher_stop", "platform_start", "platform_stop", "light_off", "light_on", "light_brightest",
           "light_darkest", "floor_prev", "donut", "teleport")
ACT_FAST = 0x80
# a teleport line's action bits (src/level.h TEL_*)
TEL_SILENT, TEL_TO_LINE, TEL_REVERSED = 1, 2, 4
DECAL_Z = 48
SECTOR_REMOTE = 1
SECTOR_SECRET = 2
SECTOR_BREAKABLE = 4
SECTOR_HIDDEN = 8
SECTOR_CYCLE = 32
SECTOR_CLOSET = 64
LOCKS = {None: 0, "red": 1, "yellow": 2, "blue": 3}
LOCK_TEXTURES = {"red": ("doorred", "trakred"), "yellow": ("dooryel", "trakyel"),
                 "blue": ("doorblue", "trakblue")}
FRONT, BACK, SPLIT = 0, 1, 2


class MapError(Exception):
    pass


def action_of(at, where):
    """The (action byte, lock byte) of an edge or line's attributes."""
    name = at.get("action")
    code = 0
    if name is not None:
        fast = name.endswith("_fast")
        base = name[:-5] if fast else name
        if base not in ACTIONS[1:]:
            raise MapError(f"{where}: unknown action '{name}'")
        code = ACTIONS.index(base) | (ACT_FAST if fast else 0)
    lock = at.get("lock")
    if lock not in LOCKS:
        raise MapError(f"{where}: 'lock' must be red, yellow or blue")
    return code, LOCKS[lock]


class Seg:
    __slots__ = ("x1", "y1", "x2", "y2", "line", "side", "offset", "sector", "dx", "dy")

    def __init__(self, x1, y1, x2, y2, line, side, offset, sector, dx, dy):
        self.x1, self.y1, self.x2, self.y2 = x1, y1, x2, y2
        self.line, self.side, self.offset, self.sector = line, side, offset, sector
        self.dx, self.dy = dx, dy  # direction of the parent line (integers)


def cross(seg, x, y):
    """Negative when (x, y) is on the front (right) side of seg's line."""
    return seg.dx * (y - seg.y1) - seg.dy * (x - seg.x1)


def classify(seg, part):
    tol = 1e-6 * (abs(part.dx) + abs(part.dy))
    c1, c2 = cross(part, seg.x1, seg.y1), cross(part, seg.x2, seg.y2)
    if abs(c1) <= tol and abs(c2) <= tol:
        return FRONT if seg.dx * part.dx + seg.dy * part.dy > 0 else BACK
    if c1 <= tol and c2 <= tol:
        return FRONT
    if c1 >= -tol and c2 >= -tol:
        return BACK
    return SPLIT


def split_seg(seg, part):
    c1, c2 = cross(part, seg.x1, seg.y1), cross(part, seg.x2, seg.y2)
    t = c1 / (c1 - c2)
    ix, iy = seg.x1 + t * (seg.x2 - seg.x1), seg.y1 + t * (seg.y2 - seg.y1)
    first = Seg(seg.x1, seg.y1, ix, iy, seg.line, seg.side, seg.offset,
                seg.sector, seg.dx, seg.dy)
    second = Seg(ix, iy, seg.x2, seg.y2, seg.line, seg.side,
                 seg.offset + math.hypot(ix - seg.x1, iy - seg.y1),
                 seg.sector, seg.dx, seg.dy)
    return (first, second) if c1 < 0 else (second, first)


class Builder:
    def __init__(self, src, data_dir):
        self.src = src
        self.data_dir = data_dir
        defaults = src.get("defaults", {})
        self.sectors = []
        for s in src["sectors"]:
            merged = {**defaults, **s}
            lock = s.get("lock")
            if lock in LOCK_TEXTURES:  # colored face and tracks unless given
                face, track = LOCK_TEXTURES[lock]
                merged["upper"] = s.get("upper", face)
                merged["wall"] = s.get("wall", track)
            self.sectors.append(merged)
        self.names, self.name_index = [], {}

    def has(self, folder, name):
        """Is there such a picture, as a source here or in the game itself?"""
        return (self.data_dir / folder / f"{name}.png").exists() or f"{folder}/{name}{COMPILED[folder]}" in GAME

    def name(self, name, kind):
        folder = {"texture": "textures", "flat": "flats"}.get(kind)
        if folder and not self.has(folder, name):
            raise MapError(f"unknown {kind} '{name}'")
        if len(name) > 31:
            raise MapError(f"name too long: {name}")
        if name not in self.name_index:
            self.name_index[name] = len(self.names)
            self.names.append(name)
        return self.name_index[name]

    # --- sectors to lines ---------------------------------------------------

    def edges(self):
        edges = []
        for si, s in enumerate(self.sectors):
            loops = [(s.get("poly"), {}, False)]
            for h in s.get("holes", []):
                if isinstance(h, dict):
                    loops.append((h["poly"], {"tex": h["wall"]} if "wall" in h else {}, True))
                else:
                    loops.append((h, {}, True))
            for pts, base, is_hole in loops:
                if not pts or len(pts) < 3:
                    raise MapError(f"sector {si}: polygon needs at least 3 points")
                for p in pts:
                    if not (isinstance(p[0], int) and isinstance(p[1], int)):
                        raise MapError(f"sector {si}: coordinates must be integers: {p}")
                coords = [(p[0], p[1]) for p in pts]
                attrs = [{**base, **(p[2] if len(p) > 2 else {})} for p in pts]
                n = len(coords)
                area2 = sum(coords[i][0] * coords[(i + 1) % n][1]
                            - coords[(i + 1) % n][0] * coords[i][1] for i in range(n))
                loop = [(coords[i], coords[(i + 1) % n], attrs[i]) for i in range(n)]
                # The sector must lie on the right of each edge: outer loops
                # clockwise, holes counter-clockwise.
                if (area2 < 0) == is_hole:
                    loop = [(b, a, at) for a, b, at in reversed(loop)]
                edges += [(a, b, si, at) for a, b, at in loop]

        # Split edges at vertices of other edges lying on them (T-junctions).
        points = {e[0] for e in edges} | {e[1] for e in edges}
        result = []
        for a, b, si, at in edges:
            dx, dy = b[0] - a[0], b[1] - a[1]
            length2 = dx * dx + dy * dy
            inner = []
            for p in points:
                px, py = p[0] - a[0], p[1] - a[1]
                if p != a and p != b and dx * py - dy * px == 0:
                    t = dx * px + dy * py
                    if 0 < t < length2:
                        inner.append((t, p))
            chain = [a] + [p for _, p in sorted(inner)] + [b]
            # Each piece knows where it lies on the whole edge, so a decal
            # or a switch goes on the piece under its position only.
            whole = math.hypot(dx, dy)
            for u, v in zip(chain, chain[1:]):
                off = math.hypot(u[0] - a[0], u[1] - a[1])
                result.append((u, v, si, {**at, "_off": off, "_len": whole,
                                          "_piece": math.hypot(v[0] - u[0], v[1] - u[1])}))
        return result

    def build_lines(self):
        edges = self.edges()
        by_dir = {}
        for i, (a, b, si, _) in enumerate(edges):
            if (a, b) in by_dir:
                raise MapError(f"sectors {edges[by_dir[(a, b)]][2]} and {si} "
                               f"overlap along {a}-{b}")
            by_dir[(a, b)] = i
        used, lines = set(), []
        for i, (a, b, si, _) in enumerate(edges):
            if i in used:
                continue
            used.add(i)
            back = by_dir.get((b, a))
            if back is not None:
                if edges[back][2] == si:
                    raise MapError(f"sector {si} touches itself along {a}-{b}")
                used.add(back)
            lines.append((a, b, i, back))
        return edges, lines

    def side(self, edge, neighbour, illusory=False):
        _, _, si, at = edge
        s = self.sectors[si]
        upper = lower = mid = NONE
        if neighbour is None or illusory:
            mid = self.name(self.edge_texture(at, s), "texture")
        if neighbour is not None:
            n = self.sectors[neighbour]
            for part in ("upper", "lower"):
                tex = (at.get(part) or n.get(part) or s.get(part)
                       or n.get("wall") or s.get("wall"))
                idx = self.name(SWITCH_WALLS.get(tex, tex), "texture")
                if part == "upper":
                    upper = idx
                else:
                    lower = idx
        if neighbour is not None and not illusory and at.get("mid"):
            mid = self.grate(at["mid"])
        scroll = self.scroll_of(at.get("scroll"), "wall")
        return (at.get("xoff", 0), at.get("yoff", 0), upper, lower, mid, si) + scroll

    def grate(self, name):
        if not str(name).startswith("mid") or not self.has("sprites", name):
            raise MapError(f"unknown grate '{name}' (data/sprites/mid*.png)")
        return self.name(name, "grate")

    def sector_at(self, x, y):
        """The number of the sector holding (x, y), or None."""
        def within(ring):
            c = False
            for i, p in enumerate(ring):
                q = ring[(i + 1) % len(ring)]
                if (p[1] > y) != (q[1] > y) and x < p[0] + (y - p[1]) * (q[0] - p[0]) / (q[1] - p[1]):
                    c = not c
            return c
        for si, s in enumerate(self.sectors):
            holes = [h["poly"] if isinstance(h, dict) else h for h in s.get("holes", [])]
            if within(s["poly"]) and not any(within(h) for h in holes):
                return si
        return None

    def free_lines(self, vertex, sides, out_lines, segs):
        """The map's "lines": two-sided lines with the same sector on both sides."""
        tags = {s.get("tag") for s in self.sectors if s.get("tag")}
        for fl in self.src.get("lines", []):
            a, b = tuple(fl["a"]), tuple(fl["b"])
            si = self.sector_at((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
            if si is None or a == b:
                continue
            special, tag, action = 0, 0, (0, 0)
            for name, number in list(TRIGGERS.items()) + list(TELEPORTS.items()):
                if fl.get(name) in tags and not special:
                    special, tag = number, fl[name]
                    if name in TRIGGERS:
                        action = action_of(fl, f"line {a}-{b}")
            flags = ML_TWOSIDED | (ML_BLOCKING if fl.get("block") else 0) \
                | (ML_BLOCKMONSTERS if fl.get("blockmonsters") else 0)
            mid = self.grate(fl["mid"]) if fl.get("mid") else NONE
            if not special and mid == NONE and not flags & (ML_BLOCKING | ML_BLOCKMONSTERS):
                continue
            if mid == NONE:
                flags |= ML_DONTDRAW
            ids = []
            for _ in range(2):
                sides.append((fl.get("xoff", 0), 0, NONE, NONE, mid, si, 0, 0))
                ids.append(len(sides) - 1)
            li = len(out_lines)
            out_lines.append((vertex(*a), vertex(*b), flags, ids[0], ids[1], special, tag, NONE) + action)
            if mid != NONE:     # only what is drawn needs to be in the BSP
                dx, dy = b[0] - a[0], b[1] - a[1]
                segs.append(Seg(a[0], a[1], b[0], b[1], li, 0, 0.0, si, dx, dy))
                segs.append(Seg(b[0], b[1], a[0], a[1], li, 1, 0.0, si, -dx, -dy))

    def extras_of(self, s, si):
        """What version 10 adds to a sector: light effect, flags2, water, friction, wind, sky."""
        fx = s.get("effect")
        if fx not in LIGHT_FX:
            raise MapError(f"sector {si}: unknown light effect '{fx}'")
        flags2 = ((1 if s.get("endhurt") else 0) | (2 if s.get("close30") else 0)
                  | (4 if s.get("open300") else 0) | (8 if s.get("current") else 0))
        wx, wy = self.scroll_of(s.get("current") or s.get("wind"), f"sector {si}")
        sky = self.name(s["sky"], "texture") if "sky" in s else NONE
        return (LIGHT_FX[fx], flags2, int(s.get("water", -32768)),
                max(0, min(65535, int(s.get("friction", 0)))), wx, wy, sky)

    @staticmethod
    def scroll_of(value, what):
        """[x, y] in eighths of a unit a tic -> two signed bytes."""
        if value is None:
            return (0, 0)
        if not (isinstance(value, (list, tuple)) and len(value) == 2
                and all(isinstance(v, int) and -127 <= v <= 127 for v in value)):
            raise MapError(f"{what} \"scroll\" is [x, y], whole numbers from -127 to 127 (eighths of a unit a tic)")
        return tuple(value)

    @staticmethod
    def edge_special(at):
        found = [k for k in SPECIALS if k in at]
        if len(found) > 1:
            raise MapError("an edge cannot be both a switch and a button")
        return found[0] if found else None

    def edge_texture(self, at, s):
        tex = at.get("tex") or s["wall"]
        return SWITCH_WALLS.get(tex, tex)

    @staticmethod
    def on_piece(at, x):
        """Where x (along the whole edge, None = its middle) falls on this
        piece of it, or None if on another piece."""
        if x is None:
            x = at["_len"] / 2
        if not 0 <= x <= at["_len"]:
            raise MapError(f"x = {x} is past the end of its edge ({at['_len']:g} long)")
        local = x - at["_off"]
        last = at["_off"] + at["_piece"] >= at["_len"] - 1e-6
        return local if 0 <= local < at["_piece"] or (last and abs(local - at["_piece"]) < 1e-6) else None

    def decal_pic(self, name):
        file = short(f"dc_{name}") if isinstance(name, str) else None
        if not file or not self.has("sprites", file):
            raise MapError(f"unknown decal '{name}' (data/sprites/dc*.png)")
        return self.name(file, "decal")

    # --- BSP ----------------------------------------------------------------

    def is_convex(self, segs):
        if len({s.sector for s in segs}) > 1:
            return False
        return all(classify(s, p) == FRONT for p in segs for s in segs if s is not p)

    def choose_partition(self, segs):
        # Big seg sets try an evenly spaced sample of partition lines (the
        # cost is candidates x segs); fall back to all of them if none fits.
        step = max(1, len(segs) // MAX_CANDIDATES)
        return (self.best_partition(segs, segs[::step]) if step > 1 else None) \
            or self.best_partition(segs, segs)

    def best_partition(self, segs, candidates):
        best, best_cost, seen = None, None, set()
        for p in candidates:
            key = (p.line, p.dx > 0 or (p.dx == 0 and p.dy > 0))
            if key in seen:
                continue
            seen.add(key)
            front = back = splits = 0
            for s in segs:
                c = classify(s, p)
                if c == FRONT:
                    front += 1
                elif c == BACK:
                    back += 1
                else:
                    splits += 1
            if back == 0 and splits == 0:
                continue
            cost = splits * 8 + abs(front - back)
            if best_cost is None or cost < best_cost:
                best, best_cost = p, cost
        if best is None and candidates is segs:
            raise MapError("cannot build BSP: are all sectors closed and non-overlapping?")
        return best

    def build_bsp(self, segs):
        if self.is_convex(segs):
            self.subsectors.append((len(segs), len(self.segs)))
            self.segs += segs
            return SUBSECTOR | (len(self.subsectors) - 1)
        part = self.choose_partition(segs)
        front, back = [], []
        for s in segs:
            c = classify(s, part)
            if c == FRONT:
                front.append(s)
            elif c == BACK:
                back.append(s)
            else:
                f, b = split_seg(s, part)
                front.append(f)
                back.append(b)
        children = (self.build_bsp(front), self.build_bsp(back))
        self.nodes.append((part, bbox(front), bbox(back), children))
        return len(self.nodes) - 1

    # --- output -------------------------------------------------------------

    def build(self):
        edges, lines = self.build_lines()

        vertices, vertex_index = [], {}

        def vertex(x, y):
            key = (round(x * 65536), round(y * 65536))
            if key not in vertex_index:
                vertex_index[key] = len(vertices)
                vertices.append(key)
            return vertex_index[key]

        neighbours = [set() for _ in self.sectors]
        sides, out_lines, segs, decals = [], [], [], []
        for li, (a, b, fe, be) in enumerate(lines):
            # a teleporter or a switch works from a line's front side: the side that names it
            one_sided = tuple(TELEPORTS) + tuple(SPECIALS) + ("tolines",)
            if (be is not None and any(k in edges[be][3] for k in one_sided)
                    and not any(k in edges[fe][3] for k in one_sided)):
                a, b, fe, be = b, a, be, fe
            front_sector = edges[fe][2]
            back_sector = edges[be][2] if be is not None else None
            flags = 0
            illusory = be is not None and any(edges[x][3].get("illusory") for x in (fe, be))
            if illusory:
                sf, sb = self.sectors[front_sector], self.sectors[back_sector]
                if sf.get("type") or sb.get("type"):
                    raise MapError(f"illusory wall at {a}-{b}: the two sectors must be plain, not moving")
            sides.append(self.side(edges[fe], back_sector, illusory))
            side_ids = [len(sides) - 1, NONE]
            attrs = [edges[fe][3]]
            if be is not None:
                flags |= ML_TWOSIDED
                sides.append(self.side(edges[be], front_sector, illusory))
                side_ids[1] = len(sides) - 1
                attrs.append(edges[be][3])
                neighbours[front_sector].add(back_sector)
                neighbours[back_sector].add(front_sector)
            elif self.sectors[front_sector].get("type") == "door":
                flags |= ML_DONTPEGBOTTOM
            special, tag, on, action = 0, 0, NONE, (0, 0)
            kind = self.edge_special(edges[fe][3])
            if kind and self.on_piece(edges[fe][3], edges[fe][3].get("x")) is None:
                kind = None  # the switch is on another piece of this edge
            if kind:
                tag = edges[fe][3][kind]
                if not isinstance(tag, int) or not 0 < tag < 0x10000:
                    raise MapError(f"{kind} at {a}-{b}: the tag must be a number from 1 to 65535")
                if not any(sec.get("tag") == tag for sec in self.sectors):
                    raise MapError(f"{kind} at {a}-{b}: no sector has tag {tag}")
                special = SPECIALS[kind][0]
                at = edges[fe][3]
                action = action_of(at, f"{kind} at {a}-{b}")
                pic = at.get("decal", SPECIALS[kind][1])
                if pic:
                    decals.append((side_ids[0], li, self.decal_pic(pic),
                                   self.decal_pic(pic + "_on"),
                                   round(self.on_piece(at, at.get("x"))), at.get("z", DECAL_Z)))
            if illusory:
                if kind or any(k in edges[fe][3] for k in TELEPORTS):
                    raise MapError(f"{a}-{b}: an illusory wall is not also a switch or a teleporter")
                special = 4
            tele = next((k for k in TELEPORTS if k in edges[fe][3]), None)
            if tele:
                tp = edges[fe][3][tele]
                if kind:
                    raise MapError(f"{a}-{b}: a teleporter line is not also a switch")
                if not isinstance(tp, int) or not 0 < tp < 0x10000 or not any(
                        sec.get("tag") == tp for sec in self.sectors):
                    raise MapError(f"teleport at {a}-{b}: needs the tag of a sector with a teleportdest in it")
                special, tag = TELEPORTS[tele], tp
                if any(at.get("silent") for at in attrs):
                    action = (TEL_SILENT, 0)
            to = next((at for at in attrs if "tolines" in at), None)
            if to and not special:  # a teleporter to another line
                who = to.get("monsters")  # only monsters: "once" or "again"
                special = TELEPORTS["teleport" if not who else
                                    "monsterteleport_once" if who == "once" else "monsterteleport"]
                tag = to["tolines"]
                action = (TEL_TO_LINE | (TEL_REVERSED if to.get("reversed") else 0), 0)
            linetag = next((at["linetag"] for at in attrs if "linetag" in at), 0)
            # (a walk-over trigger on a solid piece of an edge can't be walked over: ignored)
            found = {k: at[k] for at in attrs for k in TRIGGERS if k in at and (k == "shoot" or be is not None)}
            if found:
                if len(found) > 1 or special:
                    raise MapError(f"{a}-{b}: a trigger line is only one thing (not also a switch or teleporter)")
                (name, tag), = found.items()
                if not isinstance(tag, int) or not 0 < tag < 0x10000 or not any(
                        sec.get("tag") == tag for sec in self.sectors):
                    raise MapError(f"{name} at {a}-{b}: no sector has tag {tag}")
                special = TRIGGERS[name]
                action = action_of(next(at for at in attrs if name in at), f"{name} at {a}-{b}")
            if linetag and not special:
                tag = linetag
            if be is not None:
                if any(at.get("block") for at in attrs):
                    flags |= ML_BLOCKING
                if any(at.get("blockmonsters") for at in attrs):
                    flags |= ML_BLOCKMONSTERS
            for at in attrs:
                for key, bit in LINE_FLAGS:
                    if at.get(key):
                        flags |= bit
                if at.get("unpeg_upper"):
                    flags |= ML_DONTPEGTOP
                if at.get("unpeg_lower"):
                    flags |= ML_DONTPEGBOTTOM
            out_lines.append((vertex(*a), vertex(*b), flags, side_ids[0], side_ids[1],
                              special, tag, on) + action)
            for side_id, (_, _, _, at) in zip(side_ids, [edges[fe]] + ([edges[be]] if be is not None else [])):
                found = at.get("decals", [])
                for d in [found] if isinstance(found, dict) else found:
                    if not isinstance(d, dict) or "pic" not in d:
                        raise MapError(f"decal at {a}-{b}: needs \"pic\"")
                    z = d.get("z", DECAL_Z)
                    if not isinstance(z, int) or not isinstance(d.get("x", 0), (int, float)):
                        raise MapError(f"decal at {a}-{b}: x and z must be numbers")
                    x = self.on_piece(at, d.get("x"))
                    if x is None:
                        continue
                    decals.append((side_id, li, self.decal_pic(d["pic"]), NONE, round(x), z))

            dx, dy = b[0] - a[0], b[1] - a[1]
            segs.append(Seg(a[0], a[1], b[0], b[1], li, 0, 0.0, front_sector, dx, dy))
            if be is not None:
                segs.append(Seg(b[0], b[1], a[0], a[1], li, 1, 0.0, back_sector, -dx, -dy))

        self.free_lines(vertex, sides, out_lines, segs)

        # each group of sectors that share a noise becomes a ring: every one names the next
        groups = {}
        for si, s in enumerate(self.sectors):
            if s.get("sound"):
                groups.setdefault(s["sound"], []).append(si)
        sound_next = {}
        for members in groups.values():
            if len(members) > 1:
                sound_next.update(zip(members, members[1:] + members[:1]))

        out_sectors = []
        for si, s in enumerate(self.sectors):
            kind = s.get("type")
            if kind not in SECTOR_TYPES:
                raise MapError(f"sector {si}: unknown type '{kind}'")
            lock = s.get("lock")
            if lock not in LOCKS or (lock and kind != "door"):
                raise MapError(f"sector {si}: 'lock' must be red, yellow or blue, on a door")
            floor, ceil, alt = s["floor"], s["ceil"], 0
            if kind == "door":
                alt, ceil = ceil, floor
            elif kind == "lift":
                lows = [self.sectors[n]["floor"] for n in neighbours[si]]
                alt = s.get("low", min(lows) if lows else floor)
            elif kind is None:
                alt = s.get("to", 0)
            elif kind in ("floor", "ceiling"):
                if "to" not in s:
                    raise MapError(f"sector {si}: a {kind} sector needs \"to\"")
                alt = s["to"]
                if (kind == "floor" and alt > ceil) or (kind == "ceiling" and alt < floor):
                    raise MapError(f"sector {si}: \"to\" would close the sector inside out")
            tag = s.get("tag", 0)
            if not isinstance(tag, int) or not 0 <= tag < 0x10000:
                raise MapError(f"sector {si}: the tag must be a number from 1 to 65535")
            breakable, hidden = bool(s.get("breakable")), bool(s.get("hidden"))
            if (breakable or hidden) and kind != "door":
                raise MapError(f"sector {si}: \"breakable\" and \"hidden\" are for doors")
            if breakable and (s.get("lock") or hidden):
                raise MapError(f"sector {si}: a breakable wall is not hidden or locked")
            # a self-moving floor or ceiling is "remote" only if it waits to be set off
            remote = bool(s.get("remote")) or breakable or (kind in ("floor", "ceiling") and not s.get("cycle"))
            if s.get("remote") and kind not in ("door", "lift") and not s.get("cycle"):
                raise MapError(f"sector {si}: \"remote\" is for doors, lifts and crushers (\"cycle\")")
            cycle = bool(s.get("cycle"))
            if cycle and kind not in ("floor", "ceiling"):
                raise MapError(f"sector {si}: \"cycle\" is for floors and ceilings")
            ceiltex = s["ceiltex"]
            out_sectors.append((
                floor, ceil, alt,
                self.name(s["floortex"], "flat"),
                NONE if ceiltex == "sky" else self.name(ceiltex, "flat"),
                max(0, min(255, s.get("light", 160))),
                SECTOR_TYPES[kind] | LOCKS[lock] << 4,
                tag, (SECTOR_REMOTE if remote else 0) | (SECTOR_SECRET if s.get("secret") else 0)
                | (SECTOR_BREAKABLE if breakable else 0) | (SECTOR_HIDDEN if hidden else 0)
                | (SECTOR_CYCLE if cycle else 0) | (SECTOR_CLOSET if s.get("closet") else 0),
                max(0, min(255, int(s.get("pulse", 0)))),
                max(0, min(255, int(s.get("damage", 0)))))
                + self.scroll_of(s.get("scroll"), f"sector {si}") + (sound_next.get(si, NONE),)
                + self.extras_of(s, si))

        self.segs, self.subsectors, self.nodes = [], [], []
        self.build_bsp(segs)

        out_segs = []
        for s in self.segs:
            angle = int(math.atan2(s.dy, s.dx) / (2 * math.pi) * 2 ** 32) & 0xFFFFFFFF
            out_segs.append((vertex(s.x1, s.y1), vertex(s.x2, s.y2), s.line, s.side,
                             angle, round(s.offset * 65536)))
        out_nodes = []
        for part, fbox, bbox_, children in self.nodes:
            out_nodes.append((round(part.x1 * 65536), round(part.y1 * 65536),
                              part.dx * 65536, part.dy * 65536,
                              *fbox, *bbox_, *children))

        things = []
        players = 0
        for t in self.src.get("things", []):
            players += t["type"] == "player"
            things.append((t["x"], t["y"], t.get("angle", 0) % 360 | (0x8000 if t.get("deaf") else 0),
                           self.name(t["type"], "thing"),
                           t.get("tag", 0)))
        if players != 1:
            raise MapError("the map needs exactly one player start")

        sky = self.name(self.src["sky"], "texture") if "sky" in self.src else 0xFFFFFFFF
        level_name = self.src.get("name", "")
        if any(ord(c) > 0xFF or ord(c) < 0x20 for c in level_name):
            raise MapError("name may only use Latin-1 characters (the fonts have no others)")
        if len(level_name.encode("utf-8")) > 31:
            raise MapError("name must be at most 31 bytes of UTF-8 (accented letters take 2)")

        out = bytearray()
        out += struct.pack("<4sI", MAGIC, VERSION)
        decals.sort(key=lambda d: d[0])
        out += struct.pack("<10I", len(self.names), len(vertices), len(out_sectors), len(sides),
                           len(out_lines), len(out_segs), len(self.subsectors),
                           len(out_nodes), len(things), len(decals))
        out += struct.pack("<I32s", sky, level_name.encode("utf-8"))
        for n in self.names:
            out += struct.pack("32s", n.encode("ascii"))
        for v in vertices:
            out += struct.pack("<ii", *v)
        for s in out_sectors:
            out += struct.pack("<hhhHHBBHBBBbbHBBhHbbH", *s)
        for s in sides:
            out += struct.pack("<hhHHHHbb", *s)
        for l in out_lines:
            out += struct.pack("<HHHHHHHHBB", *l)
        for s in out_segs:
            out += struct.pack("<HHHHIi", *s)
        for s in self.subsectors:
            out += struct.pack("<HH", *s)
        for n in out_nodes:
            out += struct.pack("<iiii8hHH", *n)
        for t in things:
            out += struct.pack("<hhHHH", *t)
        for d in decals:
            out += struct.pack("<HHHHhh", *d)
        out += self.routes()
        return bytes(out)

    def routes(self):
        """The optional block of waypoints and links the deathmatch bots go by ("bots" in the
        map; see tools/botroutes.py): "BOTS", two counts, the points, the links."""
        section = self.src.get("bots")
        if not section:
            return b""
        points, links = section.get("points", []), section.get("links", [])
        kinds = {None: 0, "lift": 1, "door": 2, "tele": 3}
        if len(points) > 1024 or len(links) > 8192:
            raise MapError("bots: at most 1024 points and 8192 links")
        out = bytearray(struct.pack("<4sHH", b"BOTS", len(points), len(links)))
        for x, y in points:
            out += struct.pack("<hh", x, y)
        for link in links:
            a, b = link[0], link[1]
            kind = link[2] if len(link) > 2 else None
            if not (0 <= a < len(points) and 0 <= b < len(points)) or kind not in kinds:
                raise MapError(f"bots: bad link {link}")
            out += struct.pack("<HHBx", a, b, kinds[kind])
        return bytes(out)


def bbox(segs):
    xs = [v for s in segs for v in (s.x1, s.x2)]
    ys = [v for s in segs for v in (s.y1, s.y2)]
    return (math.ceil(max(ys)), math.floor(min(ys)), math.floor(min(xs)), math.ceil(max(xs)))


def build(path, data_dir):
    try:
        src = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        raise MapError(f"invalid JSON: {e}")
    try:
        return Builder(src, data_dir).build()
    except KeyError as e:
        raise MapError(f"missing field {e}")
