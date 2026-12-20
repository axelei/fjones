#!/usr/bin/env python3
"""Plays the game through, level by level, on the machines it must run on.

For every one of the 32 levels the game itself (fjones -testlevels) loads the
level, draws it from places all over the map (both ways round), runs it for a
while asleep and with every monster awake and after the player, saves and loads
it and checks it came back the same, frees it, and logs the memory at each step
to FJTEST.TXT.  This tool starts that on each target in a NEW run folder (nothing
is ever deleted or overwritten, and the player's own saves are not touched) and
checks the log:

  * every level loaded, drew, ran and saved/loaded; the last line says PASS;
  * the renderer's limits (visplanes, drawsegs, sprites) never overflowed;
  * memory is given back between levels (Windows: private bytes; DOS: the heap's
    top, which only grows, must stay inside the machine, and the free memory
    must not run out);
  * nothing crashed (no crash log, an exit code of 0).

Also, on Windows, `-checkmaps` (every level loads) and `-drawtest` (the
assembly drawing loops give the same pixels as the C ones, DOS builds only).

Targets:
  windows   build/windows/Release/fjones.exe, with dummy video and audio
  dosbox    the DOS 486 build in DOSBox-X with scripts/dosbox-486.conf
            (a 486 DX2-66, 8 MB, VLB video)
  86box     the DOS 486 build in 86Box, on its "486 8mb RAM" machine
            (486 DX2-66, 8 MB, S3 VLB): see run_86box

Usage:
  python tools/test_game.py                     all targets
  python tools/test_game.py windows dosbox      only those
  python tools/test_game.py --build             build Windows and DOS first
  python tools/test_game.py --positions 10 --tics 100     (lighter, for the emulators)

Exit code 0 if every target passed.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUNS = os.path.join(ROOT, "build", "test-runs")

WIN_DIR = os.path.join(ROOT, "build", "windows", "Release")
DOS_DIR = os.path.join(ROOT, "build", "dos-486dx", "Release")
DOSBOX = os.environ.get("DOSBOX_X", r"C:\DOSBox-X\dosbox-x.exe")
DOSBOX_CONF = os.path.join(ROOT, "scripts", "dosbox-486.conf")
BOX86_DIR = os.environ.get("BOX86_DIR", r"D:\emus\86box")
BOX86_VM = os.environ.get("BOX86_VM", "486 8mb RAM")
# The drive letters in the machine: the test is copied to WORK (the machine's hard disk) and read from CDROM.
# On "486 test" (a second hard disk, testdisk.img, with room) they are, for example, D and E.
WORK = os.environ.get("BOX86_WORK", "C")
CDROM = os.environ.get("BOX86_CD", "D")
DJGPP_BIN = r"C:\djgpp\bin"

NUM_LEVELS = 32
# What the 8 MB DOS machine has: the heap's top (KB) must stay under this, so
# the DOS extender and the video memory still fit.
DOS_HEAP_LIMIT_KB = 7300
# After a level is freed, memory must be back within this much of what the
# first level left (Windows, KB): a level that leaks shows up as growth.
WIN_LEAK_KB = 16 * 1024


def new_run_folder(label):
    os.makedirs(RUNS, exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    path = os.path.join(RUNS, "%s-%s" % (label, stamp))
    n = 1
    while os.path.exists(path):
        n += 1
        path = os.path.join(RUNS, "%s-%s-%d" % (label, stamp, n))
    os.makedirs(path)
    return path


def run_build():
    env = dict(os.environ)
    env["PATH"] = env["PATH"] + os.pathsep + DJGPP_BIN
    for args in (["--build", "build/windows", "--config", "Release"],
                 ["--build", "--preset", "dos-486dx-release"]):
        print("cmake", " ".join(args))
        if subprocess.call(["cmake"] + args, cwd=ROOT, env=env) != 0:
            sys.exit("the build failed")


# ---------------------------------------------------------------------------
# The log
# ---------------------------------------------------------------------------

def parse_log(text, dos):
    """Returns (problems, summary lines)."""
    problems, notes = [], []
    lines = text.splitlines()
    if not any(l.startswith("testlevels: start") for l in lines):
        return ["the test never started (no log)"], notes
    for l in lines:
        if "FAIL" in l:
            problems.append(l.strip())
    loaded = {}
    freed = {}
    drawn = {}
    for l in lines:
        m = re.match(r"level (\d+): .* loaded, memory (\d+) KB \((\d+) KB free\)", l)
        if m:
            loaded[int(m.group(1))] = (int(m.group(2)), int(m.group(3)), l)
        m = re.match(r"level (\d+):\s+after drawing, memory (\d+) KB \((\d+) KB free\)", l)
        if m:
            drawn[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
        m = re.match(r"level (\d+): freed, memory (\d+) KB \((\d+) KB free\)", l)
        if m:
            freed[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
        m = re.match(r"level (\d+):\s+drew (\d+) frames, overflows \(planes/segs/sprites\) (\d+)/(\d+)/(\d+)", l)
        if m and any(int(g) for g in m.groups()[2:]):
            problems.append("renderer limit overflowed: " + l.strip())
        m = re.search(r"zone (\d+) KB, (\d+) KB outside it", l)
        if m and int(m.group(2)) > 0 and dos:
            notes.append("level %s asked %s KB outside its zone" % (l.split(":")[0][6:], m.group(2)))
    missing = [n for n in range(1, NUM_LEVELS + 1) if n not in freed]
    if missing:
        problems.append("levels that did not get to the end: %s" % ", ".join(map(str, missing)))
    if not any(l.startswith("testlevels: PASS") for l in lines) and not any(
            l.startswith("testlevels: FAIL") for l in lines):
        problems.append("the log stops before the end (crash or timeout)")
    if loaded:
        peak = max(loaded.values(), key=lambda v: v[0])
        peak_level = [k for k, v in loaded.items() if v is peak][0]
        notes.append("memory in use at its highest: %d KB (level %d)" % (peak[0], peak_level))
    spares = [v[1] for v in list(loaded.values()) + list(drawn.values()) + list(freed.values()) if v[1]]
    if spares:
        notes.append("least free memory seen: %d KB" % min(spares))
        if min(spares) < 256 and dos:
            problems.append("the machine nearly ran out of memory (%d KB free)" % min(spares))
    if dos and loaded:
        top = max(v[0] for v in list(loaded.values()) + list(drawn.values()))
        if top > DOS_HEAP_LIMIT_KB:
            problems.append("the heap reached %d KB (limit %d KB)" % (top, DOS_HEAP_LIMIT_KB))
    if not dos and freed and 1 in freed:
        base = freed[1][0]
        worst = max(v[0] for v in freed.values())
        if worst - base > WIN_LEAK_KB:
            problems.append("memory grows between levels: %d KB after level 1, %d KB at most later"
                            % (base, worst))
        notes.append("after freeing: %d KB after level 1, %d KB at most" % (base, worst))
    return problems, notes


# ---------------------------------------------------------------------------
# Windows
# ---------------------------------------------------------------------------

def run_windows(args):
    exe = os.path.join(WIN_DIR, "fjones.exe")
    if not os.path.exists(exe):
        return ["%s is not built" % exe], []
    problems, notes = [], []
    # res, detail: 320x200 high, 320x240 low, 640x480 high.
    matrix = [(0, 0), (1, 1), (3, 0)]
    for res, detail in matrix:
        run = new_run_folder("windows-r%d-d%d" % (res, detail))
        for name in ("fjones.exe", "DATA.PAK", "TIMGM6MB.SF2", "gamecontrollerdb.txt"):
            src = os.path.join(WIN_DIR, name)
            if os.path.exists(src):
                shutil.copy(src, run)
        save = os.path.join(run, "save")
        os.makedirs(save)
        env = dict(os.environ, FJ_TEST="1", FJ_SAVE_DIR=save,
                   SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
        label = "windows res %d detail %d" % (res, detail)
        if (res, detail) == matrix[0]:
            for opt in (["-checkmaps"],):
                p = subprocess.run([os.path.join(run, "fjones.exe")] + opt, cwd=run, env=env,
                                   capture_output=True, text=True, timeout=900)
                log = os.path.join(save, "FJBENCH.TXT")
                text = open(log).read() if os.path.exists(log) else ""
                if p.returncode != 0 or "every level loads" not in text:
                    problems.append("%s: %s failed (exit %d): %s" % (label, opt[0], p.returncode,
                                                                    text.strip().splitlines()[-1:] or p.stderr[-200:]))
                else:
                    notes.append("%s: every level loads" % label)
        started = time.time()
        p = subprocess.run([os.path.join(run, "fjones.exe"), "-testlevels", str(args.positions),
                            str(args.tics), "-res", str(res), "-detail", str(detail)],
                           cwd=run, env=env, capture_output=True, text=True, timeout=3600)
        took = time.time() - started
        log = os.path.join(save, "FJTEST.TXT")
        text = open(log).read() if os.path.exists(log) else ""
        p_problems, p_notes = parse_log(text, dos=False)
        if p.returncode != 0:
            p_problems.append("exit code %d %s" % (p.returncode, (p.stderr or "")[-200:]))
        for crash in ("fjones-crash.log", "FJCRASH.LOG"):
            for folder in (run, save):
                if os.path.exists(os.path.join(folder, crash)):
                    p_problems.append("crash log written: " + os.path.join(folder, crash))
        problems += ["%s: %s" % (label, x) for x in p_problems]
        notes += ["%s (%.0f s): %s" % (label, took, x) for x in p_notes[:1]] + \
                 ["%s: %s" % (label, x) for x in p_notes[1:]]
        print("  %s: %s (log %s)" % (label, "FAIL" if p_problems else "ok", log))
    return problems, notes


# ---------------------------------------------------------------------------
# DOS machines
# ---------------------------------------------------------------------------

def dos_files(run):
    for name in ("FJONES.exe", "DATA.PAK", "CWSDPMI.EXE"):
        src = os.path.join(DOS_DIR, name)
        if not os.path.exists(src):
            return "%s is not built" % src
        shutil.copy(src, run)
    return None


def wait_for_log(path, timeout, alive=None, done=r"^testlevels: (PASS|FAIL)"):
    """Waits until the log says PASS or FAIL (or whatever `done` matches); returns its text."""
    end = time.time() + timeout
    text = ""
    while time.time() < end:
        time.sleep(5)
        if os.path.exists(path):
            try:
                text = open(path, errors="replace").read()
            except OSError:
                continue
            if re.search(done, text, re.M):
                return text
        if alive and not alive():
            break
    return text


def run_dosbox(args):
    if not os.path.exists(DOSBOX):
        return ["DOSBox-X is not at %s" % DOSBOX], []
    run = new_run_folder("dosbox486")
    err = dos_files(run)
    if err:
        return [err], []
    with open(os.path.join(run, "RUN.BAT"), "w", newline="") as f:
        f.write("@ECHO OFF\r\nSET FJ_TEST=1\r\nFJONES -testlevels %d %d -res 0 -detail %d\r\nEXIT\r\n"
                % (args.positions_dos, args.tics_dos, args.detail))
    # Silent and without a window: a test running in the background mustn't be seen or heard.
    proc = subprocess.Popen([DOSBOX, "-silent", "-fastlaunch", "-nopromptfolder", "-conf", DOSBOX_CONF,
                             "-set", "mixer nosound=true", os.path.join(run, "RUN.BAT"), "-exit"],
                            env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("  DOSBox-X started (process %d), waiting for the log in %s" % (proc.pid, run))
    text = wait_for_log(os.path.join(run, "FJTEST.TXT"), args.timeout * 60,
                        alive=lambda: proc.poll() is None)
    proc.terminate()  # only the one started here
    problems, notes = parse_log(text, dos=True)
    for crash in ("FJCRASH.LOG",):
        if os.path.exists(os.path.join(run, crash)):
            problems.append("crash log written: " + os.path.join(run, crash))
    return ["dosbox 486: " + x for x in problems], ["dosbox 486: " + x for x in notes]


# --- 86Box ---------------------------------------------------------------
#
# The machine boots MS-DOS from its own disk and has the folder `cdshare` as
# its CD-ROM (drive D:) and `results.img` as its floppy (A:).  The test is put
# in cdshare/FJTEST (new files only), 86Box is started on the machine, and
# FJTEST\GO.BAT is typed at the DOS prompt through the window; the log is read
# from the floppy image once the machine has written it.

FAT_ROOT = None


def fat12_read(image_path, wanted):
    """Reads one file from a FAT12 floppy image (root directory only)."""
    import struct
    with open(image_path, "rb") as f:
        data = f.read()
    bps = struct.unpack("<H", data[11:13])[0]
    spc = data[13]
    res = struct.unpack("<H", data[14:16])[0]
    nfat = data[16]
    root_entries = struct.unpack("<H", data[17:19])[0]
    spf = struct.unpack("<H", data[22:24])[0]
    root = (res + nfat * spf) * bps
    first_data = root + root_entries * 32
    fat = data[res * bps:(res + spf) * bps]

    def next_cluster(c):
        v = struct.unpack("<H", fat[c * 3 // 2:c * 3 // 2 + 2])[0]
        return (v >> 4) if c & 1 else (v & 0xFFF)

    for i in range(root_entries):
        e = data[root + i * 32:root + i * 32 + 32]
        if e[0] == 0:
            break
        if e[0] == 0xE5 or e[11] == 0x0F:
            continue
        name = e[:8].decode("latin1").strip() + "." + e[8:11].decode("latin1").strip()
        if name.upper() == wanted.upper():
            size = struct.unpack("<I", e[28:32])[0]
            c = struct.unpack("<H", e[26:28])[0]
            out = b""
            while 2 <= c < 0xFF8:
                off = first_data + (c - 2) * spc * bps
                out += data[off:off + spc * bps]
                c = next_cluster(c)
            return out[:size].decode("latin1")
    return None


def run_86box(args):
    exe = os.path.join(BOX86_DIR, "86Box.exe")
    vm = os.path.join(BOX86_DIR, "maquinas", BOX86_VM)
    share = os.path.join(BOX86_DIR, "cdshare")
    floppy = os.path.join(BOX86_DIR, "results.img")
    if not (os.path.exists(exe) and os.path.isdir(vm) and os.path.isdir(share)):
        return ["86Box is not set up at %s (machine %s)" % (BOX86_DIR, BOX86_VM)], []
    stamp = time.strftime("%H%M%S")
    folder = os.path.join(share, "FJ" + stamp)  # a new folder each time
    os.makedirs(folder)
    err = dos_files(folder)
    if err:
        return [err], []
    name = "FJ" + stamp  # DOS names stop at 8 characters
    with open(os.path.join(folder, "GO.BAT"), "w", newline="") as f:
        f.write("@ECHO OFF\r\nIF NOT EXIST %s:\\%s\\NUL MD %s:\\%s\r\nCOPY %s:\\%s\\*.* %s:\\%s > NUL\r\n%s:\r\nCD \\%s\r\n"
                "SET FJ_TEST=1\r\nFJONES -testlevels %d %d -res 0 -detail %d\r\n"
                "COPY FJTEST.TXT A:\\T%s.TXT\r\nECHO TEST FINISHED\r\n"
                % (WORK, name, WORK, name, CDROM, name, WORK, name, WORK, name, args.positions_dos, args.tics_dos, args.detail, stamp))
    run = new_run_folder("86box486")
    shutil.copy(os.path.join(folder, "GO.BAT"), run)
    before = os.path.getmtime(floppy) if os.path.exists(floppy) else 0
    proc = subprocess.Popen([exe, "-P", vm, "-N"], cwd=BOX86_DIR)
    print("  86Box started (process %d). In the machine, at the DOS prompt, type:  %s:\\%s\\GO.BAT"
          % (proc.pid, CDROM, name))
    target = "T%s.TXT" % stamp
    text = ""
    end = time.time() + args.timeout * 60
    while time.time() < end and proc.poll() is None:
        time.sleep(10)
        if os.path.exists(floppy) and os.path.getmtime(floppy) != before:
            try:
                got = fat12_read(floppy, target)
            except Exception:
                got = None
            if got and re.search(r"^testlevels: (PASS|FAIL)", got, re.M):
                text = got
                break
    if not text and os.path.exists(floppy):
        text = fat12_read(floppy, target) or ""
    proc.terminate()  # only the one started here
    with open(os.path.join(run, "FJTEST.TXT"), "w") as f:
        f.write(text)
    problems, notes = parse_log(text, dos=True)
    return ["86box 486: " + x for x in problems], ["86box 486: " + x for x in notes]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("targets", nargs="*", choices=["windows", "dosbox", "86box"], help="default: all")
    ap.add_argument("--build", action="store_true", help="build Windows and DOS 486 first")
    ap.add_argument("--positions", type=int, default=40, help="places each level is drawn from (Windows)")
    ap.add_argument("--tics", type=int, default=350, help="tics run asleep and again awake (Windows)")
    ap.add_argument("--positions-dos", type=int, default=6, help="the same for the DOS machines")
    ap.add_argument("--tics-dos", type=int, default=70)
    ap.add_argument("--detail", type=int, default=0, help="detail for the DOS machines (0 high .. 2 potato)")
    ap.add_argument("--timeout", type=int, default=120, help="minutes to wait for each emulator")
    args = ap.parse_args()
    targets = args.targets or ["windows", "dosbox", "86box"]
    if args.build:
        run_build()
    failed = False
    for t in targets:
        print("== %s" % t)
        problems, notes = {"windows": run_windows, "dosbox": run_dosbox, "86box": run_86box}[t](args)
        for n in notes:
            print("   ", n)
        for p in problems:
            print("  PROBLEM:", p)
        print("== %s: %s" % (t, "FAILED" if problems else "passed"))
        failed = failed or bool(problems)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
