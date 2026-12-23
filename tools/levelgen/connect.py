#!/usr/bin/env python3
"""Find what the flood-fill check says is out of reach, and join it to the rest of the level.

    python tools/levelgen/connect.py -l 1-32 [--apply] [--exe PATH]

For each level it asks the play-test bot (see navcheck.py) which things (everything but switches)
can't be got to however the player plays, then looks for the cheapest way in from the part of the
level that can: a wall the player can walk through where the step and the headroom allow it, a
step up added where a floor is a little too high, a breakable or hidden door where a room is sealed
off. Nothing is taken away. Without --apply it only says what it would do.
"""
import argparse, json, math, os, re, subprocess, sys, tempfile
from collections import defaultdict, deque

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import reach  # noqa: E402
sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parents[1]))
import mapfmt  # noqa: E402

DEFAULT_EXE = os.path.join(REPO, "build", "playbot", "Release", "fjones.exe")


def run_bot(exe, n, probe_file=None, extra=None):
    folder = tempfile.mkdtemp(prefix="connect-")
    env = dict(os.environ, FJ_TEST="1", FJ_SAVE_DIR=folder + os.sep, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               FJ_BOT_LEVELS="%d-%d" % (n, n), FJ_BOT_TRIES="1", FJ_BOT_PROFILE="4", FJ_BOT_CLOSURE="1", FJ_BOT_STATIC_ONLY="1")
    if probe_file:
        env["FJ_BOT_PROBE_CLOSURE"] = "@" + probe_file
    env.update(extra or {})
    subprocess.run([exe, "-playbot", "-", "1", "100", "-res", "0", "-detail", "0", "-skill", "1"], cwd=os.path.dirname(exe), env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
    log = os.path.join(folder, "FJBOT.TXT")
    return open(log, errors="replace").read() if os.path.exists(log) else ""


def edge_dist(x, y, ring):
    best = 1e9
    for i in range(len(ring)):
        x1, y1, x2, y2 = ring[i][0], ring[i][1], ring[(i + 1) % len(ring)][0], ring[(i + 1) % len(ring)][1]
        dx, dy = x2 - x1, y2 - y1
        L = dx * dx + dy * dy
        t = 0 if not L else max(0, min(1, ((x - x1) * dx + (y - y1) * dy) / L))
        best = min(best, math.hypot(x - x1 - t * dx, y - y1 - t * dy))
    return best


def samples(M, si, step=16, margin=14, cap=6):
    """Points well inside the sector: the ones farthest from its walls first."""
    s = M.secs[si]
    x0, y0, x1, y1 = M.bbox[si]
    rings = [s["poly"]] + s.get("holes", [])
    out = []
    while step >= 3 and not out:
        for y in range(y0 + step // 2, y1, step):
            for x in range(x0 + step // 2, x1, step):
                if reach.point_in_ring(x, y, s["poly"]) and not any(reach.point_in_ring(x, y, h) for h in s.get("holes", [])):
                    d = min(edge_dist(x, y, r) for r in rings)
                    if d >= margin:
                        out.append((d, x, y))
        step //= 2
        margin = max(margin - 4, 5)
    out.sort(reverse=True)
    best = [(x, y) for _, x, y in out[:3]]
    rest = out[3:]
    if rest:
        best += [(x, y) for _, x, y in rest[::max(1, len(rest) // (cap - 3))][:cap - 3]]
    return best


def reachable_sectors(exe, n, level, M):
    pts, owner = [], []
    for si in range(len(M.secs)):
        for p in samples(M, si):
            pts.append(p)
            owner.append(si)
    pf = os.path.join(REPO, "build", "connect", "probe%02d.txt" % n)
    open(pf, "w").write(";".join("%d,%d" % p for p in pts))
    text = run_bot(exe, n, pf)
    good = set()
    got = {}
    for m in re.finditer(r"Z level=%d probe (-?\d+),(-?\d+) (\w+)" % n, text):
        got[(int(m.group(1)), int(m.group(2)))] = m.group(3) == "reachable"
    for p, si in zip(pts, owner):
        if got.get(p):
            good.add(si)
    sampled = set(owner)
    return good, sampled, text


def lost_things(text, n):
    out = []
    for m in re.finditer(r"Z level=%d kind=(\w+) what=(\w+) x=(-?\d+) y=(-?\d+)$" % n, text, re.M):
        if m.group(1) != "switch":
            out.append((m.group(1), m.group(2), int(m.group(3)), int(m.group(4))))
    return out


def analyse(exe, n):
    path = os.path.join(REPO, "data", "maps", "level%02d.json" % n)
    level = json.load(open(path))
    M = reach.Map(level)
    good, sampled, text = reachable_sectors(exe, n, level, M)
    lost = lost_things(text, n)
    return level, M, good, sampled, lost


def neighbours(M):
    """sector -> {other sector: [(a, b) edge pieces seen from the first]}"""
    nb = defaultdict(lambda: defaultdict(list))
    for (a, b), si in M.directed.items():
        sj = M.directed.get((b, a))
        if sj is not None and sj != si:
            nb[si][sj].append((a, b))
    return nb


def edge_attrs(level, M):
    """(a, b) piece -> merged attribute dict of the ring edges it lies on"""
    out = {}
    for si, s in enumerate(level["sectors"]):
        for ring in [s["poly"]] + s.get("holes", []):
            for k in range(len(ring)):
                p, q = ring[k], ring[(k + 1) % len(ring)]
                at = p[2] if len(p) > 2 else {}
                if not at:
                    continue
                pts = M.split((p[0], p[1]), (q[0], q[1]))
                for a, b in zip(pts, pts[1:]):
                    out.setdefault((a, b), {}).update(at)
                    out.setdefault((b, a), {}).update({})
    return out


def describe_edge(level, M, ea, c, o, pieces):
    secs = level["sectors"]
    sc, so = secs[c], secs[o]
    at = {}
    for a, b in pieces:
        at.update(ea.get((a, b), {}))
        at.update(ea.get((b, a), {}))
    step = abs(sc["floor"] - so["floor"])
    head = min(sc["ceil"], so["ceil"]) - max(sc["floor"], so["floor"])
    keys = sorted(k for k in at if k not in ("tex", "xoff", "yoff", "decals", "upper", "lower"))
    return {"c": c, "o": o, "step": step, "head": head, "tc": sc.get("type") or "-", "to": so.get("type") or "-",
            "lock": sc.get("lock") or so.get("lock"), "tag": (sc.get("tag"), so.get("tag")), "keys": keys,
            "len": sum(math.hypot(b[0] - a[0], b[1] - a[1]) for a, b in pieces)}


# --- the fix: a teleporter pad in the part the player can get to, and a way back from the other side ----------

PLAIN_BAD = ("damage", "endhurt", "water", "closet", "effect", "friction", "wind", "current", "scroll", "secret", "sky")


def plain(s, dest=False):
    return not s.get("type") and not any(k in s for k in PLAIN_BAD if not (dest and k in ("secret", "water")))


def free_spots(M, level, si, half=20, clear=32, step=8, cap=30):
    """Squares of 2*half around a point that lie wholly in sector si, away from things."""
    s = level["sectors"][si]
    x0, y0, x1, y1 = M.bbox[si]
    rings = [s["poly"]] + s.get("holes", [])
    near = [(t["x"], t["y"]) for t in level["things"]]
    out = []
    for y in range(y0 // step * step, y1 + 1, step):
        for x in range(x0 // step * step, x1 + 1, step):
            if not reach.point_in_ring(x, y, s["poly"]) or any(reach.point_in_ring(x, y, h) for h in s.get("holes", [])):
                continue
            if min(edge_dist(x, y, r) for r in rings) < half + 6:
                continue
            if clear > 0 and any(abs(tx - x) < half + clear and abs(ty - y) < half + clear for tx, ty in near):
                continue
            out.append((x, y))
    if len(out) > cap:
        out = out[::len(out) // cap][:cap]
    return out


def new_tag(level):
    used = {s.get("tag") for s in level["sectors"] if s.get("tag")}
    for ring_owner in level["sectors"]:
        for ring in [ring_owner["poly"]] + ring_owner.get("holes", []):
            for p in ring:
                if len(p) > 2:
                    for v in p[2].values():
                        if isinstance(v, int) and not isinstance(v, bool):
                            used.add(v)
    t = 1
    while t in used:
        t += 1
    return t


def add_pad(level, si, cx, cy, to_tag, half=20):
    """A teleporter pad in sector si centred on (cx, cy), sending whoever steps on it to the pad with tag to_tag."""
    host = level["sectors"][si]
    x0, y0, x1, y1 = cx - half, cy - half, cx + half, cy + half
    hole = [[x0, y1, {"teleport": to_tag}], [x0, y0, {"teleport": to_tag}], [x1, y0, {"teleport": to_tag}], [x1, y1, {"teleport": to_tag}]]
    host.setdefault("holes", []).append(hole)
    pad = {"floor": host["floor"], "ceil": host["ceil"], "floortex": "telepad", "ceiltex": host.get("ceiltex", "ceil1"),
           "light": min(255, host.get("light", 160) + 32), "poly": [[x0, y0], [x0, y1], [x1, y1], [x1, y0]]}
    level["sectors"].append(pad)
    return len(level["sectors"]) - 1


def tag_of(level, si):
    s = level["sectors"][si]
    if not s.get("tag"):
        s["tag"] = new_tag(level)
    return s["tag"]


def connect_one(level, M, good, sampled, lost, cand_ok, nb, item_ok):
    """Join the lost things in one sector to the part that can be got to. Returns a description or None.
    item_ok: {(x, y): sector} of spots in the lost things' sectors, with whether the flood got to them."""
    secs = level["sectors"]
    groups = {}
    for kind, what, x, y in lost:
        si = M.sector_at(x, y)
        if si is not None:
            groups.setdefault(si, []).append((x, y))
    for si, items in sorted(groups.items(), key=lambda kv: -len(kv[1])):
        cx = sum(i[0] for i in items) / len(items)
        cy = sum(i[1] for i in items) / len(items)
        if not plain(secs[si], dest=True):
            continue
        spots = [(math.hypot(x - cx, y - cy), x, y) for (x, y), (s, ok) in item_ok.items() if s == si and not ok]
        spots.sort()
        # roomy spots first (a spot hard against a wall may not be one the flood can stand on)
        roomy = [t for t in spots if min(edge_dist(t[1], t[2], r) for r in [secs[si]["poly"]] + secs[si].get("holes", [])) >= 28]
        spots = roomy + [t for t in spots if t not in roomy]
        if not spots:
            continue
        _, ax, ay = spots[0]
        # a way back from the other side (needed only if the sector as a whole can't be left)
        bpos = None
        for _, x, y in spots[1:]:
            if math.hypot(x - ax, y - ay) >= 40:
                bpos = (x, y)
                break
        sealed = si not in good
        if sealed and not bpos:
            continue
        ranked = sorted(cand_ok.items(), key=lambda kv: math.hypot(kv[0][0] - ax, kv[0][1] - ay))
        if not ranked:
            return None
        pick = None
        for (px, py), hs in ranked[:400]:
            back = None
            if bpos:
                for (x, y), hs2 in ranked:
                    if hs2 != si and 56 <= math.hypot(x - px, y - py) <= 240:
                        back = (x, y, hs2)
                        break
                if not back and sealed:
                    continue
            pick = (px, py, hs, back)
            break
        if not pick:
            continue
        px, py, hs, back = pick
        tag_in = tag_of(level, si)
        add_pad(level, hs, px, py, tag_in)
        level["things"].append({"type": "teleportdest", "x": ax, "y": ay, "angle": 0})
        extra = ""
        if bpos and back:
            tag_out = tag_of(level, back[2])
            add_pad(level, si, bpos[0], bpos[1], tag_out, half=10)
            level["things"].append({"type": "teleportdest", "x": back[0], "y": back[1], "angle": 0})
            extra = "; back by (%d,%d)" % bpos
        return "pad at (%d,%d) in sector %d to (%d,%d) in sector %d (%d things)%s" % (px, py, hs, ax, ay, si, len(items), extra)
    return None


def relocate(level, lost, item_ok):
    """A pickup out of reach in a corner the player can't stand near (behind a column, say): move it to the
    nearest spot of its own sector that can be got to."""
    moved = []
    for kind, what, x, y in lost:
        best = None
        for (sx, sy), (si, ok) in item_ok.items():
            if not ok:
                continue
            d = math.hypot(sx - x, sy - y)
            if d <= 160 and (best is None or d < best[0]) and not any(
                    math.hypot(t["x"] - sx, t["y"] - sy) < 24 for t in level["things"] if (t["x"], t["y"]) != (x, y)):
                best = (d, sx, sy)
        if best:
            for t in level["things"]:
                if t["type"] == what and (t["x"], t["y"]) == (x, y):
                    t["x"], t["y"] = best[1], best[2]
                    moved.append("%s (%d,%d) -> (%d,%d)" % (what, x, y, best[1], best[2]))
                    break
    return "; ".join(moved)


def candidates(M, level):
    """Spots for a pad, in plain sectors, to be tested for being reachable."""
    out = []
    for si, s in enumerate(level["sectors"]):
        if plain(s) and s.get("floor", 0) < s.get("ceil", 0) - 72:
            for p in free_spots(M, level, si, half=24, cap=12):
                out.append((p, si))
    return out


def survey(exe, n, with_pads=True):
    path = os.path.join(REPO, "data", "maps", "level%02d.json" % n)
    level = json.load(open(path))
    M = reach.Map(level)
    pts, owner = [], []
    for si in range(len(M.secs)):
        for p in samples(M, si):
            pts.append(p)
            owner.append(si)
    cands = candidates(M, level) if with_pads else []
    pf = os.path.join(REPO, "build", "connect", "probe%02d.txt" % n)
    open(pf, "w").write(";".join("%d,%d" % p for p in pts + [c[0] for c in cands]))
    text = run_bot(exe, n, pf)
    got = {}
    for m in re.finditer(r"Z level=%d probe (-?\d+),(-?\d+) (\w+)" % n, text):
        got[(int(m.group(1)), int(m.group(2)))] = m.group(3) == "reachable"
    good = {si for p, si in zip(pts, owner) if got.get(p)}
    cand_ok = {p: si for p, si in cands if got.get(p)}
    lost = lost_things(text, n)
    item_ok = {}
    if lost:
        spots = []
        for si in {M.sector_at(x, y) for _, _, x, y in lost} - {None}:
            wide = free_spots(M, level, si, half=22, clear=0, step=4, cap=80)
            spots += [(p, si) for p in wide]
            spots += [(p, si) for p in free_spots(M, level, si, half=10, clear=0, step=4, cap=120) if p not in wide]
        open(pf, "w").write(";".join("%d,%d" % p for p, _ in spots))
        t2 = run_bot(exe, n, pf)
        got2 = {}
        for m in re.finditer(r"Z level=%d probe (-?\d+),(-?\d+) (\w+)" % n, t2):
            got2[(int(m.group(1)), int(m.group(2)))] = m.group(3) == "reachable"
        item_ok = {p: (si, got2.get(p, False)) for p, si in spots}
    return level, M, good, set(owner), lost, cand_ok, neighbours(M), item_ok


def save(n, level):
    path = os.path.join(REPO, "data", "maps", "level%02d.json" % n)
    mapfmt.write(path, level)


def rebuild():
    r = subprocess.run(["cmake", "--build", os.path.join(REPO, "build", "playbot"), "--config", "Release"], capture_output=True, text=True)
    if r.returncode:
        sys.exit("build failed:\n" + r.stdout[-2000:] + r.stderr[-2000:])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("-l", "--levels", default="1-32")
    ap.add_argument("--exe", default=DEFAULT_EXE)
    ap.add_argument("--apply", action="store_true", help="change the level files (each change is kept only if it brings something in reach)")
    ap.add_argument("--rounds", type=int, default=8)
    args = ap.parse_args()
    a, _, b = args.levels.partition("-")
    for n in range(int(a), int(b or a) + 1):
        level, M, good, sampled, lost, cand_ok, nb, item_ok = survey(args.exe, n)
        print("level %d: %d things out of reach" % (n, len(lost)), flush=True)
        rounds = 0
        while lost and args.apply and rounds < args.rounds:
            rounds += 1
            before = json.loads(json.dumps(level))
            msg = connect_one(level, M, good, sampled, lost, cand_ok, nb, item_ok)
            if not msg:
                print("   nothing to try for the %d left" % len(lost), flush=True)
                break
            save(n, level)
            rebuild()
            lv2, M2, good2, sampled2, lost2, cand2, nb2, item2 = survey(args.exe, n)
            if len(lost2) < len(lost):
                print("   %s: %d -> %d out of reach" % (msg, len(lost), len(lost2)), flush=True)
                level, M, good, sampled, lost, cand_ok, nb, item_ok = lv2, M2, good2, sampled2, lost2, cand2, nb2, item2
            else:
                print("   %s: did not help (%d -> %d), taken out again" % (msg, len(lost), len(lost2)), flush=True)
                level = before
                moved = relocate(level, lost, item_ok)
                if not moved:
                    save(n, before)
                    rebuild()
                    break
                print("   moved instead: " + moved, flush=True)
                save(n, level)
                rebuild()
                level, M, good, sampled, lost, cand_ok, nb, item_ok = survey(args.exe, n)
        if not args.apply:
            for kind, what, x, y in lost:
                print("   %s %s (%d,%d) sector %s" % (kind, what, x, y, M.sector_at(x, y)))


if __name__ == "__main__":
    main()
