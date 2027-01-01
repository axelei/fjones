#!/usr/bin/env python3
"""Gets the release packages ready for itch.io, and sends them there (docs/ITCH.md).

    python3 scripts/itch.py                        makes dist/itch/*-html5.zip from the web package
    python3 scripts/itch.py --push USER/GAME       and sends each package in dist/ to its channel

The page plays the web build in the browser: itch.io wants index.html at the
top of the zip, which the web package does not have. Pushing needs butler
(https://itch.io/docs/butler/) and its key in BUTLER_API_KEY, or a butler that
has logged in. --dry-run only says what would be sent.
"""

import argparse
import glob
import os
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# channel -> the package in dist/ (the first pattern that finds one). A channel
# whose name has "windows", "linux", "osx" or "android" is marked for that
# system by itch.io itself.
CHANNELS = [
    ("windows", ["*-windows.zip"]),
    ("windows-xp", ["*-windows-xp.zip"]),
    ("linux", ["*-linux.AppImage", "*-linux.tar.gz"]),
    ("linux-arm64", ["*-linux-arm64.AppImage", "*-linux-arm64.tar.gz"]),
    # The level editor (scripts/package_editor.py), a download of its own for each system.
    ("windows-editor", ["*-windows-editor.zip"]),
    ("linux-editor", ["*-linux-editor.tar.gz"]),
    ("osx-editor", ["*-mac-editor.tar.gz"]),
    ("osx", ["*-macos*.tar.gz"]),
    ("android", ["*-android.apk"]),
    ("freebsd", ["*-freebsd.tar.gz"]),
    ("dos-486", ["*-dos-486dx.zip"]),
    ("dos-pentium", ["*-dos-pentium.zip"]),
    ("dos-386", ["*-dos-386.zip"]),
    # The DOS packages bring 3dfx's Glide, whose licence asks for its source beside them.
    ("dos-glide-source", ["*-glide-source.zip"]),
    ("switch", ["*-switch.zip"]),
    ("wii", ["*-wii.zip"]),
    ("gamecube", ["*-gamecube.zip"]),
    ("3ds", ["*-3ds.zip"]),
    ("3ds-cia", ["*-3ds-cia.zip"]),
    ("dreamcast", ["*-dreamcast.zip"]),
    ("ps2", ["*-ps2.zip"]),
    ("ps3", ["*-ps3.zip"]),
    ("ps4-untested", ["*-ps4.pkg"]),
    ("psp", ["*-psp.zip"]),
    ("vita", ["*-vita.vpk"]),
]


def find(dist, patterns):
    for pattern in patterns:
        found = sorted(glob.glob(os.path.join(dist, pattern)))
        if len(found) > 1:
            if pattern.endswith("-glide-source.zip"):  # each DOS package brings the same one
                return found[0]
            sys.exit("itch: several packages match %s; keep one version in %s" % (pattern, dist))
        if found:
            return found[0]
    return None


def make_html5(dist):
    """The web package again, its files at the top and the page named index.html."""
    web = find(dist, ["*-web.zip"])
    if not web:
        return None
    out = os.path.join(dist, "itch", os.path.basename(web)[:-len("-web.zip")] + "-html5.zip")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with zipfile.ZipFile(web) as src, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as dst:
        for entry in src.infolist():
            name = entry.filename.split("/", 1)[-1]  # (without the package's folder)
            if entry.is_dir() or not name:
                continue
            dst.writestr("index.html" if name == "fjones.html" else name, src.read(entry))
        if "index.html" not in dst.namelist():
            sys.exit("itch: %s has no fjones.html" % web)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dist", default=os.path.join(ROOT, "dist"), help="where the packages are")
    ap.add_argument("--push", metavar="USER/GAME", help="the itch.io page to send them to")
    ap.add_argument("--version", help="shown on itch.io beside each download (the tag)")
    ap.add_argument("--butler", default="butler", help="the butler program")
    ap.add_argument("--dry-run", action="store_true", help="with --push: say what would be sent")
    args = ap.parse_args()

    html5 = make_html5(args.dist)
    if html5:
        print("itch: made %s" % html5)
    if not args.push:
        if not html5:
            sys.exit("itch: no web package in %s" % args.dist)
        return

    if args.push.count("/") != 1 or ":" in args.push:
        sys.exit("itch: give the page as USER/GAME, not %r" % args.push)
    packages = [("html5", html5)] + [(channel, find(args.dist, patterns)) for channel, patterns in CHANNELS]
    sent, failed = 0, []
    for channel, path in packages:
        if not path:
            print("itch: nothing for %s; its download on the page stays as it was" % channel)
            continue
        command = [args.butler, "push", path, "%s:%s" % (args.push, channel)]
        if args.version:
            command += ["--userversion", args.version]
        print("itch: " + " ".join(command), flush=True)
        if args.dry_run or subprocess.call(command) == 0:
            sent += 1
        else:
            failed.append(channel)
    if failed or not sent:
        sys.exit("itch: not sent: %s" % (", ".join(failed) or "no packages found"))


if __name__ == "__main__":
    main()
