#!/usr/bin/env python3
"""Builds game art in data/ from the generated sources in art/.

    python tools/build_art.py

The sources are PixelLab pictures (truecolor PNGs, any palette; mkpak
dithers them to the game palette when packing). This script only arranges
them into what the engine expects:

art/faces/ -> data/hud/faces.png
    base.png (healthy, looking ahead), grin.png, rage.png, p1..p4.png (the
    base face increasingly hurt) and dead.png, all 32x32. Output: 26 frames
    of 24x29, in the order src/hud.c expects: for each of 5 pain levels
    straight, left, right, grin, rage; then dead. Built by code:
      * left / right: the pupils moved to that side and the head shifted a
        pixel, so the glance reads at this size;
      * grin / rage when hurt: the injuries of that pain level (every pixel
        where p<n> differs from base, outside the mouth) laid over them.

art/weapons/ -> data/sprites/w_*.png
    knife.png, pistol.png, shotgun.png, shotgun_open.png, shotgun_load.png:
    first-person views, drawn 1:1 with their bottom edge at the bottom of
    the 3D view, RIGHT pixels right of centre. Arms that leave the picture at a side are
    extended along their own direction past the screen edge (a cut-off arm
    would show in mid-screen). The other frames are moved copies (knife
    swing, recoil), and the muzzle flashes are drawn here. The bottom LOWER
    rows are cut off, so the weapons sit that much lower in the view.

art/effects/ -> data/sprites/{puff,spark}1..4.png
    Bullet puff (puff1-3) and knife spark (spark1-3), 32x32, halved to
    16x16 (puffs averaged, sparks keeping their brightest pixels so small
    dots survive). The fourth frame of each fades the third out.

art/props/ -> data/sprites/{lamp,column,barrel}.png
    Cropped to the object; the barrel is scaled to barrel height.
    art/props/unused/ holds props with no thing type yet.
"""

import struct
import zlib
import math
import random
from pathlib import Path

import mkpak
from shortnames import short_path

ROOT = Path(__file__).resolve().parent.parent
ART = ROOT / "art"
DATA = ROOT / "data"
CLEAR = (0, 0, 0, 0)


class Pic:
    def __init__(self, w, h, px=None):
        self.w, self.h = w, h
        self.px = px if px is not None else [CLEAR] * (w * h)

    @staticmethod
    def load(path):
        png = mkpak.read_png(short_path(path))
        return Pic(png.width, png.height, [tuple(c) for c in png.rgba])

    def get(self, x, y):
        return self.px[y * self.w + x] if 0 <= x < self.w and 0 <= y < self.h else CLEAR

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y * self.w + x] = c

    def solid(self, x, y):
        return self.get(x, y)[3] >= 128

    def bbox(self):
        pts = [(i % self.w, i // self.w) for i, c in enumerate(self.px) if c[3] >= 128]
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        return min(xs), min(ys), max(xs), max(ys)

    def crop(self, x0, y0, x1, y1):
        out = Pic(x1 - x0 + 1, y1 - y0 + 1)
        for y in range(out.h):
            for x in range(out.w):
                out.set(x, y, self.get(x0 + x, y0 + y))
        return out

    def save(self, path):
        mkpak.write_png(short_path(path), self.w, self.h, self.px)


# --- faces ---------------------------------------------------------------------

FACE = 32
FACE_W, FACE_H = 24, 29
FACE_X, FACE_Y = 4, 3                 # crop of the 32x32 source
EYES = (((11, 14), (12, 14)), ((17, 14), (18, 14)))   # (white, pupil); pupils right in base
MOUTH = (9, 17, 22, 23)               # x0, y0, x1, y1: kept from grin/rage
HEAD_ROWS = range(2, 24)              # rows moved for a glance (shoulders stay)
DIFF = 24                             # colour difference that counts as an injury


def load_face(name):
    pic = Pic.load(ART / "faces" / f"{name}.png")
    if (pic.w, pic.h) != (FACE, FACE):
        raise SystemExit(f"art/faces/{name}.png must be {FACE}x{FACE}")
    return pic


def injuries(base, hurt):
    marks = {}
    for y in range(FACE):
        for x in range(FACE):
            if MOUTH[0] <= x <= MOUTH[2] and MOUTH[1] <= y <= MOUTH[3]:
                continue
            a, b = base.get(x, y), hurt.get(x, y)
            if sum(abs(a[i] - b[i]) for i in range(3)) > DIFF:
                marks[(x, y)] = b
    return marks


def marked(pic, marks):
    out = Pic(pic.w, pic.h, pic.px[:])
    for (x, y), c in marks.items():
        out.set(x, y, c)
    return out


def glance(pic, side):
    """side -1 = left, +1 = right."""
    eyes = Pic(pic.w, pic.h, pic.px[:])
    if side < 0:
        for (wx, wy), (px, py) in EYES:
            a, b = pic.get(wx, wy), pic.get(px, py)
            eyes.set(wx, wy, b)
            eyes.set(px, py, a)
    out = Pic(pic.w, pic.h, eyes.px[:])
    bg = pic.get(0, 0)
    for y in HEAD_ROWS:
        for x in range(pic.w):
            out.set(x, y, src if (src := eyes.get(x - side, y))[3] else bg)
    return out


def build_faces():
    base, grin, rage = load_face("base"), load_face("grin"), load_face("rage")
    frames = []
    for pic in [base] + [load_face(f"p{n}") for n in range(1, 5)]:
        marks = injuries(base, pic)
        frames += [pic, glance(pic, -1), glance(pic, +1), marked(grin, marks), marked(rage, marks)]
    frames.append(load_face("dead"))
    strip = Pic(FACE_W * len(frames), FACE_H)
    for i, f in enumerate(frames):
        face = f.crop(FACE_X, FACE_Y, FACE_X + FACE_W - 1, FACE_Y + FACE_H - 1)
        for y in range(FACE_H):
            for x in range(FACE_W):
                strip.set(i * FACE_W + x, y, face.get(x, y))
    strip.save(DATA / "hud" / "faces.png")
    return 1


# --- first-person weapons ----------------------------------------------------------

VIEW_W = 320       # src/render.h R_VIEW_W
PAD = 240          # room each side for extended arms (canvas stays centred)
RIGHT = 48         # pixels the weapons sit right of centre: a right-handed hero
# A weapon aimed straight ahead is drawn in the middle of the view instead:
# x = C of its picture, moved by C - x, lands on the centre.
C = 80 - RIGHT
BOB = 16           # sideways weapon bob when walking (MAXBOB in src/p_user.c)
LOWER = 40         # pixels of the weapons below the bottom of the view


def arm_cut(pic, col):
    """The rows of the arm cut off at column col: its longest solid run
    (other things, like a gun barrel, can touch the same column)."""
    runs, run = [], []
    for y in range(pic.h + 1):
        if y < pic.h and pic.solid(col, y):
            run.append(y)
        elif run:
            runs.append(run)
            run = []
    return max(runs, key=len) if runs else []


def edge_direction(pic, edge, cut, inner, col):
    """Direction (dx, dy per step) of the arm cut off at column col (rows
    cut): from the middle of the arm at column inner, a few pixels in, to
    the middle of the cut."""
    near = [y for y in range(cut[0] - 8, cut[-1] + 9) if pic.solid(inner, y)]
    if not near:
        return None
    a, b = sum(near) / len(near), sum(cut) / len(cut)
    return (edge, (b - a) / abs(col - inner))


def weapon_frame(src, arms, dx=0, dy=0):
    """src moved by (dx, dy) on a canvas PAD wider each side, bottom edge
    anchored. arms: the sides ("left", "right") where an arm is cut off by
    the edge of the picture; those are extended along their direction (and,
    when the frame moves up, the bottom of that arm too). Other arms at the
    bottom edge are continued straight down."""
    w, h = src.w + 2 * PAD, src.h
    out = Pic(w, h)
    for y in range(src.h):
        for x in range(src.w):
            if src.solid(x, y):
                out.set(PAD + RIGHT + dx + x, dy + y, src.get(x, y))

    x0, _, x1, _ = src.bbox()
    for side in arms:
        edge, col = (-1, x0) if side == "left" else (1, x1)
        cut = arm_cut(src, col)
        d = edge_direction(src, edge, cut, col - 8 * edge, col) if cut else None
        if d is None:
            raise SystemExit(f"no arm at the {side} edge")
        starts = [(col, y) for y in cut]
        if dy < 0:  # the bottom row moved up: extend it along the same arm
            starts += [(x, src.h - 1) for x in range(src.w) if src.solid(x, src.h - 1)
                       and (x - (x0 + x1) / 2) * edge > 0]
        for sx, sy in starts:
            c = src.get(sx, sy)
            for t in range(1, w):
                nx = PAD + RIGHT + dx + sx + d[0] * t
                ny = dy + sy + round(d[1] * t)
                if not (0 <= nx < w) or ny >= h:
                    break
                if out.get(nx, ny)[3] < 128:
                    out.set(nx, ny, c)
    # Anything else at the bottom edge (an arm leaving downwards) is
    # continued straight down when the frame moves up.
    for x in range(src.w):
        if src.solid(x, src.h - 1):
            for y in range(dy + src.h, h):
                if out.get(PAD + RIGHT + dx + x, y)[3] < 128:
                    out.set(PAD + RIGHT + dx + x, y, src.get(x, src.h - 1))
    return out


FIRE = ((255, 120, 20), (255, 210, 60), (255, 255, 230), (255, 230, 90))
PLASMA = ((20, 120, 255), (60, 220, 255), (230, 255, 255), (120, 240, 255))


def flash(like, x, y, r, colours=FIRE):
    """A muzzle flash centred on (x, y) of the source picture."""
    out = Pic(like.w, like.h)
    cx, cy = PAD + RIGHT + x, y
    rings = ((r, colours[0] + (255,)), (r * 2 // 3, colours[1] + (255,)),
             (r // 3, colours[2] + (255,)))
    for rad, c in rings:
        for yy in range(-rad, rad + 1):
            for xx in range(-rad, rad + 1):
                if xx * xx + yy * yy <= rad * rad:
                    out.set(cx + xx, cy + yy, c)
    for ddx, ddy in ((1, 0), (-1, 0), (0, -1), (1, -1), (-1, -1), (1, 1), (-1, 1)):
        n = r + r // 2 if ddy <= 0 else r
        for t in range(r // 2, n):
            out.set(cx + ddx * t, cy + ddy * t, colours[3] + (255,))
    return out


def burst(like, x, y, size):
    """The pistol's and submachine gun's muzzle flash: the drawn burst
    (art/weapons/muzzleflash.png), `size` pixels across, centred on (x, y)
    of the source picture."""
    src = Pic.load(ART / "weapons" / "muzzleflash.png")
    left, top, right, bottom = src.bbox()
    w, h = right - left + 1, bottom - top + 1
    out = Pic(like.w, like.h)
    cx, cy = PAD + RIGHT + x, y
    for yy in range(size):
        for xx in range(size):
            c = src.get(left + (2 * xx + 1) * w // (2 * size), top + (2 * yy + 1) * h // (2 * size))
            if c[3] >= 128:
                out.set(cx - size // 2 + xx, cy - size // 2 + yy, c[:3] + (255,))
    return out


def fit(lower, *pics):
    """Drops the empty rows above all the frames of a weapon (they share a
    height) and the bottom `lower` rows, which puts the weapon that much
    lower on the screen (the game draws its bottom edge at the bottom of
    the view)."""
    top = min(p.bbox()[1] for p in pics if any(c[3] for c in p.px))
    # Keep only the columns that can reach the screen: the view is VIEW_W
    # wide around the centre the game puts at the middle of the picture,
    # and walking bobs the weapon up to BOB pixels sideways.
    left = pics[0].w // 2 - VIEW_W // 2 - BOB
    return [p.crop(left, top, left + VIEW_W + 2 * BOB - 1, p.h - 1 - lower) for p in pics]


def build_weapons():
    def load(name):
        """The picture without empty rows at the bottom: arms must reach
        the bottom edge, which goes at the bottom of the view."""
        pic = Pic.load(ART / "weapons" / f"{name}.png")
        return pic.crop(0, 0, pic.w - 1, pic.bbox()[3])

    out = {}

    R, LR = ("right",), ("left", "right")
    # Empty rows on top, or the thrust (moved up 20) loses the tip.
    drawn = load("knife")
    knife = Pic(drawn.w, drawn.h + 20)
    for y in range(drawn.h):
        for x in range(drawn.w):
            knife.set(x, y + 20, drawn.get(x, y))
    out["w_knife"], out["w_knife2"], out["w_knife3"] = fit(LOWER,
        weapon_frame(knife, R),              # ready
        weapon_frame(knife, R, 14, 18),      # drawn back
        weapon_frame(knife, R, -12, -20))    # thrust

    pistol = load("pistol")
    ready, recoil = weapon_frame(pistol, R), weapon_frame(pistol, R, 2, -7)
    out["w_pistol"], out["w_pistol2"], out["w_pflash"] = fit(LOWER,
        ready, recoil, burst(recoil, 36 + 2, 25 - 7, 34))

    shotgun = load("shotgun")
    recoil = weapon_frame(shotgun, R, 3, -8)
    out["w_sgun"], out["w_sgun2"], out["w_sgun3"], out["w_sgun4"], out["w_sflash"] = fit(LOWER,
        weapon_frame(shotgun, R), recoil,
        weapon_frame(load("shotgun_open"), R), weapon_frame(load("shotgun_load"), LR),
        flash(recoil, 38 + 3, 20 - 8, 13))

    # The submachine gun (inspired by the MP5), both arms leaving at the
    # bottom: held sideways, but aimed straight ahead while firing, with a
    # small kick and a flash at the front sight on every shot.
    # Aimed, it is drawn in the middle (C: the sight at the centre).
    smg, aimed = load("smg"), load("smg_fire")
    recoil = weapon_frame(aimed, (), C - 80, -4)
    out["w_smg"], out["w_smg2"], out["w_smg3"], out["w_smgflash"] = fit(LOWER,
        weapon_frame(smg, ()), recoil, weapon_frame(aimed, (), C - 80),
        burst(recoil, C, 30 - 4, 30))

    # The grenade launcher, held pointing up and left like the shotgun; it
    # kicks up on firing, then breaks open to take the next grenade.
    # Aimed straight ahead to fire (w_gl4, then the kick).
    # Its pictures are 150 wide: the centre is x 75, so the sight (75) is
    # placed as an 80 would be on a 160-wide one.
    LAUNCHER_SIGHT, LAUNCHER_MUZZLE = 80, 17
    launcher, aimed = load("launcher"), load("launcher_fire")
    recoil = weapon_frame(aimed, (), C - LAUNCHER_SIGHT, -10)
    out["w_gl"], out["w_gl2"], out["w_gl3"], out["w_gl4"], out["w_glflash"] = fit(LOWER,
        weapon_frame(launcher, R), recoil, weapon_frame(load("launcher_load"), R),
        weapon_frame(aimed, (), C - LAUNCHER_SIGHT), flash(recoil, C - 5, LAUNCHER_MUZZLE - 10, 10))

    # The plasma blaster, held pointing up and left, aimed straight ahead
    # while firing: a small kick and a blue flash at the glowing muzzle on
    # every bolt.
    plasma, aimed = load("plasma"), load("plasma_fire")
    recoil = weapon_frame(aimed, (), C - 75, -3)
    out["w_plas"], out["w_plas2"], out["w_plas3"], out["w_plasflash"] = fit(LOWER,
        weapon_frame(plasma, ()), recoil, weapon_frame(aimed, (), C - 75),
        flash(recoil, C, 23 - 3, 8, PLASMA))

    for name, pic in out.items():
        pic.save(DATA / "sprites" / f"{name}.png")
    build_arms_icon()
    return len(out)


def build_arms_icon():
    """The status bar's weapon icons (data/hud/arms.png, 24x12 a slot, its
    number on the left), shrunk from the pictures in art/ui/arms (made with
    PixelLab)."""
    path = DATA / "hud" / "arms.png"
    arms = Pic.load(path)
    for slot, (name, gain) in enumerate(ARMS_ICONS):
        arms_icon(arms, slot, name, gain)
        arms_digit(arms, slot)
    arms.save(path)


# Each weapon's picture, and how much it is lightened for the dark bar.
ARMS_ICONS = (("knife", 1.35), ("pistol", 1.35), ("shotgun", 1.35),
              ("smg", 1.35), ("launcher", 1.8), ("plasma", 1.35))


# The slots' numbers, 1 to 6, and their gold from the top row to the bottom one.
ARMS_DIGITS = (
    ("..##.", ".###.", "..##.", "..##.", "..##.", "..##.", "..##.", "#####"),
    (".###.", "##.##", "...##", "...##", "..##.", ".##..", "##...", "#####"),
    ("####.", "...##", "...##", ".###.", "...##", "...##", "...##", "####."),
    ("...##", "..###", ".#.##", "##.##", "#####", "...##", "...##", "...##"),
    ("#####", "##...", "##...", "####.", "...##", "...##", "##.##", ".###."),
    (".###.", "##...", "##...", "####.", "##.##", "##.##", "##.##", ".###."),
)
ARMS_GOLD = ((255, 250, 205), (255, 236, 140), (255, 218, 84), (248, 196, 52),
             (255, 226, 110), (232, 168, 40), (204, 134, 30), (164, 98, 24))
ARMS_EDGE = (44, 24, 8, 255)


def arms_digit(arms, slot):
    """The slot's number, in bevelled gold with a dark edge."""
    bg = arms.get(23, 0)
    for y in range(12):
        for x in range(8):
            arms.set(slot * 24 + x, y, bg)
    lit = {(1 + x, 2 + y) for y, row in enumerate(ARMS_DIGITS[slot]) for x, c in enumerate(row) if c == "#"}
    for x, y in lit:
        for i in (-1, 0, 1):
            for j in (-1, 0, 1):
                arms.set(slot * 24 + x + i, y + j, ARMS_EDGE)
    for x, y in lit:
        arms.set(slot * 24 + x, y, ARMS_GOLD[y - 2] + (255,))


def arms_icon(arms, slot, name, gain):
    bg = arms.get(23, 0)
    for y in range(12):
        for x in range(7, 24):
            arms.set(slot * 24 + x, y, bg)
    icon = Pic.load(ART / "ui" / "arms" / f"{name}.png")
    # The black outline goes first: it would fill half of so small a picture.
    edge = [(x, y) for y in range(icon.h) for x in range(icon.w)
            if icon.solid(x, y) and max(icon.get(x, y)[:3]) < 45
            and not all(icon.solid(x + i, y + j) for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
    for x, y in edge:
        icon.set(x, y, CLEAR)
    icon = icon.crop(*icon.bbox())
    # Shrunk to 16x12 at most (a pixel stays free after the number): each pixel is the
    # average of what it covers, and solid where enough of that is.
    k = min(16 / icon.w, 12 / icon.h)
    w, h = max(1, round(icon.w * k)), max(1, round(icon.h * k))
    ox, oy = slot * 24 + 8 + (16 - w) // 2, (12 - h) // 2
    for y in range(h):
        y0, y1 = y * icon.h / h, (y + 1) * icon.h / h
        for x in range(w):
            x0, x1 = x * icon.w / w, (x + 1) * icon.w / w
            total, cover, rgb = 0.0, 0.0, [0.0, 0.0, 0.0]
            for sy in range(int(y0), min(icon.h, math.ceil(y1))):
                for sx in range(int(x0), min(icon.w, math.ceil(x1))):
                    area = (min(sx + 1, x1) - max(sx, x0)) * (min(sy + 1, y1) - max(sy, y0))
                    total += area
                    c = icon.get(sx, sy)
                    if c[3] >= 128:
                        cover += area
                        for n in range(3):
                            rgb[n] += c[n] * area
            if cover >= total * 0.39:
                arms.set(ox + x, oy + y, tuple(min(255, round(v / cover * gain)) for v in rgb) + (255,))


# --- props ---------------------------------------------------------------------------

# name: height to scale to (None: as drawn, about a map unit a pixel)
PROPS = {"lamp": None, "column": None, "barrel": 36,
         # horror
         "skeleton": 30, "bones": 16, "skullpole": 56, "tombstone": 36, "gravecross": 44,
         "candles": 52, "cage": 44, "coffin": None,
         # street
         "trashcan": 34, "garbage": 36, "firebarrel": 44, "cone": 24, "hydrant": 30,
         "crate": 40, "tires": 36, "newsbox": 46, "flamingo": 48,
         # rock and indoors
         "micstand": 56, "guitar": 44, "drums": 40, "tv": 30, "plant": 44, "cooler": 52,
         # trees
         "deadtree": None, "deadtree2": None, "oak": None, "palm": None,
         # pickups: the submachine gun, the grenade launcher, the plasma
         # blaster, a plasma pack and a crate of grenades; health: a roast
         # turkey and a can of beer
         "p_smg": None, "p_glaunch": None, "p_plasgun": None, "p_plasma": 14,
         "p_grenades": 20, "turkey": 22, "beer": 14,
         # a red orb, the berserker power-up, hovering a little off the floor
         "p_berserk": 24, "p_lifeforce": 24,
         # asbestos boots: negate damaging floors for a while
         "p_boots": 22,
         # body armour, green and heavy blue; the invulnerability icon (HUD only)
         "p_armor": 20, "p_megaarm": 24, "i_invuln": 20,
         # treasure (score only)
         "bills": 10, "coins": 12, "moneybag": 22, "goldbar": 10}


# props that float: pixels of air under them
HOVER = {"p_berserk": 10, "p_lifeforce": 10}


def scaled(pic, height):
    """Box-filtered downscale (alpha-weighted), keeping the aspect ratio."""
    width = max(1, round(pic.w * height / pic.h))
    out = Pic(width, height)
    for y in range(height):
        for x in range(width):
            fx0, fx1 = x * pic.w / width, (x + 1) * pic.w / width
            fy0, fy1 = y * pic.h / height, (y + 1) * pic.h / height
            acc, wsum, area = [0, 0, 0], 0.0, 0.0
            for sy in range(int(fy0), min(pic.h, int(fy1 + 0.999))):
                for sx in range(int(fx0), min(pic.w, int(fx1 + 0.999))):
                    cover = (min(fx1, sx + 1) - max(fx0, sx)) * (min(fy1, sy + 1) - max(fy0, sy))
                    c = pic.get(sx, sy)
                    a = c[3] / 255 * cover
                    for i in range(3):
                        acc[i] += c[i] * a
                    wsum += a
                    area += cover
            if wsum / area >= 0.5:
                out.set(x, y, tuple(round(v / wsum) for v in acc) + (255,))
    return out


# --- monsters --------------------------------------------------------------------

# art/monsters/<name>/<anim>/<direction>/frame_NNN.png as PixelLab exports a
# character's animations. Rotation r of the game's sprites (0 = facing the
# viewer, then clockwise seen from above) is this direction.
DIRECTIONS = ("south", "south-west", "west", "north-west",
              "north", "north-east", "east", "south-east")
# name: sprite prefix, animations that rotate, the one that doesn't (front
# only), the size to draw it at (PixelLab draws every character about as
# tall as its canvas, so the dog would stand as tall as a man), and for a
# floating monster how many pixels (before scaling) it hovers above the
# floor while alive.
MONSTERS = {"zombie": ("zom", ("idle", "walk", "attack"), "death", 1.0, 0),
            "cop": ("cop", ("idle", "walk", "attack"), "death", 1.0, 0),
            "dog": ("dog", ("idle", "walk", "attack"), "death", 0.7, 0),
            "gazer": ("gaz", ("idle", "walk", "attack"), "death", 0.8, 14),
            # also drawn red in the game (cyborgred): a colour swap, no sprites
            "cyborg": ("cyb", ("idle", "walk", "attack"), "death", 1.0, 0),
            # a head taller than a man
            "beast": ("bst", ("idle", "walk", "attack", "spit"), "death", 1.15, 0),
            # the final boss, drawn on a canvas twice as big: twice a man's height
            "demon": ("dmn", ("idle", "walk", "attack", "spit"), "death", 1.0, 0, 128),
            # short; also drawn red in the game (goblinred): a colour swap
            "goblin": ("gob", ("idle", "walk", "attack"), "death", 0.8, 0),
            # a gun on a tripod, bolted down: one picture per rotation (the
            # game uses it for every frame), and the wreck it leaves; also
            # drawn red and green in the game: colour swaps
            "turret": ("tur", ("idle",), "death", 0.72, 0),
            # a clawed, horned beast that crawls and rears up: the game's
            # charger, which also runs with its walk frames
            "charger": ("chg", ("idle", "walk", "attack"), "death", 0.8, 0)}
# PixelLab canvases are centred on a 64-pixel one, feet on its bottom row (a
# sixth entry above gives another size)
FOOT = 64
# Monsters are drawn in rotations 0-4 only: the game shows 5-7 as 3-1
# mirrored, as Doom does, which saves three sprites in eight. One that
# doesn't look right mirrored goes here, and gets all_sides in the game.
ALL_SIDES = set()
# Animations shown with fewer frames than PixelLab drew: the ones kept.
KEEP_FRAMES = {("demon", "idle"): (0, 2),  # breathing in and out
               ("goblin", "attack"): (0, 1, 2, 3, 5, 6),
               # the beast: 9 frames each, of which 4 are shown (the attack
               # crouches and swipes with a claw)
               ("charger", "idle"): (0, 2, 5, 7),
               ("charger", "attack"): (0, 2, 3, 6)}  # not the one lying flat


def build_monsters():
    """Every frame cut to one box, centred on the feet, so the sprites'
    bottom-centre origin keeps the monster in place as it turns and moves.
    The death frames are dropped to the floor one by one."""
    count = 0
    for name, (prefix, rotating, front, scale, lift, *canvas) in MONSTERS.items():
        foot = canvas[0] if canvas else FOOT
        def save(pic, sprite):
            if scale != 1.0:
                pic = scaled(pic, round(pic.h * scale))
            pic.save(DATA / "sprites" / f"{sprite}.png")
        root = ART / "monsters" / name
        frames = lambda anim, d: [Pic.load(f) for f in sorted((root / anim / d).glob("frame_*.png"))]
        anims = {a: [frames(a, d) for d in DIRECTIONS] for a in rotating}
        for a in anims:
            if (name, a) in KEEP_FRAMES:
                anims[a] = [[pics[i] for i in KEEP_FRAMES[(name, a)]] if pics else [] for pics in anims[a]]
        for old in (DATA / "sprites").glob(f"{prefix}[waids][0-9]*.png"):  # no leftovers
            old.unlink()
        death = frames(front, "south")
        # The box, in the coordinates of the 64-pixel canvas: as wide on
        # each side of the centre, from the highest pixel to the feet.
        half, top = 0, foot
        for pics in [f for dirs in anims.values() for f in dirs] + [death]:
            for pic in pics:
                s = (pic.w - foot) // 2
                x0, y0, x1, _ = pic.bbox()
                half = max(half, foot // 2 - (x0 - s), x1 - s - (foot // 2 - 1))
                if pics is not death:
                    top = min(top, y0 - s)
        height = foot - top
        for anim, dirs in anims.items():
            for r, pics in enumerate(dirs):
                if name not in ALL_SIDES and r > 4:
                    continue
                for f, pic in enumerate(pics):
                    s = (pic.w - foot) // 2
                    out = pic.crop(s + foot // 2 - half, s + top, s + foot // 2 - 1 + half, s + foot - 1)
                    if lift:
                        out = out.crop(0, 0, out.w - 1, out.h - 1 + lift)  # blank rows below
                    save(out, f"{prefix}_{anim}{f + 1}_{r}")
                    count += 1
        for f, pic in enumerate(death):
            s = (pic.w - foot) // 2
            bottom = pic.bbox()[3]
            out = pic.crop(s + foot // 2 - half, bottom - height + 1, s + foot // 2 - 1 + half, bottom)
            save(out, f"{prefix}_die{f + 1}")
            count += 1
    return count


# --- title screen -------------------------------------------------------------

def median_cut(colors, count):
    """Up to `count` colors for a list of (r, g, b): the box with the widest
    channel is split at its median until there are enough."""
    boxes = [sorted(set(colors))]
    while len(boxes) < count:
        best, axis, spread = None, 0, 0
        for i, box in enumerate(boxes):
            if len(box) < 2:
                continue
            for a in range(3):
                vals = [c[a] for c in box]
                if max(vals) - min(vals) > spread:
                    best, axis, spread = i, a, max(vals) - min(vals)
        if best is None:
            break
        box = sorted(boxes.pop(best), key=lambda c: c[axis])
        boxes += [box[:len(box) // 2], box[len(box) // 2:]]
    return [tuple(sum(c[a] for c in box) // len(box) for a in range(3)) for box in boxes]


def write_indexed(path, w, h, palette, indices):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    raw = b"".join(b"\0" + bytes(indices[y * w:(y + 1) * w]) for y in range(h))
    pal = b"".join(bytes(c) for c in palette).ljust(768, b"\0")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x89PNG\r\n\x1a\n"
                     + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 3, 0, 0, 0))
                     + chunk(b"PLTE", pal) + chunk(b"IDAT", zlib.compress(raw, 9))
                     + chunk(b"IEND", b""))


def build_title():
    """art/title/title.png (320x200, no text) and the game's name,
    art/title/logo.png, plus a logo per language in art/title/lang/<code>/,
    share one palette: color 0 is black, and transparent in the logos.
    The game fades into this palette and draws the logo over the picture."""
    root = ART / "title"
    title = Pic.load(root / "title.png")
    logos = {None: Pic.load(root / "logo.png")}
    for path in sorted((root / "lang").glob("*/logo.png")):
        logos[path.parent.name] = Pic.load(path)
    colors = [c[:3] for c in title.px]
    for logo in logos.values():
        colors += [c[:3] for c in logo.px if c[3] >= 128]
    palette = [(0, 0, 0)] + median_cut(colors, 255)
    cache = {}

    def nearest(c, first):
        key = (c, first)
        if key not in cache:
            cache[key] = min(range(first, len(palette)), key=lambda i: (
                2 * (palette[i][0] - c[0]) ** 2 + 4 * (palette[i][1] - c[1]) ** 2
                + 3 * (palette[i][2] - c[2]) ** 2))
        return cache[key]

    write_indexed(DATA / "gfx" / "title.png", title.w, title.h, palette,
                  [nearest(c[:3], 0) for c in title.px])
    for code, logo in logos.items():
        path = DATA / "gfx" / "logo.png" if code is None else DATA / "lang" / code / "gfx" / "logo.png"
        write_indexed(path, logo.w, logo.h, palette,
                      [nearest(c[:3], 1) if c[3] >= 128 else 0 for c in logo.px])
    return len(logos)


def build_ending():
    """art/ending/ending.png (320x192: the hero shaking the President's hand,
    from PixelLab, with a dark band under it) becomes the 320x200 win screen,
    gfx/win.png, with a palette of its own: the top 10 rows of sky are cut
    to widen the band, and black fills the bottom. The game scrolls the
    ending text over the band."""
    pic = Pic.load(ART / "ending" / "ending.png")
    pic = pic.crop(0, 10, pic.w - 1, pic.h - 1)
    colors = [c[:3] for c in pic.px]
    palette = [(0, 0, 0)] + median_cut(colors, 255)
    cache = {}

    def nearest(c):
        if c not in cache:
            cache[c] = min(range(len(palette)), key=lambda i: (
                2 * (palette[i][0] - c[0]) ** 2 + 4 * (palette[i][1] - c[1]) ** 2
                + 3 * (palette[i][2] - c[2]) ** 2))
        return cache[c]

    indices = [nearest(c[:3]) for c in pic.px] + [0] * (pic.w * (200 - pic.h))
    write_indexed(DATA / "gfx" / "win.png", pic.w, 200, palette, indices)


# Where the three panels of a comic page go: the picture of each, x and y.
COMIC_PANELS = (("a", 4, 4), ("b", 200, 4), ("c", 200, 72))
COMIC_PAGES = 3


def build_comics():
    """The pages shown after levels 8, 16 and 24: art/comic/<page><panel>.png
    (from PixelLab: a 188x132 panel of the hero, and two of 116x64 of what
    surrounds him) put together as gfx/comic<page>.png, 320x200 with a
    palette of its own, each panel in a white frame. The game scrolls the
    page's text under them, as on the ending, so the palette starts with
    the exact shades the text is drawn in."""
    text_colors = []
    # As in src/font.c: 16 shades from black through `mid` (at 70%) to `top`,
    # for the white, red, gold and gray text.
    for mid, top in (((179, 179, 179), (255, 255, 255)), ((179, 0, 0), (255, 0, 0)),
                     ((200, 150, 30), (255, 240, 140)), ((110, 110, 110), (150, 150, 150))):
        for shade in range(1, 16):
            t = shade / 15
            a, b, k = ((0, 0, 0), mid, t / 0.7) if t <= 0.7 else (mid, top, (t - 0.7) / 0.3)
            text_colors.append(tuple(round(a[i] + (b[i] - a[i]) * k) for i in range(3)))
    for page in range(1, COMIC_PAGES + 1):
        colors = [(0, 0, 0)] * (320 * 200)

        def put(x, y, c):
            colors[y * 320 + x] = c

        for panel, left, top in COMIC_PANELS:
            pic = Pic.load(ART / "comic" / f"{page}{panel}.png")
            for y in range(-1, pic.h + 1):
                for x in range(-1, pic.w + 1):
                    inside = 0 <= x < pic.w and 0 <= y < pic.h
                    put(left + x, top + y, pic.get(x, y)[:3] if inside else (230, 226, 214))
        palette = [(0, 0, 0)] + text_colors + median_cut(colors, 255 - len(text_colors))
        cache = {}

        def nearest(c):
            if c not in cache:
                cache[c] = min(range(len(palette)), key=lambda i: (
                    2 * (palette[i][0] - c[0]) ** 2 + 4 * (palette[i][1] - c[1]) ** 2
                    + 3 * (palette[i][2] - c[2]) ** 2))
            return cache[c]

        write_indexed(DATA / "gfx" / f"comic{page}.png", 320, 200, palette,
                      [nearest(c) for c in colors])
    return COMIC_PAGES


# The glass of the arcade monitor in art/scores/crt.png, which gets scanlines.
CRT_GLASS = (42, 18, 278, 181)


def build_scores():
    """art/scores/crt.png (320x200, an arcade monitor from PixelLab) becomes
    the high score screen's background, gfx/scores.png, with scanlines across
    its glass and a palette of its own: half the picture's colors, half
    taken from the game's, so the text over it has its golds and reds."""
    pic = Pic.load(ART / "scores" / "crt.png")
    x0, y0, x1, y1 = CRT_GLASS
    colors = []
    for y in range(pic.h):
        for x in range(pic.w):
            c = pic.get(x, y)[:3]
            if y % 2 and x0 <= x < x1 and y0 <= y < y1:
                c = tuple(v * 3 // 4 for v in c)
            colors.append(c)
    game = (DATA / "palette.pal").read_bytes()
    palette = ([(0, 0, 0)] + median_cut(colors, 127)
               + median_cut([tuple(game[i:i + 3]) for i in range(0, 768, 3)], 128))
    cache = {}

    def nearest(c):
        if c not in cache:
            cache[c] = min(range(len(palette)), key=lambda i: (
                2 * (palette[i][0] - c[0]) ** 2 + 4 * (palette[i][1] - c[1]) ** 2
                + 3 * (palette[i][2] - c[2]) ** 2))
        return cache[c]

    write_indexed(DATA / "gfx" / "scores.png", pic.w, pic.h, palette, [nearest(c) for c in colors])


# --- skies ------------------------------------------------------------------------

SKY_W, SKY_H = 256, 128  # 256 texels are a quarter turn: it repeats 4 times


def build_skies():
    """art/skies/sky<n>.png, drawn wider than the sky, become seamless
    256x128 sky textures. The columns past 256 overlap the first ones: each
    row switches from the overlap (on the left) to the picture's own pixels
    at the point where the two look most alike, along a seam that winds
    through the overlap and moves at most one column a row ("image
    quilting"). So the right edge runs on into the left one with no cloud
    cut or faded."""
    count = 0
    for path in sorted((ART / "skies").glob("sky*.png")):
        src = Pic.load(path)
        if src.h != SKY_H:
            src = scaled(src, SKY_H)
        extra = src.w - SKY_W
        if extra <= 2:
            raise SystemExit(f"{path}: needs to be wider than {SKY_W} to hide the seam")

        def cost(x, y):
            a, b = src.get(x, y), src.get(SKY_W + x, y)
            return sum(abs(a[i] - b[i]) for i in range(3))

        # Cheapest seam from top to bottom, by dynamic programming.
        total = [[cost(x, 0) for x in range(extra)]]
        for y in range(1, SKY_H):
            prev = total[-1]
            total.append([cost(x, y) + min(prev[max(0, x - 1):x + 2]) for x in range(extra)])
        seam = [0] * SKY_H
        seam[-1] = min(range(extra), key=lambda x: total[-1][x])
        for y in range(SKY_H - 2, -1, -1):
            x = seam[y + 1]
            seam[y] = min(range(max(0, x - 1), min(extra, x + 2)), key=lambda c: total[y][c])

        out = Pic(SKY_W, SKY_H)
        for y in range(SKY_H):
            for x in range(SKY_W):
                c = src.get(SKY_W + x, y) if x < seam[y] else src.get(x, y)
                out.set(x, y, c[:3] + (255,))
        out.save(DATA / "textures" / path.name)
        count += 1
    return count


# Switch and button wall textures: art/switches/{lever,button}[_on].png
# panels set into some of the walls. Switch walls are lower-unpegged (see
# tools/mapbuild.py), so the texture's bottom row is on the floor and the
# panel's centre sits PANEL_Y units above it, about chest height.
SWITCH_WALLS = {"tech": "tech1", "metal": "metal1", "stone": "stone1", "brick": "brick1",
                "conc": "concrete1"}
SWITCH_PANELS = {"sw": "lever", "bt": "button"}
PANEL_Y = 48


def build_switches():
    count = 0
    for prefix, panel in SWITCH_PANELS.items():
        pics = {state: Pic.load(ART / "switches" / f"{panel}{state}.png") for state in ("", "_on")}
        boxes = [pic.bbox() for pic in pics.values()]  # one crop: off and on line up
        box = (min(b[0] for b in boxes), min(b[1] for b in boxes),
               max(b[2] for b in boxes), max(b[3] for b in boxes))
        for state, pic in pics.items():
            pic = pic.crop(*box)
            for name, wall in SWITCH_WALLS.items():
                out = Pic.load(DATA / "textures" / f"{wall}.png")
                x0 = (out.w - pic.w) // 2
                y0 = out.h - PANEL_Y - pic.h // 2
                for y in range(pic.h):  # a soft shadow down and to the right
                    for x in range(pic.w):
                        if pic.solid(x, y):
                            for dx, dy in ((1, 1), (2, 2)):
                                c = out.get(x0 + x + dx, y0 + y + dy)
                                if not pic.solid(x + dx, y + dy):
                                    out.set(x0 + x + dx, y0 + y + dy,
                                            (c[0] * 3 // 5, c[1] * 3 // 5, c[2] * 3 // 5, 255))
                for y in range(pic.h):
                    for x in range(pic.w):
                        if pic.solid(x, y):
                            out.set(x0 + x, y0 + y, pic.get(x, y)[:3] + (255,))
                out.save(DATA / "textures" / f"{prefix}{name}{state}.png")
                count += 1
    return count


def build_decals():
    """art/decals/<name>.png become the wall decals data/sprites/dc_<name>.png,
    cropped to what is drawn; the switch and button panels of
    art/switches/ become dc_lever, dc_button and their _on versions, off
    and on cropped alike so they line up."""
    count = 0
    for path in sorted((ART / "decals").glob("*.png")):
        pic = Pic.load(path)
        pic.crop(*pic.bbox()).save(DATA / "sprites" / f"dc_{path.stem}.png")
        count += 1
    for panel in SWITCH_PANELS.values():
        pics = {state: Pic.load(ART / "switches" / f"{panel}{state}.png") for state in ("", "_on")}
        boxes = [pic.bbox() for pic in pics.values()]
        box = (min(b[0] for b in boxes), min(b[1] for b in boxes),
               max(b[2] for b in boxes), max(b[3] for b in boxes))
        for state, pic in pics.items():
            pic.crop(*box).save(DATA / "sprites" / f"dc_{panel}{state}.png")
            count += 1
    return count


# What is left of the props that can be smashed (art/props/wreck/), saved as
# w_<name>.png and shrunk by as much as the whole prop is.
WRECKS = ("tv", "cooler", "crate", "flamingo", "hydrant", "newsbox", "trashcan",
          "plant", "drums", "guitar", "cone", "tombstone")


def build_wrecks():
    for name in WRECKS:
        whole = Pic.load(ART / "props" / f"{name}.png").bbox()
        pic = Pic.load(ART / "props" / "wreck" / f"{name}.png")
        pic = pic.crop(*pic.bbox())
        height = PROPS[name]
        if height:
            pic = scaled(pic, max(1, round(pic.h * height / (whole[3] - whole[1]))))
        pic.save(DATA / "sprites" / f"w_{name}.png")


def build_props():
    build_wrecks()
    for name, height in PROPS.items():
        pic = Pic.load(ART / "props" / f"{name}.png")
        pic = pic.crop(*pic.bbox())
        if height:
            pic = scaled(pic, height)
        if name in HOVER: # transparent rows underneath lift it off the floor
            lifted = Pic(pic.w, pic.h + HOVER[name])
            for y in range(pic.h):
                for x in range(pic.w):
                    lifted.set(x, y, pic.get(x, y))
            pic = lifted
        pic.save(DATA / "sprites" / f"{name}.png")
    return len(PROPS)


# --- impact effects ------------------------------------------------------------------

def half_bright(pic):
    """Halves a picture: each 2x2 block becomes its brightest solid pixel."""
    out = Pic(pic.w // 2, pic.h // 2)
    for y in range(out.h):
        for x in range(out.w):
            block = [pic.get(2 * x + i, 2 * y + j) for j in (0, 1) for i in (0, 1)]
            solid = [c for c in block if c[3] >= 128]
            if solid:
                out.set(x, y, max(solid, key=lambda c: c[0] + c[1] + c[2]))
    return out


def fade(pic, keep, darken):
    """The picture thinned to about `keep` of its pixels (a fixed scatter)
    and darkened: a frame of it vanishing."""
    out = Pic(pic.w, pic.h)
    for y in range(pic.h):
        for x in range(pic.w):
            c = pic.get(x, y)
            if c[3] >= 128 and ((x * 7 + y * 13 + x * y) % 10) < keep * 10:
                out.set(x, y, tuple(round(v * darken) for v in c[:3]) + (255,))
    return out


def build_effects():
    load = lambda name: Pic.load(ART / "effects" / f"{name}.png")
    puffs = [scaled(load(f"puff{n}"), 16) for n in (1, 2, 3)]
    sparks = [half_bright(load(f"spark{n}")) for n in (1, 2, 3)]
    puffs.append(fade(puffs[2], 0.4, 1.0))
    sparks.append(fade(sparks[2], 0.4, 0.6))
    blood = [scaled(load(f"blood{n}"), 16) for n in (1, 2, 3, 4)]
    booms = [load(f"boom{n}") for n in (1, 2, 3, 4, 5)]  # full size, 64x64
    # The gazer's energy ball, flying, and its burst (32x32 drawn).
    balls = [scaled(load(f"ball{n}"), 16) for n in (1, 2, 3)]
    zaps = [scaled(load(f"zap{n}"), 24) for n in (1, 2, 3, 4)]
    # The plasma blaster's bolt, flickering, and its blast growing then
    # breaking up into sparks.
    plas = [scaled(load(f"plas{n}"), 10) for n in (1, 2)]
    pbooms = [scaled(load(f"pboom{n}"), hh) for n, hh in ((1, 16), (2, 26), (3, 32), (4, 32))]
    # The beast's acid: a glob wobbling as it flies (each of two drawings
    # also mirrored), and its splash spreading, then steaming away.
    def mirrored(pic):
        out = Pic(pic.w, pic.h)
        for y in range(pic.h):
            for x in range(pic.w):
                out.set(pic.w - 1 - x, y, pic.get(x, y))
        return out
    globs = [load(f"acid{n}") for n in (1, 2)]
    globs = [scaled(g.crop(*g.bbox()), 12) for g in globs]
    acids = [globs[0], globs[1], mirrored(globs[0]), mirrored(globs[1])]
    asplashes = [scaled(load(f"asplash{n}"), hh) for n, hh in ((1, 12), (2, 22), (3, 24), (4, 20))]
    # The demon's plasma ball, crackling: four drawings of it, big enough to
    # see coming (it bursts in the plasma blaster's blast, drawn red).
    dballs = []
    for n in (1, 2, 3, 4):
        b = load(f"dball{n}")
        dballs.append(scaled(b.crop(*b.bbox()), 22))
    # A launched grenade tumbling end over end: a quarter turn a frame.
    gren = load("grenade")
    gren = scaled(gren.crop(*gren.bbox()), 6)
    grens = [gren]
    for _ in range(3):
        g = grens[-1]
        r = Pic(g.h, g.w)
        for y in range(g.h):
            for x in range(g.w):
                r.set(g.h - 1 - y, x, g.get(x, y))
        grens.append(r)
    for name, frames in (("puff", puffs), ("spark", sparks), ("blood", blood),
                         ("boom", booms), ("ball", balls), ("zap", zaps), ("gren", grens),
                         ("plas", plas), ("pboom", pbooms), ("acid", acids), ("asplash", asplashes),
                         ("dball", dballs)):
        for i, pic in enumerate(frames):
            pic.save(DATA / "sprites" / f"{name}{i + 1}.png")
    return (len(puffs) + len(sparks) + len(blood) + len(booms) + len(balls) + len(zaps) + len(grens)
            + len(plas) + len(pbooms) + len(acids) + len(asplashes) + len(dballs))


# --- marks -----------------------------------------------------------------------

def splotch(size, seed, colours, radius, ragged, drops):
    """A round blot with a ragged edge and some drops flung around it,
    darkest colour first in the middle."""
    rng = random.Random(seed)
    pic = Pic(size, size)
    mid = (size - 1) / 2
    lobes = [(rng.randrange(2, 7), rng.random() * 6.28, rng.random()) for _ in range(4)]

    def edge(a):
        return radius * (1 + ragged * sum(w * math.sin(k * a + p) for k, p, w in lobes) / 2)

    for y in range(size):
        for x in range(size):
            d = math.hypot(x - mid, y - mid)
            r = edge(math.atan2(y - mid, x - mid))
            if d <= r:
                # banded from the middle out, speckled where the bands meet
                band = d / max(r, 0.1) * len(colours) + rng.random() - 0.5
                i = min(len(colours) - 1, max(0, int(band)))
                if d < r - 1.5 or rng.random() < 0.7:
                    pic.set(x, y, colours[i] + (255,))
    for _ in range(drops):
        a = rng.random() * 6.28
        d = min(mid - 0.5, radius * (1.15 + rng.random() * 0.7))
        x, y = round(mid + d * math.cos(a)), round(mid + d * math.sin(a))
        c = colours[rng.randrange(len(colours))] + (255,)
        pic.set(x, y, c)
        if rng.random() < 0.4:
            pic.set(x + 1, y, c)
    return pic


def build_marks():
    """The marks the fighting leaves on walls and floors: data/sprites/mk_*.png,
    drawn here."""
    hole = Pic(5, 5)
    for y, row in enumerate((" ..l ", ".##.l", ".###.", "l.##.", " l.. ")):
        for x, c in enumerate(row):
            if c != " ":
                hole.set(x, y, {"#": (8, 6, 5), ".": (48, 40, 34), "l": (150, 140, 126)}[c] + (255,))
    blood = ((96, 4, 4), (128, 8, 6), (156, 14, 10))
    soot = ((10, 9, 8), (20, 17, 14), (36, 30, 24), (56, 46, 36))
    pics = {
        "hole": hole,
        "blood1": splotch(14, 1, blood, 4.0, 0.5, 9),
        "blood2": splotch(16, 5, blood, 3.5, 0.8, 14),
        "blood3": splotch(12, 9, blood, 3.2, 0.6, 7),
        "pool": splotch(32, 4, blood, 12.5, 0.35, 12),
        "scorch": splotch(44, 7, soot, 17.0, 0.45, 40),
        "burn": splotch(16, 2, soot, 5.5, 0.5, 10),
    }
    # Spent casings: brass from the pistol and SMG, red shells with a brass
    # base from the shotgun, each lying two ways.
    colour = {"B": (232, 190, 80), "b": (150, 108, 36), "R": (200, 34, 26), "r": (124, 16, 12)}

    def lying(*rows):
        size = max(len(rows), max(map(len, rows)))
        pic = Pic(size, size)
        top = (size - len(rows)) // 2
        for y, row in enumerate(rows):
            for x, c in enumerate(row):
                if c != " ":
                    pic.set(x, top + y, colour[c] + (255,))
        return pic

    # They are drawn standing on the floor like things, not flat on it: seen
    # from the side and a little above, lit from over the left, with a shadow.
    colour.update({"H": (255, 244, 180), "h": (255, 112, 80), "d": (84, 56, 16), "D": (72, 8, 8),
                   "z": (20, 16, 12)})

    def solid(*rows):
        pic = Pic(max(map(len, rows)), len(rows))
        for y, row in enumerate(rows):
            for x, c in enumerate(row):
                if c != " ":
                    pic.set(x, y, colour[c] + (255,))
        return pic

    pics["case1"] = solid("HHH", "bBd", " zz")
    pics["case2"] = solid("  H", " Bd", "bz ")
    pics["shell1"] = solid("HHhhh", "BBRRr", "bbrrD", " zzzz")
    pics["shell2"] = solid("   h", " HRr", "BRrz", "bzz ")
    # Footprints: a sole, lying east-west, north-east, north-south, north-west.
    colour["x"], colour["X"] = (96, 4, 4), (128, 8, 6)
    pics["print1"] = lying("       ", "xX XXXx", "xXxXXXX", "xX XXXx", "       ")
    pics["print2"] = lying("    xXx", "    XXX", "   XXXx", "    x  ", " XX    ", "xXX    ", "xx     ")
    pics["print3"] = lying(" xXx ", " XXX ", " XXX ", "  X  ", " xx  ", " XXX ", " xXx ")
    pics["print4"] = lying("xXx    ", "XXX    ", "xXXX   ", "  x    ", "    XX ", "    XXx", "     xx")
    # What flies: casings, chips of stone, wood and plastic, a spark.
    colour.update({"g": (150, 148, 140), "G": (96, 94, 90), "w": (166, 116, 62), "W": (104, 68, 34),
                   "k": (70, 70, 78), "K": (34, 34, 40), "y": (255, 236, 130), "o": (255, 160, 40)})
    pics["flycase"] = lying("Bb")
    pics["flyshell"] = lying("BRr")
    pics["chip1"] = lying("gg ", "gGG", " GG")
    pics["chip2"] = lying("  wW", "wwWW", "WW  ")
    pics["chip3"] = lying("kk", "kK")
    pics["spark"] = lying("yo", "o ")
    # Provisional art, drawn here until there is better: drops of blood, a
    # feather, the critters (facing right, two steps each) and the single
    # pixels whose colour the rain and snow are drawn in.
    colour.update({"W": (104, 68, 34), "f": (244, 242, 232), "F": (186, 182, 172),
                   "c": (214, 30, 22), "q": (240, 170, 30), "e": (16, 12, 10),
                   "t": (128, 108, 94), "T": (86, 70, 60), "p": (214, 140, 130),
                   "a": (150, 176, 220), "s": (240, 244, 255)})

    def drawn(*rows):
        pic = Pic(max(map(len, rows)), len(rows))
        for y, row in enumerate(rows):
            for x, c in enumerate(row):
                if c != " ":
                    pic.set(x, y, colour[c] + (255,))
        return pic

    pics["drop1"] = lying(" c ", "cXX", " Xx")
    pics["drop2"] = lying("cX", "Xx")
    pics["feather"] = lying(" ff", "fF ")
    body = ("         cc  ",
            "        cffq ",
            "        ffeqq",
            " F      fff  ",
            " fF    ffc   ",
            " ffFfffff    ",
            "  ffFFfff    ",
            "  fffFFff    ",
            "   ffffF     ")
    pics["chicken1"] = drawn(*body, "    q  q     ", "    q  q     ", "   qq  qq    ")
    pics["chicken2"] = drawn(*body, "     qq      ", "    q  q     ", "   qq   qq   ")
    rat = ("          pp    ",
           "      ttttttt   ",
           "    tttttttett  ",
           "p  tttttttttttp ",
           " p ttTTTTTttt   ")
    pics["rat1"] = drawn(*rat, "  pp p     p    ")
    pics["rat2"] = drawn(*rat, "  ppp  p  p     ")
    pics["rain"] = drawn("a")
    pics["snow"] = drawn("s")
    for name, pic in pics.items():
        pic.save(DATA / "sprites" / f"mk_{name}.png")
    return len(pics)


# --- menu -------------------------------------------------------------------------


def build_menu():
    """art/menu/skull.png, the menu cursor, becomes an indexed picture with
    its own colors: color 0 is transparent. The game maps the colors onto
    whatever palette is showing (the title's or the game's)."""
    write_own_palette(Pic.load(ART / "menu" / "skull.png"), DATA / "gfx" / "skull.png")


# The loading diskette is drawn this many pixels high on the 320x200 page.
DISK_HEIGHT = 26  # its own size: drawn pixel for pixel


def build_disk():
    """art/ui/disk.png, the red diskette shown in the bottom left corner
    while the game loads, cropped and scaled to DISK_HEIGHT, as an indexed
    picture with its own colors like the menu cursor."""
    pic = Pic.load(ART / "ui" / "disk.png")
    write_own_palette(scaled(pic.crop(*pic.bbox()), DISK_HEIGHT), DATA / "gfx" / "disk.png")


def write_own_palette(src, path):
    """Writes the picture indexed, with its own colors: color 0 transparent."""
    colors = sorted({c[:3] for c in src.px if c[3] >= 128})
    if len(colors) > 255:
        colors = median_cut(colors, 255)
    palette = [(0, 0, 0)] + colors
    index = {}

    def nearest(c):
        if c not in index:
            index[c] = min(range(1, len(palette)), key=lambda i: sum(
                (palette[i][k] - c[k]) ** 2 for k in range(3)))
        return index[c]

    write_indexed(path, src.w, src.h, palette,
                  [nearest(c[:3]) if c[3] >= 128 else 0 for c in src.px])


def main():
    faces = build_faces()
    weapons = build_weapons()
    props = build_props()
    effects = build_effects()
    monsters = build_monsters()
    logos = build_title()
    build_ending()
    build_scores()
    build_comics()
    skies = build_skies()
    switches = build_switches()
    decals = build_decals()
    marks = build_marks()
    build_menu()
    build_disk()
    print(f"wrote {faces} face strip, {weapons} weapon sprites, {props} props, "
          f"{effects} effect frames, {monsters} monster frames, title, ending and {logos} logo(s), {skies} skies, "
          f"{switches} switch textures, {decals} decals, {marks} marks, menu cursor, loading disk")


if __name__ == "__main__":
    main()
