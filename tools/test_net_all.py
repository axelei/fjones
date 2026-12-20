#!/usr/bin/env python3
"""Plays a network game on every level and every deathmatch arena, a host and guests as separate programs.

    python tools/test_net_all.py [--level-guests 3] [--level-tics 500] [--arena-guests 7] [--arena-tics 700]
                                 [--loss 0] [--delay 0] [--only levels|arenas]

Each game is one run of tools/test_net.py (real UDP sockets on the loopback, silent, in new run
folders): every frame a guest takes must equal what the host recorded sending.  Prints one line
for each and a summary.  Exit code 0 if all passed.
"""

import argparse
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
LEVELS = 32
ARENAS = 8


def run(extra, args):
    cmd = [sys.executable, "-I", os.path.join(HERE, "test_net.py"), "--loss", str(args.loss), "--delay", str(args.delay)] + extra
    began = time.time()
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    frames = [int(m.group(1)) for m in re.finditer(r"^guest \d+: (\d+) frames", p.stdout, re.M)]
    bad = sum(int(m.group(1)) for m in re.finditer(r"(\d+) differ", p.stdout))
    fails = [l.strip() for l in p.stdout.splitlines() if "FAIL" in l]
    return p.returncode == 0, frames, bad, fails, time.time() - began


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--level-guests", type=int, default=3)
    ap.add_argument("--level-tics", type=int, default=500)
    ap.add_argument("--arena-guests", type=int, default=7)
    ap.add_argument("--arena-tics", type=int, default=700)
    ap.add_argument("--loss", type=int, default=0)
    ap.add_argument("--delay", type=int, default=0)
    ap.add_argument("--only", choices=["levels", "arenas"])
    args = ap.parse_args()
    failed = []
    games = []
    if args.only != "arenas":
        games += [("level %2d" % n, ["--level", str(n), "--guests", str(args.level_guests), "--tics", str(args.level_tics)])
                  for n in range(1, LEVELS + 1)]
    if args.only != "levels":
        games += [("arena %d " % n, ["--arena", str(n), "--guests", str(args.arena_guests), "--tics", str(args.arena_tics)])
                  for n in range(1, ARENAS + 1)]
    for name, extra in games:
        ok, frames, bad, fails, secs = run(extra, args)
        print("%s  %s  %d guests, frames %s, %d differ  (%.0f s)" %
              (name, "PASS" if ok else "FAIL", len(frames), "%d-%d" % (min(frames), max(frames)) if frames else "none", bad, secs),
              flush=True)
        if not ok:
            failed.append(name)
            for f in fails[:4]:
                print("    ", f, flush=True)
    print("test_net_all: %s (%d of %d games passed)" % ("PASS" if not failed else "FAIL", len(games) - len(failed), len(games)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
