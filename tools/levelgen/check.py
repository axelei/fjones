"""Validation of a level: ammo viability and geometry sanity."""

HEALTH = {"zombie": 20, "cop": 35, "dog": 20, "gazer": 200, "cyborg": 90, "cyborgred": 90, "beast": 250,
          "beastgrey": 250, "goblin": 60, "goblinred": 60, "charger": 225, "turret": 80, "turretsmg": 100,
          "turretgren": 120, "demon": 8000}

# What a pickup is worth against monsters, with pessimistic yields: bullets 6 damage a
# round, shells 20 each, plasma 9 a cell, grenades 60 each (misses counted in).
YIELD = {"clip": 10 * 6, "shells": 4 * 20, "grenades": 5 * 60, "plasmapack": 20 * 9,
         "smg": 20 * 6, "shotgun": 8 * 20, "plasmagun": 40 * 9, "glauncher": 5 * 60}


# Health pickups (turkeys, 25 each) a level gets for its monsters' health. Health is scarce, but
# from level 9 on it was capped (24 turkeys) while the monsters grew to nine times that of
# level 1, so the damage the play-test bot took outran what it could heal (tools/playbot_routes.py,
# src/playbot.c): from there one turkey per HEALTH_PER_TURKEY_LATE and a higher cap.
HEALTH_PER_TURKEY = 220
HEALTH_PER_TURKEY_LATE = 180
LATE_LEVEL = 9
MAX_TURKEYS = 24
MAX_TURKEYS_LATE = 40


def turkeys_for(monster_health, level):
    """How many turkeys a level with this much monster health (the boss not counted) gets."""
    if level >= LATE_LEVEL:
        return min(MAX_TURKEYS_LATE, monster_health // HEALTH_PER_TURKEY_LATE + 2)
    return min(MAX_TURKEYS, monster_health // HEALTH_PER_TURKEY + 2)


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


# The asbestos boots only make sense beside something to wade through.
BOOTS_RANGE = 512


def hazard_distance(sectors, x, y):
    """How far (x, y) is from the nearest damaging floor among `sectors`; 0 on one."""
    best = float("inf")
    for s in sectors:
        if not s.get("damage"):
            continue
        rings = [s["poly"]] + [h if isinstance(h, list) else h["poly"] for h in s.get("holes", [])]
        if point_in_poly(x, y, rings[0]) and not any(point_in_poly(x, y, h) for h in rings[1:]):
            return 0
        for ring in rings:
            for i, p in enumerate(ring):
                q = ring[(i + 1) % len(ring)]
                dx, dy = q[0] - p[0], q[1] - p[1]
                l2 = dx * dx + dy * dy
                t = 0 if not l2 else max(0, min(1, ((x - p[0]) * dx + (y - p[1]) * dy) / l2))
                d = ((x - p[0] - t * dx) ** 2 + (y - p[1] - t * dy) ** 2) ** 0.5
                best = min(best, d)
    return best


def boots_check(level):
    """Every pair of asbestos boots lies near a damaging floor."""
    return ["boots at %d,%d with no hazard floor nearby" % (t["x"], t["y"]) for t in level["things"]
            if t["type"] == "boots" and hazard_distance(level["sectors"], t["x"], t["y"]) > BOOTS_RANGE]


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


def playability_check(level):
    """Plays the finished level out: the exit can be reached, nothing the player can walk
    into is a dead end, every switch can be reached before what it moves, and every
    switch-operated thing has a switch. Returns a list of problems."""
    import reach
    M = reach.Map(level)
    S = level["sectors"]
    out = []
    start = M.sector_at(*[(t["x"], t["y"]) for t in level["things"] if t["type"] == "player"][0:1][0])
    keys = {}
    for t in level["things"]:
        if t["type"] in ("redcard", "yellowcard", "bluecard"):
            keys.setdefault(t["type"][:-4], []).extend(M.takers(t["x"], t["y"]))
    seen, held, tags = M.solve(start, keys)
    # a level ends at its exit, or, on the last one, by killing the boss: one or the other
    # must be there and must be somewhere the player can get to
    finish = [t for t in level["things"] if t["type"] in ("exit", "demon")]
    if not finish:
        out.append("the level has no exit and no boss")
    elif not any(M.sector_at(t["x"], t["y"]) in seen for t in finish):
        out.append("the exit can't be reached" if any(t["type"] == "exit" for t in finish)
                   else "the boss can't be reached")
    for c in M.locks() - held:
        out.append("no reachable %s card for its door" % c)
    trapped, _ = M.trapped(start, held, tags)
    if trapped:
        out.append("%d sectors the player can't get out of" % len(trapped))
    exits = [M.sector_at(t["x"], t["y"]) for t in finish]
    exits = [e for e in exits if e is not None]
    if exits and set(exits) & seen:
        for tag, where in M.strandings(start, held, exits).items():
            out.append("can get stuck before setting off tag %s: no way on from %d sectors (S%d, ...)"
                       % (tag, len(where), where[0]))
        for cards, where in M.card_traps(start, keys, exits).items():
            out.append("can get stuck with %s: no way on from %d sectors (S%d, ...)"
                       % (" and ".join(cards) + " only" if cards else "no card", len(where), where[0]))
    # a door that closes behind the player and nothing on their side opens again
    shut = {}
    for trig, sector, x, y in M.lock_ins(start, held, exits):
        shut.setdefault((trig[0], x, y), (trig, sector))
    for (tag, x, y), (trig, sector) in sorted(shut.items()):
        out.append("can be shut in: %s (tag %s, near %d,%d) closes it for good, and from S%d the exit can't "
                   "be reached" % (trig[1], tag, x, y, sector))
    # what only a switch or trigger can move (crushers aside: they need not be set off)
    targets = {s.get("tag") for s in S if s.get("tag") and not s.get("cycle")
               and (s.get("remote") or s.get("type") in ("floor", "ceiling"))}
    for tag in sorted(targets & set(M.by_tag)):
        th = set()
        while True:
            r = M.reach(start, held, th)
            more = {x for x in M.pulled(r, held) if x[0] != tag}
            if more <= th:
                break
            th |= more
        if not any(i in r for t in M.by_tag[tag] for i in M.switch_sectors[t]):
            out.append("switch %s is out of reach before what it moves" % tag)
    for tag in sorted(targets - set(M.by_tag)):
        out.append("tag %s has no switch" % tag)
    import lava
    for i, key in lava.problems(level):
        out.append("S%d: %s" % (i, "a floor that hurts without the lava texture" if level["sectors"][i].get("damage")
                                and key == "floortex" else "lava that hurts nobody"))
    return out + boots_check(level)
