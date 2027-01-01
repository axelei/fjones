"""Bigger changes to a level: cutting a room in two, joining two, turning and
mirroring, secret walls and lines inside rooms. No window here."""

import json
import math

from model import area, inside, loop_of, on_segment, rectangle, xy

POSITIONED = ("decals", "switch", "button", "decal", "x", "z")  # of a wall: stay on one piece of it


def signed(points):
    return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1])) / 2


def on_wall(level, p, reach):
    """The point of a wall nearest p that lies exactly on it in whole units, or None."""
    edge = level.edge_at(p, reach)
    if edge is None:
        return None
    si, li, i = edge
    loop = level.loops(si)[li]
    a, b = loop[i], loop[(i + 1) % len(loop)]
    dx, dy = b[0] - a[0], b[1] - a[1]
    step = math.gcd(dx, dy) or 1
    t = ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (dx * dx + dy * dy)
    t = round(min(1, max(0, t)) * step) / step
    return int(a[0] + dx * t), int(a[1] + dy * t)


def crosses(a, b, c, d):
    """Do a-b and c-d cross, other than at an end?"""
    turn = lambda p, q, r: (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
    return turn(a, b, c) * turn(a, b, d) < 0 and turn(c, d, a) * turn(c, d, b) < 0


def cut(level, path):
    """Cuts a room along `path`: from a wall of it to another, by way of any
    corners inside. Returns the two rooms. Raises ValueError (nothing changed)."""
    path = [(int(p[0]), int(p[1])) for p in path]
    if len(path) < 2:
        raise ValueError("a cut goes from one wall of a room to another")
    first = ((path[0][0] + path[1][0]) / 2, (path[0][1] + path[1][1]) / 2)
    room = level.sector_at(first)
    if room is None:
        raise ValueError("the cut must go through a room")
    loops = level.loops(room)
    outline = loops[0]
    on_outline = lambda p: any(on_segment(p, a, b) for a, b in zip(outline, outline[1:] + outline[:1]))
    if not (on_outline(path[0]) and on_outline(path[-1])) or path[0] == path[-1]:
        raise ValueError("both ends of a cut go on the outer walls of the same room")
    for p, q in zip(path, path[1:]):
        middle = ((p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
        if not inside(middle, outline) or any(inside(middle, h) for h in loops[1:]):
            raise ValueError("the cut leaves the room")
        for loop in loops:
            for a, b in zip(loop, loop[1:] + loop[:1]):
                if crosses(p, q, a, b) or on_segment(middle, a, b):
                    raise ValueError("the cut runs into a wall")
    if any(on_segment(xy(v), p, q) for loop in loops[1:] for v in loop for p, q in zip(path, path[1:])):
        raise ValueError("the cut touches something standing in the room")
    if any(on_outline(p) for p in path[1:-1]):
        raise ValueError("only the ends of a cut touch the walls")
    for end in (path[0], path[-1]):
        outline = level.data["sectors"][room]["poly"]
        if any(xy(p) == end for p in outline):
            continue
        for i, (a, b) in enumerate(zip(outline, outline[1:] + outline[:1])):
            if on_segment(end, a, b):
                level.split_edge((room, 0, i), end)
                break
    sector = level.data["sectors"][room]
    outline = sector["poly"]
    at = [xy(p) for p in outline]
    i, j = at.index(path[0]), at.index(path[-1])
    n = len(outline)
    arc = lambda start, end: [outline[(start + k) % n] for k in range((end - start) % n)]
    inner = [list(p) for p in path[1:-1]]
    one = arc(i, j) + [list(path[-1])] + inner[::-1]
    two = arc(j, i) + [list(path[0])] + inner
    if len(one) < 3 or len(two) < 3 or not area(one) or not area(two):
        raise ValueError("that cut leaves no room on one side")
    one, two = json.loads(json.dumps(one)), json.loads(json.dumps(two))
    other = {k: v for k, v in sector.items() if k not in ("poly", "holes")}
    holes = sector.pop("holes", [])
    sector["poly"] = one
    other["poly"] = two
    for hole in holes:
        loop = loop_of(hole)
        middle = ((loop[0][0] + loop[1][0]) / 2, (loop[0][1] + loop[1][1]) / 2)
        target = sector if inside(middle, one) else other
        target.setdefault("holes", []).append(hole)
    level.data["sectors"].append(json.loads(json.dumps(other)))
    return room, len(level.data["sectors"]) - 1


def join(level, first, second):
    """Makes one room of two that touch, with the first one's settings.
    Returns it. Raises ValueError (nothing changed)."""
    sectors = level.data["sectors"]
    edges, walls, corners = [], [], []
    for room in (first, second):
        s = sectors[room]
        mine = []
        for li, loop in enumerate([s["poly"]] + [loop_of(h) for h in s.get("holes", [])]):
            hole = s["holes"][li - 1] if li else None
            texture = hole.get("wall") if isinstance(hole, dict) else None
            found = []
            for i, p in enumerate(loop):
                q = loop[(i + 1) % len(loop)]
                attributes = dict(p[2]) if len(p) > 2 else {}
                if texture:
                    attributes.setdefault("tex", texture)
                found.append((xy(p), xy(q), attributes))
                corners.append(xy(p))
            # the room on the left of every edge: outline one way round, holes the other
            if (signed(loop) > 0) == bool(li):
                found = [(b, a, at) for a, b, at in found]
            mine += found
        edges.append(mine)
    for k, mine in enumerate(edges):  # cut each edge at the other's corners
        pieces = []
        for a, b, at in mine:
            along = sorted({c for c in corners if c not in (a, b) and on_segment(c, a, b)},
                           key=lambda c: math.dist(a, c))
            chain = [a] + along + [b]
            for n, (u, v) in enumerate(zip(chain, chain[1:])):
                pieces.append((u, v, at if not n else {k: x for k, x in at.items() if k not in POSITIONED}))
        edges[k] = pieces
    one, two = ({(a, b) for a, b, _ in e} for e in edges)
    shared = {(a, b) for a, b in one if (b, a) in two}
    if not shared:
        raise ValueError("these two rooms don't touch")
    left = [e for e in edges[0] if (e[0], e[1]) not in shared]
    left += [e for e in edges[1] if (e[1], e[0]) not in shared]
    starting = {}
    for e in left:
        starting.setdefault(e[0], []).append(e)
    loops = []
    while starting:
        loop = [next(iter(starting.values())).pop()]
        while loop[-1][1] != loop[0][0]:
            a, b, _ = loop[-1]
            ways = starting.get(b)
            if not ways:
                raise ValueError("these rooms overlap")

            def turn(e):  # the leftmost way keeps loops that meet at a corner apart
                ux, uy, vx, vy = b[0] - a[0], b[1] - a[1], e[1][0] - b[0], e[1][1] - b[1]
                return math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)

            best = max(ways, key=turn)
            ways.remove(best)
            loop.append(best)
        starting = {k: v for k, v in starting.items() if v}
        loops.append(loop)
    others = {xy(p) for i, _, _, p, _ in level.edges() if i not in (first, second)}
    made = []
    for loop in loops:
        points = [[a[0], a[1]] + ([at] if at else []) for a, _, at in loop]
        i = 0
        while i < len(points) and len(points) > 3:  # corners that are corners no longer
            before, p, after = points[i - 1], points[i], points[(i + 1) % len(points)]
            same = (before[2] if len(before) > 2 else {}) == (p[2] if len(p) > 2 else {})
            if same and xy(p) not in others and on_segment(xy(p), before, after):
                del points[i]
            else:
                i += 1
        made.append(points)
    outlines = [p for p in made if signed(p) > 0]
    if len(outlines) != 1:
        raise ValueError("these rooms only meet at corners")
    holes = [p for p in made if signed(p) < 0]
    turn_back = signed(sectors[first]["poly"]) < 0

    def wound(points):  # as the first room was; an edge keeps its attributes
        if not turn_back:
            return points
        n = len(points)
        back = [points[(-i) % n] for i in range(n)]
        return [back[i][:2] + back[(i + 1) % n][2:] for i in range(n)]

    old = [{xy(p) for p in sectors[r]["poly"]} for r in (first, second)]
    result = wound(outlines[0])
    for i, s in enumerate(sectors):  # a room around both: one hole where there were two
        if i in (first, second):
            continue
        marks = [{xy(p) for p in loop_of(h)} for h in s.get("holes", [])]
        if all(o in marks for o in old):
            s["holes"] = [h for h, m in zip(s["holes"], marks) if m not in old] + [[p[:2] for p in result]]
    sectors[first]["poly"] = result
    if holes:
        sectors[first]["holes"] = [wound(h) for h in holes]
    else:
        sectors[first].pop("holes", None)
    del sectors[second]
    return first if first < second else first - 1


# --- turning and mirroring -------------------------------------------------------

TURNS = {"rotate": "Turn a quarter", "mirror": "Mirror left to right", "flip": "Mirror top to bottom"}


def vector(kind, v):
    return [-v[1], v[0]] if kind == "rotate" else [-v[0], v[1]] if kind == "mirror" else [v[0], -v[1]]


def transform(level, rooms, things, kind):
    """Turns or mirrors the rooms, with what stands in them, and the things, in place."""
    sectors, all_things = level.data["sectors"], level.data["things"]
    things = set(things) | {i for i, t in enumerate(all_things)
                            if any(inside((t["x"], t["y"]), sectors[r]["poly"]) for r in rooms)}
    lines = [l for l in level.data.get("lines", [])
             if any(inside(((l["a"][0] + l["b"][0]) / 2, (l["a"][1] + l["b"][1]) / 2), sectors[r]["poly"])
                    for r in rooms)]
    points = [xy(p) for r in rooms for p in sectors[r]["poly"]] + [(all_things[i]["x"], all_things[i]["y"])
                                                                   for i in things]
    if not points:
        return
    x0, x1 = min(p[0] for p in points), max(p[0] for p in points)
    y0, y1 = min(p[1] for p in points), max(p[1] for p in points)
    cx, cy = (round((x0 + x1) / 16) * 8, round((y0 + y1) / 16) * 8)

    def moved(x, y):
        if kind == "mirror":
            return x0 + x1 - x, y
        if kind == "flip":
            return x, y0 + y1 - y
        return cx - (y - cy), cy + (x - cx)

    corners = {xy(p) for r in rooms for loop in level.loops(r) for p in loop}
    loops = [loop for r in rooms for loop in level.loops(r)]
    for i, s in enumerate(sectors):  # the holes the rooms stand in go with them
        if i not in rooms:
            loops += [loop_of(h) for h in s.get("holes", []) if all(xy(p) in corners for p in loop_of(h))]
    for loop in loops:
        if kind != "rotate":  # what was measured from the left of a wall now is from its right
            for i, p in enumerate(loop):
                if len(p) > 2:
                    q = loop[(i + 1) % len(loop)]
                    mirror_wall(p[2], math.dist(xy(p), xy(q)))
    for loop in loops:
        for p in loop:
            p[0], p[1] = moved(p[0], p[1])
    for r in rooms:
        for key in ("scroll", "wind", "current"):
            if isinstance(sectors[r].get(key), list):
                sectors[r][key] = vector(kind, sectors[r][key])
    for i in things:
        t = all_things[i]
        t["x"], t["y"] = moved(t["x"], t["y"])
        if "angle" in t:
            t["angle"] = (t["angle"] + 90 if kind == "rotate" else 180 - t["angle"] if kind == "mirror"
                          else -t["angle"]) % 360
    for line in lines:
        line["a"], line["b"] = list(moved(*line["a"])), list(moved(*line["b"]))


def mirror_wall(attributes, length):
    decals = attributes.get("decals", [])
    for d in [decals] if isinstance(decals, dict) else decals:
        if "x" in d:
            d["x"] = round(length - d["x"])
    if "x" in attributes:
        attributes["x"] = round(length - attributes["x"])
    if isinstance(attributes.get("scroll"), list):
        attributes["scroll"] = [-attributes["scroll"][0], attributes["scroll"][1]]


# --- secret walls and lines ------------------------------------------------------

def add_secret(level, a, b, breakable):
    """A wall in the gap between two rooms that hides what is behind it: brought
    down by a blast, or a door that passes for wall. Dragged from the player's
    side (a) to the secret's (b)."""
    outline = rectangle(a, b)
    sides = list(zip(outline, outline[1:] + outline[:1]))
    for corner in outline:  # the neighbours get corners where the wall starts and ends
        for si, li, i, p, q in list(level.edges()):
            if corner not in (xy(p), xy(q)) and on_segment(corner, p, q):
                level.split_edge((si, li, i), corner)
                break
    front, back = [], []
    for si, li, i, p, q in level.edges():
        if any(on_segment(xy(p), u, v) and on_segment(xy(q), u, v) for u, v in sides):
            middle = ((p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
            (front if math.dist(middle, a) <= math.dist(middle, b) else back).append((si, li, i))
    if not front or not back:
        raise ValueError("drag it across a gap between two rooms, starting on the side it is seen from")
    defaults = level.data.get("defaults", {})
    near = level.data["sectors"][front[0][0]]
    texture = near.get("wall", defaults.get("wall", "concret1"))
    door = level.add_sector(outline, like=front[0][0])
    s = level.data["sectors"][door]
    height = min(level.data["sectors"][e[0]].get("ceil", 128) for e in front + back)
    s.update(type="door", ceil=max(s.get("floor", 0) + 72, height), upper=texture, wall=texture)
    s["breakable" if breakable else "hidden"] = True
    if breakable:
        for edge in front:
            level.set_edge_attribute(edge, "decals", {"pic": "crack1", "z": 40})
    for edge in back:
        level.data["sectors"][edge[0]]["secret"] = True
    return door


def add_line(level, a, b):
    """A fence inside a room (what else it does is chosen afterwards)."""
    middle = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
    if a == b or level.sector_at(middle) is None:
        raise ValueError("a line goes inside a room")
    level.data.setdefault("lines", []).append({"a": list(a), "b": list(b), "mid": "midbars", "block": True})
    return len(level.data["lines"]) - 1


# --- the bots' waypoints ---------------------------------------------------------

def bots_of(level):
    return level.data.setdefault("bots", {"points": [], "links": []})


def delete_point(level, n):
    bots = bots_of(level)
    del bots["points"][n]
    bots["links"] = [[a - (a > n), b - (b > n)] + rest for a, b, *rest in bots["links"] if n not in (a, b)]


def toggle_link(level, a, b, both, kind):
    """Adds the link a -> b (and b -> a), or takes it away if it is there."""
    bots = bots_of(level)
    pairs = [(a, b)] + ([(b, a)] if both else [])
    there = any((l[0], l[1]) == (a, b) for l in bots["links"])
    bots["links"] = [l for l in bots["links"] if (l[0], l[1]) not in pairs]
    if not there:
        bots["links"] += [[u, v] + ([kind] if kind else []) for u, v in pairs]
