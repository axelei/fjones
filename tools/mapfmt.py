"""How the maps in data/maps/*.json are written, by every tool that writes one: a value short
enough stays on its line, anything longer takes a line for each of its items, so that moving a
point or a monster is a one-line change in a diff.

    python tools/mapfmt.py data/maps/*.json    rewrites files that way (their data is not changed)
"""

import glob
import json
import sys
from pathlib import Path

WIDTH = 100


def _compact(value):
    return json.dumps(value, ensure_ascii=False, separators=(", ", ": "))


def _format(value, indent, lead):
    """`value` as text: its first line follows `lead` characters, the rest are indented by `indent`."""
    one = _compact(value)
    if not isinstance(value, (dict, list)) or not value or lead + len(one) <= WIDTH:
        return one
    pad = " " * (indent + 1)
    if isinstance(value, dict):
        keys = [(_compact(k) + ": ", v) for k, v in value.items()]
    else:
        keys = [("", v) for v in value]
    items = [pad + k + _format(v, indent + 1, len(pad) + len(k)) for k, v in keys]
    open_, close = ("{", "}") if isinstance(value, dict) else ("[", "]")
    return open_ + "\n" + ",\n".join(items) + "\n" + " " * indent + close


def dumps(level):
    return _format(level, 0, 0) + "\n"


def write(path, level):
    Path(path).write_text(dumps(level), encoding="utf-8", newline="\n")


def main(patterns):
    for pattern in patterns:
        for name in sorted(glob.glob(pattern)):
            path = Path(name)
            level = json.loads(path.read_text(encoding="utf-8"))
            text = dumps(level)
            assert json.loads(text) == level, name
            path.write_text(text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main(sys.argv[1:])
