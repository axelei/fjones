"""Fences that the player could walk through, made solid or taken out.

A Doom map's grates and fences are a middle texture on a two-sided line, and the line
only stops anyone if its author ticked "impassable". Many did not (and many middle
textures were never fences: posters, lasers, waterfalls, a TV's static). The converter
copied the flag as it was, so a good share of the fences in the levels could be walked
through, and some pictures drawn as bars were not bars at all.

This looks at every fence a level has that does not block, finds the texture it had in
its source map (CREDITS.txt says which map; the WADs are read from the idgames archive
folder), and:

    solid   a real barrier (bars, grates, chain-link, glass, railings...): made to block
    keep    meant to be walked through (vines, hanging cables): left as it is
    remove  anything else (posters, signs, lasers, falls...): the picture is taken off,
            and the way stays open

Then it plays the level out again (check.playability_check, and that nothing the player
could reach before is cut off). If a fence being solid breaks that, the texture's fences
stay open and lose their picture instead. Monsters that end up inside a new wall are moved.

    python tools/levelgen/fences.py [LEVEL ...] [-n] [--archive DIR]

-n only reports. Run on the levels already made, once; a second run changes nothing.
The converter (tools/wad2json.py) does the same for new conversions, with the same lists.
"""

import argparse
import glob
import json
import math
import os
import re
import struct
import sys
import tempfile
import zipfile
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

ROOT = Path(__file__).resolve().parents[2]



def classify(name):
    """solid, keep or remove: the converter's own list, wad2json.fence_kind."""
    import wad2json
    return wad2json.fence_kind(name)


# --- the source maps -------------------------------------------------------------------


def sources():
    """level number -> (archive folder name, map name), from CREDITS.txt."""
    text = (ROOT / "CREDITS.txt").read_text(encoding="utf-8")
    out = {}
    for m in re.finditer(r"level (\d\d)  (.*?), (MAP\d\d|E\dM\d)\n(.*?)(?=\nlevel \d\d  |\Z)", text, re.S):
        n, _, mapname, body = m.groups()
        slug = re.search(r"source: (\S+)", body).group(1).rstrip("/").split("/")[-1]
        out[int(n)] = (slug, mapname)
    return out


def source_lines(archive, slug, mapname, cache):
    """The two-sided lines of the source map that have a middle texture:
    [(p1, p2, [names], flags)], or None if the map can't be found."""
    import wad2json
    folder = Path(cache) / slug
    if not folder.exists():
        folder.mkdir(parents=True)
        for zp in glob.glob(os.path.join(archive, slug, "*.zip")):
            with zipfile.ZipFile(zp) as z:
                for member in z.namelist():
                    if member.lower().endswith(".wad"):
                        (folder / os.path.basename(member)).write_bytes(z.read(member))
    for path in sorted(folder.glob("*.wad")):
        wad = wad2json.Wad(path)
        if mapname in wad.maps():
            break
    else:
        return None
    lumps = wad.map_lumps(mapname)
    verts = [struct.unpack("<hh", lumps["VERTEXES"][i:i + 4]) for i in range(0, len(lumps["VERTEXES"]), 4)]
    lines = [struct.unpack("<HHHHHHH", lumps["LINEDEFS"][i:i + 14]) for i in range(0, len(lumps["LINEDEFS"]), 14)]
    sides = [struct.unpack("<hh8s8s8sH", lumps["SIDEDEFS"][i:i + 30]) for i in range(0, len(lumps["SIDEDEFS"]), 30)]
    out = []
    for v1, v2, flags, _, _, right, left in lines:
        if right == 0xFFFF or left == 0xFFFF:
            continue
        names = [sides[s][4].rstrip(b"\0").decode("ascii", "replace") for s in (right, left)]
        names = [n for n in names if n not in ("-", "")]
        if names:
            out.append((verts[v1], verts[v2], names, flags))
    return out


def near(px, py, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = dx * dx + dy * dy
    t = 0 if not length else max(0, min(1, ((px - a[0]) * dx + (py - a[1]) * dy) / length))
    return math.hypot(px - (a[0] + t * dx), py - (a[1] + t * dy))


# --- a level's fences --------------------------------------------------------------------


def fences(level):
    """Every edge that hangs a fence picture and does not block: dicts with its two ends
    and its attributes (the same dict the level holds, so changing it changes the level)."""
    out = []
    for s in level["sectors"]:
        rings = [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]
        for ring in rings:
            for i, p in enumerate(ring):
                if len(p) > 2 and str(p[2].get("mid", "")).startswith("mid_") and not p[2].get("block"):
                    q = ring[(i + 1) % len(ring)]
                    out.append({"a": p[:2], "b": q[:2], "at": p[2]})
    for l in level.get("lines", []):
        if str(l.get("mid", "")).startswith("mid_") and not l.get("block"):
            out.append({"a": l["a"], "b": l["b"], "at": l})
    return out


def name_of(edge, wad_lines):
    ax, ay = edge["a"]
    bx, by = edge["b"]
    mx, my = (ax + bx) / 2, (ay + by) / 2
    for a, b, names, _ in wad_lines:
        if near(mx, my, a, b) <= 3 and near(ax, ay, a, b) <= 3 and near(bx, by, a, b) <= 3:
            return names[0]
    return None


def solved(level):
    """The reach model of a level, and the sectors the player can get to."""
    import reach
    M = reach.Map(level)
    start = M.sector_at(*[(t["x"], t["y"]) for t in level["things"] if t["type"] == "player"][0])
    keys = {}
    for t in level["things"]:
        if t["type"] in ("redcard", "yellowcard", "bluecard"):
            keys.setdefault(t["type"][:-4], []).extend(M.takers(t["x"], t["y"]))
    seen, _, _ = M.solve(start, keys)
    return M, seen


def problems(level, before):
    """What is wrong with the level now that was not before: the playability check, and
    anything lying where the player could get to before and can't now."""
    import check
    before_M, before_seen = before
    import populate
    out = check.playability_check(level)
    M, seen = solved(level)
    for t in level["things"]:
        # (a monster shut behind a window is no loss: it can be shot, or left)
        if t["type"] == "player" or t["type"] in populate.MONSTERS:
            continue
        if before_M.sector_at(t["x"], t["y"]) in before_seen and M.sector_at(t["x"], t["y"]) not in seen:
            out.append("the %s at %d,%d can no longer be reached" % (t["type"], t["x"], t["y"]))
            break
    return out


def apply(level, names, choose):
    """Sets each open fence (in the order `fences` lists them) as choose(its name) says."""
    drop = set()
    for e, name in zip(fences(level), names):
        what = choose(name)
        at = e["at"]
        if what == "solid":
            at["block"] = True
        elif what == "remove":
            del at["mid"]
            at.pop("blockmonsters", None)
            if "a" in at and "b" in at and not (set(at) - {"a", "b"}):
                drop.add(id(at))
    if drop:
        level["lines"] = [l for l in level["lines"] if id(l) not in drop]


def do_level(n, archive, cache, src, dry):
    path = ROOT / "data" / "maps" / ("level%02d.json" % n)
    raw = path.read_text(encoding="utf-8")
    level = json.loads(raw)
    if json.dumps(level, separators=(",", ":"), ensure_ascii=False) != raw.rstrip("\r\n"):
        return ["level %d: its file does not round-trip, left alone" % n]
    edges = fences(level)
    if not edges:
        return ["level %d: no open fences" % n]
    if n not in src:
        return ["level %d: no source in CREDITS.txt" % n]
    wad_lines = source_lines(archive, *src[n], cache)
    if wad_lines is None:
        return ["level %d: the source map %s/%s is not in the archive" % ((n,) + src[n])]
    names = [name_of(e, wad_lines) or "?" for e in edges]
    if all(v == "?" for v in names):
        return ["level %d: its fences don't match the source map, left alone" % n]
    # one that can't be found in the source is left as it is
    verdict = {nm: (classify(nm) if nm != "?" else "keep") for nm in set(names)}
    report = ["level %d:" % n]
    for (nm, c) in sorted(Counter(names).items(), key=lambda x: -x[1]):
        report.append("  %-9s %-7s %d" % (nm, verdict[nm], c))

    import check
    before = solved(level)
    base = set(check.playability_check(level))

    def tried(choose):
        trial = json.loads(raw)
        apply(trial, names, choose)
        return trial, [p for p in problems(trial, before) if p not in base]

    trial, bad = tried(lambda nm: verdict[nm])
    if bad:
        # a fence that can't be solid without breaking the level loses its picture instead
        for nm in sorted(k for k, v in verdict.items() if v == "solid"):
            if tried(lambda x, nm=nm: "solid" if x == nm else "keep")[1]:
                verdict[nm] = "remove"
                report.append("  %s as a solid fence breaks the level: its picture is taken off instead" % nm)
        trial, bad = tried(lambda nm: verdict[nm])
        if bad:
            return report + ["  still has problems, left alone: %s" % bad]
    import fit
    import populate
    moved, dropped, stuck = fit.unstick(trial, populate.MONSTERS)
    if moved or dropped:
        report.append("  monsters: %d moved off the new walls, %d removed" % (moved, dropped))
    for s in stuck:
        report.append("  PROBLEM: " + s)
    if not dry and any(v != "keep" for v in verdict.values()):
        path.write_bytes(json.dumps(trial, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
                         + (b"\r\n" if raw.endswith("\r\n") else b""))
    return report


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("levels", nargs="*", type=int)
    ap.add_argument("-n", action="store_true", help="only report")
    ap.add_argument("--archive", default=r"C:\dev\wad-archive")
    args = ap.parse_args()
    src = sources()
    with tempfile.TemporaryDirectory() as cache:
        for n in args.levels or sorted(src):
            print("\n".join(do_level(n, args.archive, cache, src, args.n)), flush=True)


if __name__ == "__main__":
    main()
