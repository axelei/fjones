"""No teleporter may strand the player: each must land inside the map, with room to
stand, somewhere the level can still be finished from. One that doesn't is taken out
(the line becomes plain floor or wall); the playability check then says whether the
level survives without it."""

import math

import fit
import reach

RADIUS, HEIGHT = 18, 56      # the player (16), and a little to spare: touching a wall is stuck
NUDGE = 96                   # how far a destination may be moved to make room


def _rings(level):
    for s in level["sectors"]:
        yield s["poly"]
        yield from s.get("holes", [])


def _remove(level, tags):
    for ring in _rings(level):
        for p in ring:
            if len(p) > 2 and p[2].get("teleport") in tags:
                del p[2]["teleport"]
    lines = level.get("lines", [])
    for line in lines:
        if line.get("teleport") in tags:
            del line["teleport"]


def _settle(walls, dest):
    """Moves the destination, within its sector, to where the player fits. False if nowhere."""
    x, y = dest["x"], dest["y"]
    home = walls.map.sector_at(x, y)
    if home is None:
        return False
    for dist in range(0, NUDGE + 1, 4):
        for k in range(24 if dist else 1):
            a = k * math.pi / 12
            tx, ty = round(x + dist * math.cos(a)), round(y + dist * math.sin(a))
            if walls.clear(tx, ty, RADIUS, HEIGHT) is not None and walls.map.sector_at(tx, ty) == home:
                dest["x"], dest["y"] = tx, ty
                return True
    return False


def _play(M, start, keys, tags, key_sectors):
    """Everything reachable from `start`, picking up keys and throwing switches on the way."""
    keys, tags = set(keys), set(tags)
    while True:
        seen = M.reach(start, keys, tags)
        nk = keys | {c for c, ss in key_sectors.items() if any(s in seen for s in ss)}
        nt = tags | M.pulled(seen, nk)
        if nk == keys and nt == tags:
            return seen
        keys, tags = nk, nt


def fix(level):
    """Returns (notes, problems)."""
    notes = []
    walls = fit.Walls(level)
    M = walls.map
    bad = {}
    key_sectors = {}
    for t in level["things"]:
        if t["type"].endswith("card"):
            key_sectors.setdefault(t["type"][:-4], []).extend(M.takers(t["x"], t["y"]))
    for t in level["things"]:
        if t["type"] == "teleportdest" and not _settle(walls, t):
            si = M.sector_at(t["x"], t["y"])
            tag = level["sectors"][si].get("tag") if si is not None else None
            if tag:
                bad[tag] = "no room to arrive"

    start_thing = next(t for t in level["things"] if t["type"] == "player")
    start = M.sector_at(start_thing["x"], start_thing["y"])
    exit_thing = next((t for t in level["things"] if t["type"] == "exit"), None)
    goal = M.sector_at(exit_thing["x"], exit_thing["y"]) if exit_thing else None

    # what the player holds, at the least, on first getting to each sector
    first, keys, tags = {}, set(), set()
    while True:
        seen = M.reach(start, keys, tags)
        for s in seen:
            first.setdefault(s, (frozenset(keys), frozenset(tags)))
        nk = {c for c, ss in key_sectors.items() if any(s in seen for s in ss)}
        nt = M.pulled(seen, keys | nk)
        if nk <= keys and nt <= tags:
            break
        keys, tags = keys | nk, tags | nt

    for src, tag, _, _ in M.teleport_edges:
        if not M.dest_by_tag.get(tag):
            bad[tag] = "no destination"
        if src not in first or tag in bad:
            continue
        for dest in M.dest_by_tag.get(tag, ()):
            after = _play(M, dest, *first[src], key_sectors)
            # back to the start, on to the exit, or round again to where they came from
            if start not in after and src not in after and (goal is None or goal not in after):
                bad[tag] = "no way on from where it lands"
    if bad:
        _remove(level, set(bad))
        notes = ["teleporter %d removed: %s" % (t, why) for t, why in sorted(bad.items())]
    return notes, []
