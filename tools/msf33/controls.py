"""Flight-control surfaces and the canopy as SDK joints, and the meshes bound to them (Spacecraft SDK: Joint::control,
assets[].joint). The SDK definition is the one source of hinge positions, axes, limits and control gains; the game
poses each bound mesh from the joint state and flight takes each surface's deflection from the same pose.

Signs: a hinge turning by +theta moves a trailing-edge point t by axis x (t - hinge). The gain's sign is chosen so +1
command moves the trailing edge the way the control needs (roll: port down, starboard up; pitch: tail edges up; yaw:
rudder edges to starboard, which pushes the tail to port and turns the nose right; flap: down). The definition check
CONTROL_SENSE recomputes the torque and refuses a wrong sign.
"""
from . import airframe as a
from .geom import cross, lerp, r3, sub

GAIN = {"roll": 16.0, "pitch": 20.0, "yaw": 22.0, "flap": 30.0}   # degrees per unit command (provisional)
CANOPY_OPEN_DEG = 42.0
GAP = 0.03              # control boxes start this far behind their hinge, clear of the fixed surface's box

# What +1 must do to each trailing edge (component of the edge's motion that must be positive).
WANT = {("roll", "port"): ("y", -1), ("roll", "starboard"): ("y", 1), ("pitch", "port"): ("y", 1),
        ("pitch", "starboard"): ("y", 1), ("yaw", "port"): ("x", 1), ("yaw", "starboard"): ("x", 1),
        ("flap", "port"): ("y", -1), ("flap", "starboard"): ("y", -1)}
SURFACE = {"flap": "flap", "aileron": "roll", "rudder": "yaw", "pitch": "pitch"}


def _trailing(kind, side):
    """A trailing-edge point and the box (bottom centre, size) of one control surface, starboard geometry mirrored."""
    s = -1 if side == "port" else 1
    if kind in ("flap", "aileron"):
        x0, x1 = a.FLAP_X if kind == "flap" else a.AILERON_X
        hinge = a.control_surface(x0, x1)[1]
        xm = (x0 + x1) / 2
        zh = lerp(hinge[0][2], hinge[1][2], 0.5)
        chord = max(a.wing_te(xm) - zh - GAP, 0.1)
        y = a.wing_y(xm)
        te = [xm, y, a.wing_te(xm)]
        box_at, size = [xm, y - 0.03, zh + GAP + chord / 2], [x1 - x0, 0.06, chord]
    elif kind == "pitch":
        x0, x1 = a.TAIL_FLAP_X
        xm = (x0 + x1) / 2
        zh = a.TAIL_HINGE + 0.02
        chord = max(a.tail_te(xm) - zh - GAP, 0.1)
        te = [xm, a.tail_y(xm), a.tail_te(xm)]
        box_at, size = [xm, a.tail_y(xm) - 0.03, zh + GAP + chord / 2], [x1 - x0, 0.06, chord]
    else:   # rudder: on the canted fin, mid span
        r0, r1 = a.RUDDER["span"]
        sm = (r0 + r1) / 2
        lo = [lerp(a.FIN_ROOT[1][i], a.FIN_TIP[1][i], sm) for i in range(3)]
        hinge = a.rudder()[1]
        hm = [lerp(hinge[0][i], hinge[1][i], 0.5) for i in range(3)]
        te = lo
        chord = max(lo[2] - hm[2] - GAP, 0.1)
        y0, y1 = hinge[0][1], hinge[1][1]
        box_at, size = [hm[0], y0, hm[2] + GAP + chord / 2], [0.12, y1 - y0, chord]
    if s < 0:
        te, box_at = [-te[0], te[1], te[2]], [-box_at[0], box_at[1], box_at[2]]
    return te, box_at, size


def install(ship, hinged):
    """hinged: [(recipe id, ship-space pivot, axis)]. Adds joints, control-surface components and asset bindings.
    Returns {asset id: joint id}."""
    types = {t["id"]: t for t in ship["types"]}
    for t in ("msf_roll", "msf_pitch", "msf_yaw"):          # deflection now comes from the joints
        types[t]["capabilities"].pop("control", None)
        types[t]["capabilities"].pop("control_deg", None)
    # The fixed wing's box ends ahead of the flap and aileron hinges; the fin's ahead of the rudder hinge.
    types["msf_wing"]["size"] = [1.87, 0.18, 3.1]
    types["msf_yaw"]["size"] = [0.12, 1.4, 1.8]
    parts = {c["id"]: c for c in ship["components"]}
    for side, s in (("port", -1), ("starboard", 1)):
        parts["wing_" + side]["at"] = [s * 4.485, -0.05, 2.65]
        parts["fin_" + side]["at"] = [s * 2.35, 0.72, 5.5]
    ship["components"] = [c for c in ship["components"] if c["id"] not in
                          ("roll_port", "roll_starboard", "tail_pitch")]
    sizes = {}
    bound = {}
    for rec_id, pivot, axis in hinged:
        name = rec_id.removeprefix("msf33_")
        joint = name + "_hinge"
        if name.startswith("canopy"):      # the frame and its glazing turn on one hinge
            joint = "canopy_hinge"
            if not any(j["id"] == joint for j in ship["joints"]):
                ship["joints"].append({"id": joint, "kind": "hinge", "at": pivot, "axis": axis,
                                       "limits": [0, CANOPY_OPEN_DEG], "rest": 0})
            for o in ship["openings"]:
                if o["id"] == "canopy":
                    o["joint"] = joint
                    o["glazed"] = True     # the pilot sees out through it shut, and is seen
            bound[rec_id] = joint
            continue
        kind, side = name.split("_")
        control = SURFACE[kind]
        te, box_at, size = _trailing(kind, side)
        motion = cross(axis, sub(te, pivot))
        comp, want = WANT[(control, side)]
        sign = 1 if motion["xyz".index(comp)] * want > 0 else -1
        g = sign * GAIN[control]
        limits = sorted([0.0, g]) if control == "flap" else [-abs(g), abs(g)]
        ship["joints"].append({"id": joint, "kind": "hinge", "at": pivot, "axis": axis, "limits": r3(limits, 3),
                               "rest": 0, "control": control, "gain": g})
        type_id = "msf_" + kind
        sizes[type_id] = size
        area = round(size[0 if kind != "rudder" else 1] * size[2], 3)
        normal = [1, 0, 0] if kind == "rudder" else [0, 1, 0]
        if type_id not in types:
            t = {"id": type_id, "family": "aero_surface", "mass_kg": 25, "size": r3(size, 3),
                 "capabilities": {"area_m2": area, "normal": normal, "aspect_ratio": 4}}
            ship["types"].append(t)
            types[type_id] = t
        ship["components"].append({"id": name, "type": type_id, "at": r3(box_at), "joint": joint})
        bound[rec_id] = joint
    return bound
