#!/usr/bin/env python3
"""The game password and kicking, on the loopback with a test host (new run folder, nothing deleted).

    python tools/test_kick.py [--level 5]

The host (fjones -testhost) has the password SECRET (FJ_NET_PASSWORD) and, 150 tics after its guest
is in, puts every guest out and bans it (FJ_NET_KICK_AT, the same call the menu makes). Checks:

  * a guest with no password, and one with a wrong password, are turned away ("wrong password");
  * one with the right password is let in, and plays;
  * when the host kicks it, it is told ("kicked by the host");
  * it cannot join again, with the right password or without ("kicked by the host"), and neither can
    a new socket (the ban is by address, not port);
  * the host is still up afterwards, answers a challenge, and exits without a crash log.

Exit code 0 if it passed.
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_attack as ta  # noqa: E402

OOB_CHALLENGE, OOB_GETFILES, OOB_FILES = 2, 8, 9


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--level", type=int, default=5)
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--exe", default=os.path.join(ta.ROOT, "build", "windows", "Release"))
    ap.add_argument("--out", default=tempfile.gettempdir())
    args = ap.parse_args()

    port = args.port or 20000 + os.getpid() % 20000
    run = os.path.join(args.out, "fjkick-%d-%d" % (int(time.time()), os.getpid()))
    d = os.path.join(run, "host")
    os.makedirs(os.path.join(d, "save"))
    exe = None
    for f in ta.FILES:
        src = os.path.join(args.exe, f)
        if os.path.exists(src):
            shutil.copy(src, d)
            if f.startswith("fjones"):
                exe = f
    env = dict(os.environ, FJ_TEST="1", FJ_NET_LOCAL="1", SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               FJ_SAVE_DIR=os.path.join(d, "save"), FJ_NET_PASSWORD="SECRET", FJ_NET_KICK_AT="150")
    tics = 450
    host = subprocess.Popen([os.path.join(d, exe), "-testhost", str(port), "1", str(tics), str(args.level)],
                            cwd=d, env=env, stdout=open(os.path.join(d, "out.txt"), "w"), stderr=subprocess.STDOUT)
    print("run folder:", run)
    up = ta.Guest(port)  # (the host takes a while to start)
    for _ in range(300):
        up.oob(ta.OOB_GETCHALLENGE, up.version)
        dd = up.recv()
        if dd and dd[:4] == ta.OOB:
            break
    problems = []

    def check(what, ok):
        print(("ok    " if ok else "FAIL  ") + what)
        if not ok:
            problems.append(what)

    try:
        same = ta.version(port)
        for what, said in (("an older protocol", bytes([ta.PROTOCOL - 1])), ("another version", same[:1] + b"0.0.1\0"),
                           ("a version that only begins the same", same[:-5] + b"x\0" + same[-4:]), ("no version", same[:1])):
            other = ta.Guest(port, name=b"Other", password=b"SECRET", version_said=said)
            check(what + " is turned away", not other.connect(tries=60) and other.reason == b"other version of the game")
            # and at the second step, having said the right one at the first
            other = ta.Guest(port, name=b"Other", password=b"SECRET", version_said=said)
            other.oob(ta.OOB_CONNECT, said + b"\0" * 20)
            dd = None
            for _ in range(20):
                dd = dd or other.recv()
            check(what + " is turned away when it connects", dd is not None and dd[4] == ta.OOB_REJECT and
                  dd[5:].split(b"\0")[0] == b"other version of the game")
        modded = ta.Guest(port, name=b"Modded", password=b"SECRET", version_said=same[:-4] + b"\1\2\3\4")
        check("other mods are turned away", not modded.connect(tries=60) and modded.reason == b"other maps or rules (mods)")
        # getting the host's maps: only with a challenge of our own and the password
        def get_files(said_challenge=None, password=b"SECRET"):
            g = ta.Guest(port, name=b"Fetch", password=password)
            g.oob(ta.OOB_GETCHALLENGE, g.version)
            number = None
            for _ in range(40):
                got = g.recv()
                if got is not None and got[4] == OOB_CHALLENGE:
                    number = got[5:9]
                    break
            if number is None:
                return None
            g.oob(OOB_GETFILES, g.version + (said_challenge or number) + password + b"\0" + b"\0" * 4)
            for _ in range(40):
                got = g.recv()
                if got is not None and got[4] in (ta.OOB_REJECT, OOB_FILES):
                    return got[4:]
            return None

        got = get_files()
        check("the maps are given to one with the password", got is not None and got[0] == OOB_FILES and got[1:11] == b"\0" * 10)
        got = get_files(said_challenge=b"\1\2\3\4")
        check("not without the challenge", got is not None and got[0] == ta.OOB_REJECT and got[1:].startswith(b"bad challenge"))
        got = get_files(password=b"guess")
        check("not with a wrong password", got is not None and got[0] == ta.OOB_REJECT and got[1:].startswith(b"wrong password"))
        time.sleep(2.5)  # (a wrong guess is not listened to for a while)
        none = ta.Guest(port, name=b"NoPass")
        r = none.connect(tries=60); check("no password is turned away", not r and none.reason == b"wrong password")
        wrong = ta.Guest(port, name=b"Wrong", password=b"SECRE")
        check("a wrong password is turned away", not wrong.connect(tries=60) and wrong.reason == b"wrong password")
        good = ta.Guest(port, name=b"Friend", password=b"secret")
        check("the right password gets in (capitals or not)", good.connect(tries=20))
        # plays until the host kicks it (150 tics after it was ready: about 4.3 s)
        end = time.time() + 20
        while time.time() < end and not good.kicked:
            good.send()
            good.pump()
            time.sleep(0.03)
        check("the kicked guest is told why", good.kicked and good.reason == b"kicked by the host")
        again = ta.Guest(port, name=b"Friend", password=b"SECRET")
        check("it cannot join again with the password", not again.connect(tries=8) and again.reason == b"kicked by the host")
        fresh = ta.Guest(port, name=b"Other", password=b"SECRET")
        check("nor from a new port", not fresh.connect(tries=8) and fresh.reason == b"kicked by the host")
    except Exception as e:
        problems.append("the test failed: %r" % (e,))
        print("FAIL ", problems[-1])
    probe = ta.Guest(port)
    probe.oob(ta.OOB_GETCHALLENGE, probe.version)
    answered = False
    for _ in range(20):
        dd = probe.recv()
        if dd and dd[:4] == ta.OOB and dd[4] == ta.OOB_CHALLENGE:
            answered = True
            break
        probe.oob(ta.OOB_GETCHALLENGE, probe.version)
    check("the host still answers", answered)
    try:
        code = host.wait(120)
    except subprocess.TimeoutExpired:
        host.kill()  # (our own)
        code = "timeout"
    crash = os.path.exists(os.path.join(d, "save", "fjones-crash.log"))
    check("the host ended on its own (code %s), no crash log" % (code,), code in (0, 1) and not crash)
    print("test_kick: PASS" if not problems else "test_kick: FAIL")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
