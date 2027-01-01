"""The packaged editor's program: nothing but Python and Tk. The editor itself
is the scripts in app/, beside it, shared by the programs of every system.

    fjones-editor [LEVEL.json]
    fjones-editor --run SCRIPT.py ...    (the editor running one of its scripts)
"""

import os
import runpy
import sys
import traceback
from pathlib import Path


def main():
    args = sys.argv[1:]
    log = os.environ.get("FJ_EDITOR_LOG")
    if log:  # a windowed program has nowhere else to say things
        sys.stdout = sys.stderr = open(log, "a", encoding="utf-8", buffering=1)
    app = Path(sys.executable).resolve().parent / "app"
    if args[:1] == ["--run"]:
        script, args = Path(args[1]), args[2:]
    else:
        script = app / "editor.py"
    sys.argv = [str(script)] + args
    sys.path.insert(0, str(script.parent))
    try:
        if not script.exists():
            raise FileNotFoundError(f"{script} is missing: unzip the whole editor")
        runpy.run_path(str(script), run_name="__main__")
    except SystemExit as stop:
        if isinstance(stop.code, str):
            print(stop.code, file=sys.stderr)
            sys.exit(1)
        raise
    except Exception:
        text = traceback.format_exc()
        print(text, file=sys.stderr)
        if not log:
            from tkinter import messagebox
            messagebox.showerror("The editor stopped", text[-1500:])
        sys.exit(1)


if __name__ == "__main__":
    main()
