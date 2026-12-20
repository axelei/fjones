#!/usr/bin/env python3
"""A guest does not wait for ever (new run folder, nothing deleted; only programs started here are stopped).

    python tools/test_timeout.py [--level 5]

  1. a guest asked to join where nobody listens ends with "No answer from the host";
  2. a guest whose host goes away (killed: it says nothing) ends with "Lost contact with the host";
  3. a guest that leaves a game and starts a single one has no trace of the network game (FJ_TEST_LEAVE).

The client's timeouts are shortened with FJ_NET_TIMEOUT (milliseconds). Exit code 0 if all passed.
"""
import argparse, os, shutil, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_net as tn  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--level", type=int, default=5)
    ap.add_argument("--exe", default=os.path.join(tn.ROOT, "build", "windows", "Release"))
    ap.add_argument("--out", default=tempfile.gettempdir())
    args = ap.parse_args()
    run = os.path.join(args.out, "fjtimeout-%d-%d" % (int(time.time()), os.getpid()))
    exe = None
    for n in ("host", "g1", "g2", "g3"):
        d = os.path.join(run, n)
        os.makedirs(os.path.join(d, "save"))
        for f in tn.FILES:
            s = os.path.join(args.exe, f)
            if os.path.exists(s):
                shutil.copy(s, d)
                if f.startswith("fjones"):
                    exe = f
    print("run folder:", run)
    base = dict(os.environ, FJ_TEST="1", FJ_NET_LOCAL="1", SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                FJ_NET_TIMEOUT="2000")
    port = 20000 + os.getpid() % 20000
    problems = []

    def start(n, argv, **extra):
        d = os.path.join(run, n)
        e = dict(base, FJ_SAVE_DIR=os.path.join(d, "save"), **extra)
        return subprocess.Popen([os.path.join(d, exe)] + argv, cwd=d, env=e,
                                stdout=open(os.path.join(d, "out.txt"), "w"), stderr=subprocess.STDOUT)

    def log(n):
        p = os.path.join(run, n, "save", "FJGUEST.TXT")
        return open(p, errors="replace").read() if os.path.exists(p) else ""

    def finish(p, secs):
        try:
            return p.wait(secs)
        except subprocess.TimeoutExpired:
            p.kill()  # (ours)
            return "timeout"

    # 1: nobody there
    c = finish(start("g1", ["-testguest", "127.0.0.1:%d" % (port + 1), "300"]), 40)
    if c in (0, "timeout") or "No answer" not in log("g1"):
        problems.append("dead port: exit %s, log:\n%s" % (c, log("g1")[-300:]))
    # 2: host goes away
    h = start("host", ["-testhost", str(port + 2), "1", "3000", str(args.level)])
    time.sleep(3)
    g = start("g2", ["-testguest", "127.0.0.1:%d" % (port + 2), "3000"])
    time.sleep(8)
    h.kill()  # (ours: it goes without a word)
    finish(h, 20)
    c = finish(g, 60)
    if c in (0, "timeout") or "Lost contact" not in log("g2"):
        problems.append("host gone: exit %s, log:\n%s" % (c, log("g2")[-300:]))
    # 3: leaving
    h = start("host", ["-testhost", str(port + 3), "1", "400", str(args.level)])
    time.sleep(3)
    g = start("g3", ["-testguest", "127.0.0.1:%d" % (port + 3), "200"], FJ_TEST_LEAVE="1")
    c = finish(g, 90)
    finish(h, 60)
    if c != 0 or "leave: PASS" not in log("g3"):
        problems.append("leave: exit %s, log:\n%s" % (c, log("g3")[-400:]))
    for p in problems:
        print("FAIL", p)
    print("test_timeout:", "FAIL" if problems else "PASS")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
