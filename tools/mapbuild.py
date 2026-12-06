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
         "type": "door" | "lift",             # optional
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

Sector types: "door" starts closed and opens to its "ceil"; "lift" starts
at its "floor" and lowers to "low" (default: its lowest neighbour floor).
Solid walls of a door sector (its tracks) are lower-unpegged so they stay
put while the door moves. A door with "lock": "red" or "yellow" only opens
for a player holding that keycard; unless the sector says otherwise its
face ("upper") and tracks ("wall") get the matching colored textures
(doorred/trakred, dooryel/trakyel).

Binary format (little-endian), counts in header order:

    header      "FJMP", u32 version, u32 count[9] (names, vertices, sectors,
                sides, lines, segs, subsectors, nodes, things), u32 sky name,
                char level_name[32] (UTF-8, NUL-padded)
    names       char[32] each: texture, flat and thing type names
    vertices    i32 x, i32 y (16.16 fixed point)
    sectors     i16 floor, i16 ceil, i16 alt, u16 floor flat, u16 ceil flat
                (0xFFFF = sky), u8 light, u8 type: low 4 bits the kind
                (0 normal, 1 door, 2 lift), high 4 bits the lock
                (0 none, 1 red, 2 yellow)
    sides       i16 xoff, i16 yoff, u16 upper, u16 lower, u16 mid
                (0xFFFF = none), u16 sector
    lines       u16 v1, u16 v2, u16 flags, u16 side[2] (0xFFFF = none)
    segs        u16 v1, u16 v2, u16 line, u16 side, u32 angle (BAM),
                i32 offset along the line (16.16)
    subsectors  u16 seg count, u16 first seg
    nodes       i32 x, y, dx, dy (16.16), i16 bbox[2][4] (top, bottom,
                left, right; front child then back), u16 child[2]
                (bit 15 set = subsector). The root is the last node.
    things      i16 x, i16 y, u16 angle (degrees), u16 type name
"""

import json
import math
import struct

MAGIC = b"FJMP"
VERSION = 3
NONE = 0xFFFF
# Partition lines tried per BSP node; more segs than this are sampled.
MAX_CANDIDATES = 48
SUBSECTOR = 0x8000

ML_TWOSIDED = 4
ML_DONTPEGTOP = 8
ML_DONTPEGBOTTOM = 16

SECTOR_TYPES = {None: 0, "door": 1, "lift": 2}
LOCKS = {None: 0, "red": 1, "yellow": 2}
LOCK_TEXTURES = {"red": ("doorred", "trakred"), "yellow": ("dooryel", "trakyel")}
FRONT, BACK, SPLIT = 0, 1, 2


class MapError(Exception):
    pass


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

    def name(self, name, kind):
        folder = {"texture": "textures", "flat": "flats"}.get(kind)
        if folder and not (self.data_dir / folder / f"{name}.png").exists():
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
            result += [(u, v, si, at) for u, v in zip(chain, chain[1:])]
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

    def side(self, edge, neighbour):
        _, _, si, at = edge
        s = self.sectors[si]
        upper = lower = mid = NONE
        if neighbour is None:
            mid = self.name(at.get("tex") or s["wall"], "texture")
        else:
            n = self.sectors[neighbour]
            for part in ("upper", "lower"):
                tex = (at.get(part) or n.get(part) or s.get(part)
                       or n.get("wall") or s.get("wall"))
                idx = self.name(tex, "texture")
                if part == "upper":
                    upper = idx
                else:
                    lower = idx
        return (at.get("xoff", 0), at.get("yoff", 0), upper, lower, mid, si)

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
        sides, out_lines, segs = [], [], []
        for li, (a, b, fe, be) in enumerate(lines):
            front_sector = edges[fe][2]
            back_sector = edges[be][2] if be is not None else None
            flags = 0
            sides.append(self.side(edges[fe], back_sector))
            side_ids = [len(sides) - 1, NONE]
            attrs = [edges[fe][3]]
            if be is not None:
                flags |= ML_TWOSIDED
                sides.append(self.side(edges[be], front_sector))
                side_ids[1] = len(sides) - 1
                attrs.append(edges[be][3])
                neighbours[front_sector].add(back_sector)
                neighbours[back_sector].add(front_sector)
            elif self.sectors[front_sector].get("type") == "door":
                flags |= ML_DONTPEGBOTTOM
            for at in attrs:
                if at.get("unpeg_upper"):
                    flags |= ML_DONTPEGTOP
                if at.get("unpeg_lower"):
                    flags |= ML_DONTPEGBOTTOM
            out_lines.append((vertex(*a), vertex(*b), flags, side_ids[0], side_ids[1]))

            dx, dy = b[0] - a[0], b[1] - a[1]
            segs.append(Seg(a[0], a[1], b[0], b[1], li, 0, 0.0, front_sector, dx, dy))
            if be is not None:
                segs.append(Seg(b[0], b[1], a[0], a[1], li, 1, 0.0, back_sector, -dx, -dy))

        out_sectors = []
        for si, s in enumerate(self.sectors):
            kind = s.get("type")
            if kind not in SECTOR_TYPES:
                raise MapError(f"sector {si}: unknown type '{kind}'")
            lock = s.get("lock")
            if lock not in LOCKS or (lock and kind != "door"):
                raise MapError(f"sector {si}: 'lock' must be red or yellow, on a door")
            floor, ceil, alt = s["floor"], s["ceil"], 0
            if kind == "door":
                alt, ceil = ceil, floor
            elif kind == "lift":
                lows = [self.sectors[n]["floor"] for n in neighbours[si]]
                alt = s.get("low", min(lows) if lows else floor)
            ceiltex = s["ceiltex"]
            out_sectors.append((
                floor, ceil, alt,
                self.name(s["floortex"], "flat"),
                NONE if ceiltex == "sky" else self.name(ceiltex, "flat"),
                max(0, min(255, s.get("light", 160))),
                SECTOR_TYPES[kind] | LOCKS[lock] << 4))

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
            things.append((t["x"], t["y"], t.get("angle", 0) % 360, self.name(t["type"], "thing")))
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
        out += struct.pack("<9I", len(self.names), len(vertices), len(out_sectors), len(sides),
                           len(out_lines), len(out_segs), len(self.subsectors),
                           len(out_nodes), len(things))
        out += struct.pack("<I32s", sky, level_name.encode("utf-8"))
        for n in self.names:
            out += struct.pack("32s", n.encode("ascii"))
        for v in vertices:
            out += struct.pack("<ii", *v)
        for s in out_sectors:
            out += struct.pack("<hhhHHBB", *s)
        for s in sides:
            out += struct.pack("<hhHHHH", *s)
        for l in out_lines:
            out += struct.pack("<HHHHH", *l)
        for s in out_segs:
            out += struct.pack("<HHHHIi", *s)
        for s in self.subsectors:
            out += struct.pack("<HH", *s)
        for n in out_nodes:
            out += struct.pack("<iiii8hHH", *n)
        for t in things:
            out += struct.pack("<hhHH", *t)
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
