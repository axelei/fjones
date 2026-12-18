#!/usr/bin/env python3
"""The flood-fill check on the finished levels, with the player's real box.

    python tools/levelgen/navcheck.py [-l 1-32] [--exe PATH] [-o report.txt]

Runs the play-test bot's closure check (build it with -DFJ_PLAYBOT=ON, see tools/botsweep.py)
on each level: from the start with nothing, take every keycard that can be got to, set off every
switch, button and walk line that can be got to, flood again, and go on until nothing new. What is
still out of reach at the end can't be got to in any order of play. It is stricter than reach.py
(which treats a gap of exactly the player's width as a way through, even a diagonal sliver) and
exact about the real collision box. Assumed: a trigger only ever opens things, a line that is
shot can be shot from anywhere within 400 units that can be walked to, and a breakable wall is
blown. Not looked at: a trigger that needs a monster dead.

Exit status 1 if the exit (or the boss) can't be got to, or a keycard can't, on any level.
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
DEFAULT_EXE = os.path.join(REPO, "build", "playbot", "Release", "fjones.exe")


def run_level(exe, n, explain):
    folder = tempfile.mkdtemp(prefix="navcheck-")
    env = dict(os.environ, FJ_TEST="1", FJ_SAVE_DIR=folder + os.sep, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               FJ_BOT_LEVELS="%d-%d" % (n, n), FJ_BOT_TRIES="1", FJ_BOT_PROFILE="4", FJ_BOT_CLOSURE="1",
               FJ_BOT_STATIC_ONLY="1")
    if explain:
        env["FJ_BOT_EXPLAIN"] = "1"
    subprocess.run([exe, "-playbot", "-", "1", "100", "-res", "0", "-detail", "0", "-skill", "1"], cwd=os.path.dirname(exe),
                   env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    log = os.path.join(folder, "FJBOT.TXT")
    return n, open(log, errors="replace").read() if os.path.exists(log) else ""


def parse(n, text):
    res = {"n": n, "strict": None, "squeeze": None, "left": [], "why": []}
    for line in text.splitlines():
        m = re.match(r"Z level=%d summary (exit|boss)=(\w+) mode=(\w+) .*? keys=(\S+) .*?(key=.*)$" % n, line)
        if m:
            counts = dict((k, tuple(map(int, v.split("/")))) for k, v in re.findall(r"(\w+)=(\d+/\d+)", m.group(5)))
            res[m.group(3)] = {"finish": m.group(2) == "ok", "keys": m.group(4), "counts": counts, "what": m.group(1)}
        m = re.match(r"Z level=%d kind=(\w+) what=(\w+) x=(-?\d+) y=(-?\d+)( squeeze)?$" % n, line)
        if m and not m.group(5):
            res["left"].append((m.group(1), m.group(2), int(m.group(3)), int(m.group(4))))
        if line.startswith("B ") and "first shut" in line:
            res["why"].append(line[2:])
    return res


def verdict(r):
    s, q = r["strict"], r["squeeze"]
    if not s:
        return "no result", 1
    out, bad = [], 0
    if not s["finish"]:
        if q and q["finish"]:
            out.append("the %s needs a squeeze through a gap of about the player's width" % s["what"])
        else:
            out.append("the %s CAN'T BE GOT TO" % s["what"])
            bad = 1
    lost_keys = [x for x in r["left"] if x[0] == "key"]
    if lost_keys:
        out.append("keycards out of reach: " + ", ".join("%s (%d,%d)" % (x[1], x[2], x[3]) for x in lost_keys))
        bad = 1
    others = {}
    for k, v in s["counts"].items():
        if v[0] != v[1] and k not in ("key", "switch"):
            others[k] = "%d of %d" % (v[1] - v[0], v[1])
    if others:
        out.append("out of reach: " + ", ".join("%s %s" % (k, v) for k, v in others.items()))
    return "; ".join(out) or "ok", bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-l", "--levels", default="1-32")
    ap.add_argument("--exe", default=DEFAULT_EXE)
    ap.add_argument("--explain", action="store_true", help="also say what shuts the way to each lost keycard and the exit")
    ap.add_argument("-o", "--out")
    args = ap.parse_args()
    if not os.path.exists(args.exe):
        sys.exit("no bot build at %s: configure with -DFJ_PLAYBOT=ON (see tools/botsweep.py)" % args.exe)
    a, _, b = args.levels.partition("-")
    levels = list(range(int(a), int(b or a) + 1))
    with ThreadPoolExecutor(max_workers=max(1, (os.cpu_count() or 4) - 2)) as ex:
        results = [parse(n, t) for n, t in ex.map(lambda n: run_level(args.exe, n, args.explain), levels)]
    lines, failed = [], 0
    for r in sorted(results, key=lambda r: r["n"]):
        v, bad = verdict(r)
        failed |= bad
        lines.append("level %2d: %s" % (r["n"], v))
        if bad or args.explain:
            for w in r["why"][:4]:
                lines.append("          " + w[:200])
    text = "\n".join(lines)
    print(text)
    if args.out:
        open(args.out, "w").write(text + "\n")
    sys.exit(failed)


if __name__ == "__main__":
    main()
