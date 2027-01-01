"""Making a mod, without any window: converting files (with tools/mkmod.py) and
changing rules.ini and mod.ini without losing what is written in them."""

import contextlib
import io
import re
import shutil
import struct
import tempfile
from pathlib import Path

import model

# what a file can be: (folder of the sources, extensions)
KINDS = {
    "wall texture": ("textures", (".png",)),
    "floor or ceiling": ("flats", (".png",)),
    "sprite or decal": ("sprites", (".png",)),
    "status bar picture": ("hud", (".png",)),
    "full-screen picture": ("gfx", (".png",)),
    "sound effect": ("sounds", (".wav",)),
    "music": ("music", (".mid", ".midi")),
    "level": ("maps", (".json",)),
    "text of a language": ("lang", (".ini",)),
    "palette": ("", (".pal",)),
    "font (a folder)": ("fonts", ()),
}


def guess_kind(path):
    """By the folder it is in, else by what it looks like."""
    path = Path(path)
    ext, folder = path.suffix.lower(), path.parent.name.lower()
    fits = [k for k, (_, exts) in KINDS.items() if ext in exts]
    if not fits:
        return None
    for kind in fits:
        if KINDS[kind][0] == folder:
            return kind
    if ext == ".png":
        head = path.read_bytes()[16:24]
        width, height = struct.unpack(">II", head) if len(head) == 8 else (0, 0)
        if (width, height) == (64, 64):
            return "floor or ceiling"
        square = all(n and n & (n - 1) == 0 for n in (width, height))
        return "wall texture" if square and height <= 256 else "sprite or decal"
    return fits[0]


def convert(files, mod):
    """[(path, kind, name)] into the mod folder. Returns (all went well, what was said)."""
    import mkmod
    said = io.StringIO()
    with tempfile.TemporaryDirectory() as work:
        for path, kind, name in files:
            folder = Path(work) / KINDS[kind][0]
            folder.mkdir(exist_ok=True)
            if Path(path).is_dir():
                shutil.copytree(path, folder / name)
            elif kind == "palette":
                if Path(path).stat().st_size != 768:
                    return False, f"{path}: a palette is 768 bytes (256 colours of red, green and blue)"
                shutil.copyfile(path, folder / "palette.pal")
                # the light tables have to go with the colours
                shutil.copyfile(model.DATA / "colormap.cmap", folder / "colormap.cmap")
            else:
                shutil.copyfile(path, folder / (name + Path(path).suffix.lower()))
        own = Path(mod) / "palette.pal"  # pictures are fitted to the mod's colours, if it has its own
        if own.is_file() and not (Path(work) / "palette.pal").exists():
            shutil.copyfile(own, Path(work) / "palette.pal")
        with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
            try:
                failed = mkmod.main(["mkmod", work, str(mod), "--data", str(model.DATA)])
            except SystemExit as stop:
                print(stop.code)
                failed = 1
    return not failed, said.getvalue().replace(str(work), "").strip()


class Ini:
    """"key = value" lines under [section]s: only the lines changed are touched."""

    def __init__(self, path, heading=()):
        self.path = Path(path)
        try:
            self.lines = self.path.read_text(encoding="utf-8").splitlines()
        except OSError:
            self.lines = list(heading)

    def find(self, section, key):
        """(line of the key or None, line after the section's last, or None without it)"""
        at = ""
        found, end = None, 0 if section == "" else None
        for i, line in enumerate(self.lines):
            text = re.split(r"[#;]", line)[0].strip()
            if text.startswith("["):
                at = text[1:].split("]")[0].strip()
                if at == section:
                    end = i + 1
                continue
            if at != section or "=" not in text:
                continue
            end = i + 1
            if text.split("=", 1)[0].strip() == key:
                found = i
        return found, end

    def get(self, section, key):
        found, _ = self.find(section, key)
        if found is None:
            return ""
        return re.split(r"[#;]", self.lines[found].split("=", 1)[1])[0].strip()

    def set(self, section, key, value):
        """A blank value takes the line away."""
        found, end = self.find(section, key)
        if found is not None:
            comment = re.search(r"\s+[#;].*$", self.lines[found])
            if value:
                self.lines[found] = f"{key} = {value}{comment.group() if comment else ''}"
            else:
                del self.lines[found]
        elif value:
            if end is None:
                self.lines += ([""] if self.lines else []) + [f"[{section}]"]
                end = len(self.lines)
            self.lines.insert(end, f"{key} = {value}")

    def save(self):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self.path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")


def check_value(default, value):
    """None if the game would take `value` where `default` is its own, else what is wrong."""
    if isinstance(default, int):
        return None if value.isdigit() else "a whole number is needed"
    if re.fullmatch(r"\d+-\d+", str(default)):
        return None if re.fullmatch(r"\d+(\s*-\s*\d+)?", value) else "a number, or low-high, is needed"
    return None
