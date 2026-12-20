#!/usr/bin/env python3
"""Plays the levels (--mode coop) or the deathmatch arenas (--mode dm) with several players in one
program on the DOS 486 machine (DOSBox-X).

    python tools/test_multi_dos.py [--mode coop|dm] [--players 8] [--tics 70] [--memory 8] [--build]

The game (fjones -testmulti, or -testdm) starts each level or arena with that many players, runs
it, and logs the heap's top and the free memory after each one to FJTEST.TXT (FJDM.TXT), in a NEW run folder (nothing is
deleted or overwritten).  This prints the highest heap and the least free memory, and fails if
a level did not load, a player died or the heap went past what the machine has.  It uses the
build with the network tests (build/dos-nettest), as test_net_dos.py does.

Exit code 0 if it passed.
"""

import argparse
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_game as tg  # noqa: E402


def wait_for_log(path, word, timeout, alive):
    """Waits until the log says PASS or FAIL for this test; returns its text."""
    end = time.time() + timeout
    text = ""
    while time.time() < end:
        time.sleep(5)
        if os.path.exists(path):
            try:
                text = open(path, errors="replace").read()
            except OSError:
                continue
            if re.search(r"^%s: (PASS|FAIL)" % word, text, re.M):
                return text
        if not alive():
            break
    return text


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["coop", "dm"], default="coop", help="all 32 levels, or the deathmatch arenas")
    ap.add_argument("--players", type=int, default=8)
    ap.add_argument("--tics", type=int, default=70)
    ap.add_argument("--memory", type=int, default=8, help="MB of the emulated machine")
    ap.add_argument("--timeout", type=int, default=120, help="minutes")
    ap.add_argument("--build", action="store_true", help="build the DOS program with the network tests first")
    args = ap.parse_args()
    nettest = os.path.join(tg.ROOT, "build", "dos-nettest")
    if args.build or not os.path.exists(os.path.join(nettest, "Release", "FJONES.exe")):
        env = dict(os.environ, PATH=r"C:\djgpp\bin" + os.pathsep + os.environ["PATH"])
        for cmd in (["cmake", "--preset", "dos-486dx", "-B", nettest, "-DFJ_DOS_NET_TESTS=ON"],
                    ["cmake", "--build", nettest, "--config", "Release"]):
            if subprocess.run(cmd, cwd=tg.ROOT, env=env).returncode:
                print("test_multi_dos: the build failed")
                return 1
    tg.DOS_DIR = os.path.join(nettest, "Release")
    run = tg.new_run_folder("multi-dos" if args.mode == "coop" else "dm-dos")
    err = tg.dos_files(run)
    if err:
        print(err)
        return 2
    conf = os.path.join(run, "multi.conf")
    with open(conf, "w") as f:
        f.write(open(tg.DOSBOX_CONF).read().replace("memsize        = 8", "memsize        = %d" % args.memory))
    bat = os.path.join(run, "RUN.BAT")
    with open(bat, "w", newline="") as f:
        f.write("@ECHO OFF\r\nSET FJ_TEST=1\r\nFJONES -%s %d %d -res 0 -detail 2\r\nEXIT\r\n"
                % ("testmulti" if args.mode == "coop" else "testdm", args.players, args.tics))
    proc = subprocess.Popen([tg.DOSBOX, "-silent", "-fastlaunch", "-nopromptfolder", "-conf", conf,
                             "-set", "mixer nosound=true", bat, "-exit"],
                            env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("run folder:", run, "(DOSBox-X process %d)" % proc.pid)
    log = "FJTEST.TXT" if args.mode == "coop" else "FJDM.TXT"
    word = "testmulti" if args.mode == "coop" else "testdm"
    text = wait_for_log(os.path.join(run, log), word, args.timeout * 60, lambda: proc.poll() is None)
    proc.terminate()  # only the one started here
    heap = [(int(m.group(1)), int(m.group(2)), int(m.group(3))) for m in
            re.finditer(r"^(?:level |dm)(\d+):\s+memory heap top (\d+) KB, (\d+) KB free", text or "", re.M)]
    problems = [l.strip() for l in (text or "").splitlines() if "FAIL" in l]
    if not text or word + ": PASS" not in text:
        problems.append("the test did not finish with PASS")
    if heap:
        top = max(heap, key=lambda h: h[1])
        low = min(heap, key=lambda h: h[2])
        print("%d levels; highest heap %d KB (level %d); least free memory %d KB (level %d)"
              % (len(heap), top[1], top[0], low[2], low[0]))
        if top[1] > tg.DOS_HEAP_LIMIT_KB * args.memory // 8:
            problems.append("the heap went past %d KB" % (tg.DOS_HEAP_LIMIT_KB * args.memory // 8))
    for p in problems:
        print("FAIL", p)
    print("test_multi_dos: PASS" if not problems else "test_multi_dos: FAIL")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
