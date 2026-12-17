"""The canopy as an articulated assembly: frame (recipes.frame), glazing, layered seals, hinge, latches.

* Glazing: thin sheets on the canopy surface, set into the frame members, drawn see-through by the game
  (recipe "surface": {"kind": "glazing"}). The windscreen's is fixed; the canopy's turns with canopy_hinge.
* Seals: a rubber lip on the fixed sill just below the canopy surface, and a second strip under the canopy's own rails;
  shut, the two meet.
* Hinge: knuckles on the canopy's aft bow and fixed brackets on the dorsal fairing, on the joint's line.
* Latches: on each sill a shaft along z with two hooks over pins on the canopy rail. Each latch is a dependent SDK joint
  that follows the canopy (Joint::follows): the hooks swing clear within the canopy's first degree, before it lifts,
  and close over the pins in its last, after it is down. A latch that cannot move holds the canopy shut (JOINT_WAIT).
  The canopy opening seals, so the SDK refuses to open it against a pressure difference (Systems::command: EQUALIZE).
"""
from . import airframe as a
from .geom import r3

GLASS = {"preset": "painted_black", "albedo": [0.030, 0.034, 0.038], "rough": 0.04}
GLAZING = {"kind": "glazing", "opacity": 0.10}
LATCH_OPEN = 60.0
LATCH_X, LATCH_Y = 0.822, 0.09         # shaft line (starboard), inside the sill, outboard of the side consoles (x 0.79)
HOOKS_Z = (-4.40, -3.50)
PIN_Y = 0.168


def rail_x(z):
    """x of the canopy's inner face at the pins' height (it widens aft)."""
    return a.canopy_point(z, 0.985)[0]


def _sheet(z0, z1, u0, u1, lift, nz, nu):
    # glass_sheet gives one polyline across per station; an open loft of them is a single surface.
    return {"shape": "loft", "sections": a.glass_sheet(z0, z1, u0, u1, lift=lift, nz=nz, nu=nu), "closed": False, "caps": False}


def glazing():
    """(windscreen parts, canopy parts) in ship space."""
    wind = [dict(_sheet(a.CANOPY_Z[0] + 0.03, a.WINDSCREEN_Z - 0.02, -0.985, 0.985, 0.010, 10, 24), name="windscreen", material="glass")]
    hood = [dict(_sheet(a.WINDSCREEN_Z + 0.037, a.CANOPY_Z[1] - 0.025, -0.905, 0.905, 0.010, 16, 28), name="canopy", material="glass")]
    return wind, hood


def sill_seals():
    """Fixed rubber lips along both sills of the canopy opening, just under the canopy surface."""
    return [{"name": "sill_seal_" + side, "shape": "loft", "material": "rubber",
             "sections": a.band(a.WINDSCREEN_Z + 0.02, a.CANOPY_Z[1] - 0.02, u0, u1, out=-0.004, inn=0.016, nz=14, nu=3)}
            for side, (u0, u1) in (("port", (-1.0, -0.975)), ("starboard", (0.975, 1.0)))]


def canopy_extras():
    """Moving with the canopy: seal strips under its rails, latch pins, hinge knuckles. Ship space."""
    parts = [{"name": "rail_seal_" + side, "shape": "loft", "material": "rubber",
              "sections": a.band(a.WINDSCREEN_Z + 0.03, a.CANOPY_Z[1] - 0.03, u0, u1, out=0.0, inn=0.004, nz=14, nu=3)}
             for side, (u0, u1) in (("port", (-1.0, -0.90)), ("starboard", (0.90, 1.0)))]
    for s, side in ((1, "starboard"), (-1, "port")):
        for k, z in enumerate(HOOKS_Z):
            parts.append({"name": f"latch_pin_{side}_{k}", "shape": "tube", "radius": 0.008, "seg": 8, "material": "metal",
                          "path": [r3([s * (rail_x(z) - 0.03), PIN_Y, z]), r3([s * (rail_x(z) + 0.002), PIN_Y, z])]})
    hinge = a.canopy_point(a.CANOPY_Z[1], 0)
    for k, x in enumerate((-0.16, 0.0, 0.16)):
        parts.append({"name": f"hinge_knuckle_{k}", "shape": "tube", "radius": 0.022, "seg": 12, "material": "metal",
                      "path": [r3([x - 0.035, hinge[1], hinge[2]]), r3([x + 0.035, hinge[1], hinge[2]])]})
    return parts


def hinge_brackets():
    """Fixed: lugs on the dorsal fairing between the canopy's knuckles, on its hinge line."""
    hinge = a.canopy_point(a.CANOPY_Z[1], 0)
    return [{"name": f"canopy_hinge_lug_{k}", "shape": "box", "material": "metal", "size": [0.05, 0.05, 0.09],
             "at": r3([x, hinge[1] - 0.012, hinge[2] + 0.035])} for k, x in enumerate((-0.08, 0.08))]


def latch(side):
    """Shaft and two hooks of one sill latch (ship space) and its axis: hooks upright over the pins when locked."""
    s = 1 if side == "starboard" else -1
    x = s * LATCH_X
    parts = [{"name": "shaft", "shape": "tube", "radius": 0.012, "seg": 10, "material": "metal",
              "path": [r3([x, LATCH_Y, HOOKS_Z[0] - 0.15]), r3([x, LATCH_Y, HOOKS_Z[1] + 0.15])]}]
    for k, z in enumerate(HOOKS_Z):
        parts.append({"name": f"arm_{k}", "shape": "box", "material": "metal", "size": [0.02, 0.10, 0.025],
                      "at": r3([x, LATCH_Y + 0.05, z])})
        reach = rail_x(z) - 0.006 - LATCH_X          # the tip stops short of the rail's inner face, over the pin
        parts.append({"name": f"hook_{k}", "shape": "box", "material": "metal", "size": [reach, 0.015, 0.025],
                      "at": r3([x + s * reach / 2, PIN_Y + 0.022, z])})
    # Opening swings the hook tops inboard, away from the pins.
    return parts, [x, LATCH_Y, HOOKS_Z[0] - 0.15], [0, 0, s]


def install(ship, local_parts):
    """Latch joints (dependent on the canopy's) and their meshes. Returns {asset id: joint id}."""
    canopy = next(j for j in ship["joints"] if j["id"] == "canopy_hinge")
    lo, hi = canopy["limits"]
    bound = {}
    for side in ("port", "starboard"):
        parts, origin, axis = latch(side)
        rec = local_parts("canopy_latch_" + side, parts, origin)
        joint = "canopy_latch_" + side
        ship["joints"].append({"id": joint, "kind": "hinge", "at": r3(origin), "axis": axis, "limits": [0, LATCH_OPEN],
                               "rest": 0, "follows": {"joint": "canopy_hinge", "tolerance": 1.0,
                                                      "schedule": [[lo, 0], [lo + 1.0, LATCH_OPEN], [hi, LATCH_OPEN]]}})
        bound[rec] = joint
    return bound
