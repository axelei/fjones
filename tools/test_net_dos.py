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


def write_conf(run, lines):
    """The 486 profile plus IPX, and the batch file that runs: returns (conf, bat)."""
    base = open(tg.DOSBOX_CONF).read().replace("memsize        = 8", "memsize        = 16")  # (a network game needs 16 MB)
    path = os.path.join(run, "ipx.conf")
    with open(path, "w") as f:
        f.write(base + "\n[ipx]\nipx = true\n")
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
    ap.add_argument("--timeout", type=int, default=10, help="minutes")
    args = ap.parse_args()
    if not os.path.exists(tg.DOSBOX):
        print("DOSBox-X is not at", tg.DOSBOX)
        return 2
    host_run = tg.new_run_folder("ipx-host")
    guest_run = tg.new_run_folder("ipx-guest")
    for r in (host_run, guest_run):
        err = tg.dos_files(r)
        if err:
            print(err)
            return 2
    envs = ["SET FJ_TEST=1", "SET FJ_IPX_DEBUG=1"]
    host_conf = write_conf(host_run, ["@ECHO OFF", "IPXNET STARTSERVER > IPXHOST.TXT", "IPXNET STATUS >> IPXHOST.TXT"] + envs +
                           ["FJONES -testhost 27960 1 %d %d -res 0 -detail 2" % (args.tics, args.level), "EXIT"])
    guest_conf = write_conf(guest_run, ["@ECHO OFF", "IPXNET CONNECT 127.0.0.1 > IPXGUEST.TXT", "IPXNET STATUS >> IPXGUEST.TXT"] + envs +
                            ["FJONES -testguest AUTO %d -res 0 -detail 2" % args.tics, "EXIT"])
    print("host run folder: ", host_run)
    print("guest run folder:", guest_run)
    hp = start(host_run, host_conf)
    time.sleep(10)  # (the tunnel's server must be up before the second connects)
    gp = start(guest_run, guest_conf)
    end = time.time() + args.timeout * 60
    logs = (os.path.join(host_run, "FJHOST.TXT"), os.path.join(guest_run, "FJGUEST.TXT"))
    done = False
    while time.time() < end and not done:
        time.sleep(5)
        done = all(os.path.exists(p) and ("PASS" in open(p, errors="replace").read() or "FAIL" in open(p, errors="replace").read())
                   for p in logs) or (hp.poll() is not None and gp.poll() is not None)
    for p in (hp, gp):  # (our own, started above)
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
    frames = bad = 0
    try:
        for line in open(logs[1], errors="replace"):
            p = line.split()
            if not p:
                continue
            if p[0] == "R":
                frames += 1
                k = (int(p[1]), int(p[2]))
                if k in sent and sent[k] != (int(p[3]), p[4]):
                    bad += 1
            elif "FAIL" in line:
                problems.append(line.strip())
    except OSError:
        problems.append("no guest log")
    print("guest: %d frames, %d differ from the host's" % (frames, bad))
    if frames == 0:
        problems.append("the guest took no frames")
    if bad:
        problems.append("%d frames differ" % bad)
    for p in problems:
        print("FAIL", p)
    print("test_net_dos: PASS" if not problems else "test_net_dos: FAIL")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
