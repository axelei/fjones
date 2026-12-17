"""Fills a converted level (geometry, doors, switches, teleporters, decoration) with
what the game needs: keycards, monsters, ammo, health, power-ups, treasure, a
way out. Then plays the level out with reach.py and repairs what can't be
finished (keys moved, a lock removed, a switch door turned into an ordinary
door, a too-high step made climbable), so that the checks of the generator hold.
"""

import copy
import math
import random
from collections import Counter, defaultdict

import check
import fit
import reach
import squads
import telecheck
import themes

MONSTERS = {"zombie", "cop", "dog", "gazer", "cyborg", "cyborgred", "beast", "beastgrey", "goblin",
            "goblinred", "charger", "turret", "turretsmg", "turretgren", "demon"}
# health pickups: fewer than the monsters could take off you
HEALTH_PER_TURKEY = 220
TREASURE = ("goldbar", "moneybag", "coins", "bills")
MAX_TURKEYS = 24
MAX_BEERS = 20
# armour, where the map had it
MAX_ARMOR = {"armor": 2, "megaarmor": 1}
KEY_THING = {"red": "redcard", "yellow": "yellowcard", "blue": "bluecard"}
DOOR_FACE = {"red": "doorred", "yellow": "dooryel", "blue": "doorblue"}
ALL_KEYS = ("red", "yellow", "blue")
# edge attributes that make a line do something
TRIGGERS = ("switch", "button", "walk", "rewalk", "shoot")
TELEPORTS = ("teleport", "monsterteleport", "monsterteleport_once")
ACTIVE = TRIGGERS + TELEPORTS


def ring_area(ring):
    s = 0
    for i in range(len(ring)):
        x1, y1 = ring[i][0], ring[i][1]
        x2, y2 = ring[(i + 1) % len(ring)][0], ring[(i + 1) % len(ring)][1]
        s += x1 * y2 - x2 * y1
    return abs(s) / 2


def sector_area(s):
    return ring_area(s["poly"]) - sum(ring_area(h) for h in s.get("holes", []))


def edge_distance(x, y, ring):
    best = 1e18
    n = len(ring)
    for i in range(n):
        x1, y1, x2, y2 = ring[i][0], ring[i][1], ring[(i + 1) % n][0], ring[(i + 1) % n][1]
        dx, dy = x2 - x1, y2 - y1
        l2 = dx * dx + dy * dy
        t = 0 if not l2 else max(0, min(1, ((x - x1) * dx + (y - y1) * dy) / l2))
        best = min(best, math.hypot(x - (x1 + t * dx), y - (y1 + t * dy)))
    return best


class Populator:
    def __init__(self, level, n, seed=None):
        self.level = level
        self.n = n
        self.rng = random.Random(seed if seed is not None else 4001 * n + 7)
        self.P = themes.level_params(n)
        self.W = themes.wing(n)
        self.problems = []
        self.log = []

    # --- helpers ----------------------------------------------------------------------

    def points_in(self, si, margin=28, tries=40):
        s = self.level["sectors"][si]
        x0, y0, x1, y1 = self.M.bbox[si]
        out = []
        for _ in range(tries):
            x, y = self.rng.randint(x0, x1), self.rng.randint(y0, y1)
            if not reach.point_in_ring(x, y, s["poly"]) or any(reach.point_in_ring(x, y, h) for h in s.get("holes", [])):
                continue
            rings = [s["poly"]] + s.get("holes", [])
            if min(edge_distance(x, y, r) for r in rings) < margin:
                continue
            out.append((x, y))
            if len(out) >= 4:
                break
        return out

    def put(self, kind, si, margin=28, angle=True):
        pts = self.points_in(si, margin)
        if not pts:
            return None
        x, y = self.rng.choice(pts)
        th = {"type": kind, "x": x, "y": y}
        if angle and kind in MONSTERS:
            th["angle"] = self.rng.choice((0, 90, 180, 270))
        th["_sector"] = si
        self.level["things"].append(th)
        return th

    def find_closets(self, seen):
        """The rooms the player can't get to where monsters wait to be teleported in: from
        each monsters' teleporter line outside `seen`, everything joined to it that is also
        outside (the closet, and the passage its sound comes in by). {sector: teleport tag}"""
        M = self.M
        out = {}
        for first, tag in M.monster_teleports:
            if first in seen or first in out or not M.dest_by_tag.get(tag):
                continue
            out[first] = tag
            stack = [first]
            while stack:
                for b in M.neigh[stack.pop()]:
                    if b not in seen and b not in out:
                        out[b] = tag
                        stack.append(b)
        return out

    def start_sector(self):
        p = next(t for t in self.level["things"] if t["type"] == "player")
        return self.M.sector_at(p["x"], p["y"])

    # --- the pipeline ----------------------------------------------------------------------

    def run(self):
        lv = self.level
        self.M = reach.Map(lv)
        secs = lv["sectors"]
        self.start = self.start_sector()
        if self.start is None:
            raise SystemExit("the player start is outside every sector")
        self.repair_geometry()
        self.ensure_switches()
        self.place_keys()
        self.place_exit()
        self.fix_gates()
        self.fix_traps()
        self.fix_lock_ins()
        self.add_teleporters()
        self.add_exit_sign()
        self.populate()
        self.finish()
        return lv

    # --- repairs of the geometry ------------------------------------------------------------

    def repair_geometry(self):
        """Steps the player can't climb between the part of the map he can reach and the
        rest are lowered or raised to 16; openings that are too low get a higher ceiling."""
        secs = self.level["sectors"]
        # a start sunk in a pit (Obsidian's start closets are raised by a trigger): level it up
        st = secs[self.start]
        ups = [secs[j]["floor"] for j in self.M.neigh[self.start]
               if secs[j]["ceil"] - secs[j]["floor"] >= 2 * reach.PLAYER_H and not secs[j].get("secret")]
        if ups and not self.M.moves(self.start) and st["floor"] < max(ups) - reach.STEP:
            st["floor"] = max(ups)
            st.pop("type", None)
            st.pop("tag", None)
            self.M = reach.Map(self.level)
        for _ in range(60):
            seen = self.M.reach(self.start, ALL_KEYS, set(self.M.switch_sectors))
            closets = self.find_closets(seen)       # sealed on purpose
            blocked = []
            for a in seen:
                for b in self.M.neigh[a]:
                    if b in seen or b in closets or self.M.moves(b):
                        continue
                    blocked.append((a, b))
            if not blocked:
                return
            fixed = 0
            for a, b in blocked:
                sa, sb = secs[a], secs[b]
                if not self.M.can_step(a, b):
                    # which is wrong: the step or the headroom?
                    if abs(sa["floor"] - sb["floor"]) > reach.STEP:
                        if sb.get("secret") or sb["floor"] > sa["floor"] + 96 or sb["floor"] < sa["floor"] - 96:
                            continue  # a real ledge, a pit or a secret: left alone
                        sb["floor"] = sa["floor"] + (16 if sb["floor"] > sa["floor"] else -16)
                        fixed += 1
                    elif min(sa["ceil"], sb["ceil"]) - max(sa["floor"], sb["floor"]) < reach.PLAYER_H:
                        need = max(sa["floor"], sb["floor"]) + reach.PLAYER_H + 8
                        tgt = sb if sb["ceil"] < sa["ceil"] else sa
                        if self.M.moves(a if tgt is sa else b):
                            continue
                        tgt["ceil"] = need
                        fixed += 1
            if not fixed:
                return
            self.M = reach.Map(self.level)

    def ensure_switches(self):
        """Every tagged door, lift or moving floor that only a switch can work gets one:
        a button (drawn as a decal on the wall) on a solid wall of the nearest area the
        player can get to before it; a lever for floors, which stay put once moved."""
        lv = self.level
        secs = lv["sectors"]
        # a switch counts only where the player can get to it (Obsidian's lie in closets behind
        # the very doors they open)
        seen, thrown = self.M.play(self.start, ALL_KEYS)
        have = {t[0] for t in thrown}
        need = {}
        for i, s in enumerate(secs):
            tag = s.get("tag")
            if tag and tag not in have and not s.get("cycle") and (
                    s.get("remote") or s.get("type") in ("floor", "ceiling")):
                need.setdefault(tag, []).append(i)
        if not need:
            return
        for tag, targets in need.items():
            tx = sum((self.M.bbox[i][0] + self.M.bbox[i][2]) / 2 for i in targets) / len(targets)
            ty = sum((self.M.bbox[i][1] + self.M.bbox[i][3]) / 2 for i in targets) / len(targets)
            best = None
            for si in seen:
                if si in targets or secs[si].get("type") or secs[si].get("secret"):
                    continue
                for ring in [secs[si]["poly"]]:
                    n = len(ring)
                    for i in range(n):
                        pt, q = ring[i], ring[(i + 1) % n]
                        if (pt[0], pt[1]) == (q[0], q[1]):
                            continue
                        if self.M.directed.get(((q[0], q[1]), (pt[0], pt[1]))) is not None:
                            continue          # not a solid wall
                        if len(pt) > 2 and any(k in pt[2] for k in ACTIVE + ("decals",)):
                            continue
                        ln = math.hypot(q[0] - pt[0], q[1] - pt[1])
                        if ln < 64 or secs[si]["ceil"] - secs[si]["floor"] < 72:
                            continue
                        d = math.hypot((pt[0] + q[0]) / 2 - tx, (pt[1] + q[1]) / 2 - ty)
                        if best is None or d < best[0]:
                            best = (d, si, i)
            if best is None:
                self.problems.append("no wall for the switch of tag %s" % tag)
                continue
            _, si, i = best
            ring = secs[si]["poly"]
            if len(ring[i]) == 2:
                ring[i].append({})
            kind = "button" if any(secs[t].get("type") in ("door", "lift") for t in targets) else "switch"
            ring[i][2][kind] = tag
            self.log.append("%s for tag %s on S%d" % (kind, tag, si))
        self.M = reach.Map(lv)

    def fix_traps(self):
        """Places the player can walk into but never out of (a pit deeper than a step, a
        ledge dropped from): the pit's floor is raised to one step below the way out, and
        so on outwards, until it is a stair."""
        secs = self.level["sectors"]
        for _ in range(120):
            seen, keys, tags = self.M.solve(self.start, self.key_sectors)
            trapped, ok = self.M.trapped(self.start, keys, tags)
            if not trapped:
                return
            fixed = 0
            for t in sorted(trapped):
                st = secs[t]
                if self.M.moves(t) and not st.get("cycle"):   # a crusher's floor can be raised
                    continue
                best = None
                for e in self.M.neigh[t]:
                    if e not in ok:
                        continue
                    ef = self.M.floors(e, tags)[1]
                    new = ef - 16
                    if ef - st["floor"] > reach.STEP and st["ceil"] - new >= reach.PLAYER_H + 16 \
                            and min(st["ceil"], secs[e]["ceil"]) - ef >= reach.PLAYER_H:
                        if best is None or new > best:
                            best = new
                if best is not None:
                    st["floor"] = best
                    if st.get("cycle"):
                        st["to"] = max(st["to"], best + 8)
                    fixed += 1
            if not fixed:
                self.problems.append("%d sectors the player can't get out of" % len(trapped))
                return
            self.log.append("raised %d pit sectors" % fixed)
            self.M = reach.Map(self.level)

    def fix_lock_ins(self):
        """A line or switch that closes a door for good, when nothing on the far side opens
        it again (the map's own way of reopening it was out of reach, and gone), would shut
        the player in: it is taken out, and the door stays as it was."""
        lv = self.level
        for _ in range(8):
            exits = [self.M.sector_at(t["x"], t["y"]) for t in lv["things"] if t["type"] == "exit"]
            seen, keys, tags = self.M.solve(self.start, self.key_sectors)
            shut = {trig for trig, _, _, _ in self.M.lock_ins(self.start, keys, [e for e in exits if e is not None])}
            if not shut:
                return
            for s in lv["sectors"]:
                for ring in [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]:
                    for pt in ring:
                        at = pt[2] if len(pt) > 2 else None
                        if not at:
                            continue
                        for kind in TRIGGERS:
                            if kind in at and (at[kind], at.get("action")) in {(tr[0], tr[1]) for tr in shut}:
                                self.log.append("took out the %s that closes tag %s for good" % (kind, at[kind]))
                                del at[kind]
                                at.pop("action", None)
                                at.pop("lock", None)
            lv["lines"] = [fl for fl in lv.get("lines", []) if not any(
                kind in fl and (fl[kind], fl.get("action")) in {(tr[0], tr[1]) for tr in shut} for kind in TRIGGERS)]
            if not lv["lines"]:
                lv.pop("lines")
            self.M = reach.Map(lv)

    # --- teleporters and the exit sign ------------------------------------------------------

    def pad_fits(self, si, x, y, half=32):
        s = self.level["sectors"][si]
        rings = [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]
        for dx, dy in ((-half, -half), (half, -half), (half, half), (-half, half), (0, 0)):
            if not reach.point_in_ring(x + dx, y + dy, s["poly"]) or any(
                    reach.point_in_ring(x + dx, y + dy, r) for r in rings[1:]):
                return False
        if min(edge_distance(x, y, r) for r in rings) < half + 28:
            return False
        return not any(abs(t["x"] - x) < 90 and abs(t["y"] - y) < 90 for t in self.level["things"])

    def add_teleporters(self):
        """Pairs of pads: stepping on the glowing plate in one room sends the player to the
        matching plate in a far room. A pad is a small island (a hole in its room) whose
        four edges are teleporter lines; the arrival plate is the same without the lines."""
        n = self.n
        pairs = (n >= 5) + (n >= 12) + (n >= 22)
        if not pairs:
            return
        lv, rng = self.level, self.rng
        secs = lv["sectors"]
        seen, _, _ = self.M.solve(self.start, self.key_sectors)
        rooms = [si for si in seen if secs[si].get("type") is None and not secs[si].get("tag")
                 and not secs[si].get("secret") and not secs[si].get("damage")
                 and sector_area(secs[si]) > 9000 and secs[si]["ceil"] - secs[si]["floor"] >= 96]
        if len(rooms) < 4:
            return
        tag = max([s.get("tag", 0) for s in secs] + [0])
        used = set()
        for _ in range(pairs):
            for attempt in range(40):
                a = rng.choice(rooms)
                dist = self.distances(a, seen)
                far = [r for r in rooms if r != a and r not in used and dist.get(r, 0) >= 5]
                if not far or a in used:
                    continue
                b = rng.choice(far)
                pa, pb = [], []
                for room, out in ((a, pa), (b, pb)):
                    x0, y0, x1, y1 = self.M.bbox[room]
                    for _ in range(60):
                        x, y = rng.randint(x0, x1), rng.randint(y0, y1)
                        x, y = x // 8 * 8, y // 8 * 8
                        if self.pad_fits(room, x, y):
                            out.append((x, y))
                            break
                if not pa or not pb:
                    continue
                tag += 1
                for room, (x, y), kind in ((a, pa[0], "pad"), (b, pb[0], "arrival")):
                    r = secs[room]
                    ring = [[x - 32, y - 32], [x + 32, y - 32], [x + 32, y + 32], [x - 32, y + 32]]
                    # the lines work from the side that names them: the room's, going in
                    # (the hole runs the other way round from the pad: that is what joins them)
                    r.setdefault("holes", []).append(
                        [list(p) + ([{"teleport": tag}] if kind == "pad" else []) for p in ring[::-1]])
                    pad = {"floor": r["floor"], "ceil": r["ceil"], "floortex": "telepad", "ceiltex": r["ceiltex"],
                           "light": 255, "pulse": 16, "wall": r.get("wall", "tech1"),
                           "poly": [list(p) for p in ring]}
                    if kind == "arrival":
                        pad["tag"] = tag
                        lv["things"].append({"type": "teleportdest", "x": x, "y": y, "angle": rng.choice((0, 90, 180, 270))})
                    secs.append(pad)
                used |= {a, b}
                self.log.append("teleporter %d: S%d -> S%d" % (tag, a, b))
                break
        self.M = reach.Map(lv)

    def add_exit_sign(self):
        """An exit sign on the wall nearest to the exit."""
        lv = self.level
        secs = lv["sectors"]
        ex = next((t for t in lv["things"] if t["type"] == "exit"), None)
        if not ex:
            return
        si = self.M.sector_at(ex["x"], ex["y"])
        if si is None:
            return
        best = None
        for ring in [secs[si]["poly"]]:
            n = len(ring)
            for i in range(n):
                p, q = ring[i], ring[(i + 1) % n]
                if self.M.directed.get(((q[0], q[1]), (p[0], p[1]))) is not None:
                    continue
                if len(p) > 2 and any(k in p[2] for k in ACTIVE + ("decals",)):
                    continue
                ln = math.hypot(q[0] - p[0], q[1] - p[1])
                if ln < 48 or secs[si]["ceil"] - secs[si]["floor"] < 88:
                    continue
                d = math.hypot((p[0] + q[0]) / 2 - ex["x"], (p[1] + q[1]) / 2 - ex["y"])
                if best is None or d < best[0]:
                    best = (d, ring, i)
        if best:
            _, ring, i = best
            if len(ring[i]) == 2:
                ring[i].append({})
            ring[i][2]["decals"] = {"pic": "exitsign1", "z": 76}

    # --- keys, exit, gates -------------------------------------------------------------------

    def locked(self):
        return [(i, s) for i, s in enumerate(self.level["sectors"]) if s.get("type") == "door" and s.get("lock")]

    def place_keys(self):
        """Each colour's keycard goes where the map had it, in the order the player can get
        to them (playing the level out as it goes). One the player couldn't get there goes
        in the nearest place they can; one the map never had, in a far room."""
        lv = self.level
        secs = lv["sectors"]
        lv["things"] = [t for t in lv["things"] if t["type"] not in ("redcard", "yellowcard", "bluecard")]
        own = lv.pop("_keys", [])
        have, placed = [], {}
        self.key_origin = {}
        for _ in range(3):
            seen, _ = self.M.play(self.start, have)
            # the colours whose doors or switches border what is reachable now, not held yet
            need = [s["lock"] for i, s in self.locked() if any(n in seen for n in self.M.neigh[i])]
            need += [t[2] for t, ss in sorted(self.M.switch_sectors.items(), key=str)
                     if t[2] and any(si in seen for si in ss)]
            need = [c for c in dict.fromkeys(need) if c not in have]
            if not need:
                break
            found = None
            for colour in need:
                for k in own:
                    spots = self.M.takers(k["x"], k["y"]) if k["color"] == colour else []
                    if any(si in seen for si in spots):
                        found = colour, k["x"], k["y"], spots
                        break
                if found:
                    break
            if found:
                colour, x, y, spots = found
                lv["things"].append({"type": KEY_THING[colour], "x": x, "y": y,
                                     "_sector": self.M.sector_at(x, y)})
                self.key_origin[colour] = "original"
            else:
                colour = need[0]
                th = self.key_elsewhere(colour, seen, [k for k in own if k["color"] == colour])
                if not th:
                    break
                spots = [th["_sector"]]
            placed[colour] = spots
            have.append(colour)
        self.keys_have = have
        self.key_sectors = placed

    def key_elsewhere(self, colour, seen, own):
        """A place for a keycard the map's own can't be used for."""
        secs = self.level["sectors"]
        cands = [si for si in seen if si != self.start and not self.M.moves(si) and not secs[si].get("secret")]
        if own:
            ox, oy = own[0]["x"], own[0]["y"]
            box = self.M.bbox
            cands.sort(key=lambda c: (math.hypot((box[c][0] + box[c][2]) / 2 - ox, (box[c][1] + box[c][3]) / 2 - oy), c))
            for si in cands:
                pts = self.points_in(si, 24)
                if pts:
                    x, y = min(pts, key=lambda p: math.hypot(p[0] - ox, p[1] - oy))
                    th = {"type": KEY_THING[colour], "x": x, "y": y, "_sector": si}
                    self.level["things"].append(th)
                    self.key_origin[colour] = "nearby"
                    return th
        cands = [si for si in cands if sector_area(secs[si]) > 9000]
        if not cands:
            return None
        dist = self.distances(self.start, seen)
        cands.sort(key=lambda c: (-dist.get(c, 0), c))
        top = cands[:max(1, len(cands) // 6)]
        for si in self.rng.sample(top, len(top)):
            th = self.put(KEY_THING[colour], si, margin=30)
            if th:
                self.key_origin[colour] = "made up"
                return th
        return None

    def distances(self, start, within):
        from collections import deque
        d = {start: 0}
        q = deque([start])
        while q:
            a = q.popleft()
            for b in self.M.neigh[a]:
                if b in within and b not in d:
                    d[b] = d[a] + 1
                    q.append(b)
        return d

    def place_exit(self):
        """The exit goes where the map's own is: the ordinary one before a secret one,
        opening the way to it if need be. Only a map without one the player can be got
        to has it put in the farthest room instead."""
        lv = self.level
        exits = lv.pop("_exits", [])
        self.exit_origin = "given"
        if any(t["type"] == "exit" for t in lv["things"]):
            return
        for secret in (False, True):
            spots = []
            for e in exits:
                if e["secret"] != secret:
                    continue
                # a line that is walked over can be reached from behind; a switch only from the front
                sides = [(e["bx"], e["by"]), (e["x"], e["y"])] if e["walk"] else [(e["x"], e["y"])]
                spots += [(x, y) for x, y in sides if self.M.sector_at(x, y) is not None]
            seen, _, _ = self.M.solve(self.start, self.key_sectors)
            for x, y in spots:
                if self.M.sector_at(x, y) in seen:
                    lv["things"].append({"type": "exit", "x": x, "y": y})
                    self.exit_origin = "secret" if secret else "original"
                    return
            for x, y in spots:
                if self.open_way_to(x, y):
                    self.exit_origin = "secret, way opened" if secret else "original, way opened"
                    return
        self.exit_origin = "farthest room" if exits else "farthest room (map has no exit line)"
        seen, _, _ = self.M.solve(self.start, self.key_sectors)
        dist = self.distances(self.start, seen)
        cands = sorted((si for si in seen if lv["sectors"][si].get("type") is None and sector_area(lv["sectors"][si]) > 9000),
                       key=lambda c: -dist.get(c, 0))
        for si in cands[:12]:
            th = self.put("exit", si, margin=40, angle=False)
            if th:
                self.exit_sector = si
                return
        self.problems.append("no sector for the exit")

    def open_way_to(self, x, y):
        """Puts the exit at (x, y) and opens doors until it can be reached; if that is
        not enough, the level is left as it was."""
        lv = self.level
        sectors, problems = copy.deepcopy(lv["sectors"]), list(self.problems)
        lv["things"].append({"type": "exit", "x": x, "y": y})
        self.fix_gates()
        seen, _, _ = self.M.solve(self.start, self.key_sectors)
        if self.M.sector_at(x, y) in seen:
            return True
        lv["things"].pop()
        lv["sectors"][:] = sectors
        self.problems[:] = problems
        self.M = reach.Map(lv)
        return False

    def fix_gates(self):
        """Whatever the simulation can't open is opened by an easier route: locks without
        a reachable key go; switch doors whose switch is out of reach become plain doors."""
        secs = self.level["sectors"]
        for _ in range(12):
            seen, keys, thrown = self.M.solve(self.start, self.key_sectors)
            exit_si = next((self.M.sector_at(t["x"], t["y"]) for t in self.level["things"] if t["type"] == "exit"), None)
            if exit_si in seen:
                # every door that borders the reachable part is fine; others are out of the way
                return
            changed = False
            # switches that need a card the player can't get need none
            for trig, ss in self.M.switch_sectors.items():
                if trig[2] and trig[2] not in keys and any(si in seen for si in ss):
                    self.unlock_switches(trig)
                    changed = True
            for i, s in enumerate(secs):
                if s.get("type") != "door" or self.M.opened(i, thrown):
                    continue
                if not any(n in seen for n in self.M.neigh[i]):
                    continue
                if s.get("lock") and s["lock"] not in keys:
                    del s["lock"]
                    changed = True
                elif s.get("remote"):
                    s["remote"] = False
                    changed = True
                elif s.get("breakable"):
                    s["breakable"] = False
                    changed = True
            if not changed:
                self.problems.append("the exit cannot be reached")
                return
            self.M = reach.Map(self.level)

    def unlock_switches(self, trig):
        for s in self.level["sectors"]:
            for ring in [s["poly"]] + s.get("holes", []):
                for p in ring:
                    at = p[2] if len(p) > 2 else {}
                    if at.get("lock") == trig[2] and trig[0] in (at.get("switch"), at.get("button")):
                        del at["lock"]
                        self.log.append("%s switch of tag %s unlocked" % (trig[2], trig[0]))

    # --- the population -----------------------------------------------------------------------

    def populate(self):
        lv, rng, n = self.level, self.rng, self.n
        secs = lv["sectors"]
        seen, keys, tags = self.M.solve(self.start, self.key_sectors)
        seen = set(seen)
        self.seen = seen
        self.closets = self.find_closets(seen)
        for si in self.closets:
            secs[si]["closet"] = True
        areas = {si: sector_area(secs[si]) for si in seen}
        rooms = [si for si in seen if secs[si].get("type") is None and areas[si] > 8000
                 and not secs[si].get("damage") and not secs[si].get("secret")]
        if not rooms:
            rooms = [si for si in seen if secs[si].get("type") is None]
        self.rooms = rooms
        sp = next(t for t in lv["things"] if t["type"] == "player")
        total_area = sum(areas[si] for si in rooms) or 1
        # monsters: as many as the level's tier asks for, scaled to the map's size
        ref = (themes.size_tiles(n) * 64.0) ** 2 * 0.28
        budget = max(8, int(self.P["monsters"] * min(1.6, total_area / ref)))
        budget = min(budget, 40 + 3 * n)          # the 486 has to keep up
        names, wts = zip(*themes.monster_weights(n))
        monsters = []
        pool = [si for si in rooms if si != self.start and math.hypot(
            (self.M.bbox[si][0] + self.M.bbox[si][2]) / 2 - sp["x"], (self.M.bbox[si][1] + self.M.bbox[si][3]) / 2 - sp["y"]) > 500]
        pool = pool or [si for si in rooms if si != self.start] or rooms
        wgt = {si: areas[si] * (0.2 if secs[si].get("ceiltex") == "sky" else 1.0) for si in rooms}
        tot = sum(wgt[si] for si in pool) or 1
        # the map's own monsters where it had them, as ours of this level; made up only
        # if there are too few
        monsters = self.own_monsters(lv.pop("_monsters", []), seen, sp, names, wts, min(40 + 3 * n, 130))
        missing = max(0, int(budget * 0.6) - len(monsters))
        for si in pool:
            k = missing * wgt[si] / tot
            k = int(k) + (1 if rng.random() < k - int(k) else 0)
            for _ in range(k):
                th = self.put(rng.choices(names, wts)[0], si, margin=30)
                if th:
                    monsters.append(th)
        health = {}
        for m in monsters:
            si = m["_sector"]
            if si in self.closets:              # its ammo goes where it will turn up
                lands = sorted(self.M.dest_by_tag.get(self.closets[si], set()) & seen)
                si = lands[0] if lands else self.start
            health[si] = health.get(si, 0) + check.HEALTH[m["type"]]
        total = sum(health.values())
        wa = list(health) or rooms
        ww = [health.get(si, 1) + 20 for si in wa]
        # pickups: where the map had its own (self.spots), and made up where it had too few
        dist = self.distances(self.start, seen)
        near = sorted(rooms, key=lambda c: dist.get(c, 99))[:max(3, len(rooms) // 5)]
        self.gather_spots(lv.pop("_items", []), seen)
        for w, lv_n in themes.WEAPON_LEVEL.items():
            if lv_n <= n and w != "pistol":
                found = [t for t in self.spots[w] if not t.get("_secret")]
                if found:
                    # the one the player comes to first
                    first = min(found, key=lambda t: dist.get(t["_sector"], 999))
                    lv["things"].append(first)
                else:
                    self.put(w, rng.choice(near), margin=28)
        types = ["clip", "shells"] + (["clip"] if n >= themes.WEAPON_LEVEL["smg"] else []) \
            + (["plasmapack"] if n >= themes.WEAPON_LEVEL["plasmagun"] else []) \
            + (["grenades"] if n >= themes.WEAPON_LEVEL["glauncher"] else [])
        supply = check.supply_damage([t for t in lv["things"]])
        need = total * 2.3 + 150
        ammo = [t for k in ("clip", "shells", "grenades", "plasmapack") for t in self.spots[k]]
        rng.shuffle(ammo)
        for t in ammo:
            if supply >= need:
                break
            if t["type"] not in types:              # its weapon isn't about yet
                t["type"] = "shells"
            lv["things"].append(t)
            if not t.get("_secret"):
                supply += check.YIELD[t["type"]]
        guard = 0
        while supply < need and guard < 5000:
            guard += 1
            kind = rng.choice(types)
            if self.put(kind, rng.choices(wa, ww)[0], margin=20):
                supply += check.YIELD[kind]
        # health is scarce: a turkey for every HEALTH_PER_TURKEY of monster health
        turkeys = min(MAX_TURKEYS, total // HEALTH_PER_TURKEY + 2)
        for _ in range(turkeys - self.use_spots("turkey", turkeys)):
            self.put("turkey", rng.choices(wa, ww)[0], margin=20)
        beers = min(MAX_BEERS, max(2, len(rooms) // 12))
        if not self.use_spots("beer", beers):
            for _ in range(beers):
                self.put("beer", rng.choice(rooms), margin=20)
        # treasure is mostly what the secrets hold: only some small change lies about
        hidden = [si for si, s in enumerate(secs) if s.get("secret") and si in seen]
        treasure = max(3, len(rooms) // 3)
        if hidden:
            self.stash_treasure(hidden, rooms, treasure)
        else:  # nowhere to hide it
            for k in TREASURE:
                treasure -= self.use_spots(k, max(0, treasure))
            for _ in range(max(0, treasure)):
                self.put(rng.choice(("bills", "coins", "bills", "coins", "moneybag")), rng.choice(rooms), margin=20)
        for kind, most in MAX_ARMOR.items():
            self.use_spots(kind, most)
        boots = [t for t in self.spots["boots"] if check.hazard_distance(
            [secs[si] for si in seen], t["x"], t["y"]) <= check.BOOTS_RANGE]
        if boots:
            lv["things"].append(min(boots, key=lambda t: dist.get(t["_sector"], 999)))
        else:
            self.put_boots(seen, dist)
        # the finds: the map's power-ups, else in remote rooms
        far = sorted(rooms, key=lambda c: -dist.get(c, 0))[:max(2, len(rooms) // 6)]
        if not hidden:
            for kind in ("goldbar", "moneybag"):
                self.put(kind, rng.choice(far), margin=28)
        for kind, due in (("lifeforce", n >= 4 and n % 3 == 1), ("berserker", n % 5 == 2)):
            if not self.use_spots(kind, 1) and due:
                self.put(kind, rng.choice(far), margin=28)
        # secret sectors with no supplies of their own get one, besides their treasure
        stocked = {t.get("_sector") for t in lv["things"] if t.get("_secret") and t["type"] not in TREASURE}
        for si in hidden:
            if si not in stocked:
                th = self.put(rng.choice(("clip", "shells", "turkey")), si, margin=18)
                if th:
                    th["_secret"] = True

    def own_monsters(self, originals, seen, sp, names, wts, cap):
        """The map's monsters, at most `cap` of them, a type not yet met in the game by
        this level swapped for the strongest met one no tougher. Those whose death
        opens something are all kept."""
        lv = self.level
        usable = []
        for m in originals:
            si = self.M.sector_at(m["x"], m["y"])
            if si is None or (si not in self.closets
                              and (si not in seen or math.hypot(m["x"] - sp["x"], m["y"] - sp["y"]) < 256)):
                if not m.get("tag") or si is None:
                    continue
            usable.append(dict(m, _sector=si))
        keyed = [m for m in usable if m.get("tag")]
        rest = [m for m in usable if not m.get("tag")]
        if len(rest) > cap - len(keyed):
            rest = self.rng.sample(rest, max(0, cap - len(keyed)))
        out = []
        for m in keyed + rest:
            if m["type"] not in names:
                turret = m["type"].startswith("turret")
                tough = check.HEALTH[m["type"]]
                like = [t for t in names if check.HEALTH[t] <= tough and t.startswith("turret") == turret]
                if like:
                    best = max(check.HEALTH[t] for t in like)
                    like = [t for t in like if check.HEALTH[t] == best]
                else:
                    like = [t for t in names if not t.startswith("turret")]
                m["type"] = self.rng.choice(like)
            lv["things"].append(m)
            out.append(m)
        return out

    def gather_spots(self, items, seen):
        """The map's own pickups the player can get to, by what they become."""
        secs = self.level["sectors"]
        self.spots = defaultdict(list)
        for it in items:
            si = self.M.sector_at(it["x"], it["y"])
            if si is None or si not in seen:
                continue
            t = dict(it, _sector=si)
            if secs[si].get("secret"):
                t["_secret"] = True
            self.spots[t["type"]].append(t)

    def stash_treasure(self, hidden, rooms, treasure):
        """A sixth of the treasure as coins and bills in the open; the rest, and all the
        gold and money bags, in the secret sectors: 3 to 6 finds each, as room allows."""
        rng, lv = self.rng, self.level
        secs = lv["sectors"]
        loose = max(2, treasure // 6)
        per_room = max(3, min(6, -(-(treasure - loose) // len(hidden))))
        for k in ("coins", "bills"):
            loose -= self.use_spots(k, max(0, loose), secret=False)
        for _ in range(max(0, loose)):
            self.put(rng.choice(("bills", "coins")), rng.choice(rooms), margin=20)
        for si in hidden:
            want = max(1, min(per_room, int(abs(ring_area(secs[si]["poly"])) // (48 * 48))))
            have = [t for k in TREASURE for t in self.spots[k] if t["_sector"] == si]
            have = rng.sample(have, min(want, len(have)))  # the map's own finds there first
            lv["things"].extend(have)
            rich = any(t["type"] in ("goldbar", "moneybag") for t in have)
            for _ in range(want - len(have)):
                kind = rng.choice(("goldbar", "moneybag", "coins") if rich else ("goldbar", "moneybag"))
                th = self.put(kind, si, margin=18)
                if not th:
                    break
                th["_secret"] = rich = True

    def use_spots(self, kind, most, secret=True):
        """Puts up to `most` of this pickup where the map had them (with secret=False, only
        those in the open); how many it did."""
        have = [t for t in self.spots[kind] if secret or not t.get("_secret")]
        picked = self.rng.sample(have, min(most, len(have)))
        self.level["things"].extend(picked)
        return len(picked)

    def put_boots(self, seen, dist):
        """Asbestos boots only where there is a hazard floor nearby: on safe ground within
        check.BOOTS_RANGE of one the player can get to, as early on the way as possible."""
        secs = self.level["sectors"]
        hazards = [secs[si] for si in seen if secs[si].get("damage")]
        if not hazards:
            return
        safe = [si for si in seen if secs[si].get("type") is None and not secs[si].get("damage")
                and not secs[si].get("secret")]
        for si in sorted(safe, key=lambda c: (dist.get(c, 999), c)):
            for x, y in self.points_in(si, 28):
                if check.hazard_distance(hazards, x, y) <= check.BOOTS_RANGE:
                    self.level["things"].append({"type": "boots", "x": x, "y": y, "_sector": si})
                    return

    def make_illusory(self, i):
        """A door dressed as a wall (Doom's secret door) becomes a plain sector whose edges
        are illusory walls: solid to the eye, the shot and the map, open to the feet. Needs
        its neighbours to share one floor and ceiling height; otherwise it stays a hidden door."""
        secs = self.level["sectors"]
        d = secs[i]
        nbrs = [secs[j] for j in self.M.neigh[i]]
        if any(n.get("type") for n in nbrs) or not nbrs:
            return False
        floor = max(n["floor"] for n in nbrs)
        ceil = min(n["ceil"] for n in nbrs)
        if any(floor - n["floor"] > reach.STEP for n in nbrs) or ceil - floor < reach.PLAYER_H + 8:
            return False
        tex = d.get("upper") or d.get("wall")
        d["floor"], d["ceil"] = floor, ceil
        for k in ("type", "hidden", "upper", "lower", "tag", "remote"):
            d.pop(k, None)
        d["wall"] = tex
        # a wall that is a teleporter or a switch from the other side stays what it is
        active = set()
        for sec in secs:
            for ring in [sec["poly"]] + [h if isinstance(h, list) else h["poly"] for h in sec.get("holes", [])]:
                for k in range(len(ring)):
                    p, q = ring[k], ring[(k + 1) % len(ring)]
                    if len(p) > 2 and any(key in p[2] for key in ACTIVE):
                        pts = self.M.split((p[0], p[1]), (q[0], q[1]))
                        for u, v in zip(pts, pts[1:]):
                            active.update(((u, v), (v, u)))
        for si, sec in enumerate(secs):
            for ring in [sec["poly"]] + [h if isinstance(h, list) else h["poly"] for h in sec.get("holes", [])]:
                n = len(ring)
                for k in range(n):
                    p, q = ring[k], ring[(k + 1) % n]
                    pts = self.M.split((p[0], p[1]), (q[0], q[1]))
                    if any(seg in active for seg in zip(pts, pts[1:])):
                        continue
                    if si == i:
                        owners = {self.M.directed.get((b, a)) for a, b in zip(pts, pts[1:])}
                        if None in owners:
                            continue                      # one of the door's solid sides
                    else:
                        owners = {self.M.directed.get((b, a)) for a, b in zip(pts, pts[1:])}
                        if owners != {i}:
                            continue
                    if len(p) > 2 and any(k in p[2] for k in ACTIVE):
                        continue
                    if len(p) == 2:
                        p.append({})
                    p[2]["illusory"] = True
                    if math.hypot(q[0] - p[0], q[1] - p[1]) >= 64:
                        p[2]["decals"] = {"pic": "handprint", "z": 44}      # the tell: a hand has pushed here
                    p[2]["tex"] = tex
                    p[2].pop("upper", None)
                    p[2].pop("lower", None)
        return True

    def mark_floors(self):
        """Lifts stand on the lift's floor; the plain sector on either side of a teleporter
        line (the smaller one, the pad) on the teleporter's plate. A room is not a pad:
        only a sector up to PAD_AREA gets the plate."""
        PAD_AREA = 20000        # about 140 x 140
        secs = self.level["sectors"]
        for s in secs:
            if s.get("type") == "lift":
                s["floortex"] = "liftflr"
        pads = set()
        for si, s in enumerate(secs):
            for ring in [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]:
                n = len(ring)
                for k in range(n):
                    p, q = ring[k], ring[(k + 1) % n]
                    if len(p) < 3 or "teleport" not in p[2]:
                        continue
                    pts = self.M.split((p[0], p[1]), (q[0], q[1]))
                    across = {self.M.directed.get((b, a)) for a, b in zip(pts, pts[1:])} - {None}
                    cands = [i for i in {si} | across if not secs[i].get("type")
                             and sector_area(secs[i]) <= PAD_AREA]
                    if cands:
                        pads.add(min(cands, key=lambda i: sector_area(secs[i])))
        mine = {tag for _, tag, _, _ in self.M.teleport_edges}
        for tag, sset in self.M.dest_by_tag.items():   # where the player's teleporters land
            if tag in mine:
                pads |= {i for i in sset if not secs[i].get("type") and sector_area(secs[i]) <= PAD_AREA}
        for i in pads:
            secs[i]["floortex"] = "telepad"

    def mark_actions(self):
        """Walls that do something look like it: doors wear a door texture (red and yellow
        for locks), lifts the lift's, on every side that faces them."""
        lv = self.level
        secs = lv["sectors"]
        self.M = reach.Map(lv)
        face = {}
        DOORTEX = {"door1", "doorred", "dooryel"}
        self.hidden = 0
        self.mark_floors()
        def lock_of(i):
            """The card a door needs: to open it by hand, or to use the switch that does."""
            s = secs[i]
            return s.get("lock") or next((t[2] for t in self.M.by_tag.get(s.get("tag"), ()) if t[2]), None)

        for i, s in enumerate(secs):
            if s.get("type") == "door":
                tex = [a.get(k) for p in s["poly"] if len(p) > 2 for a in [p[2]] for k in ("tex", "upper", "lower")]
                tex = [t for t in tex if t]
                if (not s.get("lock") and not s.get("remote") and tex and not DOORTEX & set(tex)
                        and set(tex) != {"doortrak"}):
                    # a door dressed as a wall: Doom's secret door. It stays one: hidden, wearing the wall
                    wall = Counter(t for t in tex if t != "doortrak").most_common(1)
                    if wall:
                        s["hidden"] = True
                        s["upper"] = s["wall"] = wall[0][0]
                        self.hidden += 1
                        continue
                face[i] = DOOR_FACE.get(lock_of(i), "door1")
            elif s.get("type") == "lift":
                face[i] = "lift2"
        # nothing the level needs may lie behind a door that passes for a wall
        hidden = [i for i, s in enumerate(secs) if s.get("hidden")]
        if hidden:
            ex = next((self.M.sector_at(t["x"], t["y"]) for t in lv["things"] if t["type"] == "exit"), None)
            need = ([ex] if ex is not None else []) + [si for ss in self.key_sectors.values() for si in ss]
            need += [si for ss in self.M.switch_sectors.values() for si in ss]
            can = self.M.solve(self.start, self.key_sectors)[0]
            need = [si for si in need if si in can]
            self.M.hidden_ok = False
            for _ in range(len(hidden) + 1):
                seen, _, _ = self.M.solve(self.start, self.key_sectors)
                missing = [si for si in need if si not in seen]
                if not missing:
                    break
                border = [i for i in hidden if secs[i].get("hidden") and any(n in seen for n in self.M.neigh[i])]
                if not border:
                    break
                i = border[0]
                secs[i].pop("hidden")
                secs[i].pop("wall", None)
                secs[i].pop("upper", None)
                face[i] = DOOR_FACE.get(lock_of(i), "door1")
                self.hidden -= 1
            self.M.hidden_ok = True
        # what is still hidden becomes a wall that can be walked through
        for i in [j for j, sec in enumerate(secs) if sec.get("hidden")]:
            if self.make_illusory(i):
                self.hidden -= 1
        if not face and not any(sec.get("hidden") for sec in secs):
            return
        for i, tex in face.items():
            secs[i]["upper"] = secs[i]["lower"] = tex
        for si, s in enumerate(secs):
            for ring in [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]:
                n = len(ring)
                for k in range(n):
                    p, q = ring[k], ring[(k + 1) % n]
                    pts = self.M.split((p[0], p[1]), (q[0], q[1]))
                    owners = {self.M.directed.get((b, a)) for a, b in zip(pts, pts[1:])}
                    if len(owners) != 1:
                        continue
                    o = owners.pop()
                    if o in face and o != si:
                        if len(p) == 2:
                            p.append({})
                        p[2]["upper"] = p[2]["lower"] = face[o]
                        p[2].pop("tex", None)

    def prune(self):
        """Drops what the player can never get to (Obsidian's stray closets and test rooms),
        keeping the sectors that border the reachable ones."""
        lv = self.level
        self.M = reach.Map(lv)
        start = self.start_sector()
        seen, _, _ = self.M.solve(start, self.key_sectors)
        keep = set(seen) | {i for i, s in enumerate(lv["sectors"]) if s.get("closet")}
        for a in list(keep):
            keep |= self.M.neigh[a]
        for ls in self.M.tele_links.values():
            keep |= ls
        if len(keep) != len(lv["sectors"]):
            def area(s):
                p = s["poly"]
                return abs(sum(p[i][0] * p[(i + 1) % len(p)][1] - p[(i + 1) % len(p)][0] * p[i][1]
                               for i in range(len(p)))) / 2
            total = sum(area(s) for s in lv["sectors"]) or 1
            lost = sum(area(s) for i, s in enumerate(lv["sectors"]) if i not in keep)
            if lost / total > 0.25:
                # usually monster-only pods and scripted areas, but worth a look at the source map
                self.log.append("warning: %d%% of the map's area can't be reached and was dropped" % round(100 * lost / total))
            lv["sectors"] = [s for i, s in enumerate(lv["sectors"]) if i in keep]
            M = reach.Map(lv)
            lv["things"] = [t for t in lv["things"] if M.sector_at(t["x"], t["y"]) is not None]
            self.log.append("pruned %d unreachable sectors" % (len(keep) and (len(self.M.secs) - len(keep))))
        # switches and teleporters of sectors that are gone are plain walls
        live = {s.get("tag") for s in lv["sectors"] if s.get("tag")}
        for s in lv["sectors"]:
            for ring in [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]:
                for p in ring:
                    if len(p) > 2:
                        for k in ACTIVE:
                            if k in p[2] and p[2][k] not in live:
                                del p[2][k]

    def finish(self):
        lv = self.level
        self.mark_actions()
        self.prune()
        removed, bad = telecheck.fix(lv)     # on the map as it will be
        self.log += removed
        self.problems += bad
        for t in lv["things"]:
            t.pop("_sector", None)
        solids = {"lamp", "lamppulse", "column", "barrel", "firebarrel", "candles", "skeleton", "skullpole", "oak",
                  "deadtree", "deadtree2", "trashcan", "plant", "crate", "cone", "hydrant", "tires", "newsbox", "flamingo",
                  "cooler"}
        # a solid prop leaves the player room to pass between it and any wall or opening
        M2 = reach.Map(lv)
        kept = []
        for t in lv["things"]:
            if t["type"] in solids and t["type"] != "barrel":   # a barrel can be blown away
                si = M2.sector_at(t["x"], t["y"])
                if si is not None:
                    sec = lv["sectors"][si]
                    rings = [sec["poly"]] + [h if isinstance(h, list) else h["poly"] for h in sec.get("holes", [])]
                    if min(edge_distance(t["x"], t["y"], r) for r in rings) < 38:
                        continue
            kept.append(t)
        lv["things"] = kept
        # monsters must have room to move: out of walls, props and each other
        squads.mix_cops(lv["things"], self.n)   # some of each group of zombies shoot
        self.moved, self.dropped, stuck = fit.unstick(lv, MONSTERS)
        self.problems += stuck
        self.calmed = fit.calm_start(lv, MONSTERS)
        fit.ensure_weapons(lv, self.n)
        # tags only the engine needs
        for t in lv["things"]:
            if t.get("_secret"):
                pass
        report = check.ammo_check(lv)
        self.ammo = report
        if report[1] < report[0]:
            self.problems.append("ammo short: %d needed, %d in the open" % report)


def populate(level, n, seed=None):
    p = Populator(level, n, seed)
    p.run()
    return p
