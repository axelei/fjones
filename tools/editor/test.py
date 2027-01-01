#!/usr/bin/env python3
"""The level editor's Play and Check: compiles a level and starts the game on it.

    python tools/editor/test.py LEVEL.json [--game PROGRAM] [--check]

The level is played as level 1, from a mod "editor-test". The game is given a
save folder of the test's own (in the temporary folder, with a copy of your
settings), so your saved games are left alone; the mod goes there and is taken
away again when the game is closed. --check only compiles.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import model  # noqa: E402

SETTINGS = Path.home() / ".fjones-editor.json"


def program(path):
    """What to run for `path`: a macOS app is a folder with the program in it."""
    path = Path(path)
    if path.suffix == ".app":
        inside = sorted((path / "Contents/MacOS").glob("*"))
        return inside[0] if inside else path
    return path


def find_game():
    """The game: the one chosen before, one beside the editor, or a build of it."""
    try:
        chosen = Path(json.loads(SETTINGS.read_text(encoding="utf-8"))["game"])
        if chosen.exists():
            return chosen
    except (OSError, ValueError, KeyError):
        pass
    editor = model.HERE.parent if model.PACKED else model.HERE.parents[1]
    folders = [editor, editor.parent] if model.PACKED else [editor / "build/windows/Release", editor / "build/linux"]
    for folder in folders:
        for pattern in ("fjones.exe", "fjones", "*.AppImage", "Frankie Jones 3D.app"):
            for found in sorted(folder.glob(pattern)):
                if "editor" not in found.name and program(found).is_file():
                    return found
    return None


def remember_game(path):
    SETTINGS.write_text(json.dumps({"game": str(path)}), encoding="utf-8")


def save_folder():
    """A save folder for tests only, with the player's settings."""
    folder = Path(tempfile.gettempdir()) / "fjones-editor"
    folder.mkdir(exist_ok=True)
    if sys.platform == "win32":
        base = Path(os.environ.get("APPDATA", str(Path.home())))
    elif sys.platform == "darwin":
        base = Path.home() / "Library/Application Support"
    else:
        base = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    for settings in (base / "Frankie Jones 3D").glob("*.CFG"):
        shutil.copy2(settings, folder / settings.name)
    return folder


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("level", type=Path)
    args.add_argument("--game", help="fjones.exe, the AppImage or the app")
    args.add_argument("--check", action="store_true", help="compile only")
    a = args.parse_args()

    import mapbuild
    try:
        compiled = mapbuild.build(a.level, model.DATA)
    except mapbuild.MapError as error:
        sys.exit(str(error))
    if a.check:
        return
    game = a.game or find_game()
    if not game or not program(game).is_file():
        sys.exit("where is the game? Give --game PROGRAM")
    exe = program(game).resolve()

    env = dict(os.environ)
    env.pop("FJ_EDITOR_LOG", None)
    saves = Path(env.get("FJ_SAVE_DIR") or save_folder())
    env["FJ_SAVE_DIR"] = str(saves) + os.sep
    made = saves / "mods/editor-test/maps/level01.map"
    made.parent.mkdir(parents=True, exist_ok=True)
    made.write_bytes(compiled)
    try:
        code = subprocess.run([str(exe), "-map", "1"], cwd=exe.parent, env=env).returncode
    finally:
        made.unlink(missing_ok=True)
        for folder in (made.parent, made.parent.parent):
            if not any(folder.iterdir()):
                folder.rmdir()
    sys.exit(code)


if __name__ == "__main__":
    main()
