"""More of the editor's window (mixed into editor.Editor): autosave, cutting and
joining rooms, turning and mirroring, the bots' waypoints by hand, the 3D view."""

import json
import math
import tkinter as tk
from tkinter import messagebox, ttk

import autosave
import model
import ops
from view3d import View3D

LINE_KEYS = ("walk", "rewalk", "shoot", "teleport", "monsterteleport", "mid", "block", "blockmonsters", "action",
             "xoff")
BOT_KINDS = ("walk", "lift", "door", "tele")


class More:
    autosaved = None   # the text of the last copy written
    point = None       # the waypoint in hand
    point_drag = None
    secret_kind = "breakable"
    link_both = True
    link_kind = "walk"

    # --- autosave ----------------------------------------------------------------

    def autosave_now(self):
        level = self.level
        try:
            if level.changed():
                text = level.snapshot()
                if text != self.autosaved:
                    autosave.write(level.path, text)
                    self.autosaved = text
            elif self.autosaved is not None:
                autosave.discard(level.path)
                self.autosaved = None
        except OSError as error:
            self.status.set(f"could not autosave: {error}")

    def autosave_tick(self):
        self.autosave_now()
        self.root.after(autosave.SECONDS * 1000, self.autosave_tick)

    def autosave_drop(self, path):
        """Saved, or given up on purpose: the copy is not needed."""
        autosave.discard(path)
        self.autosaved = None

    def recover(self):
        """Offers what an earlier session left unsaved of the level just opened."""
        data = autosave.read(self.level.path)
        if data is None or data == self.level.data:
            return
        name = self.level.path.name if self.level.path else "a new level"
        if messagebox.askyesno("Unsaved work found",
                               f"There is an autosaved copy of {name} with changes that were never saved.\n\n"
                               "Bring it back? (No throws the copy away.)", parent=self.root):
            self.level.remember()
            self.level.data = data
            self.select(None)
            self.fit()
            self.status.set("recovered - Save writes it to the level's file")
        else:
            autosave.discard(self.level.path)

    # --- rooms -------------------------------------------------------------------

    def change_level(self, work):
        """Runs `work` as one step to undo; a ValueError leaves the level as it was."""
        before = self.level.snapshot()
        try:
            result = work()
        except ValueError as error:
            self.level.data = json.loads(before)
            self.status.set(str(error))
            return None, False
        if self.level.snapshot() != before:
            self.level.remember(before)
        return result, True

    def join_rooms(self):
        rooms, _ = self.chosen()
        if len(rooms) != 2:
            self.status.set("choose two rooms that touch (Shift and click); the first one's settings stay")
            return
        first, second = sorted(rooms)
        made, good = self.change_level(lambda: ops.join(self.level, first, second))
        if good:
            self.select(("sector", made))
        else:
            self.redraw()

    def cut_click(self, p):
        on = ops.on_wall(self.level, p, 9 / self.zoom)
        if not self.drawing:
            if on is None:
                self.status.set("a cut starts on a wall")
                return
            self.drawing.append(on)
        elif on is not None and on != self.drawing[-1]:
            path = self.drawing + [on]
            self.drawing = []
            made, good = self.change_level(lambda: ops.cut(self.level, path))
            if good:
                self.select(("many", (set(made), set())))
                self.status.set("cut in two")
                return
            self.redraw()
            return
        else:
            self.drawing.append(self.snap(p))
        self.draw_pencil()

    def turn(self, kind):
        rooms, things = self.chosen()
        if not rooms and not things:
            self.status.set("choose the rooms or things to turn first")
            return
        self.change_level(lambda: ops.transform(self.level, rooms, things, kind))
        self.refresh()

    # --- the bots' waypoints, by hand --------------------------------------------

    def point_at(self, p):
        points = self.level.data.get("bots", {}).get("points", [])
        near = [(math.dist(p, q), i) for i, q in enumerate(points) if math.dist(p, q) <= 8 / self.zoom]
        return min(near)[1] if near else None

    def bots_press(self, p):
        found = self.point_at(p)
        before = self.level.snapshot()
        kind = None if self.link_kind == "walk" else self.link_kind
        if found is None:  # a new point, linked to the one in hand
            x, y = [int(round(v)) for v in p]
            self.level.remember(before)
            ops.bots_of(self.level)["points"].append([x, y])
            new = len(self.level.data["bots"]["points"]) - 1
            if self.point is not None:
                ops.toggle_link(self.level, self.point, new, self.link_both, kind)
            self.point = new
        elif self.point is not None and found != self.point:
            self.level.remember(before)
            ops.toggle_link(self.level, self.point, found, self.link_both, kind)
            self.point = found  # a chain of clicks makes a path
        else:
            self.point = found
            self.point_drag = {"before": before, "moved": False}
        self.refresh()

    def bots_motion(self, p):
        if self.point_drag and self.point is not None:
            self.level.data["bots"]["points"][self.point] = [int(round(v)) for v in p]
            self.point_drag["moved"] = True
            self.redraw()

    def bots_release(self):
        if self.point_drag and self.point_drag["moved"]:
            self.level.remember(self.point_drag["before"])
            self.refresh()
        self.point_drag = None

    def delete_point(self):
        if self.point is None:
            return
        self.level.remember()
        ops.delete_point(self.level, self.point)
        self.point = None
        self.refresh()

    def draw_waypoints(self):
        """In the bots tool: the links too, and the point in hand."""
        bots = self.level.data.get("bots")
        if not bots or self.mode != "bots":
            return
        points = bots.get("points", [])
        links = {(l[0], l[1]): (l[2] if len(l) > 2 else "walk") for l in bots.get("links", [])}
        colors = {"walk": "#3090ff", "lift": "#ffd040", "door": "#40e080", "tele": "#e060ff"}
        for (a, b), kind in links.items():
            if (b, a) in links and a > b:
                continue
            self.canvas.create_line(*self.screen(points[a]), *self.screen(points[b]), fill=colors[kind],
                                    arrow="none" if (b, a) in links else "last")
        for i, p in enumerate(points):
            x, y = self.screen(p)
            size = 6 if i == self.point else 3
            self.canvas.create_oval(x - size, y - size, x + size, y + size,
                                    fill="#ffb000" if i == self.point else "#80c0ff", outline="")

    def bot_options(self):
        bots = self.level.data.get("bots", {})
        self.title.configure(text=f"{len(bots.get('points', []))} waypoints, {len(bots.get('links', []))} links")
        self.row("both ways", "bool", self.link_both, lambda v: setattr(self, "link_both", v))
        self.row("kind", list(BOT_KINDS), self.link_kind,
                 lambda v: setattr(self, "link_kind", v or "walk"))
        note = ttk.Label(self.form, wraplength=270, justify="left", text=(
            "Click empty floor: new point, linked to the one in hand. Click another point to link to it, "
            "or to take that link away. Esc lets go, Del removes the point in hand, dragging moves one.\n"
            "Yellow: by lift. Green: by a door. Purple: by teleporter. An arrow is a one-way link."))
        note.grid(row=self.form.grid_size()[1], column=0, columnspan=3, sticky="w", pady=6)

    # --- seeing it ---------------------------------------------------------------

    def view_3d(self):
        window = getattr(self, "viewing", None)
        if window and window.window.winfo_exists():
            window.window.destroy()
        x, y = self.world(*self.mouse)
        starts = [t for t in self.level.data["things"] if t["type"] in ("player", "dmstart")]
        angle = starts[0].get("angle", 90) if starts else 90
        if self.level.sector_at((x, y)) is None:
            if starts:
                x, y = starts[0]["x"], starts[0]["y"]
            elif self.level.data["sectors"]:
                x, y = model.centre(self.level, 0)
        self.viewing = View3D(self, x, y, angle)

    def draw_heights(self):
        if not self.heights.get() or self.zoom < 0.25:
            return
        for i, s in enumerate(self.level.data["sectors"]):
            x, y = model.centre(self.level, i)
            if self.level.sector_at((x, y)) != i:  # a ring, or an odd shape: by the first wall
                a, b = s["poly"][0], s["poly"][1]
                x, y = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
            text = f"{s.get('floor', 0)} / {s.get('ceil', 128)}" + (f"\n{s['type']}" if s.get("type") else "")
            self.canvas.create_text(*self.screen((x, y)), text=text, fill="#e8e8e8", justify="center")
