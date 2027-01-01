#!/usr/bin/env python3
"""Packages the level editor (tools/editor) for the system it is run on:
Windows, Linux or macOS. A program that carries Python and Tk, the editor's
scripts in app/ beside it, and the game's pictures and levels in data/.

    python scripts/package_editor.py [--version V]     (pip install pyinstaller)

makes dist/fjones-V-windows-editor.zip, -linux-editor.tar.gz or -mac-editor.tar.gz.
(The names end in "editor" so that nothing takes them for the game's packages.)
"""

import argparse
import ast
import io
import json
import subprocess
import sys
import tarfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EDITOR = ROOT / "tools/editor"
SCRIPTS = [EDITOR / n for n in ("editor.py", "model.py", "test.py", "modfiles.py", "modwindow.py", "features.py", "checks.py", "more.py", "ops.py",
           "autosave.py", "view3d.py", "modpics.py")] + \
          [ROOT / "tools" / n for n in ("mapbuild.py", "mapfmt.py", "shortnames.py", "mkmod.py", "mkpak.py",
                                        "botroutes.py")] + \
          [ROOT / "tools/levelgen" / n for n in ("check.py", "reach.py", "lava.py", "passable.py")]
SYSTEM = "windows" if sys.platform == "win32" else "mac" if sys.platform == "darwin" else "linux"
PROGRAM = "fjones-editor.exe" if SYSTEM == "windows" else "fjones-editor"

README = """Frankie Jones 3D level editor

Unzip the whole folder and run {run}.

Nothing else to install. To play a level from the editor you need the game, of
the same version or newer: Level > Where is the game?

How to use it: app/README.md.
"""
RUN = {"windows": "fjones-editor.exe", "linux": "./fjones-editor",
       "mac": """./fjones-editor (Apple Silicon). If macOS refuses to open it, run this in
Terminal from this folder, once: xattr -dr com.apple.quarantine ."""}


def modules():
    """What the scripts import of Python's own: PyInstaller can't see into them."""
    own = {p.stem for p in SCRIPTS}
    found = set()
    for script in SCRIPTS:
        for node in ast.walk(ast.parse(script.read_text(encoding="utf-8"))):
            if isinstance(node, ast.Import):
                found |= {a.name for a in node.names}
            elif isinstance(node, ast.ImportFrom) and node.module:
                found.add(node.module)
                if node.module == "tkinter":
                    found |= {f"tkinter.{a.name}" for a in node.names}
    return sorted(m for m in found if m.split(".")[0] not in own)


def build_program():
    """The launcher, made into one file by PyInstaller."""
    work = ROOT / "build/editor"
    command = [sys.executable, "-m", "PyInstaller", "--onefile", "--noconfirm", "--clean", "--name", "fjones-editor",
               "--distpath", str(work / "bin"), "--workpath", str(work), "--specpath", str(work)]
    if SYSTEM == "windows":
        command += ["--windowed", "--icon", str(ROOT / "res/fjones.ico")]
    for module in modules():
        command += ["--hidden-import", module]
    subprocess.run(command + [str(EDITOR / "launcher.py")], check=True)
    return work / "bin" / PROGRAM


def files(program):
    """(name in the archive, contents, is a program)"""
    sys.path.insert(0, str(EDITOR))
    import model
    yield PROGRAM, program.read_bytes(), True
    for script in SCRIPTS:
        yield f"app/{script.name}", script.read_bytes(), False
    yield "app/things.json", json.dumps(model.thing_table()).encode(), False
    yield "app/rules.json", json.dumps(model.rules_schema()).encode(), False
    for name in ("palette.pal", "lang/en.ini"):
        yield f"data/{name}", (ROOT / "data" / name).read_bytes(), False
    yield "app/bots.json", json.dumps(model.bot_traits()).encode(), False
    yield "app/README.md", (EDITOR / "README.md").read_bytes(), False
    # (the texts to start one's own from, and the light tables' recipe for a new palette)
    for text in sorted((ROOT / "data").glob("text/*.txt")) + sorted((ROOT / "data").glob("lang/*/text/*.txt")):
        yield text.relative_to(ROOT).as_posix(), text.read_bytes(), False
    yield "data/colormap.cmap", (ROOT / "data/colormap.cmap").read_bytes(), False
    for folder in ("textures", "flats", "sprites", "maps"):
        for file in sorted((ROOT / "data" / folder).iterdir()):
            if file.suffix in (".png", ".json"):
                yield f"data/{folder}/{file.name}", file.read_bytes(), False
    readme = README.format(run=RUN[SYSTEM])
    yield "README.txt", readme.replace("\n", "\r\n" if SYSTEM == "windows" else "\n").encode(), False
    yield "LICENSE.txt", (ROOT / "LICENSE").read_bytes(), False
    yield "CREDITS.txt", (ROOT / "CREDITS.txt").read_bytes(), False


def make_archive(program, version):
    (ROOT / "dist").mkdir(exist_ok=True)
    base = ROOT / "dist" / f"fjones-{version}-{SYSTEM}-editor"
    if SYSTEM == "windows":
        target = Path(f"{base}.zip")
        with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as out:
            for name, data, _ in files(program):
                out.writestr(f"fjones-editor/{name}", data)
    else:
        target = Path(f"{base}.tar.gz")
        with tarfile.open(target, "w:gz") as out:
            for name, data, runs in files(program):
                info = tarfile.TarInfo(f"fjones-editor/{name}")
                info.size, info.mode, info.mtime = len(data), 0o755 if runs else 0o644, int(time.time())
                out.addfile(info, io.BytesIO(data))
    print(f"{target}: {target.stat().st_size / 1048576:.1f} MB")


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--version", default="test")
    args.add_argument("--program", type=Path, help="take this program instead of building one")
    a = args.parse_args()
    make_archive(a.program or build_program(), a.version)


if __name__ == "__main__":
    main()
