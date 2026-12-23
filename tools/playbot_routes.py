#!/usr/bin/env python3
"""Routes for the play-test bot (src/test/playbot.c, built with -DFJ_PLAYBOT=ON).

For every level this plays the level out on paper, with the same model
tools/levelgen/reach.py uses to check a level can be finished: from the start it
goes for whatever opens the way on (a keycard, a switch, a walk-over line) and
then for the exit (or, on the last level, the boss), and writes the way there as a
list of waypoints, one per doorway crossed. Pickups within --detour sectors of
the way are added as detours, the way a player takes what they pass.

    python tools/playbot_routes.py OUT.txt [--detour N] [--levels 1 2 3]

The file, per level:

    level 7
    w walk X Y     go there (a doorway, a teleporter line, a card)
    w pick X Y     a pickup to detour for
    w use X Y      a switch: face it and use it (and shoot it, for a shot one)
    w exit X Y     the exit: use it
    w boss X Y     the boss's arena: fight until it falls
    end
"""

import argparse
import json
import math
import os
import sys
from collections import defaultdict, deque

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "levelgen"))

import reach  # noqa: E402
import playbot_nav  # noqa: E402

MAPS = os.path.join(os.path.dirname(HERE), "data", "maps")
CARDS = ("redcard", "yellowcard", "bluecard")
PICKUPS = {"shells", "clip", "grenades", "plasmapack", "beer", "turkey", "armor", "megaarmor", "lifeforce",
           "berserker", "boots", "shotgun", "smg", "plasmagun", "glauncher"}


class Planner:
    def __init__(self, level):
        self.level = level
        self.all_switches = True    # throw every switch in reach, not only the ones the model says it needs
        self.M = M = reach.Map(level)
        self.S = level["sectors"]
        self.T = level["things"]
        self.state = (frozenset(), frozenset())
        self.wps = []                       # [kind, x, y, sector the player is in after it]
        # the doorways: for each pair of neighbouring sectors, the longest edge between them
        self.door = {}
        best = {}
        for (p, q), si in M.directed.items():
            sj = M.directed.get((q, p))
            if sj is None or sj == si:
                continue
            length = math.hypot(q[0] - p[0], q[1] - p[1])
            if length > best.get((si, sj), (-1,))[0]:
                best[(si, sj)] = (length, p, q)
        for k, (length, p, q) in best.items():
            self.door[k] = ((p[0] + q[0]) // 2, (p[1] + q[1]) // 2)
        self.tele = defaultdict(list)       # (from sector, to sector) -> line midpoints
        for si, tag, p, q in M.teleport_edges:
            for dest in M.dest_by_tag.get(tag, ()):
                self.tele[(si, dest)].append(((p[0] + q[0]) // 2, (p[1] + q[1]) // 2))

    def path(self, a, b, keys, thrown):
        """Sectors from a to b the player can walk through, or None."""
        M = self.M
        if a == b:
            return [a]
        prev = {a: None}
        queue = deque([a])
        while queue:
            x = queue.popleft()
            for y in list(M.neigh[x]) + list(M.tele_links.get(x, ())):
                if y not in prev and M.passable(x, y, keys, thrown):
                    prev[y] = x
                    if y == b:
                        out = [y]
                        while prev[out[-1]] is not None:
                            out.append(prev[out[-1]])
                        return out[::-1]
                    queue.append(y)
        return None

    def walk(self, route):
        """Waypoints for a list of sectors: the doorway into each."""
        for a, b in zip(route, route[1:]):
            if b in self.M.neigh[a] and (a, b) in self.door:
                x, y = self.door[(a, b)]
            elif self.tele.get((a, b)):
                x, y = self.tele[(a, b)][0]
            else:
                continue
            self.wps.append(["walk", x, y, b, self.state])

    def plan(self):
        M, T = self.M, self.T
        player = next(t for t in T if t["type"] == "player")
        cur = M.sector_at(player["x"], player["y"])
        finish = [t for t in T if t["type"] in ("exit", "demon")]
        fin_sectors = {M.sector_at(t["x"], t["y"]) for t in finish} - {None}
        cards = []                          # (colour, thing, sectors it can be taken from)
        for t in T:
            if t["type"] in CARDS:
                cards.append((t["type"][:-4], t, set(M.takers(t["x"], t["y"]))))
        keys, thrown = set(), set()
        self.start = cur
        problems = []
        for _ in range(200):
            seen = M.reach(cur, keys, thrown)
            if fin_sectors & seen and not self.all_switches:
                break
            options = []                    # (kind, payload, sector to stand in)
            for colour, t, secs in cards:
                if colour not in keys and secs & seen:
                    options.append(("key", (colour, t), min(secs & seen)))
            for trig in M.pulled(seen, keys) - thrown:
                base = (trig[1] or "")
                base = base[:-5] if base.endswith("_fast") else base
                if base in reach.CLOSING:       # never one that shuts something for good
                    continue
                options.append(("trig", trig, min(M.switch_sectors[trig] & seen)))
            useful = []
            for kind, what, sec in options:
                k2, t2 = set(keys), set(thrown)
                if kind == "key":
                    k2.add(what[0])
                else:
                    t2.add(what)
                after = M.reach(cur, k2, t2)
                if (len(after) > len(seen)) or (fin_sectors & after):
                    r = self.path(cur, sec, keys, thrown)
                    if r:
                        useful.append((len(r), kind, what, sec, r))
            if not useful:                  # nothing opens it alone: some may together
                for kind, what, sec in options:
                    r = self.path(cur, sec, keys, thrown)
                    if r:
                        useful.append((len(r), kind, what, sec, r))
            if not useful:
                if not (fin_sectors & seen):
                    problems.append("stuck: nothing opens the way on from sector %d" % cur)
                break
            useful.sort(key=lambda u: u[0])
            _, kind, what, sec, r = useful[0]
            self.state = (frozenset(keys), frozenset(thrown))
            self.walk(r)
            if kind == "key":
                colour, t = what
                self.wps.append(["walk", t["x"], t["y"], sec, self.state])
                keys.add(colour)
            else:
                at = M.trigger_at.get(what)
                if at:
                    self.wps.append(["use", at[0][0], at[0][1], sec, self.state])
                else:
                    c = self.centre(sec)
                    self.wps.append(["use", c[0], c[1], sec, self.state])
                thrown.add(what)
            cur = sec
        # and the way out
        if fin_sectors & M.reach(cur, keys, thrown):
            best = None
            for t in finish:
                s = M.sector_at(t["x"], t["y"])
                r = self.path(cur, s, keys, thrown) if s is not None else None
                if r and (best is None or len(r) < len(best[1])):
                    best = (t, r)
            t, r = best
            self.state = (frozenset(keys), frozenset(thrown))
            self.walk(r)
            self.wps.append(["boss" if t["type"] == "demon" else "exit", t["x"], t["y"], r[-1], self.state])
        else:
            problems.append("the way out can't be reached on paper")
            t = finish[0] if finish else player
            self.wps.append(["exit", t["x"], t["y"], cur, self.state])
        self.keys, self.thrown = keys, thrown
        return problems

    def centre(self, si):
        poly = self.S[si]["poly"]
        return (sum(p[0] for p in poly) // len(poly), sum(p[1] for p in poly) // len(poly))

    def detours(self, hops):
        """Pickups near the way, put in where the way passes them."""
        if hops <= 0:
            return 0
        M = self.M
        seen = M.reach(self.start, self.keys, self.thrown)
        way = [self.start] + [w[3] for w in self.wps]
        first = {}
        for i, s in enumerate(way):
            first.setdefault(s, i)
        add = defaultdict(list)             # index in the way -> pickups to take before it
        for t in self.T:
            if t["type"] not in PICKUPS:
                continue
            s = M.sector_at(t["x"], t["y"])
            if s is None or s not in seen or self.S[s].get("secret") or self.S[s].get("closet"):
                continue
            dist = {s: 0}
            queue = deque([s])
            hit = None
            while queue and hit is None:
                x = queue.popleft()
                if x in first:
                    hit = first[x]
                    break
                if dist[x] >= hops:
                    continue
                for y in M.neigh[x]:
                    if y not in dist and M.can_step(x, y) and M.can_step(y, x):
                        dist[y] = dist[x] + 1
                        queue.append(y)
            if hit is not None and hit >= 1:
                add[hit].append(["pick", t["x"], t["y"], s, None])
        out = []
        n = 0
        for i, w in enumerate(self.wps, start=1):
            for p in sorted(add.get(i, []), key=lambda p: (p[1] - (out[-1][1] if out else 0)) ** 2
                            + (p[2] - (out[-1][2] if out else 0)) ** 2):
                out.append(p)
                n += 1
            out.append(w)
        self.wps = out
        return n

    def refine(self):
        """Each leg between waypoints made into a walk the player's box fits. Returns the
        legs that have no such walk (the game's check thinks they are open, the box doesn't fit)."""
        M = self.M
        nav = playbot_nav.Nav(M, self.level)
        player = next(t for t in self.T if t["type"] == "player")
        prev = (player["x"], player["y"])
        psec = self.start
        state = (frozenset(), frozenset())
        out = []
        narrow = []
        for w in self.wps:
            kind, x, y, sec, st = w
            if st is not None:
                state = st
            adjacent = sec == psec or sec in M.neigh[psec] or psec in M.neigh[sec]
            pts = nav.leg(prev, (x, y), psec, sec, state) if adjacent else None
            if pts is None:
                if adjacent:
                    narrow.append((psec, sec, prev, (x, y)))
                out.append([kind, x, y, sec, st])
            else:
                for px, py in pts[:-1]:
                    out.append(["walk", px, py, psec, None])
                out.append([kind, x, y, sec, st])
            prev = (x, y)
            psec = sec
        self.wps = out
        return narrow


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--detour", type=int, default=2, help="sectors off the way a pickup may be (0: none)")
    ap.add_argument("--straight", action="store_true", help="no path-finding between waypoints")
    ap.add_argument("--levels", type=int, nargs="*", default=list(range(1, 33)))
    args = ap.parse_args()
    lines = []
    bad = 0
    for n in args.levels:
        with open(os.path.join(MAPS, "level%02d.json" % n)) as f:
            level = json.load(f)
        pl = Planner(level)
        problems = pl.plan()
        extra = pl.detours(args.detour)
        narrow = pl.refine() if not args.straight else []
        if narrow:
            problems.append("%d legs the player's box doesn't fit through (first: S%d to S%d, %s to %s)" % ((len(narrow),) + narrow[0]))
        lines.append("level %d" % n)
        for kind, x, y, *_ in pl.wps:
            lines.append("w %s %d %d" % (kind, x, y))
        lines.append("end")
        print("level %2d: %3d waypoints (%d detours)%s" % (n, len(pl.wps), extra,
                                                          "  !! " + "; ".join(problems) if problems else ""))
        bad += bool(problems)
    with open(args.out, "w") as f:
        f.write("\n".join(lines) + "\n")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
