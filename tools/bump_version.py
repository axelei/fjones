#!/usr/bin/env python3
"""Sets the game's version everywhere it is written down.

    python tools/bump_version.py 0.4.0

The version lives in CMakeLists.txt (project VERSION); the Vita's version (00.30)
and the Android version code (30) are worked out from it by their own build
files, so they follow. This also updates the examples in docs/BUILDING.md. It does
not make the git tag: release builds show the tag (see "Releases" in docs/BUILDING.md),
so after this commit, tag it: git tag 0.4.0
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def sub(path, pattern, repl, count=1):
    text = path.read_bytes().decode("utf-8")
    new, n = re.subn(pattern, repl, text, count=count)
    if n < 1:
        sys.exit(f"{path.relative_to(ROOT)}: nothing matched {pattern!r}")
    path.write_bytes(new.encode("utf-8"))
    print(f"updated {path.relative_to(ROOT)}")


def main():
    if len(sys.argv) != 2 or not re.fullmatch(r"\d+\.\d+\.\d+", sys.argv[1]):
        sys.exit(__doc__)
    v = sys.argv[1]
    sub(ROOT / "CMakeLists.txt", r"(project\(fjones VERSION )\d+\.\d+\.\d+", rf"\g<1>{v}")
    readme = ROOT / "docs" / "BUILDING.md" # (where the release steps are)
    sub(readme, r"git tag \d+\.\d+\.\d+", f"git tag {v}")
    sub(readme, r"git push origin \d+\.\d+\.\d+", f"git push origin {v}")
    sub(readme, r"so `v\d+\.\d+\.\d+` shows as \d+\.\d+\.\d+", f"so `v{v}` shows as {v}")
    print(f"version is now {v}: commit, then tag it with: git tag {v}")


if __name__ == "__main__":
    main()
