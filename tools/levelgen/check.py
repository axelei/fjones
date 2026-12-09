"""Validation of a level: ammo viability and geometry sanity."""

HEALTH = {"zombie": 20, "cop": 20, "dog": 20, "gazer": 100, "cyborg": 60, "cyborgred": 60, "beast": 250,
          "beastgrey": 250, "goblin": 40, "goblinred": 40, "charger": 90, "turret": 80, "turretsmg": 100,
          "turretgren": 120, "demon": 8000}

# What a pickup is worth against monsters, with pessimistic yields: bullets 6 damage a
# round, shells 20 each, plasma 9 a cell, grenades 60 each (misses counted in).
YIELD = {"clip": 10 * 6, "shells": 4 * 20, "grenades": 5 * 60, "plasmapack": 20 * 9,
         "smg": 20 * 6, "shotgun": 8 * 20, "plasmagun": 40 * 9, "glauncher": 5 * 60}


def supply_damage(things):
    """Damage the ammo lying in the open is worth (secrets and drops not counted)."""
    total = 0
    for t in things:
        if t.get("_secret"):
            continue
        total += YIELD.get(t["type"], 0)
    return total


def required_health(things):
    return sum(HEALTH.get(t["type"], 0) for t in things)


def ammo_check(level):
    """(required, supplied) for a finished level JSON: things inside secret
    sectors don't count (found by point in polygon)."""
    secret = [s for s in level["sectors"] if s.get("secret")]
    polys = [s["poly"] for s in secret]
    things = []
    for t in level["things"]:
        t2 = dict(t)
        if any(point_in_poly(t["x"], t["y"], p) for p in polys):
            t2["_secret"] = True
        things.append(t2)
    return required_health(things), supply_damage(things)


def point_in_poly(x, y, poly):
    inside = False
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i][0], poly[i][1]
        x2, y2 = poly[(i + 1) % n][0], poly[(i + 1) % n][1]
        if (y1 > y) != (y2 > y):
            if x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
                inside = not inside
    return inside


def geometry_check(level):
    """Problems found: things outside every sector, coordinates out of range."""
    problems = []
    secs = []
    for s in level["sectors"]:
        xs = [p[0] for p in s["poly"]]
        ys = [p[1] for p in s["poly"]]
        secs.append((min(xs), min(ys), max(xs), max(ys), s))
    for t in level["things"]:
        if not (-32000 < t["x"] < 32000 and -32000 < t["y"] < 32000):
            problems.append("out of range: %s" % t)
            continue
        found = False
        for x0, y0, x1, y1, s in secs:
            if x0 <= t["x"] <= x1 and y0 <= t["y"] <= y1 and point_in_poly(t["x"], t["y"], s["poly"]):
                holes = s.get("holes", [])
                if not any(point_in_poly(t["x"], t["y"], h) for h in holes):
                    found = True
                    break
        if not found:
            problems.append("thing outside the map: %s" % t)
    return problems
