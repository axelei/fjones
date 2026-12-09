"""What each level is like: size, population, gating, and the look of its wing.

Everything here is a function of the level number n (1..32), so the whole
game's curve can be read in one place.
"""

from collections import OrderedDict

NUM_LEVELS = 32

# --- the wings: eight themes of four levels each ----------------------------
# walls: textures for rooms; accent: textures used on a feature wall;
# floors / ceils: flats; props: (thing, weight) decorations for the rooms.
WINGS = [
    dict(name="strip mall", sky="sky1",
         walls=["brick1", "concrete1", "stone1", "tech1"], accent=["wood1", "crates1"],
         corridor="concrete1", floors=["lino1", "floor1", "floor2", "concflr"],
         ceils=["ceil1", "ceil2"], light=(150, 215),
         props=[("trashcan", 3), ("newsbox", 2), ("plant", 2), ("cooler", 2), ("crate", 3), ("column", 2)],
         decals=["poster1", "graffiti1", "stain1", "crack1", "exitsign1", "vent1"]),
    dict(name="arcade", sky="sky1",
         walls=["tech1", "neon1", "brick1", "computer1"], accent=["neon1", "computer1"],
         corridor="tech1", floors=["floor2", "lino1", "concflr"],
         ceils=["ceil2", "ceil1"], light=(110, 190),
         props=[("tv", 3), ("column", 2), ("plant", 1), ("cooler", 2), ("crate", 1), ("micstand", 1)],
         decals=["poster1", "graffiti2", "vent1", "fusebox1", "arrow1"]),
    dict(name="shopping mall", sky="sky2",
         walls=["marble1", "bathtile", "concrete1", "stone1"], accent=["marble1", "wood1"],
         corridor="concrete1", floors=["lino1", "floor1", "concflr"],
         ceils=["ceil1", "lightpnl"], light=(170, 230),
         props=[("plant", 4), ("column", 3), ("flamingo", 1), ("newsbox", 1), ("trashcan", 2), ("cooler", 1)],
         decals=["poster1", "exitsign1", "stain2", "arrow1", "crack2"]),
    dict(name="tv studio", sky="sky2",
         walls=["tech1", "computer1", "metal1", "brick1"], accent=["neon1", "computer1"],
         corridor="metal1", floors=["floor2", "grate1", "lino1"],
         ceils=["ceil2", "lightpnl"], light=(90, 190),
         props=[("tv", 4), ("micstand", 3), ("guitar", 1), ("drums", 1), ("column", 1), ("cone", 2)],
         decals=["poster1", "fusebox1", "vent1", "hazard1", "arrow1"]),
    dict(name="dot-com office", sky="sky3",
         walls=["concrete1", "tech1", "stone1", "metal1"], accent=["computer1", "wood1"],
         corridor="concrete1", floors=["lino1", "floor1", "floor2"],
         ceils=["ceil1", "ceil2"], light=(150, 220),
         props=[("plant", 3), ("cooler", 3), ("tv", 2), ("trashcan", 2), ("crate", 2), ("column", 1)],
         decals=["poster1", "exitsign1", "vent1", "fusebox1", "stain1"]),
    dict(name="rave warehouse", sky="sky3",
         walls=["neon1", "metal1", "brick1", "pipes1"], accent=["neon1", "pipes1"],
         corridor="metal1", floors=["grate1", "floor2", "concflr"],
         ceils=["rustceil", "ceil2"], light=(70, 170),
         props=[("drums", 2), ("guitar", 2), ("micstand", 2), ("crate", 2), ("tires", 1), ("firebarrel", 2)],
         decals=["graffiti1", "graffiti2", "skull1", "vent1", "oil1", "scorch1"]),
    dict(name="drive-in", sky="sky4",
         walls=["concrete1", "bathtile", "stone1", "sandstn1"], accent=["bathtile", "wood1"],
         corridor="concrete1", floors=["concflr", "lino1", "cobble1"],
         ceils=["ceil1", "rustceil"], light=(80, 170),
         props=[("palm", 2), ("cone", 2), ("hydrant", 1), ("tires", 1), ("flamingo", 2), ("garbage", 2)],
         decals=["poster1", "stain2", "graffiti1", "rust1", "exitsign1"]),
    dict(name="core", sky="sky4",
         walls=["metal1", "pipes1", "tech1", "bttech"], accent=["pipes1", "computer1"],
         corridor="metal1", floors=["grate1", "floor2", "concflr"],
         ceils=["rustceil", "ceil2"], light=(60, 150),
         props=[("column", 2), ("crate", 2), ("skeleton", 1), ("trashcan", 1)],
         decals=["hazard1", "fusebox1", "vent1", "scorch1", "blood1", "skull1"]),
]


def wing(n):
    return WINGS[(n - 1) // 4]


def size_tiles(n):
    """Map size in 64-unit tiles: 47 (3000 units) at level 1 up to 140 (9000) at 31."""
    s = 47 + (n - 1) * (140 - 47) / 30.0
    return int(round(s))


def level_params(n):
    t = (n - 1) / 30.0
    side = size_tiles(n)
    w, h = side, side
    aspect = [1.0, 1.15, 0.9, 1.25, 0.85][n % 5]
    w, h = int(side * aspect ** 0.5), int(side / aspect ** 0.5)
    shapes = OrderedDict([("rect", 5), ("L", 2), ("octagon", 1)])
    if n >= 4:
        shapes["cross"] = 1
    if n >= 8:
        shapes["blob"] = 1 + n // 6
    arena = 0
    if n == NUM_LEVELS:   # the finale is small: a few rooms, then one huge arena
        w, h, arena = 92, 56, 62
    return dict(
        arena=arena,
        n=n, w=w, h=h,
        cell_min=9, cell_max=max(18, 30 - n // 3),
        margin=2, shapes=shapes,
        chamfer_chance=min(0.7, 0.15 + 0.02 * n),
        loops=min(0.9, 0.25 + 0.02 * n),
        relief=32 if n < 4 else (48 if n < 10 else 64),
        terraces=min(0.85, 0.5 + 0.01 * n), partitions=min(0.9, 0.4 + 0.02 * n),
        monsters=90 if n == NUM_LEVELS else int(round(25 + 325 * t ** 1.05)),
        secrets=5 if n == NUM_LEVELS else int(round(3 + 9 * t)),
        red=n >= 3, yellow=n >= 7,
        switches=0 if n < 10 else 1 + (n - 10) // 8,
        pillars=0.25 + 0.5 * t,
        platforms=0.0 if n < 5 else min(0.5, 0.1 + n * 0.012),
    )


def monster_weights(n):
    """(thing, weight): the types appear as the game goes on."""
    w = [("zombie", max(2, 10 - n // 2)), ("cop", 4 if n >= 2 else 0), ("dog", 3 if n >= 2 else 0)]
    if n >= 5:
        w += [("cyborg", 2 + n // 6), ("goblin", 2 + n // 8)]
    if n >= 9:
        w += [("gazer", 2), ("beast", 1 + n // 10)]
    if n >= 13:
        w += [("charger", 2 + n // 8), ("cyborgred", 2), ("goblinred", 2)]
    if n >= 17:
        w += [("turret", 1), ("turretsmg", 1 + (n >= 21)), ("beastgrey", 1 + n // 12)]
    if n >= 24:
        w += [("turretgren", 2)]
    return [(t, k) for t, k in w if k > 0]


# when each weapon is certain to be in hand (found in the open earlier or on this level)
WEAPON_LEVEL = {"pistol": 1, "shotgun": 1, "smg": 3, "plasmagun": 9, "glauncher": 13}
