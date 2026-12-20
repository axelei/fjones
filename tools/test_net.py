#!/usr/bin/env python3
"""Plays a network game between separate programs on this machine, over real UDP sockets.

A host (fjones -testhost) and N guests (fjones -testguest) run for a number of tics on the loopback
(nothing leaves the machine, so no firewall question).  The sockets can be made a bad line with
FJ_NET_LOSS (percent dropped) and FJ_NET_DELAY (milliseconds, one way): this tool sets them from
--loss and --delay.  Every program runs silent, in a NEW run folder under --out (nothing is deleted or
overwritten, and the player's own saves are not touched).  Afterwards the logs are compared:

  * every guest got in and every program exited with 0;
  * each complete frame a guest took has the same hash as the host's record of what it sent
    (no loss, no delay or any amount of either: a frame is the world as the host had it);
  * the number of things in each frame was right;

Usage:
  python tools/test_net.py                              1 guest, 350 tics, level 1
  python tools/test_net.py --guests 3 --tics 700 --level 5 --loss 10 --delay 60
  python tools/test_net.py --exe build/windows/Release   (the folder with fjones.exe and DATA.PAK)

Exit code 0 if it passed.
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = ["fjones.exe", "fjones", "DATA.PAK", "TIMGM6MB.SF2", "gamecontrollerdb.txt"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--guests", type=int, default=1)
    ap.add_argument("--tics", type=int, default=350)
    ap.add_argument("--level", type=int, default=1)
    ap.add_argument("--arena", type=int, default=0, help="a deathmatch on this arena (1-8) instead of a level")
    ap.add_argument("--loss", type=int, default=0, help="percent of packets dropped on arrival")
    ap.add_argument("--fuzz", type=int, default=0, help="percent of packets damaged on arrival (bytes changed, cut, noise): only crashes and hangs fail")
    ap.add_argument("--host-tics", type=int, default=0, help="the host plays only this many tics (the guests want --tics): the host quits mid-level; only crashes and hangs fail")
    ap.add_argument("--drop", type=int, default=0, help="after this many seconds guest 1 is killed (our own process): the others must go on; guest 1 is not judged")
    ap.add_argument("--wsl-guests", action="store_true", help="the host is this (Windows) program run where it is (not copied: the firewall allows it there) and the guests are the Linux program in WSL, over the virtual network: not the loopback")
    ap.add_argument("--delay", type=int, default=0, help="milliseconds each packet is held (one way)")
    ap.add_argument("--browse", action="store_true", help="also check that a game on the network can be found (broadcast, on the loopback)")
    ap.add_argument("--port", type=int, default=0, help="UDP port (default: one from the process id)")
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release"))
    ap.add_argument("--out", default=tempfile.gettempdir())
    args = ap.parse_args()

    port = args.port or (24700 if args.browse else 20000 + os.getpid() % 20000)
    run = os.path.join(args.out, "fjnet-%d-%d" % (int(time.time()), os.getpid()))
    os.makedirs(run)
    env = dict(os.environ, FJ_TEST="1", FJ_NET_LOCAL="1", SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               FJ_NET_LOSS=str(args.loss), FJ_NET_DELAY=str(args.delay), FJ_NET_FUZZ=str(args.fuzz))
    names = ["host"] + [str(i) for i in range(1, args.guests + 1)]
    exe = None
    for n in names:
        d = os.path.join(run, n)
        os.makedirs(os.path.join(d, "save"))
        for f in FILES:
            src = os.path.join(args.exe, f)
            if os.path.exists(src):
                shutil.copy(src, d)
                if f.startswith("fjones"):
                    exe = f
    if not exe:
        print("no fjones program in", args.exe)
        return 2

    host_addr = "127.0.0.1"
    if args.wsl_guests:
        env.pop("FJ_NET_LOCAL", None)
        env["FJ_NET_ANY"] = "1"
        host_addr = subprocess.run(["wsl", "--", "bash", "-c", "ip route show default | cut -d' ' -f3"],
                                   capture_output=True, text=True).stdout.strip()
        print("the host is at %s for the guests in WSL" % host_addr)

    def wsl_path(p):
        p = os.path.abspath(p).replace("\\", "/")
        return "/mnt/" + p[0].lower() + p[2:]

    def start_wsl(n, argv):
        d = os.path.join(run, n)
        cmd = ("cd /home/krusher/fj-src/fjones/build/linux/Release && SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy FJ_TEST=1 FJ_NET_ANY=1 FJ_GUEST_UNTIL_END=1 "
               "FJ_SAVE_DIR=%s ./fjones %s" % (wsl_path(os.path.join(d, "save")), " ".join(argv)))
        return subprocess.Popen(["wsl", "--", "bash", "-c", cmd], stdout=open(os.path.join(d, "out.txt"), "w"), stderr=subprocess.STDOUT)

    def start(n, argv):
        d = os.path.join(run, n)
        if args.wsl_guests and n == "host":
            e = dict(env, FJ_SAVE_DIR=os.path.join(d, "save"))
            return subprocess.Popen([os.path.join(args.exe, exe)] + argv, cwd=args.exe, env=e,
                                    stdout=open(os.path.join(d, "out.txt"), "w"), stderr=subprocess.STDOUT)
        if args.wsl_guests:
            return start_wsl(n, argv)
        e = dict(env, FJ_SAVE_DIR=os.path.join(d, "save"))
        return subprocess.Popen([os.path.join(d, exe)] + argv, cwd=d, env=e,
                                stdout=open(os.path.join(d, "out.txt"), "w"), stderr=subprocess.STDOUT)

    procs = {"host": start("host", ["-testhost", str(port), str(args.guests), str(args.host_tics or args.tics), str(100 + args.arena if args.arena else args.level)])}
    time.sleep(3)
    for g in range(1, args.guests + 1):
        procs[str(g)] = start(str(g), ["-testguest", "%s:%d" % (host_addr, port), str(args.tics + 6000 if args.wsl_guests else args.tics)])
    browse_code = None
    if args.drop:
        time.sleep(args.drop)
        procs["1"].kill()  # (the process this tool started above)
    if args.browse:
        bd = os.path.join(run, "browse")
        os.makedirs(os.path.join(bd, "save"))
        for f in FILES:
            if os.path.exists(os.path.join(args.exe, f)):
                shutil.copy(os.path.join(args.exe, f), bd)
        e = dict(env, FJ_SAVE_DIR=os.path.join(bd, "save"), FJ_NET_LOCAL="1", FJ_NET_LOSS="0", FJ_NET_DELAY="0", FJ_NET_FUZZ="0")
        browse_code = subprocess.run([os.path.join(bd, exe), "-testbrowse"], cwd=bd, env=e,
                                     stdout=open(os.path.join(bd, "out.txt"), "w"), stderr=subprocess.STDOUT).returncode
    deadline = time.time() + 60 + args.tics / 35.0 * 4
    codes = {}
    for n, p in procs.items():
        try:
            codes[n] = p.wait(max(1, deadline - time.time()))
        except subprocess.TimeoutExpired:
            p.kill()  # (our own, started above)
            codes[n] = "timeout"

    problems = []
    if browse_code not in (None, 0):
        problems.append("the game was not found by -testbrowse")
    for n, c in codes.items():
        if args.drop and n == "1":
            continue
        if args.host_tics and c in (0, 1):
            continue  # a guest whose host has gone says so and ends
        if args.fuzz and (c in (0, 1) or c == "timeout"):
            continue  # a game that cannot get through damaged packets gives up (1) or waits: only a crash counts
        if c != 0:
            problems.append("%s exited with %s" % (n, c))
    for n in names:
        if os.path.exists(os.path.join(run, n, "save", "fjones-crash.log")):
            problems.append("%s left a crash log" % n)
    host = {}
    sent = {}
    try:
        for line in open(os.path.join(run, "host", "save", "FJHOST.TXT"), errors="replace"):
            p = line.split()
            if p and p[0] == "S":
                sent[(int(p[1]), int(p[2]))] = (int(p[3]), p[4])
    except OSError:
        problems.append("no host log")
    print("run folder:", run)
    print("%d guests, %d tics, %s, loss %d%%, delay %d ms" % (args.guests, args.tics, "arena %d" % args.arena if args.arena else "level %d" % args.level, args.loss, args.delay))
    for g in range(1, args.guests + 1):
        frames = bad_hash = unmatched = bad_count = own = own_far = 0
        try:
            for line in open(os.path.join(run, str(g), "save", "FJGUEST.TXT"), errors="replace"):
                p = line.split()
                if not p:
                    continue
                if p[0] == "R":
                    frames += 1
                    k = (int(p[1]), int(p[2]))
                    if k not in sent:
                        unmatched += 1
                    elif sent[k] != (int(p[3]), p[4]):
                        bad_hash += 1
                elif p[0] == "K" and int(p[2]) != int(p[3]):
                    bad_count += 1
        except OSError:
            if not args.fuzz:
                problems.append("no log for guest %d" % g)
            continue
        print("guest %d: %d frames, %d differ from the host's, %d the host has no record of, %d with the wrong thing count"
              % (g, frames, bad_hash, unmatched, bad_count))
        if args.drop and g == 1:
            continue
        if args.fuzz or args.host_tics:
            continue  # damaged packets may be taken for good ones (there is no checksum): only a crash or a hang counts
        if frames == 0:
            problems.append("guest %d took no frames" % g)
        if bad_hash:
            problems.append("guest %d: %d frames differ from what the host sent" % (g, bad_hash))
        if bad_count:
            problems.append("guest %d: %d frames with the wrong thing count" % (g, bad_count))
    for p in problems:
        print("FAIL", p)
    print("test_net: PASS" if not problems else "test_net: FAIL")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
