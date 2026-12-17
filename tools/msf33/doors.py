"""Gear bay wells and sequenced gear doors (Spacecraft SDK: Joint::follows).

Each bay gets a well: thin walls standing on the hull's inner surface just inside the cutout, and a roof clear of the
stowed leg. Each door is a panel cut from the body's own surface (flush when shut, a small gap at every edge), with
stiffeners and hinge knuckles on its inner face, authored about its hinge line so the SDK joint turns it.

Doors follow their leg. Down: doors open, because the struts pass through the cutouts. Retracting: the leg swings into
the bay, then the doors shut over it in its last 2 degrees. Lowering: the doors open within the leg's first 2 degrees,
before the wheel leaves the well. The SDK holds the leg until its doors stand where the schedule puts them, so a failed
door actuator keeps the gear up (JOINT_WAIT), which is the failure a pilot would read.
"""
from . import airframe as a
from .geom import lerp, r3, sub

GAP = 0.006             # door edge gap to the cutout
DOOR_T = 0.010          # door panel thickness (the mains stow 38 mm above the skin: panel and ribs take 22)
WALL_T = 0.012          # well wall thickness
DOOR_OPEN = {"nose": 88.0, "main": 95.0}
DOOR_DRIVE = {"drive": "manual", "torque_nm": 400, "speed": 70}   # deg/s: 1.3 s a door (provisional)
ROOF = {"nose": (-0.05, 0.32), "main": (-0.03, -0.03)}   # well roof y at the fore and aft ends: over the stowed legs


def _surface(z, theta):
    return a.body_point(z, theta)


def _panel(z0, z1, t0, t1, nz=9, nt=7):
    """A door panel flush with the body between z0..z1 and theta t0..t1: rings along z (outer skin, then the inner face
    DOOR_T above it, reversed), ship space."""
    secs = []
    for i in range(nz):
        z = lerp(z0, z1, i / (nz - 1))
        outer = [_surface(z, lerp(t0, t1, j / (nt - 1))) for j in range(nt)]
        inner = [[p[0], p[1] + DOOR_T, p[2]] for p in reversed(outer)]
        secs.append([r3(p) for p in outer + inner])
    return secs


NOSE_BULKHEAD = -3.285   # the nose well's full-height front, just aft of the cockpit floor's end (z -3.30)
SHELF_Y = -0.47          # ahead of it, a shelf under the cockpit floor (underside -0.44)


def _roof(kind, z):
    (z0, z1), (y0, y1) = (a.NOSE_BAY if kind == "nose" else a.MAIN_BAY)["z"], ROOF[kind]
    if kind == "nose":
        if z < NOSE_BULKHEAD: return SHELF_Y
        z0 = NOSE_BULKHEAD
    return lerp(y0, y1, (z - z0) / (z1 - z0))


def _wall(path, kind):
    """A thin wall from the hull's inner face along `path` (ship points on the hull) up to the well's roof."""
    secs = []
    for p in path:
        roof = _roof(kind, p[2])
        y0 = p[1] + 0.006
        secs.append([r3([p[0] - WALL_T / 2, y0, p[2]]), r3([p[0] - WALL_T / 2, roof, p[2]]),
                     r3([p[0] + WALL_T / 2, roof, p[2]]), r3([p[0] + WALL_T / 2, y0, p[2]])])
    return secs


def _end(z, t0, t1, kind, n=7, roof=None):
    """A transverse well wall at z between theta t0..t1."""
    roof = _roof(kind, z) if roof is None else roof
    pts = [_surface(z, lerp(t0, t1, j / (n - 1))) for j in range(n)]
    lo = [[p[0], p[1] + 0.006, z] for p in pts]
    hi = [[p[0], roof, z] for p in reversed(pts)]
    ring = lo + hi
    return [[r3([p[0], p[1], z - WALL_T / 2]) for p in ring], [r3([p[0], p[1], z + WALL_T / 2]) for p in ring]]


def wells():
    """Fixed parts: the nose well and the starboard main well (the recipe mirrors it to port)."""
    parts = []
    z0, z1 = a.NOSE_BAY["z"]
    t0, t1 = a.NOSE_BAY["theta"]
    # Stations at the bulkhead, so the walls step from the shelf to the roof there instead of ramping.
    zs = [z0, NOSE_BULKHEAD - 0.002, NOSE_BULKHEAD] + [lerp(NOSE_BULKHEAD, z1, i / 7) for i in range(1, 8)]
    for side, t in (("port", t1), ("starboard", t0)):
        path = [_surface(z, t) for z in zs]
        path = [[p[0] - (WALL_T if p[0] > 0 else -WALL_T), p[1], p[2]] for p in path]
        parts.append({"name": "nose_well_" + side, "shape": "loft", "sections": _wall(path, "nose"), "material": "bay"})
    # The cockpit floor (underside y -0.44) runs aft to z -3.30, over the well's front: there the well is a low shelf
    # under the floor, and the full-height bulkhead stands just aft of it, ahead of the leg's hinge (z -3.21).
    x0, x1 = a.body_point(z0, t1)[0], a.body_point(z0, t0)[0]
    zb = NOSE_BULKHEAD
    parts.append({"name": "nose_well_fore", "shape": "loft", "material": "bay",
                  "sections": _end(z0 + WALL_T, t1 - 1, t0 + 1, "nose", roof=SHELF_Y)})
    parts.append({"name": "nose_well_shelf", "shape": "box", "size": [x1 - x0, WALL_T, zb - z0], "material": "bay",
                  "at": r3([0, SHELF_Y + WALL_T / 2, (z0 + zb) / 2])})
    parts.append({"name": "nose_well_bulkhead", "shape": "box", "size": [x1 - x0, _roof("nose", zb) - SHELF_Y, WALL_T],
                  "material": "bay", "at": r3([0, (SHELF_Y + _roof("nose", zb)) / 2, zb + WALL_T / 2])})
    parts.append({"name": "nose_well_aft", "shape": "loft", "sections": _end(z1 - WALL_T, t1 - 1, t0 + 1, "nose"), "material": "bay"})
    parts.append({"name": "nose_well_roof", "shape": "loft", "material": "bay", "sections": [
        [r3([x, _roof("nose", z) + dy, z]) for x, dy in ((x0, 0), (x0, WALL_T), (x1, WALL_T), (x1, 0))] for z in (zb, z1)]})

    z0, z1 = a.MAIN_BAY["z"]
    t0, t1 = a.MAIN_BAY["theta"]
    for side, t, inset in (("outer", t0, -WALL_T), ("inner", t1, WALL_T)):
        path = [_surface(lerp(z0, z1, i / 8), t) for i in range(9)]
        path = [[p[0] + inset, p[1], p[2]] for p in path]
        parts.append({"name": "main_well_" + side, "shape": "loft", "sections": _wall(path, "main"),
                      "material": "bay", "mirror": "x"})
    for name, z in (("fore", z0 + WALL_T), ("aft", z1 - WALL_T)):
        parts.append({"name": "main_well_" + name, "shape": "loft", "sections": _end(z, t0 + 1, t1 - 1, "main"),
                      "material": "bay", "mirror": "x"})
    xa, xb = a.body_point(z0, t1)[0], a.body_point(z0, t0)[0]
    parts.append({"name": "main_well_roof", "shape": "box", "size": [xb - xa, WALL_T, z1 - z0], "material": "bay",
                  "at": r3([(xa + xb) / 2, ROOF["main"][0] + WALL_T / 2, (z0 + z1) / 2]), "mirror": "x"})
    return parts


def _door_parts(z0, z1, t0, t1, hinge_t):
    """Panel, stiffeners and hinge knuckles of one door, ship space. hinge_t: the theta of its hinged edge."""
    zs, ze = z0 + GAP, z1 - GAP
    ts, te = t0 + 0.4, t1 - 0.4
    parts = [{"name": "skin", "shape": "loft", "sections": _panel(zs, ze, ts, te), "material": "graphite"}]
    # Stiffeners on the inner face: a frame round the edge and two cross ribs (bay primer).
    mid = lambda z, t: _surface(z, t)
    for k, z in enumerate((zs + 0.05, (zs + ze) / 2, ze - 0.05)):
        p, q = mid(z, ts + 1), mid(z, te - 1)
        parts.append({"name": f"rib_{k}", "shape": "box", "material": "bay",
                      "size": [abs(q[0] - p[0]), 0.012, 0.03], "at": r3([(p[0] + q[0]) / 2, max(p[1], q[1]) + DOOR_T + 0.006, z])})
    for k, t in enumerate((ts + 1.2, te - 1.2)):
        p = mid((zs + ze) / 2, t)
        parts.append({"name": f"spar_{k}", "shape": "box", "material": "bay",
                      "size": [0.03, 0.010, ze - zs - 0.08], "at": r3([p[0], p[1] + DOOR_T + 0.005, (zs + ze) / 2])})
    hp = mid(zs, hinge_t)
    for k, z in enumerate((zs + 0.12, (zs + ze) / 2, ze - 0.12)):
        parts.append({"name": f"knuckle_{k}", "shape": "tube", "radius": 0.011, "seg": 10, "material": "metal",
                      "path": r3s([[hp[0], hp[1] + 0.012, z - 0.05], [hp[0], hp[1] + 0.012, z + 0.05]])})
    return parts, [hp[0], hp[1] + 0.012, zs]


def r3s(ps):
    return [r3(p) for p in ps]


def doors():
    """Yield (name, ship-space parts, hinge origin, axis, open angle, leg joint, kind)."""
    z0, z1 = a.NOSE_BAY["z"]
    t0, t1 = a.NOSE_BAY["theta"]
    # Nose: two doors split on the centreline, hinged on the outer edges. theta 180 is straight down.
    for side, (ta, tb), hinge_t, axis in (("starboard", (t0, 180 - 0.3), t0, [0, 0, 1]),
                                          ("port", (180 + 0.3, t1), t1, [0, 0, -1])):
        parts, origin = _door_parts(z0, z1, ta, tb, hinge_t)
        yield f"door_nose_{side}", parts, origin, axis, DOOR_OPEN["nose"], "gear_nose_hinge", "nose"
    z0, z1 = a.MAIN_BAY["z"]
    t0, t1 = a.MAIN_BAY["theta"]
    # Mains: one door each, hinged on the outboard edge, hanging outboard of the wheel when open.
    parts, origin = _door_parts(z0, z1, t0, t1, t0)
    yield "door_main_starboard", parts, origin, [0, 0, 1], DOOR_OPEN["main"], "gear_starboard_hinge", "main"
    mirrored = []
    for p in parts:
        q = dict(p)
        if "sections" in q:
            q["sections"] = [[[-v[0], v[1], v[2]] for v in reversed(ring)] for ring in q["sections"]]
        if "path" in q:
            q["path"] = [[-v[0], v[1], v[2]] for v in q["path"]]
        if "at" in q:
            q["at"] = [-q["at"][0], q["at"][1], q["at"][2]]
        mirrored.append(q)
    yield "door_main_port", mirrored, [-origin[0], origin[1], origin[2]], [0, 0, -1], DOOR_OPEN["main"], "gear_port_hinge", "main"


def schedule(leg, open_deg):
    """[leg, door] pairs over the leg's whole range: open while the leg is down or moving, shut only when it is stowed."""
    lo, hi = leg["limits"]
    if lo < 0:     # nose: folds to negative angles
        return [[lo, 0], [lo + 2, open_deg], [hi, open_deg]]
    return [[lo, open_deg], [hi - 2, open_deg], [hi, 0]]


def install(ship, local_parts):
    """Add the door actuators, joints and components; local_parts(name, parts, origin) -> recipe id. Returns
    {asset id: joint id}."""
    types = {t["id"]: t for t in ship["types"]}
    if "msf_door_drive" not in types:
        ship["types"].append({"id": "msf_door_drive", "family": "actuator", "mass_kg": 6, "size": [0.12, 0.12, 0.3],
                              "capabilities": dict(DOOR_DRIVE)})
    joints = {j["id"]: j for j in ship["joints"]}
    bound = {}
    for name, parts, origin, axis, open_deg, leg, kind in doors():
        rec = local_parts(name, parts, origin)
        joint = name + "_hinge"
        drive = name + "_drive"
        # The actuator sits outboard of the well wall above its hinge line, clear of the leg's sweep.
        out = 1 if origin[0] > 0 else -1
        ship["components"].append({"id": drive, "type": "msf_door_drive",
                                   "at": r3([origin[0] + out * 0.09, origin[1] + 0.06, origin[2] + 0.45])})
        ship["joints"].append({"id": joint, "kind": "hinge", "at": r3(origin), "axis": axis, "limits": [0, open_deg],
                               "rest": 0, "actuator": drive,
                               "follows": {"joint": leg, "schedule": schedule(joints[leg], open_deg)}})
        bound[rec] = joint
    return bound
