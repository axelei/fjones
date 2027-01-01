"""More of the editor's window (mixed into editor.Editor): shapes and pieces,
several things at once, copies, the problem list, links, textures by sight,
pictures on walls, play from here and the bots' waypoints."""

import json
import math
import threading
import tkinter as tk
from tkinter import ttk

import checks
import model
import ops
from model import xy

PICKED = "#ffb000"
DRAGGED = ("rect", "circle", "door", "stairs", "secret", "line")  # tools that are dragged out


class Features:
    clipboard = None
    linking = None  # the wall being linked to a room
    shape = None    # (tool, from, to) while dragging one out

    # --- shapes and pieces -----------------------------------------------------

    def shape_options(self):
        """The settings of the tool in hand, in the form."""
        if self.mode == "circle":
            self.row("sides", "int", self.sides, lambda v: self.set_option("sides", v, 3, 64))
        elif self.mode == "stairs":
            self.row("steps", "int", self.steps, lambda v: self.set_option("steps", v, 1, 64))
            self.row("rise", "int", self.rise, lambda v: self.set_option("rise", v, -24, 24))
        elif self.mode == "secret":
            self.row("kind", ["breakable", "hidden"], self.secret_kind,
                     lambda v: setattr(self, "secret_kind", v or "breakable"))
            ttk.Label(self.form, wraplength=270, text="breakable: a cracked wall a blast brings down. "
                      "hidden: looks like wall, opens when used.").grid(
                row=self.form.grid_size()[1], column=0, columnspan=3, sticky="w", pady=6)

    def set_option(self, name, value, low, high):
        if value is not None:
            setattr(self, name, max(low, min(high, value)))
            self.root.after_idle(self.refresh)

    def shape_points(self):
        tool, a, b = self.shape
        return model.circle(a, b, self.sides) if tool == "circle" else model.rectangle(a, b)

    def finish_shape(self):
        tool, a, b = self.shape
        self.shape = None
        if tool == "line":
            made, good = self.change_level(lambda: ops.add_line(self.level, a, b))
            if good:
                self.select(("line", made))
            else:
                self.redraw()
            return
        before = self.level.snapshot()
        try:
            if tool == "secret":
                made = [ops.add_secret(self.level, a, b, self.secret_kind == "breakable")]
            elif tool == "door":
                made = [model.add_door(self.level, a, b)]
            elif tool == "stairs":
                made = model.add_stairs(self.level, a, b, self.steps, self.rise)
            else:
                made = [self.level.add_sector(model.circle(a, b, self.sides) if tool == "circle"
                                              else model.rectangle(a, b))]
        except ValueError as error:
            self.level.data = json.loads(before)
            self.status.set(str(error))
            self.redraw()
            return
        self.level.remember(before)
        self.select(("sector", made[0]) if len(made) == 1 else ("many", (set(made), set())))

    # --- several at once, and copies -------------------------------------------

    def chosen(self):
        """(rooms, things) selected."""
        if not self.selected:
            return set(), set()
        kind, what = self.selected
        if kind == "many":
            return set(what[0]), set(what[1])
        return ({what}, set()) if kind == "sector" else (set(), {what}) if kind == "thing" else (set(), set())

    def choose(self, rooms, things):
        if len(rooms) + len(things) > 1:
            self.select(("many", (rooms, things)))
        else:
            self.select(("sector", rooms.pop()) if rooms else ("thing", things.pop()) if things else None)

    def toggle(self, thing, room):
        rooms, things = self.chosen()
        if thing is not None:
            things ^= {thing}
        elif room is not None:
            rooms ^= {room}
        self.choose(rooms, things)

    def box_chosen(self, a, b):
        x0, x1 = sorted((a[0], b[0]))
        y0, y1 = sorted((a[1], b[1]))
        within = lambda p: x0 <= p[0] <= x1 and y0 <= p[1] <= y1
        rooms = {i for i, s in enumerate(self.level.data["sectors"]) if all(within(p) for p in s["poly"])}
        things = {i for i, t in enumerate(self.level.data["things"]) if within((t["x"], t["y"]))}
        self.choose(rooms, things)

    def move_many(self, dx, dy):
        rooms, things = self.chosen()
        corners = {xy(p) for r in rooms for loop in self.level.loops(r) for p in loop}
        # what stands in a room goes with it
        for i, t in enumerate(self.level.data["things"]):
            if i in things or any(model.inside((t["x"], t["y"]), self.level.data["sectors"][r]["poly"])
                                  for r in rooms):
                t["x"], t["y"] = t["x"] + dx, t["y"] + dy
        self.level.move_points({p: (p[0] + dx, p[1] + dy) for p in corners})

    def delete_many(self):
        rooms, things = self.chosen()
        for i in sorted(things, reverse=True):
            del self.level.data["things"][i]
        for i in sorted(rooms, reverse=True):
            self.level.delete_sector(i)

    def copy(self):
        rooms, things = self.chosen()
        if rooms or things:
            for r in rooms:  # a room's things go with it
                outline = self.level.data["sectors"][r]["poly"]
                things |= {i for i, t in enumerate(self.level.data["things"])
                           if model.inside((t["x"], t["y"]), outline)}
            self.clipboard = model.copy_of(self.level, rooms, things)
            self.status.set(f"copied {len(rooms)} rooms, {len(things)} things - Ctrl+V pastes at the mouse")

    def paste(self):
        if not self.clipboard:
            return
        points = [p for s in self.clipboard["sectors"] for p in s["poly"]]
        points += [(t["x"], t["y"]) for t in self.clipboard["things"]]
        low = (min(p[0] for p in points), min(p[1] for p in points))
        at = self.snap(self.world(*self.mouse))
        low = self.snap(low)
        self.level.remember()
        rooms, things = model.paste(self.level, self.clipboard, at[0] - low[0], at[1] - low[1])
        self.choose(rooms, things)

    # --- links ------------------------------------------------------------------

    def start_link(self, edge, kind):
        self.linking = edge, kind
        self.status.set(f"{kind}: now click the room it moves (Esc gives up)")

    def finish_link(self, p):
        edge, kind = self.linking
        picked = ("line", edge) if isinstance(edge, int) else ("wall", edge)
        room = self.level.sector_at(p)
        if room is None:
            return
        self.linking = None
        self.level.remember()
        model.link(self.level, edge, kind, room)
        self.select(picked)
        s = self.level.data["sectors"][room]
        self.status.set("linked" if kind == "teleport" or s.get("type") else
                        "linked - the room needs a type (door, lift...) or the wall an action to do anything")

    def link_buttons(self, edge):
        line = self.form.grid_size()[1]
        box = ttk.Frame(self.form)
        box.grid(row=line, column=0, columnspan=3, sticky="w", pady=4)
        kind = tk.StringVar(value="switch")
        ttk.Button(box, text="Link to a room...", command=lambda: self.start_link(edge, kind.get())).pack(side="left")
        ttk.Combobox(box, textvariable=kind, values=model.LINKS, width=9, state="readonly").pack(side="left", padx=4)
        if not isinstance(edge, int):
            ttk.Button(self.form, text="Pictures on this wall...", command=lambda: WallView(self, edge)).grid(
                row=line + 1, column=0, columnspan=3, sticky="w")

    def draw_links(self):
        if not self.selected or self.selected[0] not in ("wall", "sector", "thing", "line"):
            return
        for a, b in model.connections(self.level, self.selected):
            self.canvas.create_line(*self.screen(a), *self.screen(b), fill="#40ff80", dash=(6, 3), width=2,
                                    arrow="last")

    # --- play from here, problems, bots ------------------------------------------

    def play_here(self):
        x, y = [int(round(v)) for v in self.world(*self.mouse)]
        if self.level.sector_at((x, y)) is None:
            self.status.set("put the mouse inside a room, then press F6")
            return
        data = json.loads(self.level.snapshot())
        starts = [t for t in data["things"] if t["type"] == "player"]
        data["things"] = [t for t in data["things"] if t["type"] != "player"]
        angle = starts[0].get("angle", 90) if starts else 90
        data["things"].append({"type": "player", "x": x, "y": y, "angle": angle})
        self.run_test(False, data)

    def in_background(self, work, done):
        """Runs `work` aside, then `done(result, error)` here."""
        box = []

        def run():
            try:
                box.append((work(), None))
            except Exception as error:
                box.append((None, error))

        thread = threading.Thread(target=run, daemon=True)
        thread.start()

        def watch():
            if thread.is_alive():
                self.root.after(100, watch)
            else:
                done(*box[0])

        watch()

    def check(self):
        self.status.set("looking for problems...")
        level = model.Level()
        level.data = json.loads(self.level.snapshot())
        self.in_background(lambda: checks.problems(level, self.things_table), self.show_problems)

    def show_problems(self, found, error):
        if error:
            self.status.set(f"the check failed: {error}")
            return
        self.status.set(f"{len(found)} problems" if found else "no problems found")
        window = getattr(self, "problem_window", None)
        if window and window.winfo_exists():
            window.destroy()
        if not found:
            return
        window = self.problem_window = tk.Toplevel(self.root)
        window.title(f"{len(found)} problems (double-click one to go there)")
        window.transient(self.root)
        listing = tk.Listbox(window, width=100, height=min(20, len(found) + 1))
        listing.pack(fill="both", expand=True)
        for text, _ in found:
            listing.insert("end", text)

        def go(event=None):
            chosen = listing.curselection()
            if chosen and found[chosen[0]][1]:
                self.center = found[chosen[0]][1]
                self.zoom = max(self.zoom, 0.8)
                self.redraw()
                x, y = self.screen(self.center)
                self.canvas.create_oval(x - 30, y - 30, x + 30, y + 30, outline="#ff3030", width=4)

        listing.bind("<Double-Button-1>", go)
        self.problem_go, self.problem_list = go, listing

    def make_bots(self):
        if not any(t["type"] == "dmstart" for t in self.level.data["things"]):
            self.status.set("bots play deathmatch: put some dmstart things first")
            return
        self.status.set("finding the bots' ways...")
        before = self.level.snapshot()

        def done(result, error):
            if error:
                self.status.set(f"could not make the waypoints: {error}")
            elif self.level.snapshot() != before:
                self.status.set("the level changed meanwhile: make the waypoints again")
            else:
                self.level.remember()
                self.level.data["bots"] = result[0]
                self.refresh()
                self.status.set(f"{len(result[0]['points'])} waypoints (blue dots): {result[1]}")

        data = json.loads(before)
        self.in_background(lambda: checks.bot_routes(data, self.things_table), done)

    def draw_bots(self):
        bots = self.level.data.get("bots")
        if bots and self.zoom >= 0.2:
            for p in bots.get("points", []):
                x, y = self.screen(p)
                self.canvas.create_oval(x - 2, y - 2, x + 2, y + 2, fill="#3090ff", outline="")

    # --- textures by sight -------------------------------------------------------

    def pick(self, title, names, folder, prefix, done):
        """A window of pictures to choose from."""
        window = self.picker = tk.Toplevel(self.root)
        window.title(title)
        window.geometry("700x520")
        window.transient(self.root)
        area = tk.Canvas(window, highlightthickness=0, background="#2a2c33")
        scroll = ttk.Scrollbar(window, orient="vertical", command=area.yview)
        area.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        area.pack(fill="both", expand=True)
        cell, across = 112, 6

        def take(name):
            window.destroy()
            done(name)

        self.picker_take = take
        for i, name in enumerate(names):
            x, y = i % across * cell + cell // 2, i // across * cell + cell // 2
            image = self.picture(folder, prefix + name)
            if image and max(image.width(), image.height()) > 88:
                image = self.picture(folder, prefix + name, math.ceil(max(image.width(), image.height()) / 88))
            box = area.create_rectangle(x - 52, y - 54, x + 52, y + 54, fill="#3a3d46", outline="")
            parts = [box, area.create_text(x, y + 44, text=name, fill="#ffffff")]
            if image:
                parts.append(area.create_image(x, y - 6, image=image))
            for part in parts:
                area.tag_bind(part, "<Button-1>", lambda e, n=name: take(n))
        area.configure(scrollregion=(0, 0, across * cell, math.ceil(len(names) / across) * cell))
        window.bind("<MouseWheel>", lambda e: area.yview_scroll(-1 if e.delta > 0 else 1, "units"))
        window.bind("<Escape>", lambda e: window.destroy())


class WallView:
    """One side of a wall seen from its room, to put pictures on by clicking."""

    SCALE = 2

    def __init__(self, editor, edge):
        self.editor, self.edge = editor, edge
        level = editor.level
        si, li, i = edge
        loop = level.loops(si)[li]
        a, b = loop[i], loop[(i + 1) % len(loop)]
        dx, dy = b[0] - a[0], b[1] - a[1]
        self.length = math.hypot(dx, dy)
        s = {**level.data.get("defaults", {}), **level.data["sectors"][si]}
        self.height = max(64, s.get("ceil", 128) - s.get("floor", 0))
        self.texture = level.edge_attributes(edge).get("tex") or s.get("wall", "concret1")
        self.scale = max(1, min(self.SCALE, int(1200 // max(1, self.length)), int(600 // self.height)))
        window = self.window = tk.Toplevel(editor.root)
        window.title("Pictures on this wall: click to put one, drag to move, right-click takes it away")
        window.transient(editor.root)
        bar = ttk.Frame(window, padding=4)
        bar.pack(fill="x")
        names = model.decal_names()
        self.pic = tk.StringVar(value=names[0] if names else "")
        ttk.Label(bar, text="picture").pack(side="left")
        ttk.Combobox(bar, textvariable=self.pic, values=names, width=12, state="readonly").pack(side="left", padx=4)
        ttk.Button(bar, text="...", width=3, command=lambda: editor.pick(
            "Pictures", names, "sprites", "dc", self.pic.set)).pack(side="left")
        self.canvas = tk.Canvas(window, width=int(self.length * self.scale) + 40,
                                height=int(self.height * self.scale) + 40, background="#15161a")
        self.canvas.pack()
        self.held = None
        self.canvas.bind("<Button-1>", self.press)
        self.canvas.bind("<B1-Motion>", self.drag)
        self.canvas.bind("<ButtonRelease-1>", lambda e: setattr(self, "held", None))
        self.canvas.bind("<Button-3>", self.remove)
        self.draw()

    def decals(self):
        found = self.editor.level.edge_attributes(self.edge).get("decals", [])
        return [dict(found)] if isinstance(found, dict) else [dict(d) for d in found]

    def put(self, decals):
        value = None if not decals else decals[0] if len(decals) == 1 else decals
        self.editor.level.set_edge_attribute(self.edge, "decals", value)
        self.draw()
        self.editor.redraw()

    def screen(self, x, z):
        return 20 + x * self.scale, 20 + (self.height - z) * self.scale

    def wall(self, e):
        x = min(self.length, max(0, (e.x - 20) / self.scale))
        z = min(self.height, max(0, self.height - (e.y - 20) / self.scale))
        return int(round(x)), int(round(z))

    def picture(self, folder, name):
        image = self.editor.picture(folder, name)
        return self.editor.enlarged(image, self.scale) if image else None

    def draw(self):
        c = self.canvas
        c.delete("all")
        width, height = self.length * self.scale, self.height * self.scale
        tile = self.picture("textures", self.texture)
        if tile:
            for x in range(0, int(width), tile.width()):
                for bottom in range(int(height), 0, -tile.height()):
                    c.create_image(20 + x, 20 + bottom, image=tile, anchor="sw")
        # what of the tiles sticks out is covered
        for box in ((0, 0, width + 400, 20), (0, 20 + height, width + 400, height + 400),
                    (20 + width, 0, width + 400, height + 400)):
            c.create_rectangle(*box, fill="#15161a", outline="")
        c.create_rectangle(20, 20, 20 + width, 20 + height, outline="#ffffff")
        for d in self.decals():
            x, y = self.screen(d.get("x", self.length / 2), d.get("z", 48))
            image = self.picture("sprites", "dc" + d.get("pic", ""))
            if image:
                c.create_image(x, y, image=image)
            else:
                c.create_text(x, y, text=d.get("pic", "?"), fill="#ff8080")

    def at(self, e):
        for i, d in enumerate(self.decals()):
            x, y = self.screen(d.get("x", self.length / 2), d.get("z", 48))
            if abs(e.x - x) <= 12 * self.scale and abs(e.y - y) <= 12 * self.scale:
                return i
        return None

    def press(self, e):
        self.editor.level.remember()
        self.held = self.at(e)
        if self.held is None and self.pic.get():
            x, z = self.wall(e)
            self.put(self.decals() + [{"pic": self.pic.get(), "x": x, "z": z}])
            self.held = len(self.decals()) - 1

    def drag(self, e):
        decals = self.decals()
        if self.held is not None and self.held < len(decals):
            decals[self.held]["x"], decals[self.held]["z"] = self.wall(e)
            self.put(decals)

    def remove(self, e):
        i = self.at(e)
        if i is not None:
            self.editor.level.remember()
            decals = self.decals()
            del decals[i]
            self.put(decals)
