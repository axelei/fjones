#!/usr/bin/env python3
"""A handheld, in its emulator, joins a game hosted by a test host on this machine.

    python tools/test_net_hh.py psp|vita|3ds [--tics N] [--level N] [--timeout MINUTES]

The console's test build (see FJ_TEST_DIR in CMakeLists.txt) joins the host named in
NETTEST.TXT instead of playing the level test (src/main.c), and stays until the host ends
the game.  The host is the Windows build's `-testhost` on the loopback (nothing leaves this
machine), run silent in a new folder under build/test-runs; the emulator's window shows
while it runs, as in tools/test_hardware.py (which finds the emulators in D:\\emus and
builds the console programs in WSL).  Afterwards both logs are read: the guest got a slot
and played, the host played its tics with the guest in.

Whether the emulator passes its programs' sockets to this machine's network is the
emulator's business: a failure here may be that, not the game.  Nothing is deleted.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

import test_game as tg
import test_hardware as th

PORT = 24700


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("target", choices=("psp", "vita", "3ds"))
    ap.add_argument("--tics", type=int, default=1500, help="tics the host plays once the guest is in")
    ap.add_argument("--level", type=int, default=1)
    ap.add_argument("--password", default="", help="the host asks for this game password, and the console sends it")
    ap.add_argument("--timeout", type=int, default=10, help="minutes to wait for the emulator")
    ap.add_argument("--lan", action="store_true", help="the host listens on every address and the console joins it at this machine's own address, not 127.0.0.1 (the host runs in place from the build folder, where the firewall allows it)")
    args = ap.parse_args()
    args.positions = 1

    hostdir = tg.new_run_folder("nethh-host")
    os.makedirs(os.path.join(hostdir, "save"))
    address = "127.0.0.1"
    if args.lan:
        import socket
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.connect(("192.0.2.1", 9))  # (a UDP connect sends nothing: it only picks the address used)
        address = probe.getsockname()[0]
        probe.close()
        hostdir_exe = tg.WIN_DIR
    else:
        hostdir_exe = hostdir
    for name in () if args.lan else ("fjones.exe", "DATA.PAK", "TIMGM6MB.SF2", "gamecontrollerdb.txt", "SDL3.dll"):
        if os.path.exists(os.path.join(tg.WIN_DIR, name)):
            shutil.copy(os.path.join(tg.WIN_DIR, name), hostdir)
    env = dict(os.environ, FJ_TEST="1", FJ_SAVE_DIR=os.path.join(hostdir, "save"),
               SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
    if args.lan:
        env["FJ_NET_ANY"] = "1"
    if args.password:
        env["FJ_NET_PASSWORD"] = args.password
    host = {}

    def start_host():
        host["p"] = subprocess.Popen([os.path.join(hostdir_exe, "fjones.exe"), "-testhost", str(PORT), "1",
                                      str(args.tics), str(args.level)], cwd=hostdir_exe, env=env,
                                     stdout=open(os.path.join(hostdir, "out.txt"), "w"), stderr=subprocess.STDOUT)
        print("  host started (process %d) in %s" % (host["p"].pid, hostdir), flush=True)

    run = tg.new_run_folder("nethh-%s" % args.target)
    th.prepare(run, "sw")
    print("== %s joins a host on this machine" % args.target, flush=True)
    problems = th.console(args.target, args, "net", run, extra={"NETTEST.TXT": "%s %d %s\n" % (address, args.tics, args.password or "-")},
                          logname="FJGUEST.TXT", done=r"^guest: (slot|FAIL)", before=start_host)
    p = host.get("p")
    if p:
        try:
            p.wait(timeout=180)
        except subprocess.TimeoutExpired:
            problems.append("the host did not finish")
            p.terminate()  # only the one started here
            p.wait()
        if p.returncode:
            problems.append("the host exited with %s" % p.returncode)
    else:
        problems.append("the emulator was never started")

    def read(*parts):
        path = os.path.join(*parts)
        return open(path, errors="replace").read() if os.path.exists(path) else ""

    guest = read(run, "save", "FJGUEST.TXT")
    hostlog = read(hostdir, "save", "FJHOST.TXT")
    if "guest: slot" not in guest:
        problems.append("the %s never got into the game%s" % (args.target, " (" + guest.strip().splitlines()[-1] + ")" if guest.strip() else " (no log: no network in the emulator?)"))
    elif "FAIL" in guest:
        problems.append("guest: " + [l for l in guest.splitlines() if "FAIL" in l][-1])
    if "host:" in hostlog and "FAIL" in hostlog:
        problems.append("host: " + [l for l in hostlog.splitlines() if "FAIL" in l][-1])
    for line in guest.splitlines() + hostlog.splitlines():
        if line.startswith(("guest: slot", "host: guest", "host: ", "guest: ")) and "of the bytes" not in line:
            print("  " + line)
    print("test_net_hh: " + ("FAIL\n  " + "\n  ".join(problems) if problems else "PASS"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
