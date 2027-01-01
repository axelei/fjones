"""What the level editor does to a level, without any window: the level is the
game's own JSON (see tools/mapbuild.py), changed in place, so that whatever the
editor doesn't know about is kept."""

import json
import math
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
# In the packaged editor (scripts/package_editor.py) everything is in app/, beside data/.
PACKED = (HERE / "things.json").exists()
TOOLS = HERE if PACKED else HERE.parent
DATA = HERE.parent / "data" if PACKED else HERE.parents[1] / "data"
sys.path.insert(0, str(TOOLS))
import mapfmt  # noqa: E402
from shortnames import fixed, short  # noqa: E402


def python(script):
    """The command that runs another of the editor's scripts."""
    # (packaged, the editor's program is also its Python: see launcher.py)
    own = [sys.executable, "--run"] if getattr(sys, "frozen", False) else [sys.executable.replace("pythonw", "python")]
    return own + [str(HERE / script)]

UNDO_DEPTH = 100
# entries of the game's table that are not put in a map
NOT_PLACED = {"grenade", "energyball", "plasmabolt", "demonball", "acid", "puff", "teleorb", "spark", "blood",
              "explosion", "plasmaboom", "demonboom", "zap", "acidsplash"}


def thing_table():
    """{name: (sprite picture, radius, height, monster)} out of src/p_mobj.c."""
    if PACKED:  # written there when it was packaged
        return json.loads((HERE / "things.json").read_text(encoding="utf-8"))
    source = (HERE.parents[1] / "src/p_mobj.c").read_text(encoding="utf-8")
    table = source[source.index("mobjinfo_t mobjinfo[] = {"):]
    table = table[:table.index("\n};")]
    found = {}
    for entry in re.split(r"\n    (?=\{)", table)[1:]:
        named = dict(re.findall(r'\.(name|sprite|radius|height) = "?(\w+)', entry))
        plain = re.match(r'\{\s*"(\w+)",\s*(?:"(\w+)"|NULL),\s*(\d+),\s*(\d+)', entry)
        if plain:
            name, sprite, radius, height = plain.groups()
        elif "name" in named:
            name, sprite = named["name"], named.get("sprite")
            radius, height = named.get("radius", 0), named.get("height", 0)
        else:
            continue
        if name.startswith("player") or name == "dmstart":  # not drawn in the game: its own seen from outside
            sprite = "plw10"
        if name not in NOT_PLACED:
            found[name] = (sprite, int(radius) or 16, int(height), ".monster" in entry)
    return found


def split_fields(entry):
    """The values of a C initializer written without names."""
    parts, depth, part, quoted = [], 0, "", False
    for c in entry:
        quoted ^= c == '"'
        if not quoted and c in "({":
            depth += 1
        elif not quoted and c in ")}":
            depth -= 1
        if c == "," and depth == 1 and not quoted:
            parts.append(part.strip())
            part = ""
        elif depth >= 1 and not (c == "{" and depth == 1):
            part += c
    parts.append(part.strip())
    return parts


def rules_schema():
    """What rules.ini can change (src/modrules.c), with the game's own values:
    {"monster": {name: {key: default}}, "weapon": ..., "thing": ..., "ammo": {"": ...}}."""
    if PACKED:
        return json.loads((HERE / "rules.json").read_text(encoding="utf-8"))
    src = HERE.parents[1] / "src"
    table = (src / "p_mobj.c").read_text(encoding="utf-8")
    table = table[table.index("mobjinfo_t mobjinfo[] = {"):]
    table = re.sub(r"/\*.*?\*/", "", table[:table.index("\n};")], flags=re.S)
    enemies = (src / "p_enemy.c").read_text(encoding="utf-8")
    monsters = {n: dict(re.findall(r'\.(\w+) = "?(\w+)', body))
                for n, body in re.findall(r"\bmonsterinfo_t (\w+) = \{(.*?)\n\};", enemies, re.S)}
    order = ("name sprite radius height flags pickup amount score message anim numanim anim_tics rise monster "
             "health speed burst burst_sound splash").split()
    out = {"monster": {}, "weapon": {}, "thing": {}, "ammo": {}}
    for entry in re.split(r"\n    (?=\{)", table)[1:]:
        entry = entry.strip().rstrip(",")
        if entry.startswith("{ .") or entry.startswith("{."):
            f = dict(re.findall(r'\.(\w+) = &?"?(\w+)', entry))
        else:
            values = split_fields(entry)
            at = next((i for i, v in enumerate(values) if v.startswith("FRAMES")), None)
            if at is not None:
                values[at:at + 1] = [values[at], values[at]]
            f = {k: v.strip('"&') for k, v in zip(order, values)}
        name = f.get("name")
        if not name or name.startswith("player") or name == "dmstart":
            continue
        number = lambda key, source=f: int(source[key]) if str(source.get(key, "")).isdigit() else 0
        info = monsters.get(f.get("monster", ""))
        if info is not None:
            keys = {k: number(k, info) for k in ("health", "speed", "pellets")}
            keys["damage"] = f"{number('damage_min', info)}-{number('damage_max', info)}"
            if info.get("lob") == "true":
                keys["lob_damage"] = f"{number('lob_damage_min', info)}-{number('lob_damage_max', info)}"
            if number("aim_error", info):
                keys["aim_error"] = number("aim_error", info)
            keys.update(score=number("score"), drop=info.get("drop", "none"))
            out["monster"][name] = keys
        else:
            keys = {}
            if f.get("pickup", "PICKUP_NONE") != "PICKUP_NONE":
                keys["amount"] = f.get("amount", "0") if not number("amount") else number("amount")
            keys["score"] = number("score")
            for k in ("health", "speed", "splash"):
                if number(k):
                    keys[k] = number(k)
            out["thing"][name] = keys
    weapons = (src / "p_weapon.c").read_text(encoding="utf-8")
    rows = weapons[weapons.index("weaponinfo[NUMWEAPONS] = {"):]
    rows = re.findall(r"^    (\{.*\}),$", rows[:rows.index("\n};")], re.M)
    names = ("knife", "pistol", "shotgun", "smg", "launcher", "plasma")
    for name, row in zip(names, rows):
        v = split_fields(row)
        keys = {"damage": int(v[-3]), "dice": int(v[-2])}
        if name == "launcher":
            keys = {"damage": out["thing"]["grenade"]["splash"]}
        if name == "shotgun":
            keys["pellets"] = int(v[-1])
        if v[1] != "AM_NONE":
            keys["ammo"] = int(v[2])
        out["weapon"][name] = keys
    most = re.search(r"maxammo\[NUMAMMO\] = \{(.*?)\}", weapons).group(1).split(",")
    out["ammo"][""] = dict(zip(("bullets", "shells", "grenades", "plasma"), map(int, most)))
    return out


def loop_of(hole):
    """A hole is a list of points, or {"poly": points, ...}."""
    return hole["poly"] if isinstance(hole, dict) else hole


def xy(point):
    return point[0], point[1]


def area(loop):
    return abs(sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(loop, loop[1:] + loop[:1]))) / 2


def on_segment(p, a, b):
    cross = (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])
    return (cross == 0 and min(a[0], b[0]) <= p[0] <= max(a[0], b[0])
            and min(a[1], b[1]) <= p[1] <= max(a[1], b[1]))


def inside(p, loop):
    x, y, odd = p[0], p[1], False
    for a, b in zip(loop, loop[1:] + loop[:1]):
        if (a[1] > y) != (b[1] > y) and x < a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]):
            odd = not odd
    return odd


def distance(p, a, b):
    """From p to the segment a-b."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = dx * dx + dy * dy
    t = max(0, min(1, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / length)) if length else 0
    return math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy)


def new_level():
    return {"name": "New level", "sky": "sky1",
            "defaults": {"floortex": "floor1", "ceiltex": "ceil1", "wall": "concret1", "light": 160},
            "sectors": [], "things": []}


class Level:
    def __init__(self, path=None):
        self.path = Path(path) if path else None
        self.data = json.loads(self.path.read_text(encoding="utf-8")) if path else new_level()
        self.data.setdefault("sectors", [])
        self.data.setdefault("things", [])
        self.undo_stack, self.redo_stack = [], []
        self.saved = self.snapshot()

    # --- files and history ---------------------------------------------------

    def snapshot(self):
        return json.dumps(self.data)

    def changed(self):
        return self.snapshot() != self.saved

    def save(self, path=None):
        self.path = Path(path) if path else self.path
        mapfmt.write(self.path, self.data)
        self.saved = self.snapshot()

    def remember(self, before=None):
        """Call before a change (or give the snapshot taken before it)."""
        self.undo_stack.append(before or self.snapshot())
        del self.undo_stack[:-UNDO_DEPTH]
        self.redo_stack.clear()

    def step(self, back):
        source, other = (self.undo_stack, self.redo_stack) if back else (self.redo_stack, self.undo_stack)
        if not source:
            return False
        other.append(self.snapshot())
        self.data = json.loads(source.pop())
        return True

    # --- looking -------------------------------------------------------------

    def loops(self, sector):
        s = self.data["sectors"][sector]
        return [s["poly"]] + [loop_of(h) for h in s.get("holes", [])]

    def edges(self):
        """(sector, loop, index, from point, to point) of every edge."""
        for si in range(len(self.data["sectors"])):
            for li, loop in enumerate(self.loops(si)):
                for i, point in enumerate(loop):
                    yield si, li, i, point, loop[(i + 1) % len(loop)]

    def sector_at(self, p):
        """The smallest sector p is in (holes left out), or None."""
        found = [si for si, s in enumerate(self.data["sectors"])
                 if inside(p, s["poly"]) and not any(inside(p, loop_of(h)) for h in s.get("holes", []))]
        return min(found, key=lambda si: area(self.data["sectors"][si]["poly"]), default=None)

    def edge_at(self, p, reach):
        """The (sector, loop, index) of the edge nearest p, taking the side p is on."""
        near = []
        for si, li, i, a, b in self.edges():
            d = distance(p, a, b)
            if d <= reach:
                near.append((round(d, 3), si, li, i))
        if not near:
            return None
        here = self.sector_at(p)
        nearest = min(near)[0]
        best = min(near, key=lambda n: (n[0] > nearest + 0.01, n[1] != here, n[0]))
        return best[1:]

    def vertex_at(self, p, reach):
        points = {xy(a) for _, _, _, a, _ in self.edges()}
        for line in self.data.get("lines", []):
            points |= {tuple(line["a"]), tuple(line["b"])}
        best = min(points, key=lambda v: math.dist(p, v), default=None)
        return best if best and math.dist(p, best) <= reach else None

    # --- rooms ---------------------------------------------------------------

    def add_sector(self, points, like=None):
        """A new room. Drawn inside another, it becomes a hole of that one.
        `like`: a sector to take heights, textures and light from."""
        points = [list(p) for p in points]
        if len(points) < 3 or area(points) == 0:
            raise ValueError("a room needs at least three corners that don't lie on one line")
        middle = (sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points))
        parent = self.sector_at(middle)
        if parent is None:  # an odd shape: try beside its first wall
            a, b = points[0], points[1]
            parent = self.sector_at(((a[0] + b[0]) / 2, (a[1] + b[1]) / 2))
        touching = parent is not None and any(
            on_segment(p, a, b) for p in points for loop in self.loops(parent)
            for a, b in zip(loop, loop[1:] + loop[:1]))
        if parent is not None and not all(inside(p, self.data["sectors"][parent]["poly"]) or touching
                                          for p in points):
            parent = None
        if touching and inside(middle, self.data["sectors"][parent]["poly"]):
            raise ValueError("this room overlaps another: draw it next to the other room, or wholly inside it")
        source = like if like is not None else parent
        base = {"floor": 0, "ceil": 128}
        if source is not None:
            old = self.data["sectors"][source]
            base = {k: old[k] for k in ("floor", "ceil", "floortex", "ceiltex", "light", "wall") if k in old}
        self.data["sectors"].append(dict(base, poly=points))
        if parent is not None and not touching:
            self.data["sectors"][parent].setdefault("holes", []).append([list(p) for p in points])
        return len(self.data["sectors"]) - 1

    def delete_sector(self, sector):
        gone = self.data["sectors"].pop(sector)
        corners = {xy(p) for p in gone["poly"]}
        for s in self.data["sectors"]:  # the hole it stood in
            holes = [h for h in s.get("holes", []) if {xy(p) for p in loop_of(h)} != corners]
            if holes:
                s["holes"] = holes
            else:
                s.pop("holes", None)

    def move_points(self, moves):
        """{(x, y): (new x, new y)} for every point of the level at those places."""
        for _, _, _, a, _ in list(self.edges()):
            if xy(a) in moves:
                a[0:2] = moves[xy(a)]
        for line in self.data.get("lines", []):
            for end in ("a", "b"):
                if tuple(line[end]) in moves:
                    line[end] = list(moves[tuple(line[end])])

    def split_edge(self, edge, at):
        """A new corner at `at` on this edge, and on every edge lying along the same line there."""
        si, li, i = edge
        loop = self.loops(si)[li]
        ends = {xy(loop[i]), xy(loop[(i + 1) % len(loop)])}
        twins = [(s, l, j) for s, l, j, a, b in self.edges() if {xy(a), xy(b)} == ends]
        for s, l, j in sorted(twins, reverse=True):
            loop = self.loops(s)[l]
            point = list(at)
            if len(loop[j]) > 2:  # pictures and switches stay on the first half
                rest = {k: v for k, v in loop[j][2].items()
                        if k not in ("decals", "switch", "button", "decal", "x", "z")}
                if rest:
                    point.append(json.loads(json.dumps(rest)))
            loop.insert(j + 1, point)

    def delete_vertex(self, v):
        for si in range(len(self.data["sectors"])):
            for loop in self.loops(si):
                if len(loop) > 3:
                    loop[:] = [p for p in loop if xy(p) != v]
                elif any(xy(p) == v for p in loop):
                    raise ValueError("a room with three corners can't lose one: delete the room")

    def edge_attributes(self, edge):
        si, li, i = edge
        point = self.loops(si)[li][i]
        return point[2] if len(point) > 2 else {}

    def set_edge_attribute(self, edge, key, value):
        si, li, i = edge
        point = self.loops(si)[li][i]
        if len(point) < 3:
            point.append({})
        set_key(point[2], key, value)
        if not point[2]:
            del point[2]

    # --- things --------------------------------------------------------------

    def thing_at(self, p, table, reach):
        best = None
        for i, t in enumerate(self.data["things"]):
            d = math.dist(p, (t["x"], t["y"]))
            if d <= max(reach, table.get(t["type"], (None, 16))[1]) and (best is None or d < best[0]):
                best = d, i
        return best[1] if best else None


MOD = None        # the mod whose pictures are used too
MOD_PICTURES = None  # them, as PNGs


def use_mod(folder):
    """The pictures of this mod count besides the game's, and win over them
    (None: the game's only). Also what to call again once the mod has changed."""
    global MOD, MOD_PICTURES
    import mapbuild
    MOD = Path(folder) if folder else None
    MOD_PICTURES, mapbuild.GAME = None, set()
    if MOD and MOD.is_dir():
        import modpics
        MOD_PICTURES, mapbuild.GAME = modpics.unpack(MOD, DATA / "palette.pal")


def picture_names(folder, pattern="*.png"):
    found = {p.stem for p in (DATA / folder).glob(pattern)}
    if MOD_PICTURES:
        found |= {p.stem for p in (MOD_PICTURES / folder).glob(pattern)}
    return sorted(found)


SETTINGS = Path(os.environ.get("FJ_EDITOR_SETTINGS") or Path.home() / ".fjones-editor.json")


def setting(name):
    try:
        return json.loads(SETTINGS.read_text(encoding="utf-8"))[name]
    except (OSError, ValueError, KeyError, TypeError):
        return None


def keep_setting(name, value):
    try:
        kept = json.loads(SETTINGS.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        kept = {}
    kept[name] = value
    SETTINGS.write_text(json.dumps(kept), encoding="utf-8")


def picture_file(folder, name):
    """The file of a picture. Levels name decals as the art scripts do ("poster1"), the files
    have DOS names ("dcpostr1"): the same translation the map builder does."""
    if folder == "sprites" and name.startswith("dc"):
        name = short("dc_" + name[2:])
    if MOD_PICTURES and (MOD_PICTURES / folder / f"{name}.png").exists():
        return MOD_PICTURES / folder / f"{name}.png"
    return DATA / folder / f"{name}.png"


def decal_names():
    """The decals there are, by the names levels use."""
    long = {v: k[3:] for k, v in fixed.items() if k.startswith("dc_")}
    return sorted(long.get(stem, stem[2:]) for stem in picture_names("sprites", "dc*.png"))


def set_key(d, key, value):
    """Blank (None, "" or False) takes the key away."""
    if value is None or value == "" or value is False:
        d.pop(key, None)
    else:
        d[key] = value


# --- shapes, pieces, copies and links --------------------------------------------

LINKS = ("switch", "button", "walk", "rewalk", "shoot", "teleport")  # what a wall can do to a tag


def rectangle(a, b):
    (x0, y0), (x1, y1) = (min(a[0], b[0]), min(a[1], b[1])), (max(a[0], b[0]), max(a[1], b[1]))
    return [(x0, y0), (x0, y1), (x1, y1), (x1, y0)]


def circle(center, edge, sides):
    radius = math.dist(center, edge)
    points = []
    for i in range(sides):
        turn = -2 * math.pi * i / sides
        p = (round(center[0] + radius * math.cos(turn)), round(center[1] + radius * math.sin(turn)))
        if p not in points:
            points.append(p)
    return points


def add_door(level, a, b):
    """A closed door in a gap between two rooms."""
    door = level.add_sector(rectangle(a, b))
    s = level.data["sectors"][door]
    # (a door starts closed, and "ceil" is what it opens to)
    s.update(type="door", ceil=s.get("floor", 0) + 128, upper="door1", wall="doortrak")
    return door


def add_stairs(level, a, b, steps, rise):
    """Steps along the longer side of the rectangle, going up from `a` towards `b`."""
    wide = abs(b[0] - a[0]) >= abs(b[1] - a[1])
    axis = 0 if wide else 1
    length = abs(b[axis] - a[axis])
    if steps < 1 or length < steps or a[0] == b[0] or a[1] == b[1]:
        raise ValueError("too small for that many steps")
    outline = rectangle(a, b)
    middle = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
    parent = level.sector_at(middle)
    if parent is not None and not all(inside(p, level.data["sectors"][parent]["poly"]) for p in outline):
        parent = None
    base = level.data["sectors"][parent] if parent is not None else {"floor": 0, "ceil": 128}
    base = {k: base[k] for k in ("floor", "ceil", "floortex", "ceiltex", "light", "wall") if k in base}
    sign = 1 if b[axis] > a[axis] else -1
    made = []
    for i in range(steps):
        start, end = list(a), list(b)
        start[axis] = a[axis] + sign * (length * i // steps)
        end[axis] = a[axis] + sign * (length * (i + 1) // steps)
        height = base.get("floor", 0) + rise * (i + 1)
        level.data["sectors"].append(dict(base, floor=height, lower="step1", ceil=max(base.get("ceil", 128), height + 72),
                                          poly=[list(p) for p in rectangle(start, end)]))
        made.append(len(level.data["sectors"]) - 1)
    if parent is not None:
        level.data["sectors"][parent].setdefault("holes", []).append([list(p) for p in outline])
    return made


def copy_of(level, rooms, things):
    sectors = [level.data["sectors"][i] for i in sorted(rooms)]
    lines = [l for l in level.data.get("lines", [])
             if any(inside(((l["a"][0] + l["b"][0]) / 2, (l["a"][1] + l["b"][1]) / 2), s["poly"]) for s in sectors)]
    return json.loads(json.dumps({"sectors": sectors, "lines": lines,
                                  "things": [level.data["things"][i] for i in sorted(things)]}))


def paste(level, clip, dx, dy):
    """Puts the copy in, moved by dx, dy. Returns (rooms, things) made."""
    clip = json.loads(json.dumps(clip))
    first_room, first_thing = len(level.data["sectors"]), len(level.data["things"])
    for s in clip["sectors"]:
        for loop in [s["poly"]] + [loop_of(h) for h in s.get("holes", [])]:
            for p in loop:
                p[0], p[1] = p[0] + dx, p[1] + dy
    for t in clip["things"]:
        t["x"], t["y"] = t["x"] + dx, t["y"] + dy
    # a room copied into another stands in it
    for s in clip["sectors"]:
        xs, ys = [p[0] for p in s["poly"]], [p[1] for p in s["poly"]]
        parent = level.sector_at(((min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2))
        if parent is not None and parent < first_room \
                and all(inside(p, level.data["sectors"][parent]["poly"]) for p in s["poly"]):
            level.data["sectors"][parent].setdefault("holes", []).append([list(p[:2]) for p in s["poly"]])
    level.data["sectors"] += clip["sectors"]
    level.data["things"] += clip["things"]
    for line in clip.get("lines", []):
        for end in ("a", "b"):
            line[end] = [line[end][0] + dx, line[end][1] + dy]
        level.data.setdefault("lines", []).append(line)
    return (set(range(first_room, len(level.data["sectors"]))),
            set(range(first_thing, len(level.data["things"]))))


def all_walls(level):
    """(attributes, from, to) of every wall and free line."""
    for _, _, _, a, b in level.edges():
        yield (a[2] if len(a) > 2 else {}), xy(a), xy(b)
    for line in level.data.get("lines", []):
        yield line, tuple(line["a"]), tuple(line["b"])


def new_tag(level):
    used = [s.get("tag", 0) for s in level.data["sectors"]] + [t.get("tag", 0) for t in level.data["things"]]
    for at, _, _ in all_walls(level):
        used += [at[k] for k in LINKS + ("monsterteleport", "monsterteleport_once") if isinstance(at.get(k), int)]
    return max(used, default=0) + 1


def link(level, edge, kind, sector):
    """The wall (or the line inside a room, by its number) moves or teleports to the room."""
    room = level.data["sectors"][sector]
    tag = room.get("tag") or new_tag(level)
    room["tag"] = tag
    if isinstance(edge, int):
        put = lambda key, value: set_key(level.data["lines"][edge], key, value)
    else:
        put = lambda key, value: level.set_edge_attribute(edge, key, value)
    for other in LINKS:
        put(other, None)
    put(kind, tag)


def centre(level, sector):
    poly = level.data["sectors"][sector]["poly"]
    return (sum(p[0] for p in poly) / len(poly), sum(p[1] for p in poly) / len(poly))


def connections(level, selected):
    """(from, to) for what the selection is linked with."""
    kind, what = selected
    keys = LINKS + ("monsterteleport", "monsterteleport_once")
    rooms = {}
    for i, s in enumerate(level.data["sectors"]):
        if s.get("tag"):
            rooms.setdefault(s["tag"], []).append(i)
    middle = lambda a, b: ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
    if kind == "wall":
        at = level.edge_attributes(what)
        si, li, i = what
        loop = level.loops(si)[li]
        here = middle(loop[i], loop[(i + 1) % len(loop)])
        return [(here, centre(level, r)) for k in keys for r in rooms.get(at.get(k), [])]
    if kind == "line":
        line = level.data["lines"][what]
        here = middle(line["a"], line["b"])
        return [(here, centre(level, r)) for k in keys for r in rooms.get(line.get(k), [])]
    if kind == "sector":
        tag = level.data["sectors"][what].get("tag")
        if not tag:
            return []
        to = centre(level, what)
        found = [(middle(a, b), to) for at, a, b in all_walls(level) if any(at.get(k) == tag for k in keys)]
        return found + [((t["x"], t["y"]), to) for t in level.data["things"] if t.get("tag") == tag]
    if kind == "thing":
        t = level.data["things"][what]
        return [((t["x"], t["y"]), centre(level, r)) for r in rooms.get(t.get("tag"), [])]
    return []


def bot_traits():
    """What the bots' route maker asks of the things: which block, which are picked up."""
    if PACKED:
        return json.loads((HERE / "bots.json").read_text(encoding="utf-8"))
    sys.path.insert(0, str(TOOLS))
    import types
    sys.modules.setdefault("populate", types.SimpleNamespace(MONSTERS={n for n, v in thing_table().items() if v[3]}))
    import botroutes
    solid, pickups = botroutes.thing_table()
    return {"solid": solid, "pickups": sorted(pickups)}
