"""What is wrong with a level, and the deathmatch bots' waypoints: the level
generator's own tools (tools/levelgen, tools/botroutes.py), for the editor."""

import json
import re
import sys
import tempfile
import types
from pathlib import Path

import model

sys.path.insert(0, str(model.TOOLS / "levelgen"))


def plain(data):
    """A copy as the generator's tools want it: every hole a list of points."""
    data = json.loads(json.dumps(data))
    usual = {"floortex": "floor1", "ceiltex": "ceil1", "wall": "concret1", **data.get("defaults", {})}
    data["sectors"] = [{**usual, **s} for s in data["sectors"]]
    for s in data["sectors"]:
        if "holes" in s:
            s["holes"] = [model.loop_of(h) for h in s["holes"]]
    return data


def where_of(level, text):
    """The place a message of the generator's speaks of, or None."""
    found = re.search(r"near (-?\d+),(-?\d+)|at (-?\d+),(-?\d+)", text)
    if found:
        x, y = [int(v) for v in found.groups() if v is not None]
        return x, y
    found = re.search(r"\bS(\d+)", text)
    if found and int(found.group(1)) < len(level.data["sectors"]):
        return model.centre(level, int(found.group(1)))
    found = re.search(r"tag (\d+)", text)
    if found:
        for i, s in enumerate(level.data["sectors"]):
            if s.get("tag") == int(found.group(1)):
                return model.centre(level, i)
    return None


def simple(level, table):
    """The checks that need nothing but the level."""
    data, out = level.data, []
    if not data["sectors"]:
        return [("there are no rooms", None)]
    starts = [t for t in data["things"] if t["type"] == "player"]
    if not starts:
        out.append(("there is no player start (a thing of type player)", None))
    for t in data["things"]:
        at = (t["x"], t["y"])
        if t["type"] not in table:
            out.append((f"unknown thing '{t['type']}'", at))
        if level.sector_at(at) is None:
            out.append((f"{t['type']} is outside every room", at))
    rooms = {}
    for s in data["sectors"]:
        if s.get("tag"):
            rooms.setdefault(s["tag"], []).append(s)
    destinations = [level.sector_at((t["x"], t["y"])) for t in data["things"] if t["type"] == "teleportdest"]
    destinations = {data["sectors"][i].get("tag") for i in destinations if i is not None}
    for at, a, b in model.all_walls(level):
        middle = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
        for kind in model.LINKS + ("monsterteleport",):
            tag = at.get(kind)
            if tag is None:
                continue
            if tag not in rooms:
                out.append((f"a {kind} with tag {tag} moves nothing: no room has that tag", middle))
            elif kind in ("teleport", "monsterteleport") and tag not in destinations:
                out.append((f"{kind} {tag}: its room has no teleportdest thing", middle))
    return out


def problems(level, table):
    """[(what is wrong, (x, y) or None)]"""
    out = simple(level, table)
    data = level.data
    if not data["sectors"]:
        return out
    import mapbuild
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / "level.json"
        path.write_text(json.dumps(data), encoding="utf-8")
        try:
            mapbuild.build(path, model.DATA)
        except mapbuild.MapError as error:
            return out + [(f"does not compile: {error}", where_of(level, str(error)))]
    if any(t["type"] == "player" and level.sector_at((t["x"], t["y"])) is not None for t in data["things"]):
        import check
        arena = any(t["type"] == "dmstart" for t in data["things"])
        try:
            for text in check.playability_check(plain(data)):
                # (the generator's rules of taste, and an arena has no end)
                if "boots" in text or "lava" in text or (arena and "no exit and no boss" in text):
                    continue
                out.append((text, where_of(level, text)))
        except Exception as error:  # (it expects finished levels)
            out.append((f"the play-through check could not run: {error!r}", None))
    return out


def bot_routes(data, table):
    """The "bots" section for a deathmatch arena, and what is said of it."""
    monsters = {n for n, v in table.items() if v[3]}
    # (botroutes only wants the monsters' names of the generator, which would bring all of it)
    sys.modules.setdefault("populate", types.SimpleNamespace(MONSTERS=monsters))
    import botroutes
    traits = model.bot_traits()
    botroutes.thing_table = lambda: (dict(traits["solid"]), set(traits["pickups"]))
    level = plain(data)
    level.pop("bots", None)
    section = botroutes.routes(level)
    return section, botroutes.check(section, level) if section["points"] else "no points: is there anywhere to walk?"
