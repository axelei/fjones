#!/usr/bin/env python3
"""Compares hardware drawing with software drawing, view by view.

    python tools/test_hardware.py [windows] [linux] [dosbox] [psp] [vita] [3ds]

Each target plays the level test twice (`fjones -testlevels`), once with each
renderer, saving every 3D view drawn (FJ_SHOTS), then compares the pairs.
With no targets named, the first three run. The desktop and DOS programs are
not built here; the consoles' are (in WSL, as their own test builds: see
FJ_TEST_DIR in CMakeLists.txt).

    windows  build/windows/Release (the SDL_GPU renderer, hidden window)
    linux    ~/fj-build/linux-native2 in WSL, after copying the sources there
             and building (the SDL_GPU renderer on Mesa's software Vulkan)
    dosbox   build/dos-486dx/Release under DOSBox-X with its emulated Voodoo,
             and the drivers in build/glide
    psp      PPSSPP with its software renderer
    vita     Vita3K, installed as its own title (FJHW00001)
    3ds      Azahar
    3ds3d    the same with the 3D slider up (--stereo PERCENT): the left eye is
             compared with software, and the two eyes with each other

The emulators are looked for in FJ_EMUS (D:\\emus). Their windows show while
they run, and each run leaves its folder in the emulator's storage.

The renderers never match pixel for pixel (filtering, lighting, 16-bit colour),
so both pictures are blurred and the share of the view that still differs a lot
is measured. A contact sheet of the worst pairs is written for a person to
look at: that, not the number, says whether something is wrong.

Runs go in new folders under build/test-runs; nothing is deleted.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import zipfile

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageStat

import test_game as tg

ROOT = tg.ROOT
WIDE = 320          # pictures are compared at this width
FAR = 56            # a channel this far off (of 255) counts as different
HW_GROWTH_KB = 64 * 1024  # memory may grow this much between the first level and any later one
SUSPECT = 0.10      # ... and a view with this share of them is listed

CONFIG = {
    "sw": "hardware = 0\n",
    # The plainest the hardware renderer does, to be nearest software.
    "hw": "hardware = 1\ntextures = 0\neffects = 0\nantialias = 0\nmipmaps = 0\nmotionblur = 0\n",
}


def prepare(run, mode):
    for d in ("save", "shots"):
        os.makedirs(os.path.join(run, d), exist_ok=True)
    with open(os.path.join(run, "save", "FJONES.CFG"), "w") as f:
        f.write(CONFIG[mode])


def check_log(path, label):
    text = open(path, errors="replace").read() if os.path.exists(path) else ""
    problems, _ = tg.parse_log(text, dos=label.startswith("dos"))
    if label.endswith("hw"):
        # test_game.py's limit is for software drawing: the hardware renderer
        # fills its sprite atlas over the first levels. Memory that keeps
        # growing past this is a leak, and it was the test's hidden window once.
        problems = [p for p in problems if not p.startswith("memory grows")]
        freed = [int(m) for m in re.findall(r"freed, memory (\d+) KB", text)]
        if freed and max(freed) - freed[0] > HW_GROWTH_KB:
            problems.append("memory grows between levels: %d KB after level 1, %d KB at most later"
                            % (freed[0], max(freed)))
    return ["%s: %s" % (label, p) for p in problems]


def run_windows(args, mode, run):
    exe_dir = tg.WIN_DIR
    for name in ("fjones.exe", "DATA.PAK", "TIMGM6MB.SF2", "gamecontrollerdb.txt", "SDL3.dll"):
        if os.path.exists(os.path.join(exe_dir, name)):
            shutil.copy(os.path.join(exe_dir, name), run)
    env = dict(os.environ, FJ_TEST="1", FJ_SAVE_DIR=os.path.join(run, "save"),
               FJ_SHOTS=os.path.join(run, "shots"), SDL_AUDIO_DRIVER="dummy")
    if mode == "sw":
        env["SDL_VIDEO_DRIVER"] = "dummy"
    p = subprocess.run([os.path.join(run, "fjones.exe"), "-testlevels", str(args.positions), "1", "-res", "3",
                        "-detail", "0"], cwd=run, env=env, capture_output=True, text=True, timeout=1800)
    problems = check_log(os.path.join(run, "save", "FJTEST.TXT"), "windows " + mode)
    if p.returncode:
        problems.append("windows %s: exit code %d %s" % (mode, p.returncode, p.stderr[-300:]))
    return problems


def wsl_path(path):
    drive, rest = os.path.splitdrive(os.path.abspath(path))
    return "/mnt/%s%s" % (drive[0].lower(), rest.replace("\\", "/"))


def run_linux(args, mode, run):
    video = "dummy" if mode == "sw" else "offscreen"
    script = r"""set -e
src="%(src)s"; run="%(run)s"; build="$HOME/fj-build/linux-native2"
if [ "%(mode)s" = sw ]; then
  rsync -a --delete --exclude=/build --exclude=/dist --exclude=/.git "$src/" "$HOME/fj-src/fjones/"
  [ -x "$HOME/fj-toolchains/cmake/bin/cmake" ] && PATH="$HOME/fj-toolchains/cmake/bin:$PATH"
  FJ_PAK_CACHE="$src/build/pakcache" cmake --build "$build" > "$run/build.log" 2>&1
fi
cd "$run"
FJ_TEST=1 FJ_SAVE_DIR="$run/save" FJ_SHOTS="$run/shots" SDL_AUDIO_DRIVER=dummy SDL_VIDEO_DRIVER=%(video)s \
  VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json \
  "$build/fjones" -testlevels %(positions)d 1 -res 3 -detail 0 > out.txt 2>&1
""" % {"src": wsl_path(ROOT), "run": wsl_path(run), "mode": mode, "video": video, "positions": args.positions}
    name = os.path.join(run, "run.sh")
    with open(name, "w", newline="\n") as f:
        f.write(script)
    p = subprocess.run(["wsl", "--", "bash", wsl_path(name)], capture_output=True, timeout=3600)
    problems = check_log(os.path.join(run, "save", "FJTEST.TXT"), "linux " + mode)
    if p.returncode:
        problems.append("linux %s: exit code %d (see %s)" % (mode, p.returncode, run))
    return problems


def run_dosbox(args, mode, run):
    err = tg.dos_files(run)
    if err:
        return ["dosbox %s: %s" % (mode, err)]
    os.makedirs(os.path.join(run, "GLIDE"), exist_ok=True)
    for dxe in glob.glob(os.path.join(ROOT, "build", "glide", "*.DXE")):
        shutil.copy(dxe, os.path.join(run, "GLIDE"))
    # On DOS the settings are beside the program.
    shutil.copy(os.path.join(run, "save", "FJONES.CFG"), os.path.join(run, "FJONES.CFG"))
    with open(os.path.join(run, "RUN.BAT"), "w", newline="") as f:
        f.write("@ECHO OFF\r\nSET FJ_TEST=1\r\nSET FJ_SHOTS=SHOTS\r\n"
                "FJONES -testlevels %d 1 -res 3 -detail 0 > OUT.TXT\r\nEXIT\r\n" % args.positions)
    proc = subprocess.Popen([tg.DOSBOX, "-silent", "-fastlaunch", "-nopromptfolder",
                             "-conf", os.path.join(ROOT, "scripts", "dosbox-pentium.conf"),
                             "-set", "mixer nosound=true", "-set", "voodoo voodoo_card=software",
                             "-set", "cpu core=dynamic", "-set", "cpu cycles=max",
                             os.path.join(run, "RUN.BAT"), "-exit"],
                            cwd=run, env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("  DOSBox-X started (process %d) in %s" % (proc.pid, run))
    try:
        tg.wait_for_log(os.path.join(run, "FJTEST.TXT"), args.timeout * 60, alive=lambda: proc.poll() is None)
    finally:
        proc.terminate()  # only the one started here
    return check_log(os.path.join(run, "FJTEST.TXT"), "dosbox " + mode)


def load(path, size=None):
    im = Image.open(path).convert("RGB")
    if size is None:
        size = (WIDE, round(im.height * WIDE / im.width))
    return im.resize(size, Image.BOX)


def stereo_report(hw_run, sheet_size=12):
    """Left against right eye of the pictures of a 3ds3d run: a sheet of
    red/cyan pairs to look at through glasses, and how far apart the eyes are."""
    # (the automap, NNmap.ppm, is always drawn in software: it has no right eye)
    left = {os.path.splitext(os.path.basename(p))[0]: p for p in glob.glob(os.path.join(hw_run, "shots", "*"))
            if not p.lower().endswith("map.ppm")}
    right = {os.path.splitext(os.path.basename(p))[0]: p for p in glob.glob(os.path.join(hw_run, "shots-right", "*"))}
    names = sorted(set(left) & set(right))
    if not names:
        return ["3ds3d: no right-eye pictures"], []
    problems = []
    if len(names) != len(left) or len(names) != len(right):
        problems.append("3ds3d: %d left pictures but %d right" % (len(left), len(right)))
    same = 0
    shifts = []
    rows = []
    for n in names:
        a = load(left[n])
        b = load(right[n], a.size)
        if ImageChops.difference(a, b).getbbox() is None:
            same += 1
        ga, gb = a.convert("L"), b.convert("L")
        best = []
        for band in ((0, a.height // 3), (a.height * 2 // 3, a.height)):  # far (top), near (bottom)
            scores = []
            for s in range(-12, 13):
                x0, x1 = 16, a.width - 16
                ca = ga.crop((x0, band[0], x1, band[1]))
                cb = gb.crop((x0 - s, band[0], x1 - s, band[1]))
                scores.append((ImageStat.Stat(ImageChops.difference(ca, cb)).mean[0], s))
            best.append(min(scores)[1])
        shifts.append(best)
        if len(rows) < sheet_size:
            ra = a.split()[0]
            _, gg, bb = b.split()
            rows.append((n, Image.merge("RGB", (ra, gg, bb))))
    if rows:
        w, h = rows[0][1].size
        sheet = Image.new("RGB", (w * 2 + 6, ((len(rows) + 1) // 2) * (h + 4)), (0, 0, 0))
        for i, (n, im) in enumerate(rows):
            sheet.paste(im, ((i % 2) * (w + 6), (i // 2) * (h + 4)))
            ImageDraw.Draw(sheet).text(((i % 2) * (w + 6) + 3, (i // 2) * (h + 4) + 2), n, fill=(255, 255, 0))
        sheet.save(os.path.join(hw_run, "stereo.png"))
    far = sorted(s[0] for s in shifts)
    near = sorted(s[1] for s in shifts)
    apart = sum(1 for s in shifts if s[0] != s[1])
    note = ("3ds3d: %d pairs; identical eyes in %d; best shift of the right eye against the left, in pixels at %d "
            "wide: far (top) median %d, near (bottom) median %d; the two differ in %d pairs; sheet %s"
            % (len(names), same, WIDE, far[len(far) // 2], near[len(near) // 2], apart,
               os.path.join(hw_run, "stereo.png")))
    if same == len(names):
        problems.append("3ds3d: both eyes are the same picture in every pair")
    return problems, [note]


def share_different(a, b):
    blur = ImageFilter.GaussianBlur(2)
    r, g, bl = ImageChops.difference(a.filter(blur), b.filter(blur)).split()
    worst = ImageChops.lighter(ImageChops.lighter(r, g), bl)
    return sum(worst.histogram()[FAR:]) / (a.width * a.height)


def compare(label, sw, hw, out, sheet_size):
    """Compares the two runs' pictures. Returns (problems, notes)."""
    soft = {os.path.splitext(os.path.basename(p))[0].lower(): p for p in glob.glob(os.path.join(sw, "*"))}
    hard = {os.path.splitext(os.path.basename(p))[0].lower(): p for p in glob.glob(os.path.join(hw, "*"))}
    # (the automap, NNmap.ppm, is always drawn in software: it is not a 3D view)
    if any(p.lower().endswith(".ppm") and not os.path.basename(p).lower().endswith("map.ppm") for p in hard.values()) and label != "dosbox":
        return ["%s: the hardware run drew in software" % label], []
    both = sorted(set(soft) & set(hard))
    if not both:
        return ["%s: no views to compare (%d software, %d hardware)" % (label, len(soft), len(hard))], []
    problems = []
    if len(both) != len(soft) or len(both) != len(hard):
        problems.append("%s: %d software views but %d hardware" % (label, len(soft), len(hard)))
    scores = []
    for name in both:
        a = load(soft[name])
        scores.append((share_different(a, load(hard[name], a.size)), name))
    scores.sort(reverse=True)

    rows = []
    for score, name in scores[:sheet_size]:
        a = load(soft[name])
        b = load(hard[name], a.size)
        row = Image.new("RGB", (a.width * 2 + 4, a.height), (255, 0, 255))
        row.paste(a, (0, 0))
        row.paste(b, (a.width + 4, 0))
        ImageDraw.Draw(row).text((3, 2), "%s  %.0f%%" % (name, score * 100), fill=(255, 255, 0))
        rows.append(row)
    columns = 2
    w, h = rows[0].width, rows[0].height
    sheet = Image.new("RGB", (w * columns + 12, ((len(rows) + 1) // columns) * (h + 6)), (0, 0, 0))
    for i, row in enumerate(rows):
        sheet.paste(row, ((i % columns) * (w + 12), (i // columns) * (h + 6)))
    sheet.save(os.path.join(out, "worst.png"))
    with open(os.path.join(out, "scores.txt"), "w") as f:
        f.writelines("%s %.4f\n" % (n, s) for s, n in scores)

    shares = sorted(s for s, _ in scores)
    notes = ["%s: %d views; differing share: median %.1f%%, 95th percentile %.1f%%, worst %.1f%%; "
             "%d over %.0f%%; sheet %s"
             % (label, len(scores), shares[len(shares) // 2] * 100, shares[len(shares) * 95 // 100] * 100,
                shares[-1] * 100, sum(s > SUSPECT for s in shares), SUSPECT * 100,
                os.path.join(out, "worst.png"))]
    return problems, notes


# The consoles under their emulators. Their windows show while they run.
EMUS = os.environ.get("FJ_EMUS", r"D:\emus")
PPSSPP = os.path.join(EMUS, "ppsspp")
VITA3K = os.path.join(EMUS, "vita3k", "Vita3K.exe")
AZAHAR = os.path.join(EMUS, "azahar-windows-msvc-2127.1-rc1", "azahar.exe")


def build_console(target, run, stereo=None):
    """Builds the console's test program in WSL; returns its build folder.
    `stereo`: the 3DS's depth slider for the build, in percent."""
    script = r"""set -e
src="%(src)s"; tc="$HOME/fj-toolchains"; b="$HOME/fj-build/hwtest-%(t)s%(suffix)s"
rsync -a --delete --exclude=/build --exclude=/dist --exclude=/.git "$src/" "$HOME/fj-src/fjones/"
[ -d "$tc/cmake/bin" ] && PATH="$tc/cmake/bin:$PATH"
export PSPDEV="$tc/pspdev" VITASDK="$tc/vitasdk" DEVKITPRO="$tc/devkitpro" DEVKITARM="$tc/devkitpro/devkitARM"
export PATH="$PSPDEV/bin:$VITASDK/bin:$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH" FJ_PAK_CACHE="$src/build/pakcache"
case %(t)s in
    psp)  tool="$PSPDEV/psp/share/pspdev.cmake"; dir=./ ;;
    vita) tool="$VITASDK/share/vita.toolchain.cmake"; dir=ux0:data/fjhwtest/ ;;
    3ds)  tool="$DEVKITPRO/cmake/3DS.cmake"; dir=sdmc:/3ds/fjhwtest/ ;;
esac
# The SDL sources the packages fetched, not to fetch them again.
extra="%(flags)s"
for d in "$HOME/fj-src/fjones/build/%(t)s/_deps/sdl3-src" "$HOME/fj-build/%(t)s/_deps/sdl3-src"; do
    [ -d "$d" ] && extra="-DFETCHCONTENT_SOURCE_DIR_SDL3=$d" && break
done
cd "$HOME/fj-src/fjones"
cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$tool" -DFJ_TEST_DIR="$dir" $extra
cmake --build "$b"
mkdir -p "%(run)s/program"
cp "$b"/DATA.PAK "%(run)s/program/"
cp "$b"/EBOOT.PBP "$b"/fjones.vpk "$b"/fjones.3dsx "%(run)s/program/" 2>/dev/null || true
""" % {"src": wsl_path(ROOT), "run": wsl_path(run), "t": target, "suffix": "3d" if stereo else "",
           "flags": "-DFJ_TEST_STEREO=%s" % stereo if stereo else ""}
    name = os.path.join(run, "build.sh")
    with open(name, "w", newline="\n") as f:
        f.write(script)
    with open(os.path.join(run, "build.log"), "wb") as log:
        p = subprocess.run(["wsl", "--", "bash", wsl_path(name)], stdout=log, stderr=log, timeout=3600)
    return None if p.returncode else os.path.join(run, "program")


def set_aside(folder, run):
    """A test folder left in an emulator is renamed, never deleted."""
    if os.path.exists(folder):
        name, n = "%s-%s-%d" % (folder, os.path.basename(run), os.getpid()), 1
        while os.path.exists(name):  # (one left from before the run, and the run's own)
            n += 1
            name = "%s-%s-%d-%d" % (folder, os.path.basename(run), os.getpid(), n)
        os.rename(folder, name)


def play(args, label, run, command, work, logname="FJTEST.TXT", done=None):
    """Runs an emulator until the test in `work` has finished, then copies the
    log and the pictures into the run's folder."""
    log = os.path.join(work, logname)
    # (the emulator's own messages go to emulator.txt in the run's folder: why it ended, if it did)
    said = open(os.path.join(run, "emulator.txt"), "w")
    proc = subprocess.Popen(command, cwd=os.path.dirname(command[0]), stdin=subprocess.DEVNULL, stdout=said, stderr=subprocess.STDOUT)
    print("  %s started (process %d)" % (os.path.basename(command[0]), proc.pid), flush=True)
    try:
        tg.wait_for_log(log, args.timeout * 60, alive=lambda: proc.poll() is None,
                        **({"done": done} if done else {}))
    finally:
        proc.terminate()  # only the one started here
        proc.wait()
    for name in glob.glob(os.path.join(work, "shots-right", "*")):
        shutil.move(name, os.path.join(run, "shots-right"))
    for name in glob.glob(os.path.join(work, "shots", "*")):
        shutil.move(name, os.path.join(run, "shots"))  # not kept twice
    if os.path.exists(log):
        shutil.copy(log, os.path.join(run, "save"))
    if os.path.exists(os.path.join(work, "NETHH.TXT")):  # (how the console's network came up: net_hh.c)
        shutil.copy(os.path.join(work, "NETHH.TXT"), os.path.join(run, "save"))
    if logname != "FJTEST.TXT":
        return []  # (tools/test_net_hh.py reads the log itself)
    return check_log(os.path.join(run, "save", "FJTEST.TXT"), label)


def console(target, args, mode, run, stereo=None, extra=None, logname="FJTEST.TXT", done=None, before=None):
    """extra: {file name: text} put beside the program (tools/test_net_hh.py)."""
    program = build_console(target, run, stereo)
    if not program:
        return ["%s %s: the build failed (%s)" % (target, mode, os.path.join(run, "build.log"))]
    if target == "psp":
        work = os.path.join(PPSSPP, "memstick", "PSP", "GAME", "fjhw-%s" % os.path.basename(run))
        os.makedirs(work)
        for name in ("EBOOT.PBP", "DATA.PAK"):
            shutil.copy(os.path.join(program, name), work)
        # The software renderer: the only one where the program can read its frames.
        command = [os.path.join(PPSSPP, "PPSSPPWindows64.exe"), "--graphics=software",
                   os.path.join(work, "EBOOT.PBP")]
    elif target == "3ds":
        work = os.path.join(os.environ["APPDATA"], "Azahar", "sdmc", "3ds", "fjhwtest")
        set_aside(work, run)
        os.makedirs(work)
        shutil.copy(os.path.join(program, "DATA.PAK"), work)
        command = [AZAHAR, os.path.join(program, "fjones.3dsx")]
    else:
        pref = os.path.join(os.environ["APPDATA"], "Vita3K", "Vita3K")
        work = os.path.join(pref, "ux0", "data", "fjhwtest")
        set_aside(work, run)
        os.makedirs(work)
        with zipfile.ZipFile(os.path.join(program, "fjones.vpk")) as vpk:
            vpk.extractall(os.path.join(pref, "ux0", "app", "FJHW00001"))  # our own title
        # The user's settings, but with what the chip draws copied back to
        # memory, where the program reads it; theirs are left as they are.
        with open(os.path.join(os.path.dirname(VITA3K), "config.yml"), errors="replace") as f:
            settings = f.read().replace("disable-surface-sync: true", "disable-surface-sync: false")
        own = os.path.join(run, "vita3k.yml")
        with open(own, "w") as f:
            f.write(settings)
        command = [VITA3K, "--config-location", own, "--keep-config", "--load-config", "-r", "FJHW00001"]
    os.makedirs(os.path.join(work, "shots"))
    os.makedirs(os.path.join(work, "shots-right"))
    os.makedirs(os.path.join(run, "shots-right"), exist_ok=True)
    shutil.copy(os.path.join(run, "save", "FJONES.CFG"), work)
    for name, text in (extra or {}).items():
        with open(os.path.join(work, name), "w") as f:
            f.write(text)
    if before:
        before()  # (tools/test_net_hh.py starts its host just before the emulator)
    try:
        return play(args, "%s %s" % (target, mode), run, command, work, logname, done)
    finally:
        if target != "psp":
            set_aside(work, run)


RUNNERS = {"windows": run_windows, "linux": run_linux, "dosbox": run_dosbox}
for name in ("psp", "vita", "3ds"):
    RUNNERS[name] = lambda args, mode, run, name=name: console(name, args, mode, run)
# The 3DS with its depth slider all the way up (STEREO_PERCENT): the left eye is
# compared like any other picture, and the two are compared with each other.
STEREO_PERCENT = "100"
RUNNERS["3ds3d"] = lambda args, mode, run: console("3ds", args, mode, run, STEREO_PERCENT)
DEFAULT = ["windows", "linux", "dosbox"]  # the consoles only when asked: they open windows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("targets", nargs="*", choices=list(RUNNERS) + [[]])
    ap.add_argument("--stereo", default=None, help="for 3ds3d: the 3D slider, in percent (default 100)")
    ap.add_argument("--positions", type=int, default=8, help="places per level, two views each")
    ap.add_argument("--sheet", type=int, default=24, help="pairs on the contact sheet")
    ap.add_argument("--timeout", type=int, default=30, help="minutes for each DOSBox-X run")
    args = ap.parse_args()
    if args.stereo:
        global STEREO_PERCENT
        STEREO_PERCENT = args.stereo
    problems, notes = [], []
    for target in args.targets or DEFAULT:
        print("== " + target, flush=True)
        runs = {}
        found = []
        for mode in ("sw", "hw"):
            runs[mode] = tg.new_run_folder("%s-%s" % (target, mode))
            prepare(runs[mode], mode)
            found += RUNNERS[target](args, mode, runs[mode])
            print("  %s: %s" % (mode, runs[mode]), flush=True)
        more, said = compare(target, os.path.join(runs["sw"], "shots"), os.path.join(runs["hw"], "shots"),
                             runs["hw"], args.sheet)
        if target == "3ds3d":
            extra, said_more = stereo_report(runs["hw"])
            more += extra
            said += said_more
        problems += found + more
        notes += said
        for line in found + more + said:
            print("  " + line, flush=True)
    print("\n".join(["", "FAILED:"] + problems if problems else ["", "every run completed"]))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
