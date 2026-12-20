#!/usr/bin/env python3
"""A serial-cable network game between two DOS programs, each in an 86Box machine of its own.

The machines "486 mp1" (host side of the pipe) and "486 mp2" (client side) are copies of the
"486 8mb RAM" machine, each with its own hard disk and floppy image, and COM2 on a named pipe
(\\\\.\\pipe\\fjserial): the null-modem cable.  The game plays over it with `-com 2`.

86Box has no way to type into a machine on its own, so this tool only prepares and reads:

  python tools/test_net_86box.py prepare   puts the program in a new folder of cdshare (D: in the
                                           machine) with HOST.BAT and GUEST.BAT, and prints what to type
  python tools/test_net_86box.py check NAME  reads the logs from the two floppy images and compares
                                           every frame the guest took with the host's, as test_net_dos.py

Nothing is deleted or overwritten (a new folder each time).
"""

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_game as tg  # noqa: E402

FLOPPY_HOST = os.path.join(tg.BOX86_DIR, "results.img")
FLOPPY_GUEST = os.path.join(tg.BOX86_DIR, "results2.img")


def prepare(tics, level):
    tg.DOS_DIR = os.path.join(tg.ROOT, "build", "dos-nettest", "Release")
    stamp = time.strftime("%H%M%S")
    name = "FJ" + stamp
    folder = os.path.join(tg.BOX86_DIR, "cdshare", name)
    os.makedirs(folder)
    err = tg.dos_files(folder)
    if err:
        print(err)
        return 2

    def bat(file, who, command, log, out):
        with open(os.path.join(folder, file), "w", newline="") as f:
            f.write("@ECHO OFF\r\nMD C:\\%s\r\nCOPY D:\\%s\\*.* C:\\%s > NUL\r\nC:\r\nCD \\%s\r\n"
                    "SET FJ_TEST=1\r\nSET FJ_IPX_DEBUG=1\r\n%s\r\nCOPY %s A:\\%s%s.TXT\r\nCOPY FJSER.LOG A:\\S%s.TXT\r\nECHO %s FINISHED\r\n"
                    % (name, name, name, name, command, log, out, stamp, stamp, who))

    bat("HOST.BAT", "HOST", "FJONES -testhost 24700 1 %d %d -res 0 -detail 2 -com 2" % (tics, level), "FJHOST.TXT", "H")
    bat("GUEST.BAT", "GUEST", "SET FJ_GUEST_UNTIL_END=1\r\nFJONES -testguest AUTO %d -res 0 -detail 2 -com 2" % (tics + 6000),
        "FJGUEST.TXT", "G")
    print("folder %s ready." % name)
    print("host machine (486 mp1), at the DOS prompt:   D:  then  CD %s  then  HOST" % name)
    print("guest machine (486 mp2), about 10 s later:   D:  then  CD %s  then  GUEST" % name)
    print("afterwards:  python tools/test_net_86box.py check %s" % stamp)
    return 0


def check(stamp):
    problems = []
    host = tg.fat12_read(FLOPPY_HOST, "H%s.TXT" % stamp)
    guest = tg.fat12_read(FLOPPY_GUEST, "G%s.TXT" % stamp)
    if host is None:
        problems.append("no host log on the floppy yet")
    if guest is None:
        problems.append("no guest log on the floppy yet")
    if problems:
        print("\n".join(problems))
        return 1
    sent = {}
    for line in host.splitlines():
        p = line.split()
        if p and p[0] == "S":
            sent[(int(p[1]), int(p[2]))] = (int(p[3]), p[4])
        elif p and p[0] in ("host:", "testhost:") and "FAIL" in line:
            problems.append(line.strip())
        elif "memory heap top" in line or "events" in line and "made" in line:
            print("host:", line.strip())
    for fl, n in ((FLOPPY_HOST, "host"), (FLOPPY_GUEST, "guest")):
        ser = tg.fat12_read(fl, "S%s.TXT" % stamp)
        if ser:
            print("%s cable: %s" % (n, ser.strip().replace("\n", " | ")))
    frames = bad = 0
    for line in guest.splitlines():
        p = line.split()
        if not p:
            continue
        if p[0] == "R":
            frames += 1
            k = (int(p[1]), int(p[2]))
            if k in sent and sent[k] != (int(p[3]), p[4]):
                bad += 1
        elif "FAIL" in line:
            problems.append("guest: " + line.strip())
        elif "memory heap top" in line:
            print("guest:", line.strip())
    print("guest: %d frames, %d differ from the host's" % (frames, bad))
    if frames == 0:
        problems.append("the guest took no frames")
    if bad:
        problems.append("%d frames differ" % bad)
    for p in problems:
        print("FAIL", p)
    print("test_net_86box: " + ("FAIL" if problems else "PASS"))
    return 1 if problems else 0


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "prepare":
        sys.exit(prepare(int(sys.argv[2]) if len(sys.argv) > 2 else 350, int(sys.argv[3]) if len(sys.argv) > 3 else 1))
    if len(sys.argv) >= 3 and sys.argv[1] == "check":
        sys.exit(check(sys.argv[2]))
    print(__doc__)
    sys.exit(2)
