"""A look at the level from inside: walls, floors and ceilings with their
textures and light, and the things as flat pictures. Drawn here, not by the
game: doors are shut, lifts up, and nothing moves."""

import math
import tkinter as tk

import model
from model import area, inside, loop_of, picture_file

W, H = 320, 200
FOCAL = W / 2      # 90 degrees across
EYE = 41
SHADES = 32


class View3D:
    def __init__(self, editor, x, y, angle):
        self.editor = editor
        self.x, self.y, self.angle, self.lift = float(x), float(y), float(angle), 0
        self.textures, self.tables = {}, {}
        self.mod_pictures = model.MOD_PICTURES
        self.pending = False
        window = self.window = tk.Toplevel(editor.root)
        window.title("3D view - arrows or WASD move, Q/E down and up, drag to look around")
        window.resizable(False, False)
        self.image = tk.PhotoImage(master=window, width=W * 3, height=H * 3)
        tk.Label(window, image=self.image, borderwidth=0).pack()
        for keys, action in ((("Up", "w"), lambda: self.walk(32, 0)), (("Down", "s"), lambda: self.walk(-32, 0)),
                             (("Left",), lambda: self.turn(15)), (("Right",), lambda: self.turn(-15)),
                             (("a",), lambda: self.walk(0, -32)), (("d",), lambda: self.walk(0, 32)),
                             (("q",), lambda: self.raise_eye(-16)), (("e",), lambda: self.raise_eye(16))):
            for key in keys:
                window.bind(f"<KeyPress-{key}>", lambda e, f=action: f())
        window.bind("<Escape>", lambda e: window.destroy())
        window.bind("<Button-1>", lambda e: setattr(self, "held", e.x))
        window.bind("<B1-Motion>", self.look)
        window.bind("<FocusIn>", lambda e: self.reload() if e.widget is window else None)
        window.focus_set()
        self.reload()

    # --- moving ------------------------------------------------------------------

    def walk(self, forward, right):
        a = math.radians(self.angle)
        self.x += math.cos(a) * forward + math.sin(a) * right
        self.y += math.sin(a) * forward - math.cos(a) * right
        self.later()

    def turn(self, degrees):
        self.angle = (self.angle + degrees) % 360
        self.later()

    def raise_eye(self, by):
        self.lift += by
        self.later()

    def look(self, e):
        self.turn((self.held - e.x) / 4)
        self.held = e.x

    def later(self):
        if not self.pending:
            self.pending = True
            self.window.after_idle(self.draw)

    # --- the level ---------------------------------------------------------------

    def reload(self):
        """Takes the level as it is now."""
        data = self.editor.level.data
        if self.mod_pictures != model.MOD_PICTURES:  # another mod, or it changed
            self.mod_pictures, self.textures = model.MOD_PICTURES, {}
        defaults = {"floortex": "floor1", "ceiltex": "ceil1", "wall": "concret1", "light": 160,
                    **data.get("defaults", {})}
        self.sky = data.get("sky", "sky1")
        self.sectors, self.edges = [], []
        for si, s in enumerate(data["sectors"]):
            full = {**defaults, **s}
            floor, ceil = full.get("floor", 0), full.get("ceil", 128)
            if full.get("type") == "door":
                ceil = floor  # shut
            full["floor"], full["ceil"], full["area"] = floor, ceil, area(s["poly"])
            self.sectors.append(full)
            for loop in [s["poly"]] + [loop_of(h) for h in s.get("holes", [])]:
                for i, a in enumerate(loop):
                    b = loop[(i + 1) % len(loop)]
                    self.edges.append((a[0], a[1], b[0], b[1], si, a[2] if len(a) > 2 else {}))
        self.later()

    def sectors_at(self, x, y):
        return {i for i, s in enumerate(self.editor.level.data["sectors"])
                if inside((x, y), s["poly"]) and not any(inside((x, y), loop_of(h)) for h in s.get("holes", []))}

    def smallest(self, active):
        return min(active, key=lambda i: self.sectors[i]["area"]) if active else None

    # --- pictures ----------------------------------------------------------------

    def texture(self, folder, name):
        """(width, height, columns of bytes, rows of which pixels are solid)"""
        key = folder, name
        if key not in self.textures:
            path = picture_file(folder, name)
            if not path.exists():
                self.textures[key] = None
            else:
                image = tk.PhotoImage(master=self.window, file=str(path))
                w, h = image.width(), image.height()
                columns = [b"".join(bytes(image.get(x, y)) for y in range(h)) for x in range(w)]
                holes = [bytes(not image.transparency_get(x, y) for y in range(h)) for x in range(w)]
                self.textures[key] = w, h, columns, holes
        return self.textures[key]

    def shade(self, light, depth):
        level = int(max(0, min(255, light)) / 255 * (SHADES - 1) * max(0.35, min(1.0, 1.25 - depth / 2400)))
        if level not in self.tables:
            k = 0.2 + 0.8 * level / (SHADES - 1)
            self.tables[level] = bytes(int(v * k) for v in range(256))
        return self.tables[level]

    # --- drawing -----------------------------------------------------------------

    def draw(self):
        self.pending = False
        if not self.window.winfo_exists():
            return
        screen = bytearray(W * H * 3)
        a = math.radians(self.angle)
        fx, fy = math.cos(a), math.sin(a)
        rx, ry = fy, -fx
        inside_of = self.sectors_at(self.x, self.y)
        here = self.smallest(inside_of)
        eye = (self.sectors[here]["floor"] if here is not None else 0) + EYE + self.lift
        columns = [[] for _ in range(W)]
        for edge in self.edges:
            x1, y1, x2, y2 = edge[:4]
            f1, r1 = (x1 - self.x) * fx + (y1 - self.y) * fy, (x1 - self.x) * rx + (y1 - self.y) * ry
            f2, r2 = (x2 - self.x) * fx + (y2 - self.y) * fy, (x2 - self.x) * rx + (y2 - self.y) * ry
            if f1 <= 0 and f2 <= 0:
                continue
            first, last = 0, W - 1
            if f1 > 1 and f2 > 1:
                s1, s2 = W / 2 + r1 / f1 * FOCAL, W / 2 + r2 / f2 * FOCAL
                first, last = max(0, int(min(s1, s2)) - 1), min(W - 1, int(max(s1, s2)) + 1)
            length = math.hypot(x2 - x1, y2 - y1)
            for column in range(first, last + 1):
                k = (column + 0.5 - W / 2) / FOCAL
                d1, d2 = r1 - k * f1, r2 - k * f2
                if (d1 > 0) == (d2 > 0):
                    continue
                u = d1 / (d1 - d2)
                depth = f1 + (f2 - f1) * u
                if depth > 0.5:  # measured from the end seen on the left
                    along = (1 - u) * length if d1 > 0 else u * length
                    columns[column].append((depth, along, length, edge))
        windows = [[] for _ in range(W)]  # per column, what of it is still open, by depth
        for column in range(W):
            self.draw_column(screen, column, sorted(columns[column], key=lambda c: c[0]), set(inside_of), eye,
                             (fx + rx * (column + 0.5 - W / 2) / FOCAL, fy + ry * (column + 0.5 - W / 2) / FOCAL),
                             windows[column])
        self.draw_things(screen, windows, fx, fy, rx, ry, eye)
        small = tk.PhotoImage(master=self.window, data=b"P6 %d %d 255\n" % (W, H) + bytes(screen), format="PPM")
        self.image.tk.call(self.image, "copy", small, "-zoom", 3)

    def flat(self, screen, column, top, bottom, height, name, light, ray, eye):
        """Floor or ceiling of height `height` in the rows top..bottom-1."""
        if top >= bottom:
            return
        if name == "sky":
            sky = self.texture("textures", self.sky)
            if sky:
                w, h, cols, _ = sky
                turn = math.atan2(ray[1], ray[0])
                strip = cols[int(-turn / (2 * math.pi) * w * 4) % w]
                for y in range(top, bottom):
                    at = (y * W + column) * 3
                    v = y * h // H % h * 3
                    screen[at:at + 3] = strip[v:v + 3]
            return
        texture = self.texture("flats", name)
        if not texture:
            return
        w, h, cols, _ = texture
        above = (eye - height) * FOCAL
        table, shaded = None, -1
        for y in range(top, bottom):
            below = y + 0.5 - H / 2
            if below == 0:
                continue
            depth = above / below
            if depth <= 0:
                continue
            band = int(depth) >> 8
            if band != shaded:
                table, shaded = self.shade(light, depth), band
            u, v = int(self.x + ray[0] * depth) % w, int(-(self.y + ray[1] * depth)) % h
            at, v = (y * W + column) * 3, v * 3
            pixel = cols[u]
            screen[at] = table[pixel[v]]
            screen[at + 1] = table[pixel[v + 1]]
            screen[at + 2] = table[pixel[v + 2]]

    def wall(self, screen, column, top, bottom, name, along, anchor, depth, light, eye, folder="textures"):
        """Rows top..bottom-1 of a wall; `anchor` is the height of its texture's top."""
        texture = self.texture(folder, name) or self.texture(folder, "concret1")
        if top >= bottom or not texture:
            return
        w, h, cols, solid = texture
        u = int(along) % w
        strip, holes = cols[u].translate(self.shade(light, depth)), solid[u]
        masked = folder == "sprites"
        z = eye - (top + 0.5 - H / 2) * depth / FOCAL
        step = depth / FOCAL
        for y in range(top, bottom):
            v = int(anchor - z)
            z -= step
            if masked:
                if not 0 <= v < h or not holes[v]:
                    continue
            v = v % h * 3
            at = (y * W + column) * 3
            screen[at:at + 3] = strip[v:v + 3]

    def draw_column(self, screen, column, hits, active, eye, ray, windows):
        top, bottom = 0, H
        mids = []
        i = 0
        while i < len(hits) and top < bottom:
            depth = hits[i][0]
            crossed = [hits[i]]
            while i + 1 < len(hits) and hits[i + 1][0] - depth < 0.01:
                i += 1
                crossed.append(hits[i])
            i += 1
            current = self.smallest(active)
            for hit in crossed:
                active ^= {hit[3][4]}
            after = self.smallest(active)
            if current == after:
                continue
            if current is None:  # looking in from outside every room
                continue
            s = self.sectors[current]
            own = next((h for h in crossed if h[3][4] == current), crossed[0])
            attributes, along = own[3][5], own[1]
            if own[3][4] != current:
                attributes = {}
            shift = attributes.get("xoff", 0)
            screen_y = lambda z: H / 2 - (z - eye) * FOCAL / depth
            clip = lambda y: max(top, min(bottom, int(math.ceil(y - 0.5))))
            ceiling, floor = clip(screen_y(s["ceil"])), clip(screen_y(s["floor"]))
            self.flat(screen, column, top, ceiling, s["ceil"], s["ceiltex"], s["light"], ray, eye)
            self.flat(screen, column, floor, bottom, s["floor"], s["floortex"], s["light"], ray, eye)
            top, bottom = ceiling, max(ceiling, floor)
            if after is None:
                self.wall(screen, column, top, bottom, attributes.get("tex") or s["wall"], along + shift,
                          s["ceil"], depth, s["light"], eye)
                self.decals(screen, column, top, bottom, attributes, along, own[2], s["floor"], depth, s["light"], eye)
                windows.append((depth, top, top))
                top = bottom
                break
            o = self.sectors[after]
            low = min(s["ceil"], o["ceil"])
            high = max(s["floor"], o["floor"])
            under = clip(screen_y(low)) if o["ceil"] < s["ceil"] else top
            over = clip(screen_y(high)) if o["floor"] > s["floor"] else bottom
            if s["ceiltex"] == "sky" and o["ceiltex"] == "sky":
                self.flat(screen, column, top, under, s["ceil"], "sky", 255, ray, eye)
            elif under > top:
                name = attributes.get("upper") or attributes.get("tex") or o.get("upper") or o["wall"]
                self.wall(screen, column, top, under, name, along + shift, o["ceil"] + 128, depth, s["light"], eye)
                self.decals(screen, column, top, under, attributes, along, own[2], s["floor"], depth, s["light"], eye)
            if over < bottom:
                name = attributes.get("lower") or attributes.get("tex") or o.get("lower") or o["wall"]
                self.wall(screen, column, over, bottom, name, along + shift, o["floor"], depth, s["light"], eye)
                self.decals(screen, column, over, bottom, attributes, along, own[2], s["floor"], depth, s["light"], eye)
            top, bottom = max(top, under), min(bottom, over)
            if attributes.get("mid"):
                mids.append((top, bottom, attributes["mid"], along, high, depth, s["light"]))
            windows.append((depth, top, bottom))
        for top, bottom, name, along, base, depth, light in reversed(mids):
            picture = self.texture("sprites", name)
            if picture:
                self.wall(screen, column, top, bottom, name, along, base + picture[1], depth, light, eye, "sprites")

    def decals(self, screen, column, top, bottom, attributes, along, length, floor, depth, light, eye):
        found = attributes.get("decals", [])
        found = [found] if isinstance(found, dict) else list(found)
        if "switch" in attributes or "button" in attributes:
            default = "lever" if "switch" in attributes else "button"
            found.append({"pic": attributes.get("decal", default), "x": attributes.get("x", length / 2),
                          "z": attributes.get("z", 48)})
        if not found:
            return
        for d in found:
            texture = self.texture("sprites", "dc" + d.get("pic", ""))
            if not texture:
                continue
            w, h = texture[0], texture[1]
            u = along - (d.get("x", length / 2) - w / 2)
            if 0 <= u < w:
                self.wall(screen, column, top, bottom, "dc" + d["pic"], u, floor + d.get("z", 48) + h / 2,
                          depth, light, eye, "sprites")

    def draw_things(self, screen, windows, fx, fy, rx, ry, eye):
        seen = []
        for t in self.editor.level.data["things"]:
            sprite = self.editor.things_table.get(t["type"], (None,))[0]
            dx, dy = t["x"] - self.x, t["y"] - self.y
            depth = dx * fx + dy * fy
            if sprite and depth > 8:
                seen.append((depth, dx * rx + dy * ry, sprite, t["x"], t["y"]))
        for depth, right, sprite, x, y in sorted(seen, reverse=True):
            texture = self.texture("sprites", sprite)
            if not texture:
                continue
            w, h, cols, solid = texture
            room = self.smallest(self.sectors_at(x, y))
            if room is None:
                continue
            s = self.sectors[room]
            scale = FOCAL / depth
            left = W / 2 + right * scale - w * scale / 2
            foot = H / 2 - (s["floor"] - eye) * scale
            head = foot - h * scale
            table = self.shade(s["light"], depth)
            for column in range(max(0, int(left)), min(W, int(left + w * scale))):
                top, bottom = 0, H
                for at, upper, lower in windows[column]:
                    if at >= depth:
                        break
                    top, bottom = upper, lower
                u = min(w - 1, max(0, int((column + 0.5 - left) / scale)))
                strip, holes = cols[u].translate(table), solid[u]
                for row in range(max(top, int(head)), min(bottom, int(foot))):
                    v = min(h - 1, max(0, int((row + 0.5 - head) / scale)))
                    if holes[v]:
                        at = (row * W + column) * 3
                        screen[at:at + 3] = strip[v * 3:v * 3 + 3]
