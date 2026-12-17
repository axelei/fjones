#!/usr/bin/env python3
"""Self-test of the lock-in check (reach.Map.lock_ins) on a tiny level:

    E (exit) -- C (start, with the button of door D) -- D (a remote door) -- R (a dead end)

A line between D and R that closes D for good shuts the player in R: they can't reach the
button from there. Without the line, or with a way to open D again from R, they can't be.
Run: python tools/levelgen/test_lockin.py
"""

import copy
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import reach  # noqa: E402


def box(x0, x1, **extra):
    s = {"floor": 0, "ceil": 128, "floortex": "floor1", "ceiltex": "ceil1", "light": 160,
         "poly": [[x0, 0], [x1, 0], [x1, 128], [x0, 128]]}
    s.update(extra)
    return s


def level(close_line=True, reopen_in_r=False):
    e, c = box(0, 128), box(128, 384)
    d = box(384, 400, type="door", remote=True, tag=5)
    r = box(400, 528)
    c["poly"][2].append({"button": 5})                    # the button, on C's north wall
    if close_line:
        r["poly"][3].append({"walk": 5, "action": "door_close"})   # R's west edge
    if reopen_in_r:
        r["poly"][1].append({"button": 5})                # a button on R's south wall
    return {"sectors": [e, c, d, r],
            "things": [{"type": "player", "x": 256, "y": 64}, {"type": "exit", "x": 64, "y": 64}]}


def shut_in(lv):
    M = reach.Map(lv)
    start = M.sector_at(256, 64)
    exits = [M.sector_at(64, 64)]
    return M.lock_ins(start, (), exits)


def main():
    assert shut_in(level(close_line=True)), "a door closed for good behind the player was not found"
    assert not shut_in(level(close_line=False)), "no closing line: nothing to find"
    assert not shut_in(level(close_line=True, reopen_in_r=True)), "a button on the far side reopens it"
    print("lock-in check: ok")


if __name__ == "__main__":
    main()
