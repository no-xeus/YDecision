"""The MSF-33 production cockpit: an older airframe's analog cockpit with retrofitted augmented-reality avionics.

Everything is laid out from one design eye point (EYE) and a 1.8 m pilot (proportions below), in ship metres:
* the coaming stays under the sightline from the eye to the windscreen base, so the pilot sees over the nose;
* the seat back stands so the headrest meets the head behind the eye; the pan, knees, footwells and pedals follow;
* stick, throttle and the console switch fields sit within reach of the shoulders (check: reach()).

The original aircraft shows in the black analog panel (gauges with bezels, glass and needles), the grey-green tub, the
side consoles with toggle, guarded and rotary switches, breakers, lamps and placards, and the mechanical stick, throttle
and pedals. The retrofit shows in two bolt-on multifunction displays on adapter plates over former gauge cut-outs, an
AR head-up unit clamped to the coaming, and newer looms with bright connectors run on the surface to them.

Moving controls (stick, throttle, pedals, gear handle, canopy lever) are recipes of their own, authored about their
pivots, so the SDK can turn them with joints. Every control is listed with its kind, place and reach bounds in
controls(): the interaction metadata the cockpit's switches and displays are bound to.
"""
import math

from . import airframe as a
from .geom import r3

EYE = (0.0, 0.93, -3.98)
SEAT_BACK = (0.0, 0.14, -3.98)      # where the seat back meets the pan, centreline
RECLINE = 16.0                      # seat back from vertical, deg
FLOOR = -0.28
FOOTWELL = -5.30                    # pedal bulkhead
PANEL = dict(z=-4.68, y=0.41, w=0.86, h=0.44, tilt=12.0)
COAMING_Y = 0.64                    # under the sightline from the eye over the nose (sightline())
CONSOLE = dict(x0=0.40, z0=-4.52, z1=-3.44, top=0.20, pitch=0.132, panels=8)
SHOULDER = (0.20, 0.57, -3.86)      # 1.8 m pilot, harnessed (estimate)

MATERIALS = {
    # Original finish: a worn grey-green tub, black anti-glare panels and coaming.
    "tub": {"preset": "painted_steel_green", "albedo": [0.060, 0.070, 0.062], "rough": 0.62,
            "layers": [{"type": "edge_wear", "amount": 0.5, "to": "bare_steel", "width": 0.6, "scale": 0.05},
                       {"type": "grime", "amount": 0.4, "to": "dirt", "power": 2.0, "scale": 0.2}]},
    "panel": {"preset": "painted_black", "albedo": [0.028, 0.029, 0.031], "rough": 0.66,
              "layers": [{"type": "edge_wear", "amount": 0.35, "to": {"albedo": [0.10, 0.10, 0.10], "rough": 0.45}, "width": 0.4, "scale": 0.04}]},
    "metal": {"preset": "bare_steel", "rough": 0.42},
    "dark_metal": {"preset": "bare_steel", "albedo": [0.46, 0.46, 0.47], "rough": 0.55},
    "fabric": {"preset": "wood_weathered", "albedo": [0.115, 0.066, 0.038], "rough": 0.92,
               "layers": [{"type": "height", "kind": "cells", "scale": 0.03, "amp": 0.0015}]},
    "webbing": {"preset": "dirt", "albedo": [0.085, 0.082, 0.065], "rough": 0.88,
                "layers": [{"type": "height", "kind": "grooves", "scale": 0.004, "amp": 0.0004, "direction": [0, 1, 0]}]},
    "rubber": {"preset": "rubber", "albedo": [0.025, 0.025, 0.026], "rough": 0.82},
    "insulation": {"preset": "concrete", "albedo": [0.30, 0.30, 0.28], "rough": 0.78,
                   "layers": [{"type": "height", "kind": "cells", "scale": 0.09, "amp": 0.004}]},
    "wire": {"preset": "rubber", "albedo": [0.05, 0.05, 0.048], "rough": 0.6},
    "wire_new": {"preset": "rubber", "albedo": [0.20, 0.20, 0.19], "rough": 0.5},   # retrofit looms, lighter sleeving
    "connector": {"preset": "galvanized", "rough": 0.35},
    "amber": {"preset": "hazard_yellow", "albedo": [0.30, 0.13, 0.015], "rough": 0.25},
    "green": {"preset": "painted_steel_green", "albedo": [0.04, 0.16, 0.05], "rough": 0.25},
    "red": {"preset": "painted_steel_orange", "albedo": [0.30, 0.025, 0.02], "rough": 0.45},
    "ivory": {"preset": "concrete", "albedo": [0.55, 0.50, 0.40], "rough": 0.6},          # placards, needles, markings
    "gauge_face": {"preset": "painted_black", "albedo": [0.016, 0.016, 0.017], "rough": 0.7},
    "display": {"preset": "painted_black", "albedo": [0.013, 0.015, 0.017], "rough": 0.12},
    "retrofit": {"preset": "painted_black", "albedo": [0.045, 0.046, 0.05], "rough": 0.4},   # newer, smoother housings
}
WEIGHTS = {"tub": 3, "panel": 3, "fabric": 2, "insulation": 2}


# ---------------------------------------------------------------- placing things on tilted plates
def _mat(rx, ry, rz):
    x, y, z = (math.radians(v) for v in (rx, ry, rz))
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    Rx = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
    Ry = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
    Rz = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]
    return _mm(Rz, _mm(Ry, Rx))


def _apply(m, v):
    return [sum(m[i][k] * v[k] for k in range(3)) for i in range(3)]


def _mm(A, B):
    return [[sum(A[i][k] * B[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def _euler(m):
    """XYZ degrees with R = Rz Ry Rx."""
    ry = math.asin(max(-1.0, min(1.0, -m[2][0])))
    return [math.degrees(math.atan2(m[2][1], m[2][2])), math.degrees(ry), math.degrees(math.atan2(m[1][0], m[0][0]))]


class Plate:
    """A flat plate: origin, Euler rotation (recipe convention) and local axes: u right, v up the plate, n out of it."""
    def __init__(self, origin, rot):
        self.o, self.rot = list(origin), list(rot)
        m = _mat(*rot)
        self.u, self.v, self.n = _apply(m, [1, 0, 0]), _apply(m, [0, 1, 0]), _apply(m, [0, 0, 1])

    def at(self, u, v, out=0.0):
        return r3([self.o[i] + self.u[i] * u + self.v[i] * v + self.n[i] * out for i in range(3)])

    def turn(self, local):
        """Euler angles (recipe convention) for a rotation `local` made in the plate's own axes."""
        return r3(_euler(_mm(_mat(*self.rot), _mat(*local))), 3)

    def part(self, name, shape, u, v, out, material, rot_local=(0, 0, 0), **kw):
        """A shape whose local +z is the plate's normal; rot_local turns it in the plate's axes."""
        return dict(name=name, shape=shape, at=self.at(u, v, out), rot=self.turn(rot_local), material=material, **kw)

    def stud(self, name, u, v, radius, height, material, seg=12, out=0.0):
        """A cylinder standing `height` out of the plate from `out` (cylinders grow along their +y from 0)."""
        return dict(name=name, shape="cylinder", radius=radius, height=height, seg=seg, material=material,
                    at=self.at(u, v, out), rot=self.turn((90, 0, 0)))

    def rod(self, name, u, v, length, radius, material, lean=(0.0, 0.0), seg=8):
        """A rod from the plate outwards, leaning by (du, dv) per metre of length (toggles, levers)."""
        a = self.at(u, v, 0.002)
        b = self.at(u + lean[0] * length, v + lean[1] * length, length)
        return dict(name=name, shape="tube", path=[a, b], radius=radius, seg=seg, material=material)


# ---------------------------------------------------------------- controls (switches and lamps) on plates
def toggle(p, name, u, v, guarded=False, up=True):
    parts = [p.stud(name + "_nut", u, v, 0.0065, 0.008, "metal", seg=6),
             p.rod(name + "_lever", u, v, 0.022, 0.0022, "metal", lean=(0, 0.45 if up else -0.45))]
    if guarded:
        parts.append(p.part(name + "_guard", "box", u, v + 0.006, 0.0265, "red", size=[0.022, 0.036, 0.003]))
        for s in (-1, 1):
            parts.append(p.part(f"{name}_guard_side_{s}", "box", u + s * 0.011, v + 0.006, 0.0125, "red", size=[0.002, 0.036, 0.025]))
    return parts


def rotary(p, name, u, v, big=False):
    r = 0.012 if big else 0.009
    return [p.stud(name + "_skirt", u, v, r * 1.35, 0.003, "panel", seg=20),
            p.stud(name + "_knob", u, v, r, 0.016, "rubber", seg=16),
            p.part(name + "_pointer", "box", u, v + r * 0.55, 0.0165, "ivory", size=[0.002, r * 0.9, 0.001])]


def button(p, name, u, v, lamp=None):
    return [p.part(name + "_cap", "rounded_box", u, v, 0.006, lamp or "panel", size=[0.018, 0.014, 0.012], radius=0.002)]


def lamp(p, name, u, v, colour="amber"):
    return [p.stud(name + "_bezel", u, v, 0.0062, 0.005, "dark_metal", seg=12),
            p.stud(name + "_lens", u, v, 0.0045, 0.0075, colour, seg=12)]


def breaker(p, name, u, v):
    return [p.stud(name + "_collar", u, v, 0.0055, 0.004, "ivory", seg=10),
            p.stud(name + "_button", u, v, 0.0042, 0.012, "rubber", seg=10)]


def placard(p, name, u, v, w, h=0.008):
    return [p.part(name, "box", u, v, 0.0006, "ivory", size=[w, h, 0.0012])]


def fasteners(p, name, w, h, inset=0.012):
    """Quarter-turn fasteners in the corners of a w x h panel."""
    return [p.stud(f"{name}_dzus_{i}", su * (w / 2 - inset), sv * (h / 2 - inset), 0.0045, 0.002, "metal", seg=10)
            for i, (su, sv) in enumerate(((-1, -1), (1, -1), (-1, 1), (1, 1)))]


# ---------------------------------------------------------------- the tub
def _sill_x(z):
    return a.canopy_point(z, 1)[0]


WALL_TOP = 0.06     # the tub's sidewall stops under the canopy latches in the sill (shaft y 0.09, its arms swing inboard)


def _wall_x(z):
    """The tub sidewall's inner face: below the sill, inboard of the canopy latches in it (canopy.LATCH_X 0.822)."""
    return min(_sill_x(z) - 0.065, 0.772)


def section_outline(z):
    """The closed canopy over the body's lower section at z: (x, y) points, starboard top round to port."""
    pts, yc = a.body_section(z)
    out = [a.canopy_point(z, u / 20)[:2] for u in range(-20, 21)]
    th0 = a.CANOPY_THETA
    out += [list(a.ray_hit(pts, yc, th0 + (360 - 2 * th0) * k / 24)) for k in range(1, 24)]
    return out


def half_width(z, y):
    """The inside half width at height y (largest x where the section crosses y), or 0."""
    poly, best = section_outline(z), 0.0
    for (x0, y0), (x1, y1) in zip(poly, poly[1:] + poly[:1]):
        if (y0 - y) * (y1 - y) <= 0 and y0 != y1:
            best = max(best, x0 + (x1 - x0) * (y - y0) / (y1 - y0))
    return best


# Behind the seat the opening canopy's lower aft corners swing forward and down (hinge high and aft): the lowest the
# canopy, its glass and latches come over z -3.5 .. -3.3 is y 0.55 for |x| 0.4-0.6 and 0.35 beyond (measured from the
# baked meshes through 0-42 deg). The rear bulkhead and its equipment stay under this, with 3 cm or more to spare.
CANOPY_SWEEP = ((0.38, 0.74), (0.58, 0.52), (0.80, 0.30))    # (half width, highest point) steps


def _cap(y, steps):
    for x, top in reversed(steps):
        if y <= top:
            return x
    return 0.0


def bulkhead(name, z, thick, top, inset, material="tub", n=10, steps=None):
    """A bulkhead across the cockpit at z (thick towards +z), from the floor to `top`, `inset` inside the skin and canopy,
    and within `steps` ((half width, highest point) from the middle out) if given."""
    ys = [FLOOR + (top - FLOOR) * k / n for k in range(n + 1)]
    def ring(zz):
        # Out to the sill line at most: beyond it lie the chines, wing roots and intakes, not the cockpit.
        side = [(min(min(half_width(z, y), half_width(z + thick, y)) - inset, _sill_x(z) - 0.02,
                     _cap(y, steps) if steps else 9.0), y) for y in ys]
        return [r3([x, y, zz]) for x, y in side] + [r3([-x, y, zz]) for x, y in reversed(side)]
    return dict(name=name, shape="loft", sections=[ring(z), ring(z + thick)], material=material)


def tub():
    parts = []
    z0, z1 = FOOTWELL, -3.34
    # Floor, with rubber heel mats in the footwells.
    parts.append(dict(name="floor", shape="box", size=[1.20, 0.03, z1 - z0], at=r3([0, FLOOR - 0.015, (z0 + z1) / 2]), material="tub"))
    for s in (-1, 1):
        parts.append(dict(name=f"heel_mat_{s}", shape="box", size=[0.20, 0.006, 0.34], at=r3([s * 0.17, FLOOR + 0.003, -4.78]), material="rubber"))
    # Sidewalls: on the hull's inner face, below the sill rail, from the pedal bulkhead to the rear bulkhead.
    for s, side in ((-1, "port"), (1, "starboard")):
        secs = []
        for k in range(9):
            z = z0 + (z1 - z0) * k / 8
            x = s * _wall_x(z)
            secs.append([r3([x, FLOOR, z]), r3([x, WALL_TOP, z]), r3([x + s * 0.012, WALL_TOP, z]), r3([x + s * 0.012, FLOOR, z])])
        parts.append(dict(name="sidewall_" + side, shape="loft", sections=secs if s > 0 else [list(reversed(r)) for r in secs], material="tub"))
        # Sill rail (longeron) the canopy seals against, and frames down the sidewall.
        parts.append(dict(name="longeron_" + side, shape="tube", radius=0.018, seg=10, material="tub",
                          path=[r3([s * (_wall_x(z) - 0.014), WALL_TOP - 0.012, z]) for z in (z0 + 0.05, -4.6, -3.9, z1 - 0.02)]))
        for k, z in enumerate((-5.12, -4.86, -4.60, -4.32, -4.04, -3.76, -3.50)):
            x = s * (_wall_x(z) - 0.012)
            parts.append(dict(name=f"frame_{side}_{k}", shape="box", size=[0.022, WALL_TOP - FLOOR - 0.03, 0.035], at=r3([x, (FLOOR + WALL_TOP - 0.03) / 2, z]), material="tub"))
        # Insulation blankets between the frames in the footwell, quilted.
        for k, (za, zb) in enumerate(((-5.28, -5.14), (-5.10, -4.88), (-4.84, -4.72))):
            x = s * (_wall_x((za + zb) / 2) - 0.009)
            parts.append(dict(name=f"blanket_{side}_{k}", shape="rounded_box", size=[0.016, 0.27, zb - za - 0.012], radius=0.006,
                              at=r3([x, FLOOR + 0.165, (za + zb) / 2]), material="insulation"))
    # Pedal bulkhead and the rear bulkhead behind the seat.
    parts.append(bulkhead("pedal_bulkhead", z0 - 0.02, 0.02, FLOOR + 0.62, 0.05))
    parts.append(bulkhead("rear_bulkhead", z1, 0.025, 0.74, 0.07, steps=CANOPY_SWEEP))
    # A service panel on the rear bulkhead, held by quarter-turn fasteners.
    rb = Plate([-0.50, 0.24, z1 - 0.001], [0, 180, 0])
    parts.append(rb.part("rear_service_panel", "box", 0, 0, 0.003, "tub", size=[0.20, 0.13, 0.004]))
    parts += fasteners(rb, "rear_service", 0.20, 0.13, inset=0.01)
    parts += placard(rb, "rear_service_placard", 0, 0.045, 0.09, 0.006)
    return parts


# ---------------------------------------------------------------- side consoles
def console_plate(side, k):
    """The k-th panel down a console (from the front), as a Plate on its top."""
    s = -1 if side == "port" else 1
    zc = CONSOLE["z0"] + 0.012 + CONSOLE["pitch"] * (k + 0.5)
    xc = s * (CONSOLE["x0"] + 0.155)
    return Plate([xc, CONSOLE["top"] + 0.001, zc], [-90, 0, 0])   # plate normal +y, plate v toward -z (forward)


def consoles():
    parts = []
    for s, side in ((-1, "port"), (1, "starboard")):
        z0, z1 = CONSOLE["z0"], CONSOLE["z1"]
        xi = s * CONSOLE["x0"]
        xo = s * (_sill_x(z0) - 0.10)      # inboard of the canopy rails and latches
        parts.append(dict(name="console_" + side, shape="rounded_box", radius=0.008, material="tub",
                          size=[abs(xo - xi), CONSOLE["top"] - FLOOR, z1 - z0], at=r3([(xi + xo) / 2, FLOOR, (z0 + z1) / 2])))
        # Its face panels, each with fasteners, a placard and its controls.
        for k in range(CONSOLE["panels"]):
            p = console_plate(side, k)
            parts.append(p.part(f"console_{side}_panel_{k}", "box", 0, 0, 0.002, "panel", size=[0.29, CONSOLE["pitch"] - 0.004, 0.004]))
            parts += fasteners(p, f"console_{side}_{k}", 0.29, CONSOLE["pitch"] - 0.004, inset=0.009)
        # A kick panel down its inboard face: the original aircraft's wiring is reached through it.
        kz = (z0 + z1) / 2
        parts.append(dict(name=f"console_{side}_kick_panel", shape="box", size=[0.004, 0.20, 0.50], material="tub",
                          at=r3([xi - s * 0.002, FLOOR + 0.13, kz])))
    return parts


# ---------------------------------------------------------------- the instrument panel, coaming and HUD
def panel_plate():
    return Plate([0, PANEL["y"], PANEL["z"]], [-PANEL["tilt"], 0, 0])   # normal toward the pilot, leaning back


def gauge(p, name, u, v, d, needles=1):
    r = d / 2
    parts = [p.stud(name + "_bezel", u, v, r + 0.006, 0.010, "dark_metal", seg=28),
             p.stud(name + "_face", u, v, r, 0.011, "gauge_face", seg=28)]
    for k in range(12):   # graduations
        t = math.radians(k * 30)
        parts.append(p.part(f"{name}_tick_{k}", "box", u + 0.8 * r * math.sin(t), v + 0.8 * r * math.cos(t), 0.0114, "ivory",
                            rot_local=(0, 0, -k * 30), size=[0.0016, 0.18 * r, 0.0008]))
    for k in range(needles):
        parts.append(p.part(f"{name}_needle_{k}", "box", u, v + 0.33 * r, 0.0121 + 0.001 * k, "ivory",
                            rot_local=(0, 0, -40 - 95 * k), size=[0.0028, 0.66 * r, 0.0009]))
    parts.append(p.stud(name + "_hub", u, v, 0.004, 0.0132, "dark_metal", seg=10))
    for k, (su, sv) in enumerate(((-1, -1), (1, -1), (-1, 1), (1, 1))):
        parts.append(p.stud(f"{name}_screw_{k}", u + su * (r + 0.004), v + sv * (r + 0.004), 0.0028, 0.012, "metal", seg=8))
    return parts


def gauge_glass(p, u, v, d):
    return p.stud("glass", u, v, d / 2 + 0.001, 0.0015, "glass", seg=28, out=0.0140)


GAUGES = [  # name, u, v (on the panel, its middle at 0, 0), diameter, needles
    ("attitude", 0.0, 0.055, 0.105, 1), ("heading", 0.0, -0.085, 0.092, 1),
    ("airspeed", -0.115, 0.075, 0.072, 1), ("vertical_speed", -0.115, -0.045, 0.066, 1),
    ("altitude", 0.115, 0.075, 0.072, 2), ("accelerometer", 0.115, -0.045, 0.060, 1),
    ("thrust_port", -0.128, -0.168, 0.046, 1), ("thrust_starboard", -0.063, -0.168, 0.046, 1),
    ("temp_port", 0.063, -0.168, 0.046, 1), ("temp_starboard", 0.128, -0.168, 0.046, 1),
    ("hydraulic", -0.235, -0.160, 0.052, 1), ("clock", 0.235, -0.160, 0.044, 2),
    ("propellant", 0.355, -0.160, 0.058, 2),
]
MFD = dict(size=0.18, u=0.27, v=0.035)   # the two retrofitted displays, either side of the flight instruments


def mfd(p, side):
    s = -1 if side == "port" else 1
    u, v, w = s * MFD["u"], MFD["v"], MFD["size"]
    parts = [p.part(f"mfd_{side}_adapter", "box", u, v, 0.004, "retrofit", size=[w + 0.03, w + 0.03, 0.006]),
             p.part(f"mfd_{side}_housing", "rounded_box", u, v, 0.024, "retrofit", size=[w, w, 0.036], radius=0.006),
             p.part(f"mfd_{side}_face", "box", u, v, 0.0425, "display", size=[w * 0.74, w * 0.74, 0.002])]
    # Adapter bolts into the old gauge cut-out's holes, and the bezel's push buttons round the display.
    for k, (su, sv) in enumerate(((-1, -1), (1, -1), (-1, 1), (1, 1))):
        parts.append(p.stud(f"mfd_{side}_bolt_{k}", u + su * (w / 2 + 0.008), v + sv * (w / 2 + 0.008), 0.0035, 0.010, "connector", seg=6))
    for k in range(5):
        o = (k - 2) * 0.031
        for name, du, dv in (("top", o, w * 0.44), ("bottom", o, -w * 0.44), ("left", -w * 0.44, o), ("right", w * 0.44, o)):
            parts.append(p.part(f"mfd_{side}_key_{name}_{k}", "rounded_box", u + du, v + dv, 0.044, "rubber",
                                size=[0.016 if name in ("top", "bottom") else 0.009, 0.009 if name in ("top", "bottom") else 0.016, 0.006], radius=0.002))
    for k, du in enumerate((-0.06, 0.06)):
        parts += rotary(Plate(p.at(u + du, v - w * 0.5 - 0.004, 0.007), p.rot), f"mfd_{side}_rocker_{k}", 0, 0)
    return parts


def panel():
    p = panel_plate()
    parts = [p.part("panel_plate", "box", 0, 0, -0.012, "panel", size=[PANEL["w"], PANEL["h"], 0.024])]
    # The panel's own frame and its lighting rails: a raised lip round it.
    for name, (u, v, w, h) in {"top": (0, PANEL["h"] / 2 - 0.008, PANEL["w"], 0.016), "bottom": (0, -PANEL["h"] / 2 + 0.008, PANEL["w"], 0.016),
                               "left": (-PANEL["w"] / 2 + 0.008, 0, 0.016, PANEL["h"]), "right": (PANEL["w"] / 2 - 0.008, 0, 0.016, PANEL["h"])}.items():
        parts.append(p.part("panel_lip_" + name, "box", u, v, 0.004, "panel", size=[w, h, 0.008]))
    for name, u, v, d, n in GAUGES:
        parts += gauge(p, name, u, v, d, n)
    parts += mfd(p, "port") + mfd(p, "starboard")
    # Master caution and warning, and a row of annunciator lamps under the coaming.
    parts += button(p, "master_warning", -0.142, 0.14, "red") + button(p, "master_caution", 0.142, 0.14, "amber")   # under the hood's edge
    for k in range(6):
        parts += lamp(p, f"annunciator_{k}", -0.10 + k * 0.04, 0.140, "amber" if k % 2 else "green")
    # Gear position lamps (nose, port, starboard) over the gear handle (the handle moves: its own recipe).
    for k, (du, dv) in enumerate(((0, 0.018), (-0.02, 0), (0.02, 0))):
        parts += lamp(p, f"gear_lamp_{k}", GEAR_HANDLE["u"] + du, -0.105 + dv, "green")
    parts += placard(p, "gear_placard", GEAR_HANDLE["u"], -0.205, 0.05, 0.006)
    # The panel's back: the cut-outs' old wiring and the retrofit's newer looms.
    for s in (-1, 1):
        parts.append(dict(name=f"mfd_loom_{s}", shape="tube", radius=0.011, seg=8, material="wire_new",
                          path=[p.at(s * MFD["u"], MFD["v"] - 0.06, -0.03), p.at(s * MFD["u"], -0.26, -0.06),
                                r3([s * 0.36, FLOOR + 0.20, -4.90]), r3([s * 0.52, FLOOR + 0.12, -4.95])]))
        parts.append(dict(name=f"mfd_connector_{s}", shape="cylinder", radius=0.016, height=0.03, seg=12, material="connector",
                          at=p.at(s * MFD["u"], -0.10, -0.03)))
    parts.append(dict(name="panel_loom", shape="tube", radius=0.016, seg=8, material="wire",
                      path=[p.at(-0.3, -0.20, -0.05), p.at(0, -0.24, -0.07), p.at(0.3, -0.20, -0.05)]))
    return parts


def coaming():
    """The glare shield: a hood over the panel top, under the over-nose sightline."""
    p = panel_plate()
    top = p.at(0, PANEL["h"] / 2, 0)
    secs = []
    for k in range(9):
        x = -0.48 + 0.96 * k / 8
        bulge = 0.012 * (1 - (x / 0.48) ** 2)
        secs.append([r3([x, top[1] - 0.012, top[2] - 0.12]), r3([x, COAMING_Y + bulge, top[2] - 0.10]),
                     r3([x, COAMING_Y + bulge - 0.006, top[2] + 0.075]), r3([x, COAMING_Y + bulge - 0.026, top[2] + 0.070])])
    parts = [dict(name="coaming", shape="loft", sections=secs, material="panel")]
    # A rubber lip along its aft edge.
    parts.append(dict(name="coaming_lip", shape="tube", radius=0.007, seg=8, material="rubber",
                      path=[r3([x, COAMING_Y - 0.004, top[2] + 0.085]) for x in (-0.46, -0.2, 0.2, 0.46)]))
    return parts


HUD = dict(at=(0.0, COAMING_Y, -4.80), w=0.15, h=0.20, lean=32.0)


def hud():
    """The retrofit AR head-up unit: projector box clamped to the coaming, two posts and the combiner (glazing)."""
    x, y, z = HUD["at"]
    parts = [dict(name="hud_projector", shape="rounded_box", size=[0.17, 0.055, 0.15], radius=0.008, at=r3([x, y, z]), material="retrofit"),
             dict(name="hud_lens", shape="box", size=[0.11, 0.002, 0.07], at=r3([x, y + 0.0285, z + 0.0]), material="display")]
    for s in (-1, 1):
        parts.append(dict(name=f"hud_clamp_{s}", shape="box", size=[0.02, 0.03, 0.06], at=r3([x + s * 0.095, y - 0.01, z]), material="connector"))
        parts.append(dict(name=f"hud_post_{s}", shape="tube", radius=0.004, seg=8, material="dark_metal",
                          path=[r3([x + s * HUD["w"] / 2, y + 0.05, z + 0.03]), r3([x + s * HUD["w"] / 2, y + 0.05 + HUD["h"], z + 0.03 + HUD["h"] * math.tan(math.radians(HUD["lean"]))])]))
    t = math.tan(math.radians(HUD["lean"]))
    top = [y + 0.05 + HUD["h"] + 0.006, z + 0.03 + (HUD["h"] + 0.006) * t]
    parts.append(dict(name="hud_combiner_frame", shape="tube", radius=0.004, seg=8, material="dark_metal",
                      path=[r3([x - HUD["w"] / 2, top[0], top[1]]), r3([x + HUD["w"] / 2, top[0], top[1]])]))
    return parts


def hud_combiner():
    """The combiner pane, a glazing asset of its own (ship space)."""
    x, y, z = HUD["at"]
    t = math.tan(math.radians(HUD["lean"]))
    secs = []
    for k in range(4):
        h = 0.012 + (HUD["h"] - 0.012) * k / 3
        secs.append([r3([x + u, y + 0.05 + h, z + 0.03 + h * t]) for u in (-HUD["w"] / 2 + 0.009, 0, HUD["w"] / 2 - 0.009)])
    return [dict(name="combiner", shape="loft", sections=secs, closed=False, caps=False, material="glass")]


# ---------------------------------------------------------------- the seat
def _back(h, out=0.0):
    """A point on the seat back's plane h metres up it, `out` towards the pilot (ship space)."""
    t = math.radians(RECLINE)
    return [0.0, SEAT_BACK[1] + h * math.cos(t) + out * math.sin(t), SEAT_BACK[2] + h * math.sin(t) - out * math.cos(t)]


def seat():
    back_rot = [RECLINE, 0, 0]      # +x turns +y aft (toward +z)
    parts = []
    # Bucket: side frames and the survival-kit pan under the cushion.
    for s in (-1, 1):
        parts.append(dict(name=f"seat_side_{s}", shape="box", size=[0.018, 0.30, 0.46], material="dark_metal", at=r3([s * 0.245, 0.02, -4.19])))
        parts.append(dict(name=f"seat_back_frame_{s}", shape="box", size=[0.018, 0.78, 0.07], material="dark_metal",
                          at=r3([s * 0.245] + _back(0.39, -0.02)[1:]), rot=back_rot))
        # Mounting rails on the rear bulkhead and the rollers that ride them.
        parts.append(dict(name=f"seat_rail_{s}", shape="box", size=[0.035, 0.98, 0.03], material="metal",
                          at=r3([s * 0.14] + _back(0.36, -0.115)[1:]), rot=back_rot))
        for k, h in enumerate((0.12, 0.55)):
            parts.append(dict(name=f"seat_roller_{s}_{k}", shape="cylinder", radius=0.018, height=0.03, seg=12, material="metal",
                              at=r3([s * 0.14] + _back(h, -0.09)[1:]), rot=[0, 0, 90]))
        # Side handles (harness release, height adjustment).
        parts.append(dict(name=f"seat_handle_{s}", shape="tube", radius=0.009, seg=8, material="metal",
                          path=[r3([s * 0.255, 0.14, -4.30]), r3([s * 0.29, 0.17, -4.22]), r3([s * 0.29, 0.17, -4.08]), r3([s * 0.255, 0.14, -4.02])]))
    parts.append(dict(name="seat_kit", shape="rounded_box", size=[0.47, 0.15, 0.44], radius=0.01, material="tub", at=r3([0, -0.13, -4.19])))
    parts.append(dict(name="seat_pan_cushion", shape="rounded_box", size=[0.44, 0.075, 0.42], radius=0.03, material="fabric", at=r3([0, 0.045, -4.19])))
    parts.append(dict(name="seat_back_cushion", shape="rounded_box", size=[0.42, 0.60, 0.075], radius=0.03, material="fabric",
                      at=r3(_back(0.36, 0.04)), rot=back_rot))
    parts.append(dict(name="seat_headrest", shape="rounded_box", size=[0.27, 0.19, 0.10], radius=0.035, material="fabric",
                      at=r3(_back(0.70, 0.06)), rot=back_rot))
    parts.append(dict(name="seat_back_shell", shape="rounded_box", size=[0.50, 0.86, 0.04], radius=0.012, material="tub",
                      at=r3(_back(0.42, -0.02)), rot=back_rot))
    # Height adjustment actuator under the pan, on the rails' foot.
    parts.append(dict(name="seat_actuator", shape="cylinder", radius=0.03, height=0.20, seg=14, material="metal",
                      at=r3(_back(-0.25, -0.10)), rot=back_rot))
    # Harness: shoulder straps over the headrest's foot to the buckle, lap belts from the pan's sides.
    buckle = [0.0, 0.24, -4.24]
    for s in (-1, 1):
        top = _back(0.62, 0.08)
        top[0] = s * 0.09
        parts.append(dict(name=f"harness_shoulder_{s}", shape="sweep", material="webbing",
                          profile=[[-0.022, -0.0025], [0.022, -0.0025], [0.022, 0.0025], [-0.022, 0.0025]],
                          path=[r3(top), r3([s * 0.11, 0.62, -4.02]), r3([s * 0.07, 0.40, -4.17]), r3([s * 0.02, buckle[1] + 0.01, buckle[2] + 0.01])]))
        parts.append(dict(name=f"harness_lap_{s}", shape="sweep", material="webbing",
                          profile=[[-0.024, -0.0025], [0.024, -0.0025], [0.024, 0.0025], [-0.024, 0.0025]],
                          path=[r3([s * 0.235, 0.09, -4.02]), r3([s * 0.17, 0.17, -4.16]), r3([s * 0.03, buckle[1], buckle[2]])]))
    parts.append(dict(name="harness_buckle", shape="rounded_box", size=[0.07, 0.07, 0.018], radius=0.008, material="metal", at=r3(buckle), rot=[-60, 0, 0]))
    # Oxygen and comms hose from the seat's side to the regulator on the starboard console's aft end.
    parts.append(dict(name="seat_hose", shape="tube", radius=0.012, seg=10, material="rubber",
                      path=[r3([0.26, 0.10, -3.98]), r3([0.33, 0.12, -3.70]), r3([0.46, 0.27, -3.42])]))
    return parts


# ---------------------------------------------------------------- equipment, looms
def equipment():
    parts = []
    z = -3.34
    # Rear bulkhead equipment: two avionics boxes (one original, one retrofit computer) and the O2 regulator.
    for name, x, y, w, h, mat in (("avionics_original", -0.36, 0.40, 0.18, 0.16, "tub"), ("flight_computer", 0.36, 0.42, 0.17, 0.14, "retrofit")):
        parts.append(dict(name=name, shape="rounded_box", size=[w, h, 0.14], radius=0.008, at=r3([x, y, z - 0.07]), material=mat))
        for k in range(4):
            parts.append(dict(name=f"{name}_vent_{k}", shape="box", size=[w * 0.7, 0.006, 0.004], at=r3([x, y - h * 0.3 + k * 0.025, z - 0.142]), material="panel"))
        parts.append(dict(name=f"{name}_connector", shape="cylinder", radius=0.018, height=0.03, seg=12, at=r3([x + w * 0.3, y - h / 2 - 0.01, z - 0.07]), material="connector"))
    parts.append(dict(name="o2_regulator", shape="rounded_box", size=[0.12, 0.11, 0.07], radius=0.01, at=r3([0.50, 0.32, z - 0.035]), material="tub"))
    parts.append(dict(name="o2_gauge", shape="cylinder", radius=0.024, height=0.01, seg=20, at=r3([0.50, 0.335, z - 0.07]), rot=[-90, 0, 0], material="gauge_face"))
    # Looms along both sidewalls above the consoles, clamped to the frames; the retrofit's run beside the old.
    for s, side in ((-1, "port"), (1, "starboard")):
        for k, (dy, mat, r) in enumerate(((0.0, "wire", 0.013), (0.026, "wire_new", 0.009))):
            parts.append(dict(name=f"loom_{side}_{k}", shape="tube", radius=r, seg=8, material=mat,
                              path=[r3([s * (_wall_x(zz) - 0.035), -0.02 + dy, zz]) for zz in (-5.25, -4.75, -4.2, -3.7, -3.4)]))
        for k, zz in enumerate((-5.12, -4.86, -4.60, -4.32, -4.04, -3.76, -3.50)):
            parts.append(dict(name=f"loom_clamp_{side}_{k}", shape="box", size=[0.018, 0.06, 0.016], at=r3([s * (_wall_x(zz) - 0.035), -0.007, zz]), material="connector"))
    return parts


# ---------------------------------------------------------------- moving controls (own recipes, about their pivots)
STICK = dict(pivot=(0.0, FLOOR + 0.04, -4.515), length=0.55)   # +-12 deg: full aft clears the cushion, full forward the panel
THROTTLE = dict(pivot=(-0.56, CONSOLE["top"] - 0.02, CONSOLE["z0"] + 0.012 + CONSOLE["pitch"] * 3), length=0.13)   # over panels 2 and 3
PEDAL = dict(pivot_y=0.06, pivot_z=-5.12, x=0.17)
GEAR_HANDLE = dict(u=-0.365, v=-0.175)
CANOPY_LEVER = dict(pivot=(0.725, CONSOLE["top"] + 0.015, -3.60))   # on the console's outboard strip, aft


def stick():
    px, py, pz = STICK["pivot"]
    L = STICK["length"]
    top = [px, py + L, pz + 0.08]
    return [dict(name="boot", shape="lathe", material="rubber", seg=16,
                 profile=[[0.0, 0.0], [0.075, 0.0], [0.065, 0.03], [0.05, 0.06], [0.035, 0.09], [0.022, 0.12], [0.0, 0.12]], at=r3([px, py - 0.01, pz])),
            dict(name="shaft", shape="tube", radius=0.014, seg=10, material="dark_metal", path=[r3([px, py + 0.08, pz]), r3([px, py + L - 0.12, pz + 0.05])]),
            dict(name="grip", shape="rounded_box", size=[0.045, 0.13, 0.055], radius=0.018, material="rubber", at=r3([px, py + L - 0.065, pz + 0.065]), rot=[-12, 0, 0]),
            dict(name="trim_hat", shape="cylinder", radius=0.008, height=0.012, seg=10, material="dark_metal", at=r3([px, top[1], top[2] - 0.005])),
            dict(name="trigger", shape="box", size=[0.012, 0.03, 0.012], material="dark_metal", at=r3([px, py + L - 0.03, pz + 0.03]))]


def tilt(parts, pivot, deg):
    """Parts turned by `deg` about the x axis through `pivot` (at, rot and path), for authoring a rest pose."""
    R = _mat(deg, 0, 0)
    move = lambda q: r3([pivot[i] + v for i, v in enumerate(_apply(R, [q[k] - pivot[k] for k in range(3)]))])
    out = []
    for p in parts:
        q = dict(p)
        if "at" in q:
            q["at"] = move(q["at"])
        if "path" in q:
            q["path"] = [move(v) for v in q["path"]]
        q["rot"] = r3(_euler(_mm(R, _mat(*q.get("rot", (0, 0, 0))))), 3)
        out.append(q)
    return out


THROTTLE_IDLE = 20.0    # deg aft of upright at idle (the joint's rest); full thrust is as far forward


def throttle():
    """Authored at idle, its rest pose."""
    px, py, pz = THROTTLE["pivot"]
    L = THROTTLE["length"]
    return tilt(upright_throttle(px, py, pz, L), THROTTLE["pivot"], THROTTLE_IDLE)


def upright_throttle(px, py, pz, L):
    return [dict(name="arm", shape="box", size=[0.016, L - 0.054, 0.022], material="dark_metal", at=r3([px, py + (L + 0.054) / 2, pz])),   # out of the gate
            dict(name="grip", shape="rounded_box", size=[0.06, 0.06, 0.11], radius=0.02, material="rubber", at=r3([px + 0.01, py + L + 0.02, pz])),
            dict(name="thumb_switch", shape="cylinder", radius=0.006, height=0.01, seg=8, material="dark_metal", at=r3([px + 0.045, py + L + 0.035, pz - 0.02]), rot=[0, 0, 90])]


def pedals(side):
    s = -1 if side == "port" else 1
    x, y, z = s * PEDAL["x"], PEDAL["pivot_y"], PEDAL["pivot_z"]
    return [dict(name="arm", shape="box", size=[0.025, 0.24, 0.025], material="dark_metal", at=r3([x, y - 0.12, z + 0.06]), rot=[-25, 0, 0]),
            dict(name="plate", shape="rounded_box", size=[0.10, 0.17, 0.02], radius=0.006, material="dark_metal", at=r3([x, y - 0.20, z + 0.16]), rot=[-55, 0, 0]),
            dict(name="tread", shape="box", size=[0.085, 0.14, 0.004], material="rubber", at=r3([x, y - 0.194, z + 0.172]), rot=[-55, 0, 0]),
            dict(name="pivot", shape="tube", radius=0.012, seg=10, material="metal", path=[r3([x - 0.05, y, z]), r3([x + 0.05, y, z])])]


def gear_handle():
    p = panel_plate()
    u, v = GEAR_HANDLE["u"], GEAR_HANDLE["v"]
    base = p.at(u, v, 0.008)       # through the slot plate (front at 0.004)
    knob = p.at(u, v + 0.02, 0.085)
    return [dict(name="lever", shape="tube", radius=0.006, seg=8, material="metal", path=[base, knob]),
            dict(name="wheel_knob", shape="cylinder", radius=0.022, height=0.016, seg=18, material="ivory", at=knob, rot=[p.rot[0], 0, 0])]


def canopy_lever():
    px, py, pz = CANOPY_LEVER["pivot"]
    return [dict(name="lever", shape="tube", radius=0.008, seg=8, material="metal", path=[r3([px, py + 0.01, pz]), r3([px - 0.01, py + 0.03, pz - 0.16])]),
            dict(name="grip", shape="rounded_box", size=[0.03, 0.03, 0.06], radius=0.01, material="red", at=r3([px - 0.012, py + 0.032, pz - 0.18]))]


# ---------------------------------------------------------------- the console switch fields (interaction metadata)
CONSOLE_LAYOUT = {
    # (panel index from the front) -> (title, [(kind, id), ...]) laid out in a grid on that 0.29 x 0.142 m panel.
    # Front to back; the throttle quadrant covers port panels 2 and 3.
    ("port", 0): ("ENGINE START", [("guarded", "start_port"), ("guarded", "start_starboard"), ("toggle", "ignition"), ("toggle", "apu"), ("lamp", "start_ready")]),
    ("port", 1): ("PROPELLANT", [("toggle", "pump_port"), ("toggle", "pump_starboard"), ("toggle", "crossfeed"), ("rotary", "tank_select")]),
    ("port", 2): ("THROTTLE", []),
    ("port", 3): ("THROTTLE", []),
    ("port", 4): ("FLIGHT CONTROL", [("toggle", "hydraulics"), ("toggle", "control_augment"), ("rotary", "flaps"), ("lamp", "fcs_ready")]),
    ("port", 5): ("RCS", [("guarded", "rcs_arm"), ("toggle", "rcs_mode"), ("lamp", "rcs_ready")]),
    ("port", 6): ("LIGHTS", [("rotary", "panel_lights"), ("rotary", "flood_lights"), ("toggle", "nav_lights"), ("toggle", "beacon")]),
    ("port", 7): ("COMMS", [("rotary", "volume"), ("rotary", "channel"), ("button", "ident")]),
    ("starboard", 0): ("ELECTRICAL", [("guarded", "battery"), ("toggle", "generator_port"), ("toggle", "generator_starboard"), ("lamp", "bus_ok")]),
    ("starboard", 1): ("DISTRIBUTION", [("toggle", "avionics_bus"), ("toggle", "essential_bus"), ("rotary", "meter_select")]),
    ("starboard", 2): ("COMPUTER", [("toggle", "flight_computer"), ("toggle", "nav_computer"), ("button", "align"), ("lamp", "computer_ready")]),
    ("starboard", 3): ("COOLING", [("toggle", "coolant_pump"), ("toggle", "radiator"), ("rotary", "coolant_mode"), ("lamp", "coolant_ok")]),
    ("starboard", 4): ("ENVIRONMENT", [("toggle", "cabin_air"), ("rotary", "cabin_temp"), ("toggle", "oxygen"), ("lamp", "pressure_ok")]),
    ("starboard", 5): ("CIRCUIT BREAKERS", [("breakers", "breakers_a")]),
    ("starboard", 6): ("CIRCUIT BREAKERS", [("breakers", "breakers_b")]),
    ("starboard", 7): ("STARTUP", [("button", "assisted_start"), ("guarded", "master_off"), ("lamp", "flight_ready")]),
}


def breaker_grid():
    return [(i, j) for i in range(4) for j in range(2)]


def breaker_uv(i, j):
    return -0.10 + i * 0.066, 0.012 - j * 0.036


# Moving pieces (P4): drawn from shared recipes posed by their SDK joints, so they are left out of the fixed cockpit.
MOVING_SUFFIX = ("_lever", "_guard", "_knob", "_pointer", "_cap", "_button")


def moving_piece(name):
    return name.endswith(MOVING_SUFFIX) or "_guard_side_" in name or "_needle_" in name


def switch_fields():
    """Console controls and their interaction entries: (parts, [(id, kind, ship-space point, reach radius)])."""
    parts, entries = [], []
    for (side, k), (title, items) in CONSOLE_LAYOUT.items():
        p = console_plate(side, k)
        parts += placard(p, f"title_{side}_{k}", 0, CONSOLE["pitch"] / 2 - 0.011, 0.10, 0.006)
        if not items:
            continue
        if items[0][0] == "breakers":
            for i, j in breaker_grid():
                parts += breaker(p, f"{items[0][1]}_{i}_{j}", *breaker_uv(i, j))
            entries.append((items[0][1], "breakers", p.at(0, 0, 0.01), 0.12))
            continue
        n = len(items)
        for i, (kind, cid) in enumerate(items):
            u = -0.105 + i * (0.21 / max(n - 1, 1))
            v = -0.012
            if kind == "toggle":
                parts += toggle(p, cid, u, v)
            elif kind == "guarded":
                parts += toggle(p, cid, u, v, guarded=True)
            elif kind == "rotary":
                parts += rotary(p, cid, u, v, big=True)
            elif kind == "button":
                parts += button(p, cid, u, v)
            elif kind == "lamp":
                parts += lamp(p, cid, u, v, "green")
            parts += placard(p, cid + "_placard", u, v - 0.032, 0.045, 0.005)
            entries.append((cid, kind, p.at(u, v, 0.015), 0.03))
    return parts, entries


def controls():
    """Interaction metadata: every control's id, kind, place (ship space) and reach radius. Panel items included."""
    _, entries = switch_fields()
    p = panel_plate()
    for name, u, v, d, n in GAUGES:
        entries.append((name, "gauge", p.at(u, v, 0.014), d / 2))
    for side in ("port", "starboard"):
        entries.append((f"mfd_{side}", "display", p.at((-1 if side == "port" else 1) * MFD["u"], MFD["v"], 0.043), MFD["size"] / 2))
    entries += [("master_warning", "button", p.at(-0.142, 0.14, 0.012), 0.015), ("master_caution", "button", p.at(0.142, 0.14, 0.012), 0.015),
                ("gear_handle", "lever", p.at(GEAR_HANDLE["u"], GEAR_HANDLE["v"] + 0.02, 0.085), 0.04),
                ("stick", "stick", [STICK["pivot"][0], STICK["pivot"][1] + STICK["length"] - 0.06, STICK["pivot"][2] + 0.065], 0.06),
                ("throttle", "throttle", [THROTTLE["pivot"][0], THROTTLE["pivot"][1] + THROTTLE["length"] + 0.02, THROTTLE["pivot"][2]], 0.06),
                ("canopy_lever", "lever", [CANOPY_LEVER["pivot"][0], CANOPY_LEVER["pivot"][1] + 0.03, CANOPY_LEVER["pivot"][2] - 0.18], 0.04),
                ("hud", "display", list(HUD["at"]), 0.08)]
    return [{"id": i, "kind": k, "at": r3(at), "reach_m": round(r, 3)} for i, k, at, r in entries]


def reach():
    """Distances from the nearer shoulder to each control (estimate for a 1.8 m pilot, harnessed). -> {id: m}"""
    out = {}
    for c in controls():
        if c["kind"] in ("gauge", "display", "lamp"):
            continue
        x, y, z = c["at"]
        sx = SHOULDER[0] if x >= 0 else -SHOULDER[0]
        out[c["id"]] = round(math.dist((sx, SHOULDER[1], SHOULDER[2]), (x, y, z)), 3)
    return out


def sightline():
    """Over-nose view: degrees below the horizontal from the eye past the coaming's top, and to the windscreen base."""
    p = panel_plate()
    coam = [0, COAMING_Y + 0.012, p.at(0, PANEL["h"] / 2, 0)[2] - 0.10]
    base = a.canopy_point(a.CANOPY_Z[0] + 0.03, 0)
    ang = lambda q: math.degrees(math.atan2(EYE[1] - q[1], EYE[2] - q[2]))
    return round(ang(coam), 2), round(ang(base), 2)


def mounts():
    """The fixed parts the moving controls work in: throttle quadrant, gear handle slot, release lever bracket."""
    p = panel_plate()
    px, py, pz = THROTTLE["pivot"]
    cx, cy, cz = CANOPY_LEVER["pivot"]
    return [dict(name="throttle_quadrant", shape="box", size=[0.05, 0.012, 0.30], material="panel", at=r3([px, CONSOLE["top"] + 0.006, pz])),
            dict(name="throttle_gate_in", shape="box", size=[0.006, 0.02, 0.30], material="dark_metal", at=r3([px - 0.022, CONSOLE["top"] + 0.022, pz])),
            dict(name="throttle_gate_out", shape="box", size=[0.006, 0.02, 0.30], material="dark_metal", at=r3([px + 0.022, CONSOLE["top"] + 0.022, pz])),
            # The gear handle's slot: two rails with the lever running between them.
            p.part("gear_slot_rail_in", "box", GEAR_HANDLE["u"] + 0.0145, GEAR_HANDLE["v"] + 0.02, 0.002, "dark_metal", size=[0.016, 0.095, 0.004]),
            p.part("gear_slot_rail_out", "box", GEAR_HANDLE["u"] - 0.0145, GEAR_HANDLE["v"] + 0.02, 0.002, "dark_metal", size=[0.016, 0.095, 0.004]),
            dict(name="release_bracket", shape="box", size=[0.03, 0.02, 0.05], material="tub", at=r3([cx + 0.028, cy - 0.004, cz]))]


def parts():
    """All fixed cockpit parts (ship space): tub, consoles, panel, coaming, HUD unit, seat, equipment, switch fields.
    The moving pieces of switches, knobs, buttons, breakers and needles are not among them (msf33/panel.py)."""
    fields, _ = switch_fields()
    every = tub() + consoles() + panel() + coaming() + hud() + seat() + equipment() + fields + mounts()
    return [p for p in every if not moving_piece(p["name"])]


def gauge_glasses():
    p = panel_plate()
    return [dict(gauge_glass(p, u, v, d), name="glass_" + name) for name, u, v, d, n in GAUGES]


MOVING = {"stick": stick, "throttle": throttle, "pedal_port": lambda: pedals("port"), "pedal_starboard": lambda: pedals("starboard"),
          "gear_handle": gear_handle, "canopy_lever": canopy_lever}


# ---------------------------------------------------------------- recipes, joints and the package
def cockpit_recipe(name, parts, provenance, surface=None, size=2048, density=420):
    """A cockpit recipe on its own trim sheet: close-up density, a strip per material weighted by how much it covers."""
    from .recipes import MATERIALS as SHIP
    mats = {}
    for p in parts:
        m = p["material"]
        mats[m] = MATERIALS.get(m) or SHIP[m]
    total = sum(WEIGHTS.get(m, 1) for m in mats)
    strips, row = {}, 0
    for m in mats:
        strips[m] = [row / total, (row + WEIGHTS.get(m, 1)) / total]
        row += WEIGHTS.get(m, 1)
    out = {"id": name, "class": "hero", "pivot": "origin", "provenance": provenance,
           "description": "MSF-33 production cockpit (P3): analog tub, panel and consoles with retrofitted displays and AR head-up unit.",
           "materials": mats, "parts": parts, "collision": {"mode": "none"},
           "texture": {"mode": "trim", "size": size, "density": density, "strips": strips},
           "lod": {"ratios": [1, 0.5, 0.25]}}
    if surface:
        out["surface"] = surface
    return out


def _hinge(id, at, axis, limits, rest, **kw):
    return dict(id=id, kind="hinge", at=r3(at), axis=axis, limits=limits, rest=rest, **kw)


def seat_at():
    """The helm seat component's place: the SDK puts the eye 1.15 m up and 0.05 m aft of it (Vessel::seat)."""
    return r3([EYE[0], EYE[1] - 1.15, EYE[2] - 0.05])


def install(ship, provenance, local_parts, glazing):
    """Fixed cockpit, glass, the moving controls and their joints. local_parts(name, parts, origin, recipe_fn) builds a
    pivot-local recipe and returns its id. Returns ([fixed recipes], {asset id: joint id})."""
    from .geom import sub
    helm = next(c for c in ship["components"] if c["id"] == "helm")
    helm["at"] = seat_at()
    p = panel_plate()
    gear_at = p.at(GEAR_HANDLE["u"], GEAR_HANDLE["v"], 0.0)
    joints = [
        # Inceptors: the stick in pitch (pull back: grip aft) carrying roll (right: grip to starboard), the pedals (right
        # forward for yaw right), the throttle (forward for thrust) and the gear handle (up for gear up).
        _hinge("stick_pitch", STICK["pivot"], [1, 0, 0], [-12, 12], 0, input="pitch", gain=12.0),
        _hinge("stick_roll", STICK["pivot"], [0, 0, -1], [-12, 12], 0, parent="stick_pitch", input="roll", gain=12.0),
        _hinge("pedal_port", [-PEDAL["x"], PEDAL["pivot_y"], PEDAL["pivot_z"]], [1, 0, 0], [-12, 12], 0, input="yaw", gain=-11.0),
        _hinge("pedal_starboard", [PEDAL["x"], PEDAL["pivot_y"], PEDAL["pivot_z"]], [1, 0, 0], [-12, 12], 0, input="yaw", gain=11.0),
        _hinge("throttle_lever", THROTTLE["pivot"], [1, 0, 0], [-THROTTLE_IDLE, THROTTLE_IDLE], THROTTLE_IDLE, input="throttle", gain=-2 * THROTTLE_IDLE),
        _hinge("gear_selector", gear_at, p.u, [-40, 0], 0, input="gear", gain=-38.0),
    ]
    canopy = next(j for j in ship["joints"] if j["id"] == "canopy_hinge")
    lo, hi = canopy["limits"]
    # The canopy's release handle is linked to the latches: it swings up as they clear, before the canopy lifts.
    joints.append(_hinge("canopy_release", CANOPY_LEVER["pivot"], [1, 0, 0], [0, 50], 0,
                         follows={"joint": "canopy_hinge", "tolerance": 1.0, "schedule": [[lo, 0], [lo + 1, 50], [hi, 50]]}))
    ship["joints"].extend(joints)
    bound = {}
    for name, joint, origin in (("stick", "stick_roll", STICK["pivot"]), ("throttle", "throttle_lever", THROTTLE["pivot"]),
                                ("pedal_port", "pedal_port", joints[2]["at"]), ("pedal_starboard", "pedal_starboard", joints[3]["at"]),
                                ("gear_handle", "gear_selector", gear_at), ("canopy_lever", "canopy_release", CANOPY_LEVER["pivot"])):
        rid = local_parts("cockpit_" + name, MOVING[name](), origin, lambda n, ps: cockpit_recipe(n, ps, provenance, size=512, density=512))
        bound[rid] = joint
    fixed = [cockpit_recipe("msf33_cockpit", parts(), provenance),
             cockpit_recipe("msf33_cockpit_glass", gauge_glasses() + hud_combiner(), provenance, glazing, size=256, density=256)]
    return fixed, bound


def metadata(ship):
    """The cockpit's interaction metadata (ydcockpit/1): eye, sightline, controls with reach, joints of the inceptors."""
    over, base = sightline()
    r = reach()
    return {"format": "ydcockpit/1", "ship": ship["id"], "room": "cockpit", "eye": list(EYE), "seat": seat_at(),
            "sightline_deg": {"coaming": over, "nose": base},
            "pilot": {"stature_m": 1.8, "shoulder": list(SHOULDER), "note": "estimate for layout, not a measured body"},
            "controls": [dict(c, shoulder_m=r.get(c["id"])) for c in controls()],
            "inceptors": {j["id"]: j.get("input") for j in ship["joints"] if j.get("input")}}
