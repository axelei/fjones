"""Copies of unsaved work, kept apart from the level's own file (which only
Save writes), to come back to after a crash or a power cut."""

import hashlib
import json
import os
from pathlib import Path

SECONDS = 20


def folder():
    return Path(os.environ.get("FJ_EDITOR_AUTOSAVE") or Path.home() / ".fjones-editor-autosave")


def file_for(path):
    if not path:
        return folder() / "new-level.json"
    full = os.path.normcase(str(Path(path).resolve()))
    return folder() / f"{Path(path).stem}-{hashlib.sha1(full.encode()).hexdigest()[:8]}.json"


def write(path, text):
    """`text`: the level as JSON."""
    target = file_for(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    work = target.with_suffix(".tmp")
    work.write_text(text, encoding="utf-8")
    os.replace(work, target)  # never half a copy


def read(path):
    """The copy kept for this level, or None."""
    try:
        return json.loads(file_for(path).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def discard(path):
    try:
        file_for(path).unlink()
    except OSError:
        pass
