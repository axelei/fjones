#!/usr/bin/env python3
"""The PlayStation 2 build in PCSX2: every level, or the benchmark.

    python tools/test_ps2.py            # the level test, pictures against Windows
    python tools/test_ps2.py --hw       # ... with the hardware renderer
    python tools/test_ps2.py --bench    # the benchmark (-bench); with --hw too

It builds a test program in WSL (ps2dev and SDL3, see docs/BUILDING.md), boots
its disc image in PCSX2, and the program writes its log and pictures to the run's
folder through the emulator's host file system. The level test also draws the
same views with the Windows build (build/windows, already built) and compares:
both are the software renderer, so they should be the same pixel for pixel. With
--hw the PS2's pictures are its graphics chip's, read back from its memory, and
are compared as tools/test_hardware.py does: blurred, with the worst ones on a
sheet (worst.png) for a person to look at.

PCSX2's settings are changed for the run (console in its log, host file system
on, sound off, memory cards: copies of the first two) and put back after it.
Runs go in new folders under build/test-runs; nothing is deleted.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys

import test_game as tg
import test_hardware as hw

ROOT = tg.ROOT
PCSX2 = os.path.join(hw.EMUS, "PCSX2")
# Where SDL3 for the PS2 was installed, in WSL.
SDL3_PREFIX = os.environ.get("FJ_PS2_SDL3", "$HOME/fj-build/ps2/prefix")


def build(run, work):
    script = r"""set -e
export PS2DEV="$HOME/fj-toolchains/ps2dev"; export PS2SDK="$PS2DEV/ps2sdk" GSKIT="$PS2DEV/gsKit"
export PATH="$HOME/fj-toolchains/cmake/bin:$PS2DEV/bin:$PS2DEV/ee/bin:$PS2DEV/iop/bin:$PS2DEV/dvp/bin:$PS2SDK/bin:$PATH"
export FJ_PAK_CACHE="%(src)s/build/pakcache"
b="$HOME/fj-build/hwtest-ps2"
cmake -S "%(src)s" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$PS2DEV/share/ps2dev.cmake" \
    -DSDL3_DIR="%(sdl)s/lib/cmake/SDL3" -DFJ_TEST_DIR="host:%(work)s/"
cmake --build "$b"
cp "$b/fjones.iso" "%(run)s/"
""" % {"src": hw.wsl_path(ROOT), "run": hw.wsl_path(run), "sdl": SDL3_PREFIX,
       "work": os.path.abspath(work).replace("\\", "/")}
    name = os.path.join(run, "build.sh")
    with open(name, "w", newline="\n") as f:
        f.write(script)
    with open(os.path.join(run, "build.log"), "wb") as log:
        p = subprocess.run(["wsl", "--", "bash", hw.wsl_path(name)], stdout=log, stderr=log, timeout=3600)
    return None if p.returncode else os.path.join(run, "fjones.iso")


def test_settings(text, run):
    """PCSX2.ini for a run."""
    wanted = {
        ("Logging", "EnableEEConsole"): "true",
        ("Logging", "EnableIOPConsole"): "true",
        ("EmuCore", "HostFs"): "true",
        ("SPU2/Output", "OutputMuted"): "true",
        ("Folders", "MemoryCards"): os.path.join(run, "cards"),
    }
    lines, section = [], ""
    for line in text.splitlines():
        if line.startswith("["):
            section = line.strip("[]")
        name = line.split(" = ")[0]
        if (section, name) in wanted:
            line = "%s = %s" % (name, wanted[section, name])
        elif name in ("EnableEEConsole", "EnableIOPConsole"):
            line = name + " = true"  # (whichever section this version keeps them in)
        lines.append(line)
    return "\n".join(lines) + "\n"


def running():
    out = subprocess.run(["tasklist", "/fo", "csv", "/nh"], capture_output=True, text=True, errors="replace").stdout
    return "pcsx2" in out.lower()


def play(run, iso, log, done, minutes):
    """Boots the disc until the log in the work folder says it is done."""
    ini = os.path.join(PCSX2, "inis", "PCSX2.ini")
    before = os.path.join(run, "PCSX2.ini.before")
    os.makedirs(os.path.join(run, "cards"))
    for name in ("Mcd001.ps2", "Mcd002.ps2"):
        if os.path.exists(os.path.join(PCSX2, "memcards", name)):
            shutil.copy(os.path.join(PCSX2, "memcards", name), os.path.join(run, "cards"))
    shutil.copy(ini, before)
    try:
        with open(before, encoding="utf-8-sig") as f:
            text = test_settings(f.read(), run)
        with open(ini, "w", encoding="utf-8") as f:
            f.write(text)
        proc = subprocess.Popen([os.path.join(PCSX2, "pcsx2-qt.exe"), "-batch", "-nogui", "-fastboot",
                                 "-logfile", os.path.join(run, "emulator.txt"), "--", iso], cwd=PCSX2)
        print("  PCSX2 started (process %d)" % proc.pid, flush=True)
        try:
            tg.wait_for_log(log, minutes * 60, alive=lambda: proc.poll() is None, done=done)
        finally:
            proc.kill()  # only the one started here
            proc.wait()
    finally:
        shutil.copy(before, ini)


def reference(run):
    """The same views from the Windows build: {name: path}."""
    save, shots = os.path.join(run, "reference", "save"), os.path.join(run, "reference", "shots")
    os.makedirs(save)
    os.makedirs(shots)
    env = dict(os.environ, FJ_TEST="1", FJ_SAVE_DIR=save + os.sep, FJ_SHOTS=shots,
               SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
    subprocess.run([os.path.join(ROOT, "build", "windows", "Release", "fjones.exe"),
                    "-testlevels", "8", "1", "-res", "0", "-detail", "0", "-lang", "en"], env=env, check=True, timeout=1800)
    return {os.path.basename(p): p for p in glob.glob(os.path.join(shots, "*.ppm"))}


def compare_hardware(run, work):
    reference(run)
    problems, notes = hw.compare("ps2", os.path.join(run, "reference", "shots"), os.path.join(work, "shots"), run, 24)
    for line in notes:
        print("  " + line)
    vram = os.path.join(work, "VRAM.TXT")
    if os.path.exists(vram):
        frames = [tuple(map(int, line.split())) for line in open(vram) if len(line.split()) == 3]
        print("  textures in one view: %d KB at most (%d KB on average) of %d KB for them; %d views"
              % (max(f[0] for f in frames) // 1024, sum(f[0] for f in frames) // len(frames) // 1024,
                 frames[0][2] // 1024, len(frames)))
    return problems


def compare(run, work):
    from PIL import ImageChops

    # (the automap, NNmap.ppm, names the keys or the pad's buttons: it is left out)
    views = lambda found: {n: p for n, p in found.items() if not n.endswith("map.ppm")}
    ref = views(reference(run))
    ps2 = views({os.path.basename(p): p for p in glob.glob(os.path.join(work, "shots", "*.ppm"))})
    if set(ref) != set(ps2):
        return ["%d pictures from the PS2 but %d from Windows" % (len(ps2), len(ref))]
    shares = []
    for name in sorted(ref):
        a, b = hw.load(ref[name]), hw.load(ps2[name])
        if a.size != b.size:
            return ["%s: %dx%d on Windows, %dx%d on the PS2" % ((name,) + a.size + b.size)]
        if ImageChops.difference(a, b).getbbox():
            shares.append((hw.share_different(a, b), name))
    shares.sort(reverse=True)
    print("  %d pictures, %d the same as on Windows" % (len(ref), len(ref) - len(shares)))
    for share, name in shares[:10]:
        print("    %s differs: %.1f%% of it far off" % (name, share * 100))
    return ["%s: %.0f%% of it is not as on Windows" % (n, s * 100) for s, n in shares if s > hw.SUSPECT]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bench", action="store_true", help="the benchmark instead of the levels")
    ap.add_argument("--hw", action="store_true", help="the hardware renderer")
    ap.add_argument("--timeout", type=int, default=40, help="minutes for the run")
    args = ap.parse_args()
    if running():
        print("a PCSX2 is running: close it first")
        return 1
    run = tg.new_run_folder("ps2" + ("-hw" if args.hw else "") + ("-bench" if args.bench else ""))
    work = os.path.join(run, "work")
    os.makedirs(os.path.join(work, "shots"))
    print("== ps2: " + run, flush=True)
    with open(os.path.join(work, "FJONES.CFG"), "w") as f:
        f.write(hw.CONFIG["hw" if args.hw else "sw"])
    if args.bench:
        with open(os.path.join(work, "BENCH.TXT"), "w") as f:
            f.write("140\n")
    iso = build(run, work)
    if not iso:
        print("the build failed (%s)" % os.path.join(run, "build.log"))
        return 1
    if args.bench:
        log = os.path.join(work, "FJBENCH.TXT")
        play(run, iso, log, r"^  simulation:", args.timeout)
        print(open(log, errors="replace").read() if os.path.exists(log) else "no log")
        return 0 if os.path.exists(log) else 1
    log = os.path.join(work, "FJTEST.TXT")
    play(run, iso, log, r"^testlevels: (PASS|FAIL)", args.timeout)
    text = open(log, errors="replace").read() if os.path.exists(log) else ""
    problems, notes = tg.parse_log(text, dos=False)
    if not problems:
        problems = compare_hardware(run, work) if args.hw else compare(run, work)
    for line in notes + problems:
        print("  " + line)
    print("== ps2: " + ("FAILED" if problems else "passed"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
