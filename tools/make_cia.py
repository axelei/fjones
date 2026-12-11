#!/usr/bin/env python3
"""Packs the 3DS build into an installable CIA (for FBI and the like).

The CIA holds the program and DATA.PAK (as its romfs, so the game finds it inside), a
banner with a jingle and the icon. It is made with two small open-source tools:
makerom (Project_CTR, MIT) and bannertool (3ds-bannertool, MIT). `--fetch DIR` downloads
the exact versions pinned below (checking their SHA-256) into DIR.

  python tools/make_cia.py --fetch build/ciatools           (once)
  python tools/make_cia.py --tools build/ciatools --elf build/3ds/fjones.elf \
      --smdh build/3ds/fjones.smdh --pak build/3ds/DATA.PAK --version 0.4.0 \
      --out dist/fjones-0.4.0.cia

The version must be X.Y.Z (the CIA's title version). Needs nothing outside Python's
standard library.
"""

import argparse
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RES = os.path.join(ROOT, "res")

MAKEROM = "https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/"
BANNERTOOL = "https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/"
# name, url, sha256, the one file to take out, and what to call it
TOOLS = {
    "linux": [
        ("makerom", MAKEROM + "makerom-v0.19.0-ubuntu_x86_64.zip",
         "287b809dec064e0ad597e3d272c49ecb7eed41693d5ee6fef9d8a8aa24c2497e", "makerom", "makerom"),
        ("bannertool", BANNERTOOL + "bannertool-1.2.3-linux.tar.gz",
         "748519d200519db18e9fd00c332ac32f5411e41230258291e89953a76c1f7155",
         "bannertool-1.2.3-linux/bannertool", "bannertool"),
    ],
    "windows": [
        ("makerom", MAKEROM + "makerom-v0.19.0-win_x86_64.zip",
         "88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0", "makerom.exe", "makerom.exe"),
        ("bannertool", BANNERTOOL + "bannertool-1.2.3-windows.zip",
         "d0f277bd875e2ad411844378155d27afe124780fcccbd81d9a594e886e2dd3c4",
         "bannertool-1.2.3-windows/bannertool.exe", "bannertool.exe"),
    ],
}


def host():
    if sys.platform.startswith("win"):
        return "windows"
    if sys.platform.startswith("linux") and platform.machine() in ("x86_64", "AMD64"):
        return "linux"
    sys.exit("No prebuilt makerom/bannertool for this system: put them in the tools folder yourself.")


def fetch(folder):
    os.makedirs(folder, exist_ok=True)
    for name, url, sha, member, out in TOOLS[host()]:
        dest = os.path.join(folder, out)
        if os.path.exists(dest):
            continue
        print("downloading", url)
        with urllib.request.urlopen(url, timeout=60) as r:
            blob = r.read()
        if hashlib.sha256(blob).hexdigest() != sha:
            sys.exit("%s: the download does not match the pinned SHA-256" % url)
        with tempfile.NamedTemporaryFile(delete=False) as tmp:
            tmp.write(blob)
        try:
            # Only the one named file is taken out of the archive.
            if url.endswith(".zip"):
                with zipfile.ZipFile(tmp.name) as z, z.open(member) as src, open(dest, "wb") as dst:
                    shutil.copyfileobj(src, dst)
            else:
                with tarfile.open(tmp.name) as t:
                    src = t.extractfile(member)
                    with open(dest, "wb") as dst:
                        shutil.copyfileobj(src, dst)
        finally:
            os.unlink(tmp.name)
        os.chmod(dest, 0o755)


def tool(folder, name):
    for candidate in (name, name + ".exe"):
        path = os.path.join(folder, candidate)
        if os.path.exists(path):
            return path
    found = shutil.which(name)
    if found:
        return found
    sys.exit("%s not found in %s (run with --fetch first)" % (name, folder))


def run(cmd):
    print(" ".join(cmd))
    done = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if done.returncode != 0:
        sys.exit("%s failed:\n%s" % (os.path.basename(cmd[0]), done.stdout))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--fetch", metavar="DIR", help="download makerom and bannertool into DIR and stop")
    ap.add_argument("--tools", metavar="DIR", default=os.path.join(ROOT, "build", "ciatools"))
    ap.add_argument("--elf")
    ap.add_argument("--smdh")
    ap.add_argument("--pak")
    ap.add_argument("--version")
    ap.add_argument("--out")
    args = ap.parse_args()
    if args.fetch:
        fetch(args.fetch)
        return
    for need in ("elf", "smdh", "pak", "version", "out"):
        if not getattr(args, need):
            ap.error("--%s is required" % need)
    m = re.match(r"^v?(\d+)\.(\d+)\.(\d+)", args.version)
    if not m:
        sys.exit("the version must start with X.Y.Z, not %r" % args.version)
    major, minor, _patch = (int(x) for x in m.groups())
    # makerom leaves the title version's middle field (bits 4-9) at zero whatever it is given,
    # and the last has room for 0-15: the minor number goes there, so 0.4.0 is 4. The patch
    # number is not in it.
    if major > 63 or minor > 15:
        sys.exit("a CIA's title version has room for a major version up to 63 and a minor up to 15")
    title_version = major << 10 | minor
    makerom, bannertool = tool(args.tools, "makerom"), tool(args.tools, "bannertool")

    work = tempfile.mkdtemp(prefix="fjcia-")
    romfs = os.path.join(work, "romfs")
    os.makedirs(romfs)
    shutil.copy(args.pak, os.path.join(romfs, "DATA.PAK"))
    banner = os.path.join(work, "banner.bnr")
    run([bannertool, "makebanner", "-i", os.path.join(RES, "n3ds_banner.png"),
         "-a", os.path.join(RES, "n3ds_banner.wav"), "-o", banner])
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    run([makerom, "-f", "cia", "-o", args.out, "-elf", args.elf, "-rsf", os.path.join(RES, "n3ds.rsf"),
         "-icon", args.smdh, "-banner", banner, "-exefslogo", "-target", "t",
         "-ver", str(title_version),
         "-DAPP_ROMFS=" + romfs, "-DAPP_VERSION_MAJOR=%d" % major])
    print("made", args.out, os.path.getsize(args.out), "bytes")


if __name__ == "__main__":
    main()
