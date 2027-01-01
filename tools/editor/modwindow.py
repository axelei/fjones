"""The editor's mod window: the mod's description, files converted into it, and
its rules.ini."""

import re
import tempfile
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

import model
import modfiles

SECTIONS = ("monster", "weapon", "thing", "ammo", "levels")
HINTS = {"lob_damage": "low-high", "damage": "a number or low-high", "ammo": "used by a shot",
         "aim_error": "degrees", "splash": "blast strength", "drop": "a thing, or none"}


class ModWindow:
    def __init__(self, editor, folder=None):
        self.editor = editor
        self.folder = Path(folder) if folder else None
        self.files = []  # [path, kind, name]
        self.schema = model.rules_schema()
        top = self.window = tk.Toplevel(editor.root)
        top.geometry("820x600")
        bar = ttk.Frame(top, padding=6)
        bar.pack(fill="x")
        ttk.Button(bar, text="Mod folder...", command=self.choose_folder).pack(side="left")
        self.where = ttk.Label(bar, padding=(8, 0))
        self.where.pack(side="left")
        tabs = ttk.Notebook(top)
        tabs.pack(fill="both", expand=True)
        self.tabs = tabs
        self.build_about()
        self.build_files()
        self.build_rules()
        self.say = tk.StringVar()
        ttk.Label(top, textvariable=self.say, padding=6, anchor="w").pack(fill="x")
        self.show_folder()

    # --- the folder ------------------------------------------------------------

    def choose_folder(self):
        path = filedialog.askdirectory(parent=self.window, title="The mod's folder (mods/NAME beside the game)",
                                       mustexist=False)
        if path:
            self.folder = Path(path)
            self.show_folder()

    def need_folder(self):
        if not self.folder:
            self.choose_folder()
        return self.folder is not None

    def show_folder(self):
        self.window.title(f"Mod: {self.folder.name if self.folder else 'no folder yet'}")
        self.where.configure(text=str(self.folder) if self.folder else "choose where the mod goes")
        ini = modfiles.Ini(self.folder / "mod.ini") if self.folder else None
        for key, var in self.about.items():
            var.set(ini.get("", key) if ini else "")
        self.show_rules()

    # --- about -----------------------------------------------------------------

    def build_about(self):
        page = ttk.Frame(self.tabs, padding=10)
        self.tabs.add(page, text="About")
        self.about = {}
        for row, key in enumerate(("name", "author", "description")):
            ttk.Label(page, text=key).grid(row=row, column=0, sticky="w", padx=(0, 8), pady=3)
            self.about[key] = tk.StringVar()
            ttk.Entry(page, textvariable=self.about[key], width=70).grid(row=row, column=1, sticky="we", pady=3)
        ttk.Button(page, text="Save", command=self.save_about).grid(row=3, column=1, sticky="e", pady=8)

    def save_about(self):
        if not self.need_folder():
            return
        texts = {k: v.get().strip() for k, v in self.about.items()}
        ini = modfiles.Ini(self.folder / "mod.ini")
        for key, value in texts.items():
            ini.set("", key, value)
        ini.save()
        self.say.set("mod.ini saved")

    # --- files -----------------------------------------------------------------

    def build_files(self):
        page = ttk.Frame(self.tabs, padding=6)
        self.tabs.add(page, text="Files")
        bar = ttk.Frame(page)
        bar.pack(fill="x")
        for text, command in (("Add files...", self.add_files), ("Remove", self.remove_file),
                              ("Convert into the mod", self.convert)):
            ttk.Button(bar, text=text, command=command).pack(side="left", padx=(0, 4))
        level = ttk.Frame(page)
        level.pack(fill="x", pady=4)
        ttk.Button(level, text="Put the level being edited in the mod as level",
                   command=self.add_level).pack(side="left")
        self.number = tk.StringVar(value="1")
        ttk.Spinbox(level, from_=1, to=99, width=4, textvariable=self.number).pack(side="left", padx=6)

        self.list = ttk.Treeview(page, columns=("kind", "name"), height=9, selectmode="browse")
        self.list.heading("#0", text="file")
        self.list.heading("kind", text="what it is")
        self.list.heading("name", text="name in the game")
        self.list.column("#0", width=360)
        self.list.pack(fill="both", expand=True, pady=4)
        self.list.bind("<<TreeviewSelect>>", lambda e: self.show_file())

        edit = ttk.Frame(page)
        edit.pack(fill="x")
        self.kind, self.name = tk.StringVar(), tk.StringVar()
        ttk.Label(edit, text="what it is").pack(side="left")
        box = ttk.Combobox(edit, textvariable=self.kind, values=list(modfiles.KINDS), state="readonly", width=20)
        box.pack(side="left", padx=6)
        box.bind("<<ComboboxSelected>>", lambda e: self.change_file())
        ttk.Label(edit, text="name (up to 8 letters)").pack(side="left")
        entry = ttk.Entry(edit, textvariable=self.name, width=14)
        entry.pack(side="left", padx=6)
        entry.bind("<KeyRelease>", lambda e: self.change_file())
        self.log = tk.Text(page, height=7, wrap="word")
        self.log.pack(fill="x", pady=(6, 0))
        self.log.insert("end", "A file with the name of one of the game's replaces it. Textures: sizes that are "
                        "powers of two, up to 256 high. Floors: 64x64. Sounds: PCM WAV. Music: MIDI.")

    def add_files(self):
        paths = filedialog.askopenfilenames(parent=self.window, filetypes=[
            ("What can go in a mod", "*.png *.wav *.mid *.midi *.json *.ini"), ("All files", "*.*")])
        self.add(paths)

    def add(self, paths):
        for path in paths:
            kind = modfiles.guess_kind(path)
            if kind:
                self.files.append([path, kind, Path(path).stem.lower()])
            else:
                self.say.set(f"{Path(path).name}: not something the game loads")
        self.show_files()

    def show_files(self):
        self.list.delete(*self.list.get_children())
        for i, (path, kind, name) in enumerate(self.files):
            self.list.insert("", "end", iid=str(i), text=path, values=(kind, name))

    def selected_file(self):
        chosen = self.list.selection()
        return int(chosen[0]) if chosen else None

    def show_file(self):
        i = self.selected_file()
        if i is not None:
            self.kind.set(self.files[i][1])
            self.name.set(self.files[i][2])

    def change_file(self):
        i = self.selected_file()
        if i is not None:
            self.files[i][1:] = self.kind.get(), self.name.get().strip().lower()
            self.list.item(str(i), values=self.files[i][1:])

    def remove_file(self):
        i = self.selected_file()
        if i is not None:
            del self.files[i]
            self.show_files()

    def converted(self, files):
        good, said = modfiles.convert(files, self.folder)
        self.log.delete("1.0", "end")
        self.log.insert("end", said)
        self.say.set("done" if good else "some files could not be converted (see above)")
        return good

    def convert(self):
        if self.files and self.need_folder() and self.converted(self.files):
            self.files = []
            self.show_files()

    def add_level(self):
        if not self.need_folder() or not self.number.get().isdigit():
            return
        n = int(self.number.get())
        with tempfile.TemporaryDirectory() as work:
            level = Path(work) / "level.json"
            model.mapfmt.write(level, self.editor.level.data)
            if self.converted([(level, "level", f"level{n:02d}")]) and n > 32:
                self.say.set(f"done - set Rules > levels > count to {n} at least, and add every level from 33 to it")

    # --- rules -----------------------------------------------------------------

    def build_rules(self):
        page = ttk.Frame(self.tabs, padding=6)
        self.tabs.add(page, text="Rules")
        bar = ttk.Frame(page)
        bar.pack(fill="x")
        self.section, self.item = tk.StringVar(value="monster"), tk.StringVar()
        box = ttk.Combobox(bar, textvariable=self.section, values=SECTIONS, state="readonly", width=10)
        box.pack(side="left")
        box.bind("<<ComboboxSelected>>", lambda e: self.show_rules(new_section=True))
        self.items = ttk.Combobox(bar, textvariable=self.item, state="readonly", width=18)
        self.items.pack(side="left", padx=6)
        self.items.bind("<<ComboboxSelected>>", lambda e: self.show_rules())
        ttk.Button(bar, text="Save", command=self.save_rules).pack(side="right")
        ttk.Label(page, text="Only what is filled in changes; in grey, the game's own value.",
                  padding=(0, 4)).pack(anchor="w")
        self.form = ttk.Frame(page)
        self.form.pack(fill="both", expand=True)
        self.rules = None
        self.entries = {}  # (section, key) -> (variable, the game's value)

    def rule_rows(self):
        """(section in the file, [(key, the game's value)])"""
        section, item = self.section.get(), self.item.get()
        if section == "ammo":
            return "ammo", list(self.schema["ammo"][""].items())
        if section == "levels":
            rows = [("count", 32)]
            if item:
                n = int(item)
                rows += [(f"level{n}", "the map's name"), (f"weather{n}", "clear, rain or snow")]
            return "levels", rows
        return f"{section} {item}", list(self.schema[section][item].items())

    def keep_entries(self):
        """What was typed in the form goes into the rules in memory."""
        for (section, key), (var, default) in self.entries.items():
            value = var.get().strip()
            wrong = value and modfiles.check_value(default, value)
            if wrong:
                self.say.set(f"[{section}] {key}: {wrong}")
            elif value != self.rules.get(section, key):
                self.rules.set(section, key, value)

    def show_rules(self, new_section=False):
        path = self.folder / "rules.ini" if self.folder else None
        if self.rules is not None and self.entries:
            self.keep_entries()
        if path and self.rules is not None and self.rules.path == Path("rules.ini") and not path.exists():
            self.rules.path = path  # what was filled in before there was a folder
        if self.rules is None or (path and self.rules.path != path):
            self.rules = modfiles.Ini(path or "rules.ini", heading=["version = 1"])
        section = self.section.get()
        names = [] if section == "ammo" else [str(n) for n in range(1, 100)] if section == "levels" \
            else sorted(self.schema[section])
        self.items.configure(values=names, state="disabled" if section == "ammo" else "readonly")
        if new_section or (names and self.item.get() not in names):
            self.item.set(names[0] if names else "")
        for child in self.form.winfo_children():
            child.destroy()
        self.entries = {}
        where, rows = self.rule_rows()
        for row, (key, default) in enumerate(rows):
            ttk.Label(self.form, text=key).grid(row=row, column=0, sticky="w", padx=(0, 10), pady=2)
            var = tk.StringVar(value=self.rules.get(where, key))
            if key == "drop":
                choices = [""] + ["none"] + sorted(n for n, k in self.schema["thing"].items() if "amount" in k)
                ttk.Combobox(self.form, textvariable=var, values=choices, width=22).grid(row=row, column=1, sticky="w")
            else:
                ttk.Entry(self.form, textvariable=var, width=25).grid(row=row, column=1, sticky="w")
            hint = HINTS.get(re.sub(r"\d+$", "", key), "")
            ttk.Label(self.form, text=f"{default}   {hint}", foreground="#777").grid(row=row, column=2, sticky="w", padx=10)
            self.entries[where, key] = var, default

    def save_rules(self):
        typed = {k: var.get() for k, (var, _) in self.entries.items()}
        if not self.need_folder():
            return
        self.say.set("")
        if self.rules.path != self.folder / "rules.ini":  # the folder was just chosen
            self.rules = modfiles.Ini(self.folder / "rules.ini", heading=["version = 1"])
        for key, value in typed.items():
            self.entries[key][0].set(value)
        self.keep_entries()
        if self.say.get():
            return
        self.rules.save()
        self.say.set("rules.ini saved")
