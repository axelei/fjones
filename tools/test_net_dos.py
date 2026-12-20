#!/usr/bin/env python3
"""Plays a network game between two DOS programs over IPX, each in its own DOSBox-X.

DOSBox-X tunnels IPX over UDP: the first instance runs `IPXNET STARTSERVER` (the tunnel's server,
UDP port 213) and hosts (fjones -testhost); the second runs `IPXNET CONNECT 127.0.0.1`, finds the
game with a broadcast (fjones -testguest AUTO) and plays.  Both run silent and without a window,
each in a NEW run folder under tools' run folder for DOS tests (nothing is deleted or overwritten).
Afterwards the logs are compared as in tools/test_net.py: every frame the guest took must have the
hash the host recorded.

  python tools/test_net_dos.py [--tics 350] [--level 1]

Exit code 0 if it passed.
"""

import argparse
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_game as tg  # noqa: E402


def write_conf(run, lines, extra="", memory=16):
    """The 486 profile plus IPX, and the batch file that runs: returns (conf, bat)."""
    base = open(tg.DOSBOX_CONF).read().replace("memsize        = 8", "memsize        = %d" % memory)  # (8 MB is the least; 16 MB is recommended for a host)
    path = os.path.join(run, "ipx.conf")
    with open(path, "w") as f:
        f.write(base + "\n[ipx]\nipx = true\n" + extra)
    bat = os.path.join(run, "RUN.BAT")
    with open(bat, "w", newline="") as f:
        f.write("\r\n".join(lines) + "\r\n")
    return path, bat


def start(run, conf):
    conf, bat = conf
    return subprocess.Popen([tg.DOSBOX, "-silent", "-fastlaunch", "-nopromptfolder", "-conf", conf,
                             "-set", "mixer nosound=true", bat, "-exit"],
                            env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tics", type=int, default=350)
    ap.add_argument("--level", type=int, default=1)
    ap.add_argument("--baud", type=int, default=0, help="with --serial: the game keeps to the rate of this many baud (the emulated cable stays fast)")
    ap.add_argument("--noprio", action="store_true", help="the game does not put the events that are only to look at last (to compare)")
    ap.add_argument("--serial", action="store_true", help="a null-modem cable on COM1 (DOSBox-X's nullmodem, TCP 25000) instead of IPX")
    ap.add_argument("--timeout", type=int, default=10, help="minutes")
    ap.add_argument("--guests", type=int, default=1, help="guests, each in a DOSBox-X of its own (IPX only; 7 is a full game)")
    ap.add_argument("--memory", type=int, default=16, help="MB of the emulated machines (a network game runs on 8; 16 is recommended for a host)")
    ap.add_argument("--build", action="store_true", help="build the DOS program with the network tests first")
    args = ap.parse_args()
    # The ordinary DOS build leaves the network tests out (it is short of memory): this one has them.
    nettest = os.path.join(tg.ROOT, "build", "dos-nettest")
    if args.build or not os.path.exists(os.path.join(nettest, "Release", "FJONES.exe")):
        env = dict(os.environ, PATH=r"C:\djgpp\bin" + os.pathsep + os.environ["PATH"])
        for cmd in (["cmake", "--preset", "dos-486dx", "-B", nettest, "-DFJ_DOS_NET_TESTS=ON"],
                    ["cmake", "--build", nettest, "--config", "Release"]):
            if subprocess.run(cmd, cwd=tg.ROOT, env=env).returncode:
                print("test_net_dos: the build failed")
                return 1
    tg.DOS_DIR = os.path.join(nettest, "Release")
    if not os.path.exists(tg.DOSBOX):
        print("DOSBox-X is not at", tg.DOSBOX)
        return 2
    host_run = tg.new_run_folder("ipx-host")
    guest_runs = [tg.new_run_folder("ipx-guest%d" % (i + 1)) for i in range(args.guests)]
    for r in [host_run] + guest_runs:
        err = tg.dos_files(r)
        if err:
            print(err)
            return 2
    envs = ["SET FJ_TEST=1", "SET FJ_IPX_DEBUG=1"] + (["SET FJ_NET_BAUD=%d" % args.baud] if args.baud else []) + (["SET FJ_NET_NOPRIO=1"] if args.noprio else [])
    com = " -com 1" if args.serial else ""
    serial_host = "\n[serial]\nserial1 = nullmodem port:25000\n"
    serial_guest = "\n[serial]\nserial1 = nullmodem server:127.0.0.1 port:25000\n"
    ipx_h = [] if args.serial else ["IPXNET STARTSERVER > IPXHOST.TXT", "IPXNET STATUS >> IPXHOST.TXT"]
    ipx_g = [] if args.serial else ["IPXNET CONNECT 127.0.0.1 > IPXGUEST.TXT", "IPXNET STATUS >> IPXGUEST.TXT"]
    host_conf = write_conf(host_run, ["@ECHO OFF"] + ipx_h + envs +
                           ["FJONES -testhost 24700 %d %d %d -res 0 -detail 2%s" % (args.guests, args.tics, args.level, com), "EXIT"],
                           serial_host if args.serial else "", args.memory)
    # With several guests they come at different times: each stays until the host ends the game, so that
    # all of them are in it together (the host plays --tics from when the last one is in).
    many = True  # (a guest joins a little after the host starts: it stays until the host ends, or it would play fewer tics than the host)
    guest_tics = args.tics + 6000 if many else args.tics
    guest_envs = envs + (["SET FJ_GUEST_UNTIL_END=1"] if many else [])
    guest_confs = [write_conf(r, ["@ECHO OFF"] + ipx_g + guest_envs +
                              ["FJONES -testguest AUTO %d -res 0 -detail 2%s" % (guest_tics, com), "EXIT"],
                              serial_guest if args.serial else "", args.memory) for r in guest_runs]
    print("host run folder: ", host_run)
    for r in guest_runs:
        print("guest run folder:", r)
    hp = start(host_run, host_conf)
    time.sleep(10)  # (the tunnel's server must be up before the second connects)
    gps = []
    for r, c in zip(guest_runs, guest_confs):
        gps.append(start(r, c))
        time.sleep(4 if args.guests > 1 else 0)
    procs = [hp] + gps
    end = time.time() + args.timeout * 60
    logs = [os.path.join(host_run, "FJHOST.TXT")] + [os.path.join(r, "FJGUEST.TXT") for r in guest_runs]
    done = False
    while time.time() < end and not done:
        time.sleep(5)
        done = all(os.path.exists(p) and ("PASS" in open(p, errors="replace").read() or "FAIL" in open(p, errors="replace").read())
                   for p in logs) or all(p.poll() is not None for p in procs)
    for p in procs:  # (our own, started above)
        if p.poll() is None:
            p.terminate()
    sent = {}
    problems = []
    try:
        for line in open(logs[0], errors="replace"):
            p = line.split()
            if p and p[0] == "S":
                sent[(int(p[1]), int(p[2]))] = (int(p[3]), p[4])
            elif p and p[0] in ("host:", "testhost:") and "FAIL" in line:
                problems.append(line.strip())
    except OSError:
        problems.append("no host log")
    for n, log in enumerate(logs[1:], 1):
        frames = bad = 0
        try:
            for line in open(log, errors="replace"):
                p = line.split()
                if not p:
                    continue
                if p[0] == "R":
                    frames += 1
                    k = (int(p[1]), int(p[2]))
                    if k in sent and sent[k] != (int(p[3]), p[4]):
                        bad += 1
                elif "FAIL" in line:
                    problems.append("guest %d: %s" % (n, line.strip()))
        except OSError:
            problems.append("no log of guest %d" % n)
        print("guest %d: %d frames, %d differ from the host's" % (n, frames, bad))
        if frames == 0:
            problems.append("guest %d took no frames" % n)
        if bad:
            problems.append("guest %d: %d frames differ" % (n, bad))
    for name, log in zip(["host"] + ["guest %d" % n for n in range(1, args.guests + 1)], logs):  # (the memory each used)
        try:
            for line in open(log, errors="replace"):
                if "memory heap top" in line:
                    print("%s: %s" % (name, line.split(": ", 1)[1].strip()))
        except OSError:
            pass
    for p in problems:
        print("FAIL", p)
    print("test_net_dos: PASS" if not problems else "test_net_dos: FAIL")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
