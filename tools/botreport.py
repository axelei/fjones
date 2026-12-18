#!/usr/bin/env python3
"""Reads what tools/botsweep.py (or a single -playbot run) logged and writes a report.

    python tools/botreport.py SWEEP_DIR [-o report.html]

One HTML file: a table of all 32 levels (how often each skill of bot got out, how long it took, what
hurt it), the structural findings (things the player's box can't reach, narrow places, a level the
bot could not finish even when it could not die) and a section for each level with a map showing
where the damage was taken (red), where the bots died (black crosses) and what was left unreached
(blue). Every number is the bot's: it plays unlike a person, so read it for comparing levels.
"""

import argparse
import collections
import glob
import html
import json
import math
import os
import re
import statistics
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MAPS = os.path.join(HERE, "..", "data", "maps")
PROFILES = ["novice", "average", "expert", "speedrun", "ghost"]
HEAT = 128  # the size of a heat square (the bot's own)


def kv(text):
    out = {}
    for part in text.split():
        if "=" in part:
            k, v = part.split("=", 1)
            out[k] = v
    return out


def ratio(text):
    a, _, b = text.partition("/")
    return int(a), int(b or 0)


class Level:
    def __init__(self, n):
        self.n = n
        self.tries = collections.defaultdict(list)   # profile -> [R dict]
        self.cover = collections.defaultdict(list)   # profile -> [C dict]
        self.deaths = []                              # (profile, x, y, secs, killer)
        self.heat = collections.Counter()             # (bx, by) -> damage
        self.left = collections.defaultdict(collections.Counter)  # (kind, what, x, y, why) -> tries it was left in
        self.static = []                              # S lines (not the summary)
        self.static_summary = None
        self.choke = []

    def profile_tries(self, p):
        return self.tries.get(p, [])


def read_log(path, profile, levels):
    for line in open(path, errors="replace"):
        if len(line) < 3 or line[1] != " " or line[0] not in "RCDHSUK":
            continue
        tag, rest = line[0], line[2:].strip()
        if tag == "R":
            head, _, by = rest.partition(" by=")
            d = kv(head)
            n = int(d["level"])
            d["by"] = by
            levels[n].tries[profile].append(d)
        elif tag == "C":
            d = kv(rest)
            levels[int(d["level"])].cover[profile].append(d)
        elif tag == "D":
            d = kv(rest)
            levels[int(d["level"])].deaths.append((profile, int(d["x"]), int(d["y"]), int(d["secs"]), d.get("killer", "?")))
        elif tag == "H":
            d = kv(rest)
            levels[int(d["level"])].heat[(int(d["bx"]), int(d["by"]))] += int(d["dmg"])
        elif tag == "S":
            d = kv(rest)
            lv = levels[int(d["level"])]
            if "summary" in rest:
                lv.static_summary = d
            else:
                key = (d["kind"], d["what"], int(d["x"]), int(d["y"]), d["status"])
                if key not in lv.static:
                    lv.static.append(key)
        elif tag == "U":
            d = kv(rest)
            levels[int(d["level"])].left[(d["kind"], d["what"], int(d["x"]), int(d["y"]), d["why"])][profile] += 1
        elif tag == "K":
            m = re.search(r"level=(\d+)", rest)
            if m:
                levels[int(m.group(1))].choke.append(rest)


def load(folder):
    levels = {n: Level(n) for n in range(1, 33)}
    files = []
    if os.path.isfile(folder):
        files = [folder]
    else:
        files = sorted(glob.glob(os.path.join(folder, "**", "FJBOT*.TXT"), recursive=True))
    for f in files:
        m = re.search(r"p(\d)_s\d+", f)
        profile = None
        if m:
            profile = int(m.group(1))
        else:
            for line in open(f, errors="replace"):
                m2 = re.match(r"playbot: start, profile (\w+)", line)
                if m2:
                    profile = PROFILES.index(m2.group(1))
                    break
        if profile is None:
            profile = 1
        read_log(f, profile, levels)
    return levels, files


def wilson(k, n, z=1.96):
    if n == 0:
        return (0.0, 1.0)
    p = k / n
    d = 1 + z * z / n
    c = p + z * z / (2 * n)
    r = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n))
    return ((c - r) / d, (c + r) / d)


def pct(x):
    return "%d%%" % round(100 * x)


def med(values):
    return statistics.median(values) if values else None


# ---- the maps ----------------------------------------------------------------------------------

def level_geometry(n):
    path = os.path.join(MAPS, "level%02d.json" % n)
    if not os.path.exists(path):
        return None
    return json.load(open(path))


def ring_path(ring, tx, ty):
    pts = [(p[0], p[1]) for p in ring]
    return "M" + " L".join("%.1f,%.1f" % (tx(x), ty(y)) for x, y in pts) + " Z"


def level_svg(n, lv, geom):
    if not geom:
        return ""
    xs, ys = [], []
    for s in geom["sectors"]:
        for p in s["poly"]:
            xs.append(p[0])
            ys.append(p[1])
    if not xs:
        return ""
    pad = 60
    x0, x1, y0, y1 = min(xs) - pad, max(xs) + pad, min(ys) - pad, max(ys) + pad
    W = 900.0
    sc = W / (x1 - x0)
    H = (y1 - y0) * sc
    tx = lambda x: (x - x0) * sc
    ty = lambda y: (y1 - y) * sc
    out = ['<svg viewBox="0 0 %.0f %.0f" width="100%%" style="background:#14171c;border-radius:6px">' % (W, H)]
    for s in geom["sectors"]:
        d = ring_path(s["poly"], tx, ty)
        for h in s.get("holes", []):
            d += " " + ring_path(h if isinstance(h, list) else h["poly"], tx, ty)
        fill = "#3b4250"
        if s.get("damage") or s.get("effect") in ("lava", "slime"):
            fill = "#5a3b3b"
        out.append('<path d="%s" fill="%s" fill-rule="evenodd" stroke="#6a7384" stroke-width="0.6"/>' % (d, fill))
    if lv.heat:
        top = max(lv.heat.values())
        for (bx, by), dmg in lv.heat.items():
            a = 0.15 + 0.75 * math.sqrt(dmg / top)
            out.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="#ff3b30" fill-opacity="%.2f"><title>%d damage</title></rect>' % (
                tx(bx * HEAT), ty((by + 1) * HEAT), HEAT * sc, HEAT * sc, a, dmg))
    for kind, what, x, y, status in lv.static:
        col = "#c77dff" if status == "unreachable" else "#ffd166"
        out.append('<path d="M%.1f,%.1f l4,4 l-4,4 l-4,-4 z" fill="%s"><title>%s %s (%s, static)</title></path>' % (tx(x), ty(y) - 4, col, kind, what, status))
    for (kind, what, x, y, why), who in lv.left.items():
        out.append('<circle cx="%.1f" cy="%.1f" r="3.2" fill="#4cc9f0" fill-opacity="0.8"><title>%s %s left (%s) by %s</title></circle>' % (
            tx(x), ty(y), kind, what, why, ", ".join("%s x%d" % (PROFILES[p], c) for p, c in who.items())))
    for p, x, y, secs, killer in lv.deaths:
        out.append('<path d="M%.1f,%.1f l6,6 m0,-6 l-6,6" stroke="#fff" stroke-width="1.6"><title>%s died after %ds to %s</title></path>' % (
            tx(x) - 3, ty(y) - 3, PROFILES[p], secs, html.escape(killer)))
    pl = [t for t in geom["things"] if t["type"] == "player"]
    for t in pl[:1]:
        out.append('<circle cx="%.1f" cy="%.1f" r="5" fill="none" stroke="#7CFC00" stroke-width="2"><title>start</title></circle>' % (tx(t["x"]), ty(t["y"])))
    for t in geom["things"]:
        if t["type"] in ("exit", "demon"):
            out.append('<circle cx="%.1f" cy="%.1f" r="5" fill="#7CFC00"><title>%s</title></circle>' % (tx(t["x"]), ty(t["y"]), t["type"]))
    out.append("</svg>")
    return "".join(out)


# ---- the report --------------------------------------------------------------------------------

STYLE = """
body{font:14px/1.45 system-ui,Segoe UI,sans-serif;background:#0e1014;color:#d9dee7;margin:0;padding:24px 32px;max-width:1100px}
h1{font-size:24px;margin:0 0 4px}h2{font-size:18px;margin:34px 0 8px;border-bottom:1px solid #2a303b;padding-bottom:4px}
h3{font-size:15px;margin:18px 0 6px}
table{border-collapse:collapse;width:100%;margin:8px 0 16px}th,td{padding:4px 8px;text-align:right;border-bottom:1px solid #20252e}
th{color:#9aa4b5;font-weight:600}td:first-child,th:first-child{text-align:left}
.bad{color:#ff6b61}.warn{color:#ffd166}.ok{color:#7ee787}.dim{color:#7d8798}
.note{background:#181c23;border-left:3px solid #4cc9f0;padding:8px 12px;margin:10px 0}
.small{font-size:12px}details{margin:6px 0}summary{cursor:pointer}
a{color:#79b8ff}ul{margin:4px 0 4px 18px;padding:0}
"""


def cls_rate(rate, lo=0.25, hi=0.6):
    return "bad" if rate < lo else "warn" if rate < hi else "ok"


def build_report(levels, files, out_path):
    # what was run
    profiles_seen = sorted({p for lv in levels.values() for p in lv.tries})
    n_tries = sum(len(v) for lv in levels.values() for v in lv.tries.values())
    h = ["<!doctype html><meta charset=utf-8><title>Play-test bot report</title><style>%s</style>" % STYLE]
    h.append("<h1>Play-test bot report</h1>")
    h.append("<div class=dim>%d logs, %d tries of the levels; bots: %s</div>" % (
        len(files), n_tries, ", ".join(PROFILES[p] for p in profiles_seen) or "none"))
    h.append("<div class=note>The bot is not a person: it plays unlike one and reads a level differently. Use the table to "
             "compare levels with each other and settings with each other, and the findings to look at the level. "
             "A <b>ghost</b> bot cannot die, so what stops it is the level (or the bot's way-finding, which the "
             "reasons say).</div>")

    # ---- findings
    findings = []
    for n in range(1, 33):
        lv = levels[n]
        ghost = lv.profile_tries(4)
        if ghost:
            ex = sum(1 for r in ghost if r["outcome"] == "EXIT")
            if ex == 0:
                reasons = collections.Counter(c.get("reason", "?") for c in lv.cover.get(4, []))
                findings.append((1, n, "a ghost (can't die) never got out in %d tries (%s)" % (
                    len(ghost), ", ".join("%s x%d" % kv_ for kv_ in reasons.items()))))
        bad_static = [s for s in lv.static if s[4] == "unreachable"]
        tight_static = [s for s in lv.static if s[4] == "tight"]
        for kind in ("exit", "boss"):
            if any(s[0] == kind and s[4] == "unreachable" for s in lv.static):
                findings.append((0, n, "the %s can't be got to with every door open and every switch thrown (the player's box doesn't fit somewhere)" % kind))
            if any(s[0] == kind and s[4] == "tight" for s in lv.static):
                findings.append((2, n, "the way to the %s has a place the box only just fits (less than 3 units to spare)" % kind))
        pk = [s for s in bad_static if s[0] == "pickup"]
        if pk:
            findings.append((2, n, "%d pickups can't be got to even with everything open: %s" % (
                len(pk), ", ".join("%s (%d,%d)" % (s[1], s[2], s[3]) for s in pk[:4]) + (" ..." if len(pk) > 4 else ""))))
        sw = [s for s in bad_static if s[0] == "switch"]
        if sw:
            findings.append((2, n, "%d switches can't be got to: %s" % (len(sw), ", ".join("%s (%d,%d)" % (s[1], s[2], s[3]) for s in sw[:4]))))
        for p in (1, 2):
            t = lv.profile_tries(p)
            if len(t) >= 6:
                dead = sum(1 for r in t if r["outcome"] == "DEAD")
                if dead / len(t) >= 0.85:
                    findings.append((3, n, "%s bots died in %d of %d tries" % (PROFILES[p], dead, len(t))))
    h.append("<h2>Findings</h2>")
    if findings:
        names = {0: "Can't be finished", 1: "The bot could not finish", 2: "Structure", 3: "Hard"}
        cur = None
        for sev, n, text in sorted(findings):
            if sev != cur:
                if cur is not None:
                    h.append("</ul>")
                h.append("<h3>%s</h3><ul>" % names[sev])
                cur = sev
            h.append("<li><a href=#l%d>Level %d</a>: %s</li>" % (n, n, html.escape(text)))
        h.append("</ul>")
    else:
        h.append("<div class=dim>nothing flagged</div>")

    # ---- the table
    h.append("<h2>Levels</h2><table><tr><th>level</th>")
    for p in profiles_seen:
        h.append("<th colspan=2>%s</th>" % PROFILES[p])
    h.append("<th>hurt a min</th><th>healed / hurt</th></tr>")
    for n in range(1, 33):
        lv = levels[n]
        h.append("<tr><td><a href=#l%d>%d</a></td>" % (n, n))
        for p in profiles_seen:
            t = lv.profile_tries(p)
            if not t:
                h.append("<td class=dim>-</td><td class=dim>-</td>")
                continue
            ex = [r for r in t if r["outcome"] == "EXIT"]
            lo, hi = wilson(len(ex), len(t))
            h.append("<td class=%s title='%d of %d, 95%% %s to %s'>%s</td><td class=dim>%s</td>" % (
                cls_rate(len(ex) / len(t)), len(ex), len(t), pct(lo), pct(hi), pct(len(ex) / len(t)),
                ("%ds" % med([int(r["secs"]) for r in ex])) if ex else "-"))
        allr = [r for p in profiles_seen if p != 4 for r in lv.profile_tries(p)]
        secs = sum(int(r["secs"]) for r in allr)
        hurt = sum(int(r["hurt"]) for r in allr)
        healed = sum(int(r["healed"]) for r in allr)
        h.append("<td>%s</td><td>%s</td></tr>" % (
            ("%.0f" % (hurt * 60 / secs)) if secs else "-", ("%.2f" % (healed / hurt)) if hurt else "-"))
    h.append("</table><div class='small dim'>each bot cell: how often it got out (hover for the 95%% range) and the median time when it did</div>")

    # ---- each level
    for n in range(1, 33):
        lv = levels[n]
        geom = level_geometry(n)
        name = geom.get("name", "") if geom else ""
        h.append("<h2 id=l%d>Level %d %s</h2>" % (n, n, html.escape(name)))
        rows = []
        for p in profiles_seen:
            t = lv.profile_tries(p)
            if not t:
                continue
            ex = [r for r in t if r["outcome"] == "EXIT"]
            dead = sum(1 for r in t if r["outcome"] == "DEAD")
            to = sum(1 for r in t if r["outcome"] == "TIMEOUT")
            reasons = collections.Counter(c.get("reason", "?") for c in lv.cover.get(p, []) if c.get("reason") not in ("-", None))
            ammo_s = sum(int(r.get("spent_bullets", 0)) + int(r.get("spent_shells", 0)) for r in t) / len(t)
            ammo_f = sum(int(r.get("found_bullets", 0)) + int(r.get("found_shells", 0)) for r in t) / len(t)
            pk = [ratio(c["pickups"]) for c in lv.cover.get(p, []) if "pickups" in c]
            rows.append("<tr><td>%s</td><td>%d</td><td>%d</td><td>%d</td><td>%d</td><td>%s</td><td>%s</td><td>%s</td><td class=small>%s</td></tr>" % (
                PROFILES[p], len(t), len(ex), dead, to,
                ("%d s" % med([int(r["secs"]) for r in ex])) if ex else "-",
                "%.0f" % statistics.mean(int(r["hurt"]) for r in t),
                "%.0f / %.0f" % (ammo_s, ammo_f),
                ", ".join("%s x%d" % kv_ for kv_ in reasons.most_common(3))))
        if rows:
            h.append("<table><tr><th>bot</th><th>tries</th><th>out</th><th>died</th><th>timed out</th><th>median time out</th>"
                     "<th>damage taken</th><th>bullets+shells spent / found</th><th>why the rest stopped</th></tr>%s</table>" % "".join(rows))
        by = collections.Counter()
        for p in profiles_seen:
            if p == 4:
                continue
            for r in lv.profile_tries(p):
                for part in r.get("by", "").split(","):
                    if ":" in part:
                        k, v = part.rsplit(":", 1)
                        by[k] += int(v)
        if by:
            tot = sum(by.values())
            h.append("<div class=small>damage came from: %s</div>" % ", ".join("%s %d%%" % (html.escape(k), round(100 * v / tot)) for k, v in by.most_common(6)))
        killers = collections.Counter(k for p, x, y, s, k in lv.deaths if p != 4)
        if killers:
            h.append("<div class=small>killed by: %s</div>" % ", ".join("%s x%d" % (html.escape(k), v) for k, v in killers.most_common(5)))
        if lv.static_summary:
            s = lv.static_summary
            h.append("<div class=small>with everything open: %s of %s items reachable by the real box%s</div>" % (
                int(s["items"]) - int(s["unreachable"]), s["items"],
                ", %s only just fit" % s["tight"] if s["tight"] != "0" else ""))
        if lv.static:
            h.append("<details><summary>%d structural findings</summary><ul class=small>%s</ul></details>" % (
                len(lv.static), "".join("<li>%s %s at %d,%d: %s</li>" % (html.escape(k), html.escape(w), x, y, st) for k, w, x, y, st in lv.static[:60])))
        left = [(k, sum(who.values())) for k, who in lv.left.items() if k[0] != "pickup" or k[4] == "unreachable"]
        if left:
            left.sort(key=lambda kv_: -kv_[1])
            h.append("<details><summary>%d things the bots left alone (switches, unreachable pickups)</summary><ul class=small>%s</ul></details>" % (
                len(left), "".join("<li>%s %s at %d,%d (%s) in %d tries</li>" % (k[0], html.escape(k[1]), k[2], k[3], k[4], c) for k, c in left[:40])))
        svg = level_svg(n, lv, geom)
        if svg:
            h.append(svg)
            h.append("<div class='small dim'>red: where damage was taken (the %d-unit squares) &middot; white crosses: deaths &middot; blue: what was "
                     "left &middot; purple/yellow: unreachable / tight with everything open &middot; green: start and exit</div>" % HEAT)
    open(out_path, "w", encoding="utf-8").write("".join(h))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", help="a sweep folder from tools/botsweep.py, or one FJBOT.TXT")
    ap.add_argument("-o", "--out", default=None)
    args = ap.parse_args()
    levels, files = load(args.logs)
    if not files:
        sys.exit("no FJBOT logs in %s" % args.logs)
    out = args.out or os.path.join(args.logs if os.path.isdir(args.logs) else os.path.dirname(args.logs), "report.html")
    build_report(levels, files, out)
    print("report: %s (%d logs)" % (out, len(files)))


if __name__ == "__main__":
    main()
