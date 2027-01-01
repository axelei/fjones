#!/usr/bin/env python3
"""The level editor: draws and changes the game's levels (data/maps/*.json).

    python tools/editor/editor.py [LEVEL.json]

Python 3 and its own window toolkit, nothing to install. See README.md here.
"""

import json
import math
import os
import subprocess
import sys
import tempfile
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import autosave  # noqa: E402
import model  # noqa: E402
import test  # noqa: E402
from modwindow import ModWindow  # noqa: E402
from features import DRAGGED, Features  # noqa: E402
from more import LINE_KEYS, More  # noqa: E402
import ops  # noqa: E402
from model import DATA, Level, set_key, xy  # noqa: E402
BACKGROUND, SOLID, SHARED, PICKED = "#15161a", "#f0f0f0", "#6a6e78", "#ffb000"
GRIDS = (1, 2, 4, 8, 16, 32, 64, 128)
SELECT, DRAW, THING = "select", "draw", "thing"


def actions():
    import mapbuild
    return [a + fast for a in mapbuild.ACTIONS[1:] for fast in ("", "_fast")]


TEXTURES = model.picture_names("textures")
FLATS = model.picture_names("flats")
MIDS = model.picture_names("sprites", "mid*.png")
DECALS = model.decal_names()
THINGS = model.thing_table()

# What each form shows: key -> "int", "bool", "text" (of any kind, as JSON) or a list to choose from.
SECTOR_KEYS = {
    "floor": "int", "ceil": "int", "floortex": FLATS, "ceiltex": ["sky"] + FLATS, "light": "int",
    "wall": TEXTURES, "upper": TEXTURES, "lower": TEXTURES, "type": ["door", "lift", "floor", "ceiling"],
    "tag": "int", "to": "int", "low": "int", "lock": ["red", "yellow", "blue"], "remote": "bool", "secret": "bool",
    "hidden": "bool", "breakable": "bool", "closet": "bool", "cycle": "bool", "sound": "int", "damage": "int",
    "water": "int", "effect": ["blink", "strobe_fast", "strobe_slow", "sync_slow", "sync_fast", "fire"],
    "pulse": "int", "friction": "int", "wind": "text", "current": "text", "scroll": "text", "sky": TEXTURES,
    "endhurt": "bool", "close30": "bool", "open300": "bool"}
WALL_KEYS = {
    "tex": TEXTURES, "upper": TEXTURES, "lower": TEXTURES, "mid": MIDS, "xoff": "int", "yoff": "int",
    "unpeg_upper": "bool", "unpeg_lower": "bool", "block": "bool", "blockmonsters": "bool", "switch": "int",
    "button": "int", "walk": "int", "rewalk": "int", "shoot": "int", "teleport": "int", "monsterteleport": "int",
    "monsterteleport_once": "int", "tolines": "int", "linetag": "int",
    "reversed": "bool", "monsters": ["once", "again"], "action": actions(),
    "lock": ["red", "yellow", "blue"], "decal": DECALS, "x": "int", "z": "int", "decals": "text",
    "scroll": "text", "silent": "bool", "illusory": "bool", "translucent": "bool", "soundblock": "bool",
    "secretline": "bool", "nomap": "bool", "premapped": "bool"}
# shown without asking for more (the others too, once set)
COMMON = {"floor", "ceil", "floortex", "ceiltex", "light", "wall", "upper", "lower", "type", "tag", "lock", "secret",
          "tex", "mid", "xoff", "yoff", "switch", "button", "walk", "action", "x", "y", "angle", "deaf"}
MODES = (("Select (1)", "select"), ("Room (2)", "draw"), ("Things (3)", "thing"), ("Rectangle (4)", "rect"),
         ("Circle (5)", "circle"), ("Door (6)", "door"), ("Stairs (7)", "stairs"), ("Secret (8)", "secret"),
         ("Cut (9)", "cut"), ("Line (0)", "line"), ("Bots (B)", "bots"))
THING_KEYS = {"type": sorted(THINGS), "x": "int", "y": "int", "angle": "int", "tag": "int", "deaf": "bool"}
REQUIRED = {"floor", "ceil", "x", "y", "type_of_thing"}


class Editor(More, Features):
    def __init__(self, root, path=None):
        self.root = root
        self.level = Level()
        self.mode = SELECT
        self.grid, self.zoom, self.center = 32, 0.5, (0.0, 0.0)
        self.selected = None  # ("sector", i) ("wall", (s, l, i)) ("vertex", (x, y)) ("thing", i) ("line", i)
        self.drawing = []
        self.drag = None
        self.mouse = (0, 0)
        self.new_thing = "zombie"
        self.pictures, self.colors = {}, {}
        self.playing = None
        self.sides, self.steps, self.rise = 16, 8, 16
        self.things_table = THINGS
        self.box = None  # (from, to) of a selection being dragged out
        self.build_window()
        mod = model.setting("mod")
        if mod and Path(mod).is_dir():
            self.use_mod(mod, False)
        if path:
            self.open(path)
        else:
            self.refresh()
            self.root.after(300, self.recover)
        self.root.after(1000 * autosave.SECONDS, self.autosave_tick)

    # --- window ----------------------------------------------------------------

    def build_window(self):
        r = self.root
        r.geometry("1280x800")
        menu = tk.Menu(r)
        self.heights = tk.BooleanVar(value=False)
        for title, items in (
                ("File", (("New", "Ctrl+N", self.new), ("Open...", "Ctrl+O", self.open),
                          ("Save", "Ctrl+S", self.save), ("Save as...", "", lambda: self.save(ask=True)))),
                ("Edit", (("Undo", "Ctrl+Z", lambda: self.history(True)),
                          ("Redo", "Ctrl+Y", lambda: self.history(False)), ("Delete", "Del", self.delete),
                          ("Copy", "Ctrl+C", self.copy), ("Paste", "Ctrl+V", self.paste),
                          ("Join two rooms", "J", self.join_rooms),
                          (ops.TURNS["rotate"], "R", lambda: self.turn("rotate")),
                          (ops.TURNS["mirror"], "M", lambda: self.turn("mirror")),
                          (ops.TURNS["flip"], "F", lambda: self.turn("flip")))),
                ("View", (("3D view from the mouse", "F3", self.view_3d),)),
                ("Level", (("Properties", "", self.level_properties), ("Look for problems", "F4", self.check),
                           ("Play", "F5", self.play), ("Play from the mouse", "F6", self.play_here),
                           ("Make the bots' waypoints", "", self.make_bots),
                           ("Where is the game?", "", self.choose_game))),
                ("Mod", (("Convert files, rules...", "", self.mod_window),
                         ("Use a mod's pictures...", "", self.choose_mod),
                         ("Use the game's pictures only", "", lambda: self.use_mod(None))))):
            sub = tk.Menu(menu, tearoff=False)
            for label, key, command in items:
                sub.add_command(label=label, accelerator=key, command=command)
            if title == "View":
                sub.add_checkbutton(label="Floor and ceiling heights", accelerator="H", variable=self.heights,
                                    command=self.redraw)
            menu.add_cascade(label=title, menu=sub)
        r.config(menu=menu)

        bar = ttk.Frame(r, padding=3)
        bar.pack(side="top", fill="x")
        self.mode_var = tk.StringVar(value=SELECT)
        for text, mode in MODES:
            ttk.Radiobutton(bar, text=text, value=mode, variable=self.mode_var, style="Toolbutton",
                            command=lambda: self.set_mode(self.mode_var.get())).pack(side="left", padx=2)
        ttk.Label(bar, text="  Grid").pack(side="left")
        self.grid_var = tk.StringVar(value=str(self.grid))
        box = ttk.Combobox(bar, textvariable=self.grid_var, values=[str(g) for g in GRIDS], width=4, state="readonly")
        box.pack(side="left", padx=3)
        box.bind("<<ComboboxSelected>>", lambda e: self.set_grid(int(self.grid_var.get())))
        ttk.Button(bar, text="Play (F5)", command=self.play).pack(side="right")
        ttk.Button(bar, text="Save", command=self.save).pack(side="right", padx=4)

        self.status = tk.StringVar()
        ttk.Label(r, textvariable=self.status, anchor="w", padding=3).pack(side="bottom", fill="x")

        side = ttk.Frame(r, width=330)
        side.pack(side="right", fill="y")
        side.pack_propagate(False)
        self.title = ttk.Label(side, font=("", 11, "bold"), padding=(6, 6))
        self.title.pack(side="top", anchor="w")
        self.more = tk.BooleanVar(value=False)
        ttk.Checkbutton(side, text="All settings", variable=self.more, command=self.refresh).pack(side="top", anchor="w", padx=6)
        self.preview = ttk.Label(side)
        self.preview.pack(side="bottom", pady=6)
        holder = tk.Canvas(side, highlightthickness=0, width=310)
        scroll = ttk.Scrollbar(side, orient="vertical", command=holder.yview)
        self.form = ttk.Frame(holder, padding=4)
        self.form.bind("<Configure>", lambda e: holder.configure(scrollregion=holder.bbox("all")))
        holder.create_window((0, 0), window=self.form, anchor="nw")
        holder.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        holder.pack(side="left", fill="both", expand=True)
        self.holder = holder
        side.bind_all("<MouseWheel>", self.wheel)

        c = self.canvas = tk.Canvas(r, background=BACKGROUND, highlightthickness=0, cursor="crosshair")
        c.pack(side="left", fill="both", expand=True)
        c.bind("<Configure>", lambda e: self.redraw())
        c.bind("<Button-1>", self.press)
        c.bind("<B1-Motion>", self.motion)
        c.bind("<ButtonRelease-1>", self.release)
        c.bind("<Double-Button-1>", self.double)
        c.bind("<Motion>", self.hover)
        for button in ("2", "3"):
            c.bind(f"<Button-{button}>", self.pan_start)
            c.bind(f"<B{button}-Motion>", self.pan)
            c.bind(f"<ButtonRelease-{button}>", self.pan_end)

        keys = {"<Control-n>": self.new, "<Control-o>": self.open, "<Control-s>": self.save,
                "<Control-z>": lambda: self.history(True), "<Control-y>": lambda: self.history(False),
                "<F3>": self.view_3d, "<F4>": self.check, "<F5>": self.play, "<F6>": self.play_here}
        for key, command in keys.items():
            r.bind(key, lambda e, f=command: f())
        plain = {"1": lambda: self.set_mode(SELECT), "2": lambda: self.set_mode(DRAW),
                 "3": lambda: self.set_mode(THING), "<Delete>": self.delete, "<Escape>": self.escape,
                 "4": lambda: self.set_mode("rect"), "5": lambda: self.set_mode("circle"),
                 "6": lambda: self.set_mode("door"), "7": lambda: self.set_mode("stairs"),
                 "<Control-c>": self.copy, "<Control-v>": self.paste,
                 "8": lambda: self.set_mode("secret"), "9": lambda: self.set_mode("cut"),
                 "0": lambda: self.set_mode("line"), "b": lambda: self.set_mode("bots"),
                 "j": self.join_rooms, "r": lambda: self.turn("rotate"), "m": lambda: self.turn("mirror"),
                 "f": lambda: self.turn("flip"),
                 "h": lambda: (self.heights.set(not self.heights.get()), self.redraw()),
                 "<Return>": self.close_room, "<BackSpace>": self.undo_corner,
                 "bracketleft": lambda: self.set_grid(GRIDS[max(0, GRIDS.index(self.grid) - 1)]),
                 "bracketright": lambda: self.set_grid(GRIDS[min(len(GRIDS) - 1, GRIDS.index(self.grid) + 1)])}
        for key, command in plain.items():
            sequence = key if key.startswith("<") else f"<Key-{key}>" if key.startswith("bracket") else key
            c.bind(sequence, lambda e, f=command: f())
        r.protocol("WM_DELETE_WINDOW", self.quit)
        c.focus_set()

    # --- coordinates -----------------------------------------------------------

    def screen(self, p):
        w, h = self.canvas.winfo_width(), self.canvas.winfo_height()
        return ((p[0] - self.center[0]) * self.zoom + w / 2, (self.center[1] - p[1]) * self.zoom + h / 2)

    def world(self, x, y):
        w, h = self.canvas.winfo_width(), self.canvas.winfo_height()
        return ((x - w / 2) / self.zoom + self.center[0], self.center[1] - (y - h / 2) / self.zoom)

    def snap(self, p):
        return (int(round(p[0] / self.grid)) * self.grid, int(round(p[1] / self.grid)) * self.grid)

    def corner(self, p):
        """An existing corner if one is near, else the grid."""
        return self.level.vertex_at(p, 8 / self.zoom) or self.snap(p)

    # --- drawing ---------------------------------------------------------------

    def picture(self, folder, name, factor=1):
        key = folder, name, factor
        if key not in self.pictures:
            path = model.picture_file(folder, name)
            image = tk.PhotoImage(file=str(path)) if path.exists() else None
            self.pictures[key] = image.subsample(factor) if image and factor > 1 else image
        return self.pictures[key]

    def floor_color(self, name, light):
        if name not in self.colors:
            image = self.picture("flats", name)
            total, n = [0, 0, 0], 0
            if image:
                for x in range(0, image.width(), 4):
                    for y in range(0, image.height(), 4):
                        total = [t + c for t, c in zip(total, image.get(x, y))]
                        n += 1
            self.colors[name] = [t / n for t in total] if n else [96, 96, 96]
        k = 0.25 + 0.75 * max(0, min(255, light)) / 255
        return "#%02x%02x%02x" % tuple(int(c * k) for c in self.colors[name])

    def redraw(self):
        c, data = self.canvas, self.level.data
        c.delete("all")
        w, h = c.winfo_width(), c.winfo_height()
        step = self.grid
        while step * self.zoom < 8:
            step *= 2
        left, top = self.world(0, 0)
        right, bottom = self.world(w, h)

        def flat(points):
            return [v for p in points for v in self.screen(p)]

        defaults = data.get("defaults", {})
        order = sorted(range(len(data["sectors"])), key=lambda i: -model.area(data["sectors"][i]["poly"]))
        for si in order:
            s = data["sectors"][si]
            color = self.floor_color(s.get("floortex", defaults.get("floortex", "floor1")),
                                     s.get("light", defaults.get("light", 160)))
            c.create_polygon(flat(s["poly"]), fill=color, outline="")
            for hole in s.get("holes", []):
                c.create_polygon(flat(model.loop_of(hole)), fill=BACKGROUND, outline="")

        for k in range(math.floor(left / step), math.ceil(right / step) + 1):
            x = self.screen((k * step, 0))[0]
            c.create_line(x, 0, x, h, fill="#3a3d46" if k == 0 else "#26282f", dash=() if k == 0 else (1, 3))
        for k in range(math.floor(bottom / step), math.ceil(top / step) + 1):
            y = self.screen((0, k * step))[1]
            c.create_line(0, y, w, y, fill="#3a3d46" if k == 0 else "#26282f", dash=() if k == 0 else (1, 3))

        seen = {}
        for si, li, i, a, b in self.level.edges():
            seen.setdefault(frozenset((xy(a), xy(b))), []).append((a, b))
        for found in seen.values():
            a, b = found[0]
            attributes = {k for p, _ in found if len(p) > 2 for k in p[2]}
            special = attributes & {"switch", "button", "walk", "rewalk", "shoot", "teleport", "monsterteleport"}
            color = "#40c0ff" if special else SHARED if len(found) > 1 else SOLID
            c.create_line(*self.screen(a), *self.screen(b), fill=color)
        for line in data.get("lines", []):
            c.create_line(*self.screen(line["a"]), *self.screen(line["b"]), fill="#c060ff", dash=(4, 2))

        if self.zoom >= 0.35:
            for point in {xy(a) for _, _, _, a, _ in self.level.edges()}:
                x, y = self.screen(point)
                c.create_rectangle(x - 2, y - 2, x + 2, y + 2, fill="#9aa0ac", outline="")

        factor = max(1, math.ceil(1 / self.zoom - 0.01))
        for i, t in enumerate(data["things"]):
            x, y = self.screen((t["x"], t["y"]))
            if not (-60 < x < w + 60 and -60 < y < h + 60):
                continue
            sprite, radius, _, monster = THINGS.get(t["type"], (None, 16, 0, False))
            picked = self.selected == ("thing", i)
            color = PICKED if picked else "#ff5050" if monster else "#50ff80" if "player" in t["type"] else "#d0c060"
            size = max(3, radius * self.zoom)
            c.create_oval(x - size, y - size, x + size, y + size, outline=color, width=2 if picked else 1)
            image = self.picture("sprites", sprite, factor) if sprite and self.zoom >= 0.2 else None
            if image:
                c.create_image(x, y, image=image)
            if monster or "player" in t["type"] or t["type"] == "teleportdest":
                angle = math.radians(t.get("angle", 0))
                c.create_line(x, y, x + math.cos(angle) * (size + 8), y - math.sin(angle) * (size + 8),
                              fill=color, arrow="last")
        self.draw_bots()
        self.draw_selection(flat)
        self.draw_links()
        self.draw_waypoints()
        self.draw_heights()
        self.draw_pencil()

    def draw_selection(self, flat):
        c, sel = self.canvas, self.selected
        if not sel:
            return
        kind, what = sel
        if kind == "many":
            for r in what[0]:
                c.create_polygon(flat(self.level.data["sectors"][r]["poly"]), fill="", outline=PICKED, width=2)
            for i in what[1]:
                x, y = self.screen((self.level.data["things"][i]["x"], self.level.data["things"][i]["y"]))
                c.create_rectangle(x - 10, y - 10, x + 10, y + 10, outline=PICKED, width=2)
        elif kind == "sector":
            for loop in self.level.loops(what):
                c.create_polygon(flat(loop), fill="", outline=PICKED, width=2)
        elif kind == "wall":
            si, li, i = what
            loop = self.level.loops(si)[li]
            a, b = loop[i], loop[(i + 1) % len(loop)]
            c.create_line(*self.screen(a), *self.screen(b), fill=PICKED, width=3)
            # a tick towards the room whose side of the wall this is
            mx, my = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
            length = math.hypot(b[0] - a[0], b[1] - a[1]) or 1
            nx, ny = (b[1] - a[1]) / length, (a[0] - b[0]) / length
            tick = 10 / self.zoom
            if not model.inside((mx + nx, my + ny), self.level.data["sectors"][si]["poly"]) ^ (li > 0):
                nx, ny = -nx, -ny
            c.create_line(*self.screen((mx, my)), *self.screen((mx + nx * tick, my + ny * tick)), fill=PICKED, width=2)
        elif kind == "vertex":
            x, y = self.screen(what)
            c.create_rectangle(x - 5, y - 5, x + 5, y + 5, outline=PICKED, width=2)
        elif kind == "line":
            line = self.level.data["lines"][what]
            c.create_line(*self.screen(line["a"]), *self.screen(line["b"]), fill=PICKED, width=3)

    def draw_pencil(self):
        c = self.canvas
        c.delete("pencil")
        if self.shape and self.shape[0] == "line":
            c.create_line(*self.screen(self.shape[1]), *self.screen(self.shape[2]), fill=PICKED, width=2,
                          dash=(4, 2), tags="pencil")
        elif self.shape:
            c.create_polygon([v for p in self.shape_points() for v in self.screen(p)], fill="", outline=PICKED,
                             dash=(4, 2), width=2, tags="pencil")
        if self.box:
            c.create_rectangle(*self.screen(self.box[0]), *self.screen(self.box[1]), outline="#80c0ff",
                               dash=(3, 3), tags="pencil")
        if self.mode not in (DRAW, "cut") or (self.mode == "cut" and not self.drawing):
            return
        cursor = self.corner(self.world(*self.mouse))
        points = self.drawing + [cursor]
        for a, b in zip(points, points[1:]):
            c.create_line(*self.screen(a), *self.screen(b), fill=PICKED, width=2, tags="pencil")
        for p in points:
            x, y = self.screen(p)
            c.create_oval(x - 3, y - 3, x + 3, y + 3, fill=PICKED, outline="", tags="pencil")

    # --- mouse -----------------------------------------------------------------

    def press(self, e):
        self.canvas.focus_set()
        p = self.world(e.x, e.y)
        if self.linking:
            self.finish_link(p)
            return
        if self.mode in DRAGGED:
            self.shape = (self.mode, self.snap(p), self.snap(p))
            return
        if self.mode == "cut":
            self.cut_click(p)
            return
        if self.mode == "bots":
            self.bots_press(p)
            return
        if self.mode == DRAW:
            corner = self.corner(p)
            if len(self.drawing) >= 3 and corner == self.drawing[0]:
                self.close_room()
            elif corner not in self.drawing:
                self.drawing.append(corner)
                self.draw_pencil()
            return
        reach = 7 / self.zoom
        thing = self.level.thing_at(p, THINGS, reach)
        if self.mode == THING and thing is None:
            self.level.remember()
            x, y = self.snap(p)
            self.level.data["things"].append({"type": self.new_thing, "x": x, "y": y})
            thing = len(self.level.data["things"]) - 1
        vertex = self.level.vertex_at(p, reach)
        lines = [i for i, l in enumerate(self.level.data.get("lines", [])) if model.distance(p, l["a"], l["b"]) <= reach]
        edge = self.level.edge_at(p, reach)
        sector = self.level.sector_at(p)
        before = self.level.snapshot()
        if self.mode == SELECT and e.state & 0x0001:  # Shift: add or take away
            if thing is None and sector is None:
                self.box = (p, p)
            else:
                self.toggle(thing, sector)
            return
        rooms, things = self.chosen()
        if self.selected and self.selected[0] == "many" and (thing in things or (thing is None and sector in rooms)):
            self.drag = {"from": self.snap(p), "before": before, "moved": False}
            return
        if thing is None and vertex is None and not lines and edge is None and sector is None and self.mode == SELECT:
            self.select(None)
            self.box = (p, p)  # from empty space: a box around several
            return
        if thing is not None:
            self.select(("thing", thing))
        elif vertex and self.mode == SELECT:
            self.select(("vertex", vertex))
        elif lines and self.mode == SELECT:
            self.select(("line", lines[0]))
        elif edge and self.mode == SELECT:
            self.select(("wall", edge))
        elif sector is not None and self.mode == SELECT:
            self.select(("sector", sector))
        else:
            self.select(None)
        if self.selected and self.selected[0] in ("thing", "vertex", "sector"):
            self.drag = {"from": self.snap(p), "before": before, "moved": False}

    def motion(self, e):
        self.hover(e)
        if self.mode == "bots":
            self.bots_motion(self.world(e.x, e.y))
            return
        if self.shape:
            self.shape = (self.shape[0], self.shape[1], self.snap(self.world(e.x, e.y)))
            self.draw_pencil()
            return
        if self.box:
            self.box = (self.box[0], self.world(e.x, e.y))
            self.draw_pencil()
            return
        if not self.drag:
            return
        now = self.snap(self.world(e.x, e.y))
        start = self.drag["from"]
        dx, dy = now[0] - start[0], now[1] - start[1]
        if not dx and not dy:
            return
        kind, what = self.selected
        if kind == "many":
            self.move_many(dx, dy)
        elif kind == "thing":
            t = self.level.data["things"][what]
            t["x"], t["y"] = now
        elif kind == "vertex":
            if what == now:
                return
            self.level.move_points({what: now})
            self.selected = ("vertex", now)
        else:  # a whole room, with whatever stands in it
            corners = {xy(p) for loop in self.level.loops(what) for p in loop}
            outline = self.level.data["sectors"][what]["poly"]
            for t in self.level.data["things"]:
                if model.inside((t["x"], t["y"]), outline):
                    t["x"], t["y"] = t["x"] + dx, t["y"] + dy
            self.level.move_points({p: (p[0] + dx, p[1] + dy) for p in corners})
        self.drag["from"] = now
        self.drag["moved"] = True
        self.redraw()

    def release(self, e):
        if self.mode == "bots":
            self.bots_release()
            return
        if self.shape:
            tool, a, b = self.shape
            if a != b:
                self.finish_shape()
            self.shape = None
            self.draw_pencil()
            return
        if self.box:
            a, b = self.box
            self.box = None
            if math.dist(a, b) * self.zoom > 4:
                self.box_chosen(a, b)
            self.draw_pencil()
            return
        if self.drag and self.drag["moved"]:
            self.level.remember(self.drag["before"])
            self.refresh()
        self.drag = None

    def double(self, e):
        """A new corner on the wall under the mouse."""
        if self.mode != SELECT:
            return
        p = self.world(e.x, e.y)
        edge = self.level.edge_at(p, 7 / self.zoom)
        if edge is None or self.level.vertex_at(p, 7 / self.zoom):
            return
        si, li, i = edge
        loop = self.level.loops(si)[li]
        a, b = loop[i], loop[(i + 1) % len(loop)]
        dx, dy = b[0] - a[0], b[1] - a[1]
        t = ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (dx * dx + dy * dy)
        step = max(1, math.gcd(dx, dy))  # only whole map units on the wall itself
        t = round(t * step) / step
        if 0 < t < 1:
            at = (int(a[0] + dx * t), int(a[1] + dy * t))
            self.level.remember()
            self.level.split_edge(edge, at)
            self.drag = None
            self.select(("vertex", at))

    def hover(self, e):
        self.mouse = (e.x, e.y)
        x, y = self.world(e.x, e.y)
        hints = {SELECT: "click: room, wall, corner or thing - Shift: several - double-click a wall: new corner - F6: play here",
                 DRAW: "click the corners - click the first one or press Enter to finish - Esc gives up",
                 THING: f"click to place: {self.new_thing}"}
        hints.update(rect="drag a rectangle", circle="drag from the middle outwards",
                     door="drag a rectangle in the gap between two rooms",
                     stairs="drag from the foot of the stairs to the top",
                     secret="drag across a gap, starting on the side the wall is seen from",
                     cut="click a wall, any corners on the way, then the wall where the cut ends",
                     line="drag a line inside a room", bots="the bots' waypoints - see the form")
        if not self.linking:
            self.status.set(f"{int(x)}, {int(y)}    {hints[self.mode]}")
        if self.mode in (DRAW, "cut"):
            self.draw_pencil()

    def pan_start(self, e):
        self.panning = (e.x, e.y)

    def pan(self, e):
        dx, dy = e.x - self.panning[0], e.y - self.panning[1]
        self.panning = (e.x, e.y)
        self.center = (self.center[0] - dx / self.zoom, self.center[1] + dy / self.zoom)
        self.canvas.move("all", dx, dy)

    def pan_end(self, e):
        self.redraw()

    def wheel(self, e):
        if e.widget is not self.canvas:
            if str(e.widget).startswith(str(self.holder)):
                self.holder.yview_scroll(-1 if e.delta > 0 else 1, "units")
            return
        before = self.world(e.x, e.y)
        self.zoom = max(0.05, min(8, self.zoom * (1.25 if e.delta > 0 else 0.8)))
        after = self.world(e.x, e.y)
        self.center = (self.center[0] + before[0] - after[0], self.center[1] + before[1] - after[1])
        self.redraw()

    # --- commands --------------------------------------------------------------

    def set_mode(self, mode):
        self.mode = mode
        self.mode_var.set(mode)
        self.drawing = []
        self.shape = self.linking = self.point = self.point_drag = None
        self.select(None)
        self.canvas.focus_set()

    def set_grid(self, grid):
        self.grid = grid
        self.grid_var.set(str(grid))
        self.redraw()
        self.canvas.focus_set()

    def escape(self):
        if self.mode == "bots" and self.point is not None:
            self.point = None
            self.refresh()
        elif self.linking:
            self.linking = None
            self.status.set("")
        elif self.drawing:
            self.drawing = []
            self.redraw()
        else:
            self.set_mode(SELECT)

    def undo_corner(self):
        if self.drawing:
            self.drawing.pop()
            self.draw_pencil()

    def close_room(self):
        if self.mode != DRAW or not self.drawing:
            return
        before = self.level.snapshot()
        try:
            made = self.level.add_sector(self.drawing)
        except ValueError as error:
            self.status.set(str(error))
            return
        self.level.remember(before)
        self.drawing = []
        self.mode = SELECT
        self.mode_var.set(SELECT)
        self.select(("sector", made))

    def delete(self):
        if self.mode == "bots":
            self.delete_point()
            return
        if not self.selected:
            return
        kind, what = self.selected
        before = self.level.snapshot()
        try:
            if kind == "many":
                self.delete_many()
            elif kind == "sector":
                self.level.delete_sector(what)
            elif kind == "vertex":
                self.level.delete_vertex(what)
            elif kind == "thing":
                del self.level.data["things"][what]
            elif kind == "line":
                del self.level.data["lines"][what]
            else:
                self.status.set("a wall goes with its corners or its room")
                return
        except ValueError as error:
            self.level.data = json.loads(before)
            self.status.set(str(error))
            return
        self.level.remember(before)
        self.select(None)

    def history(self, back):
        if self.level.step(back):
            self.drawing = []
            self.point = None
            self.select(None)

    # --- the form on the right -------------------------------------------------

    def select(self, selected):
        self.selected = selected
        self.refresh()

    def refresh(self):
        for child in self.form.winfo_children():
            child.destroy()
        self.preview.configure(image="")
        self.holder.yview_moveto(0)
        data, sel = self.level.data, self.selected
        name = self.level.path.name if self.level.path else "not saved yet"
        using = f" - with mod {model.MOD.name}" if model.MOD else ""
        self.root.title(f"{'* ' if self.level.changed() else ''}{data.get('name', '')} ({name}){using}"
                        " - Frankie Jones levels")
        if self.mode == "bots":
            self.bot_options()
        elif sel is None:
            if self.mode == THING:
                self.title.configure(text="New thing")
                self.row("type", THING_KEYS["type"], self.new_thing, self.choose_thing)
                self.show_picture("sprites", THINGS[self.new_thing][0])
            else:
                self.title.configure(text=f"{len(data['sectors'])} rooms, {len(data['things'])} things")
                self.shape_options()
        else:
            kind, what = sel
            if kind == "many":
                rooms, things = what
                self.title.configure(text=f"{len(rooms)} rooms, {len(things)} things")
                if rooms:  # a setting given here goes to every room chosen
                    chosen = [data["sectors"][r] for r in rooms]
                    shared = {k: v for k, v in chosen[0].items() if all(c.get(k) == v for c in chosen)}
                    shared.pop("poly", None)
                    shared.pop("holes", None)
                    self.fields(SECTOR_KEYS, shared, lambda k, v: [set_key(c, k, v) for c in chosen])
            elif kind == "sector":
                self.title.configure(text=f"Room {what}")
                s = data["sectors"][what]
                keys = dict(SECTOR_KEYS)
                COMMON.difference_update(("low",))
                if s.get("type") == "lift":
                    COMMON.add("low")
                if s.get("type") == "door":  # doors show their secret kinds without asking
                    COMMON.update(("breakable", "hidden", "remote"))
                else:
                    COMMON.difference_update(("breakable", "hidden", "remote"))
                usual = {"floortex": "floor1", "ceiltex": "ceil1", "wall": "concret1", "light": 160,
                         **data.get("defaults", {})}
                self.fields(keys, s, lambda k, v: set_key(s, k, v), usual)
                self.show_picture("flats", s.get("floortex", data.get("defaults", {}).get("floortex")))
            elif kind == "wall":
                self.title.configure(text="Wall (the side with the tick)")
                attributes = self.level.edge_attributes(what)
                self.link_buttons(what)
                room = {"wall": "concret1", **data.get("defaults", {}), **data["sectors"][what[0]]}
                self.fields(WALL_KEYS, attributes, lambda k, v: self.level.set_edge_attribute(what, k, v),
                            {"tex": room["wall"]})
                self.show_picture("textures", attributes.get("tex"))
            elif kind == "thing":
                t = data["things"][what]
                self.title.configure(text=f"Thing {what}")
                self.fields(THING_KEYS, t, lambda k, v: set_key(t, k, v))
                self.show_picture("sprites", THINGS.get(t["type"], (None,))[0])
            elif kind == "line":
                line = data["lines"][what]
                self.title.configure(text="Line inside a room")
                self.link_buttons(what)
                self.more.get() or COMMON.update(("block", "blockmonsters", "rewalk", "shoot", "teleport"))
                self.fields({k: WALL_KEYS[k] for k in LINE_KEYS}, line, lambda k, v: set_key(line, k, v))
                COMMON.difference_update(("block", "blockmonsters", "rewalk", "shoot", "teleport"))
            else:
                self.title.configure(text=f"Corner {what[0]}, {what[1]}")
        self.redraw()

    def show_picture(self, folder, name):
        image = self.picture(folder, name) if name else None
        if image and max(image.width(), image.height()) > 128:
            image = self.picture(folder, name, math.ceil(max(image.width(), image.height()) / 128))
        self.preview.configure(image=image or "")

    def fields(self, keys, values, put, usual=None):
        # what is set comes first, then what could be
        for key in sorted(keys, key=lambda k: k not in values):
            if key in values or (key in COMMON and not (keys is WALL_KEYS and key == "x")) or self.more.get():
                inherited = None if key in values else (usual or {}).get(key)
                self.row(key, keys[key], values.get(key), lambda v, k=key: self.change(put, k, v, k in values),
                         inherited)
        for key in values:
            if key not in keys and key not in ("poly", "holes", "a", "b"):
                self.row(key, "text", values[key], lambda v, k=key: self.change(put, k, v, True))

    def change(self, put, key, value, had):
        if value in (None, "") and (key in ("floor", "ceil", "x", "y") or (key == "type" and self.selected[0] == "thing")):
            self.refresh()
            return
        before = self.level.snapshot()
        put(key, value)
        if self.level.snapshot() != before:
            self.level.remember(before)
            self.root.after_idle(self.refresh)

    def choose_thing(self, value):
        if value in THINGS:
            self.new_thing = value
            self.root.after_idle(self.refresh)

    def row(self, key, kind, value, done, inherited=None):
        line = self.form.grid_size()[1]
        ttk.Label(self.form, text=key).grid(row=line, column=0, sticky="w", padx=(0, 6), pady=1)
        if inherited is not None:
            ttk.Label(self.form, text=f"({inherited})", foreground="#777").grid(row=line, column=3, sticky="w")
        if kind == "bool":
            var = tk.BooleanVar(value=bool(value))
            ttk.Checkbutton(self.form, variable=var, command=lambda: done(var.get())).grid(row=line, column=1, sticky="w")
            return
        shown = "" if value is None else value if isinstance(value, str) else json.dumps(value)
        var = tk.StringVar(value=shown)
        if isinstance(kind, list):
            widget = ttk.Combobox(self.form, textvariable=var, values=[""] + kind, width=15, height=20)
            seen = self.pictures_of(key, kind)
            if seen:
                ttk.Button(self.form, text="...", width=2, command=lambda: self.pick(
                    key, seen[0], seen[1], seen[2], done)).grid(row=line, column=2)
        else:
            widget = ttk.Entry(self.form, textvariable=var, width=18)
        widget.grid(row=line, column=1, sticky="we", pady=1)

        def apply(event=None):
            text = var.get().strip()
            if text == shown:
                return
            try:
                if not text:
                    result = None
                elif kind == "int":
                    result = int(text)
                elif kind == "text":
                    result = json.loads(text)
                else:
                    result = text
            except ValueError:
                self.status.set(f"{key}: {'a whole number' if kind == 'int' else 'JSON text'} is needed")
                return
            done(result)

        for event in ("<Return>", "<FocusOut>", "<<ComboboxSelected>>"):
            widget.bind(event, apply)

    def pictures_of(self, key, choices):
        """(names, folder, prefix) if the choices are pictures."""
        if choices is TEXTURES:
            return choices, "textures", ""
        if choices and choices[-1] in FLATS:
            return FLATS, "flats", ""
        if choices is DECALS:
            return choices, "sprites", "dc"
        if choices is MIDS:
            return choices, "sprites", ""
        return None

    def enlarged(self, image, factor):
        key = "big", str(image), factor
        if key not in self.pictures:
            self.pictures[key] = image.zoom(factor) if factor > 1 else image
        return self.pictures[key]

    def level_properties(self):
        data = self.level.data
        window = tk.Toplevel(self.root)
        window.title("Level properties")
        window.transient(self.root)
        defaults = data.get("defaults", {})
        rows = [("name", data.get("name", "")), ("sky", data.get("sky", ""))]
        rows += [(f"default {k}", defaults.get(k, "")) for k in ("wall", "floortex", "ceiltex", "light")]
        fields = {}
        for i, (label, value) in enumerate(rows):
            ttk.Label(window, text=label).grid(row=i, column=0, sticky="w", padx=8, pady=3)
            fields[label] = tk.StringVar(value=str(value))
            choices = {"sky": TEXTURES, "default wall": TEXTURES, "default floortex": FLATS,
                       "default ceiltex": ["sky"] + FLATS}.get(label)
            widget = (ttk.Combobox(window, textvariable=fields[label], values=choices, width=28) if choices
                      else ttk.Entry(window, textvariable=fields[label], width=31))
            widget.grid(row=i, column=1, padx=8, pady=3)

        def apply():
            before = self.level.snapshot()
            data["name"], data["sky"] = fields["name"].get()[:31], fields["sky"].get()
            made = data.setdefault("defaults", {})
            for key in ("wall", "floortex", "ceiltex", "light"):
                text = fields[f"default {key}"].get().strip()
                set_key(made, key, int(text) if key == "light" and text.isdigit() else text)
            if self.level.snapshot() != before:
                self.level.remember(before)
            window.destroy()
            self.refresh()

        ttk.Button(window, text="OK", command=apply).grid(row=len(rows), column=1, sticky="e", padx=8, pady=8)

    # --- files and the game ----------------------------------------------------

    def keep_changes(self):
        """False if the user wants to stay with the level as it is."""
        if not self.level.changed():
            return True
        answer = messagebox.askyesnocancel("Level changed", "Save the changes first?", parent=self.root)
        return False if answer is None else self.save() if answer else True

    def new(self):
        if self.keep_changes():
            self.autosave_drop(self.level.path)
            self.level = Level()
            self.center, self.zoom, self.drawing = (0, 0), 0.5, []
            self.select(None)

    def open(self, path=None):
        if not path:
            if not self.keep_changes():
                return
            path = filedialog.askopenfilename(parent=self.root, initialdir=DATA / "maps",
                                              filetypes=[("Levels", "*.json")])
            if not path:
                return
        try:
            level = Level(path)
        except (OSError, ValueError) as error:
            messagebox.showerror("Cannot open", str(error), parent=self.root)
            return
        if self.level.changed():  # given up on, just now
            self.autosave_drop(self.level.path)
        self.level, self.autosaved = level, None
        self.drawing, self.point = [], None
        self.select(None)
        self.fit()
        self.recover()

    def fit(self):
        self.root.update_idletasks()
        points = [a for _, _, _, a, _ in self.level.edges()]
        if points:
            xs, ys = [p[0] for p in points], [p[1] for p in points]
            self.center = ((min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2)
            self.zoom = min(self.canvas.winfo_width() / (max(xs) - min(xs) + 128),
                            self.canvas.winfo_height() / (max(ys) - min(ys) + 128), 2)
            self.zoom = max(self.zoom, 0.05)
        self.redraw()

    def save(self, ask=False):
        path = self.level.path
        if ask or not path:
            path = filedialog.asksaveasfilename(parent=self.root, initialdir=DATA / "maps", defaultextension=".json",
                                                filetypes=[("Levels", "*.json")])
            if not path:
                return False
        old = self.level.path
        try:
            self.level.save(path)
        except OSError as error:
            messagebox.showerror("Cannot save", str(error), parent=self.root)
            return False
        self.autosave_drop(old)
        self.autosave_drop(self.level.path)
        self.refresh()
        self.status.set(f"saved {path}")
        return True

    def run_test(self, only_check, data=None):
        """The level as it is now, saved apart, through test.py."""
        if self.playing:
            self.status.set("the game is still running")
            return
        work = tempfile.TemporaryDirectory()
        level = Path(work.name) / "level.json"
        level.write_text(json.dumps(data or self.level.data), encoding="utf-8")
        log = (Path(work.name) / "log.txt").open("w+", encoding="utf-8")
        command = model.python("test.py") + [str(level)]
        if model.MOD:
            command += ["--mod", str(model.MOD)]
        if only_check:
            command.append("--check")
        else:
            game = test.find_game() or self.choose_game()
            if not game:
                log.close()
                work.cleanup()
                return
            command += ["--game", str(game)]
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, creationflags=flags,
                                   
                                   # (the packaged program: a copy of its own, not this one's files)
                                   env=dict(os.environ, FJ_EDITOR_LOG=log.name, PYINSTALLER_RESET_ENVIRONMENT="1"))
        self.playing = process, work, log
        self.status.set("checking..." if only_check else "starting the game...")
        self.root.after(200, lambda: self.watch(only_check))

    def watch(self, only_check):
        process, work, log = self.playing
        if process.poll() is None:
            self.root.after(200, lambda: self.watch(only_check))
            return
        log.seek(0)
        text = log.read().strip()
        log.close()
        work.cleanup()
        self.playing = None
        if process.returncode:
            messagebox.showerror("The level did not run", text[-1500:] or f"error {process.returncode}",
                                 parent=self.root)
        self.status.set("" if process.returncode else "the level compiles" if only_check else "the game was closed")

    def choose_game(self):
        path = filedialog.askopenfilename(parent=self.root, title="The game: fjones.exe, the AppImage or the app")
        if not path:
            return None
        test.remember_game(path)
        self.status.set(f"the game is {path}")
        return path

    def choose_mod(self):
        path = filedialog.askdirectory(parent=self.root, title="The mod's folder", mustexist=True)
        if path:
            self.use_mod(path)

    def use_mod(self, folder, remember=True):
        """Its pictures in the lists, the drawing, compiling and play."""
        model.use_mod(folder)
        TEXTURES[:] = model.picture_names("textures")
        FLATS[:] = model.picture_names("flats")
        SECTOR_KEYS["ceiltex"][:] = ["sky"] + FLATS
        MIDS[:] = model.picture_names("sprites", "mid*.png")
        DECALS[:] = model.decal_names()
        self.pictures.clear()
        self.colors.clear()
        if remember:
            model.keep_setting("mod", str(model.MOD) if model.MOD else "")
            self.refresh()

    def mod_window(self):
        window = getattr(self, "modding", None)
        if window and window.window.winfo_exists():
            window.window.lift()
        else:
            self.modding = ModWindow(self, model.MOD)

    def play(self):
        self.run_test(False)

    def quit(self):
        if self.keep_changes():
            self.autosave_drop(self.level.path)
            self.root.destroy()


def main():
    root = tk.Tk()
    Editor(root, sys.argv[1] if len(sys.argv) > 1 else None)
    root.mainloop()


if __name__ == "__main__":
    main()
