"""MSF-33 airframe: the editable geometry source of the aircraft's exterior, in native yd-asset recipes.

The numbers follow the supplied three-view (kept local in Spacecraft/References/, never committed; cut and overlay it
with `tools/build_msf33.py --views --reference-sheet PATH`, see Documentation/MSF33Study.md): nose at z -9, nozzles at
+8.9, span 14.1 m; a deep blended body between faceted trapezoid nacelles at x +-3.1 with blunt intakes; a wing whose
inner leading edge is almost unswept and whose clipped tip and trailing edge sweep; inward-canted fins; ventral fins;
a dorsal fairing behind the canopy; the nose leg under the canopy's aft end and the main legs in the body at x +-1.7.
Ship axes: x starboard, y up, z aft. Metres.

Everything here is parametric: change a table below and rebuild (tools/build_msf33.py). Articulated pieces (control
surfaces, canopy, gear, doors) are their own recipes, authored about their hinge so the SDK joint can turn them.
"""
import math
from functools import lru_cache
from .geom import curve, r3, airfoil_ring, surface_section, unit, cross, sub, add, mul, lerp, smooth

# ---------------------------------------------------------------- the body: radome, forward fuselage, centre, tail
# Stations (z): core half-width, core top, belly, chine half-span, chine height, spine rise, spine half-width
Z_NOSE, Z_RADOME, Z_TAIL = -9.0, -6.6, 8.9
# Forebody (z < -4.0) from tools/msf33/master.json (measured on the original sheet, brief stage B): the nose tip sits
# low, 0.44 m above the belly line, the upper line rises steadily to a high cowl at the windscreen (0.74 m) and the
# belly drops to its full depth by z -7.2; in plan the nose is a narrow ogive, the chine lips a quarter narrower than
# the study's as far aft as the wing roots. Aft of z -4.0 the study's numbers already fit the sheet.
# The core stays about 0.8 of the chine's half-span ahead of the cockpit, so the chine reads as a sharp lip, not a cone.
CORE_W = curve([(-9.0, 0.03), (-8.8, 0.075), (-8.6, 0.115), (-8.3, 0.215), (-8.0, 0.335), (-7.6, 0.41), (-7.2, 0.48),
                (-6.8, 0.52), (-6.4, 0.555), (-6.0, 0.595), (-5.5, 0.66), (-5.0, 0.76), (-4.5, 0.84),
                (-4.0, 0.88), (-3.0, 0.90), (-1.0, 0.92), (1.0, 0.92), (3.0, 0.90), (5.0, 0.84), (6.6, 0.70), (7.6, 0.54),
                (8.4, 0.34), (8.9, 0.14)])
CORE_TOP = curve([(-9.0, -0.42), (-8.8, -0.33), (-8.6, -0.22), (-8.3, -0.09), (-8.0, 0.05), (-7.6, 0.19), (-7.2, 0.34),
                  (-6.8, 0.46), (-6.4, 0.57), (-6.0, 0.66), (-5.78, 0.74), (-5.5, 0.78), (-5.1, 0.56),
                  (-4.4, 0.45), (-3.4, 0.47), (-2.4, 0.50), (-1.0, 0.52), (1.0, 0.52), (3.0, 0.48), (5.0, 0.42), (6.6, 0.34),
                  (7.6, 0.27), (8.4, 0.19), (8.9, 0.10)])
BELLY = curve([(-9.0, -0.46), (-8.8, -0.53), (-8.6, -0.58), (-8.3, -0.66), (-8.0, -0.73), (-7.6, -0.79), (-7.2, -0.83),
               (-6.4, -0.85), (-5.8, -0.83), (-5.0, -0.82), (-4.0, -0.85),
               (-3.0, -0.88), (-1.0, -0.88), (1.0, -0.86), (3.0, -0.81), (5.0, -0.70), (6.6, -0.56),
               (7.6, -0.42), (8.4, -0.27), (8.9, -0.10)])
CHINE = curve([(-9.0, 0.04), (-8.8, 0.10), (-8.6, 0.15), (-8.3, 0.27), (-8.0, 0.42), (-7.6, 0.51), (-7.2, 0.60),
               (-6.8, 0.65), (-6.4, 0.69), (-6.0, 0.735), (-5.5, 0.79), (-5.0, 0.86), (-4.5, 0.94), (-4.0, 1.04),
               (-3.5, 1.13), (-3.0, 1.28), (-2.5, 1.42), (-2.0, 1.63), (-1.5, 1.84), (-1.0, 2.08), (0.0, 2.45), (1.0, 2.70), (3.0, 2.80), (5.0, 2.78),
               (6.3, 2.55), (7.0, 1.55), (7.8, 0.82), (8.4, 0.46), (8.9, 0.18)])
CHINE_Y = curve([(-9.0, -0.44), (-8.0, -0.33), (-7.0, -0.21), (-6.2, -0.10), (-5.6, -0.04), (-4.0, -0.03), (0.0, -0.03), (6.0, -0.02), (8.9, 0.0)])
# The dorsal spine: rises behind the canopy, runs aft narrowing to the tail.
SPINE = curve([(-9.0, 0.0), (-3.4, 0.0), (-2.92, 0.53), (-2.5, 0.72), (-1.6, 0.76), (0.0, 0.60), (2.0, 0.42), (3.5, 0.32), (5.0, 0.24), (7.2, 0.10), (8.9, 0.0)])
SPINE_W = curve([(-9.0, 0.30), (-2.7, 0.46), (-1.0, 0.50), (2.0, 0.40), (5.0, 0.28), (8.9, 0.12)])
CHINE_EDGE_DEG = 1.2     # half-angle of the chine edge seen from the hull centre: thickness grows with span
SEG = 64                # hull angular samples (multiple of 4)


FILLET_UP = curve([(-9.0, 0.30), (-6.6, 0.30), (-4.0, 0.26), (-2.0, 0.30), (0.0, 0.40), (3.0, 0.46), (6.6, 0.44), (8.9, 0.30)])
FILLET_LO = curve([(-9.0, 0.30), (-6.6, 0.34), (-4.0, 0.32), (-1.0, 0.36), (3.0, 0.40), (6.6, 0.40), (8.9, 0.30)])
# Between the nacelles the reference body is one deep blended mass, nearly as deep as the nacelles and flat underneath
# (front and side views): there the fillets keep their depth out towards the chine (a superellipse falloff) instead of
# tapering at once. BLEND is the share of that deep section, 0 on the slender forebody and tail.
BLEND = curve([(-9.0, 0.0), (-2.2, 0.0), (-0.2, 1.0), (5.8, 1.0), (7.6, 0.0), (8.9, 0.0)])
DEEP_UP, DEEP_LO = 0.80, 0.90           # fillet depth at the core edge, share of the core's height above/below the chine
DEEP_M = 2.6                            # superellipse exponent of the deep fillets' falloff towards the chine


def _relax(ys, k=6):
    ys = list(ys)
    for _ in range(k):
        ys = [ys[0]] + [0.25 * ys[i - 1] + 0.5 * ys[i] + 0.25 * ys[i + 1] for i in range(1, len(ys) - 1)] + [ys[-1]]
    return ys


@lru_cache(maxsize=256)
def body_section(z):
    """Explicit section points of the body at z, star-shaped about (0, chine height): a core with a narrow dorsal
    spine, blended by concave fillets into thin lateral chines; flat belly."""
    w, top, belly, c, yc = CORE_W(z), CORE_TOP(z), BELLY(z), CHINE(z), CHINE_Y(z)
    sp, sw = SPINE(z), SPINE_W(z)
    c = max(c, w * 1.08)
    half_t = math.tan(math.radians(CHINE_EDGE_DEG)) * c
    H, D = top - yc, yc - belly
    n = 44
    xs = [c * (0.5 - 0.5 * math.cos(math.pi * i / n)) for i in range(n + 1)]
    up, lo = [], []
    for x in xs:
        q = (x - w) / max(c - w, 1e-6)
        core = yc + H * max(0.0, 1 - (x / w) ** 2.4) ** (1 / 2.4) if x < w else -1e9
        if x < sw: core += sp * (0.5 + 0.5 * math.cos(math.pi * x / sw)) ** 1.4
        k = BLEND(z)
        qq = min(max(q, 0.0), 1.0)
        fall_up = lerp(max(0.0, 1 - qq) ** 1.3, (1 - qq ** DEEP_M) ** (1 / DEEP_M), k)
        fil = yc + half_t + (lerp(FILLET_UP(z), DEEP_UP, k) * H - half_t) * fall_up if x >= w * 0.6 else -1e9
        up.append(max(core, fil, yc + half_t))
        core_l = yc - D * max(0.0, 1 - (x / (w * 1.05)) ** 3.4) ** (1 / 3.4) if x < w * 1.05 else 1e9
        ql = min(max((x - w * 1.05) / max(c - w * 1.05, 1e-6), 0.0), 1.0)
        fall_lo = lerp((1 - ql) ** 1.6, (1 - ql ** DEEP_M) ** (1 / DEEP_M), k)
        fl = yc - half_t - (lerp(FILLET_LO(z), DEEP_LO, k) * D - half_t) * fall_lo if x >= w * 0.6 else 1e9
        lo.append(min(core_l, fl, yc - half_t))
    up, lo = _relax(up), _relax(lo)
    up[-1], lo[-1] = yc + half_t, yc - half_t
    star = [(xs[i], up[i]) for i in range(n + 1)] + [(c + half_t * 0.4, yc)] + [(xs[i], lo[i]) for i in range(n, -1, -1)]
    port = [(-x, y) for (x, y) in reversed(star[1:-1])]
    return [r3(p, 4) for p in star + port], yc


def ray_hit(pts, yc, theta_deg):
    """Where the ray from (0, yc) at theta (0 up, 90 starboard) leaves the section polygon."""
    t = math.radians(theta_deg)
    d = (math.sin(t), math.cos(t))
    best = None
    n = len(pts)
    for i in range(n):
        a, b = pts[i], pts[(i + 1) % n]
        e = (b[0] - a[0], b[1] - a[1])
        den = d[0] * e[1] - d[1] * e[0]
        if abs(den) < 1e-12: continue
        w = (a[0], a[1] - yc)
        s_ = (w[0] * e[1] - w[1] * e[0]) / den
        u = (w[0] * d[1] - w[1] * d[0]) / den
        if s_ > 1e-9 and -1e-9 <= u <= 1 + 1e-9 and (best is None or s_ < best): best = s_
    return (d[0] * best, yc + d[1] * best)


def body_point(z, theta):
    pts, yc = body_section(z)
    x, y = ray_hit(pts, yc, theta)
    return [x, y, z]


# Angles of the body's sharp chine edges and of the cutouts, sampled exactly.
EDGE = CHINE_EDGE_DEG
BODY_THETA = [90 - EDGE, 90, 90 + EDGE, 270 - EDGE, 270, 270 + EDGE]
CANOPY_THETA = 79.0                     # the cockpit opening reaches this far round from the top
CANOPY_Z = (-5.78, -2.92)
WINDSCREEN_Z = -4.98                    # the fixed windscreen ahead, the hinged canopy behind
# Reference side view: the nose leg stands under the canopy's aft end (wheel near z -3.45; here -3.15, clear of the seat in its swing), not under the radome.
NOSE_BAY = dict(z=(-3.38, -1.62), theta=(152.0, 208.0))   # P2: 0.14 m longer aft, the leg 0.06 m aft of the well bulkhead
# Main legs: under the deep blended body between fuselage and nacelle (reference front view, track about +-1.7 m),
# folding forward into the body. theta on the body hull (starboard; the port bay mirrors it).
MAIN_X = 1.70
MAIN_BAY = dict(z=(0.76, 2.70), theta=(108.0, 117.5))
BODY_STATIONS = sorted(set([round(Z_NOSE + 0.05, 3), -8.8, -8.4, -8.0] + [round(-7.6 + 0.3 * i, 3) for i in range(56)] + [Z_RADOME, Z_TAIL]))
BODY_STATIONS = [z for z in BODY_STATIONS if Z_NOSE < z <= Z_TAIL]


def body_hull():
    st = [{"z": z, "section": {"points": [p for p in body_section(z)[0]], "y": round(body_section(z)[1], 4)}} for z in BODY_STATIONS]
    return {
        "stations": st, "seg": SEG, "step": 0.3, "theta": BODY_THETA,
        "layers": [{"kind": "structure", "thickness": 0.004}, {"kind": "finish", "thickness": 0.001}],
        "cutouts": [
            {"name": "cockpit", "z": list(CANOPY_Z), "theta": [-CANOPY_THETA, CANOPY_THETA]},
            {"name": "nose_gear_bay", "z": list(NOSE_BAY['z']), "theta": list(NOSE_BAY['theta'])},
            {"name": "main_gear_bay_starboard", "z": list(MAIN_BAY['z']), "theta": list(MAIN_BAY['theta'])},
            {"name": "main_gear_bay_port", "z": list(MAIN_BAY['z']), "theta": [360 - MAIN_BAY['theta'][1], 360 - MAIN_BAY['theta'][0]]},
        ],
        # Panel lines: the radome joint, the avionics bay, behind the cockpit, the tank bay and the engine bay.
        "seams": {"z": [Z_RADOME, -6.05, -2.4, -0.6, 2.7, 4.6, 6.4], "theta": [90 - 14, 270 + 14, 180 - 35, 180 + 35],
                  "width": 0.010, "depth": 0.003},
        "caps": True,
    }


# ---------------------------------------------------------------- nacelles (starboard; the recipe mirrors)
NAC_X, NAC_Y = 3.1, -0.05
# Reference front view: each nacelle is an inverted trapezoid, a broad flat top over faces that close towards a narrow
# keel, with chamfered corners; it becomes round only where it meets the nozzle shroud. Its front is a blunt intake.
# The reference intake lip runs diagonally in plan (inner corner forward at about z -0.8, outer edge 1.3 m aft): ahead of
# z 0.6 the outboard half of the section is drawn in, so the outer face sweeps back like a caret intake.
# z, top half-width, bottom half-width, top, bottom (above/below NAC_Y), roundness 0 faceted .. 1 round, outboard share
NACELLE = [(-0.72, 0.86, 0.36, 0.50, 0.66, 0.0, 0.30), (-0.50, 0.94, 0.40, 0.56, 0.72, 0.0, 0.42),
           (0.0, 0.99, 0.42, 0.60, 0.75, 0.0, 0.70), (0.6, 1.00, 0.42, 0.60, 0.75, 0.0, 1.0),
           (5.0, 1.00, 0.42, 0.60, 0.75, 0.0, 1.0), (6.2, 0.92, 0.46, 0.62, 0.72, 0.25, 1.0),
           (6.85, 0.78, 0.62, 0.70, 0.70, 0.8, 1.0), (7.25, 0.72, 0.72, 0.72, 0.72, 1.0, 1.0)]
NAC_CHAMFER = 0.09
NAC_RAYS = 96


def _trapezoid(wt, wb, top, bot, ch, out=1.0):
    """Corners of the faceted section (starboard nacelle, about its own centre), each corner chamfered by ch. `out`
    scales the outboard (+x) half-widths."""
    corners = [(-wt, top), (wt * out, top), (wb * out, -bot), (-wb, -bot)]
    out = []
    for i, c in enumerate(corners):
        a, b = corners[i - 1], corners[(i + 1) % 4]
        da = (a[0] - c[0], a[1] - c[1]); db = (b[0] - c[0], b[1] - c[1])
        la, lb = math.hypot(*da), math.hypot(*db)
        out.append((c[0] + da[0] / la * ch, c[1] + da[1] / la * ch))
        out.append((c[0] + db[0] / lb * ch, c[1] + db[1] / lb * ch))
    return out


def _ray(poly, t):
    """Distance from the centre to a convex polygon along the ray at theta t (0 up, 90 starboard), radians."""
    d = (math.sin(t), math.cos(t))
    best = 1e9
    for i in range(len(poly)):
        a, b = poly[i], poly[(i + 1) % len(poly)]
        e = (b[0] - a[0], b[1] - a[1])
        den = d[0] * e[1] - d[1] * e[0]
        if abs(den) < 1e-12: continue
        s_ = (a[0] * e[1] - a[1] * e[0]) / den
        u = (a[0] * d[1] - a[1] * d[0]) / den
        if s_ > 0 and -1e-9 <= u <= 1 + 1e-9: best = min(best, s_)
    return best


def nacelle_section(wt, wb, top, bot, r, out=1.0):
    poly = _trapezoid(wt, wb, top, bot, NAC_CHAMFER, out)
    pts = []
    for i in range(NAC_RAYS):
        t = 2 * math.pi * i / NAC_RAYS
        d = (math.sin(t), math.cos(t))
        rf = _ray(poly, t)
        # the round end: an ellipse through the same half-width and heights
        hw, hh = (wt + wb) / 2 * (out if d[0] > 0 else 1.0), (top if d[1] > 0 else bot)
        re = 1 / math.sqrt((d[0] / hw) ** 2 + (d[1] / hh) ** 2)
        k = lerp(rf, re, r)
        pts.append(r3([NAC_X + d[0] * k, NAC_Y + d[1] * k], 4))
    return pts


def nacelle_hull():
    st = [{"z": z, "section": {"points": nacelle_section(wt, wb, t, b, r, o), "x": NAC_X, "y": NAC_Y}}
          for (z, wt, wb, t, b, r, o) in NACELLE]
    return {"stations": st, "seg": NAC_RAYS, "step": 0.25,
            "layers": [{"kind": "structure", "thickness": 0.01}, {"kind": "finish", "thickness": 0.004}],
            "seams": {"z": [1.0, 3.0, 3.75, 5.3, 6.55], "theta": [90, 0], "width": 0.010, "depth": 0.003},
            "caps": True}


def intake_parts():
    """The blunt intake on the nacelle's front face: a raised lip frame and the dark duct face set inside it."""
    z, wt, wb, t, b, _, o = NACELLE[0]
    def ring(zz, inset, lift=0.0):
        pts = _trapezoid(wt - inset, wb - inset * 0.6, t - inset, b - inset, max(NAC_CHAMFER - inset * 0.5, 0.02),
                         (wt * o - inset) / max(wt - inset, 1e-6))
        return [r3([NAC_X + x, NAC_Y + y, zz]) for (x, y) in pts]
    parts = [dict(name="intake_lip", shape="loft", material="panel",
                  sections=[ring(z + 0.02, -0.006), ring(z - 0.035, -0.006), ring(z - 0.035, 0.07), ring(z + 0.01, 0.07)]),
             dict(name="intake_face", shape="loft", material="soot",
                  sections=[ring(z - 0.002, 0.07), ring(z - 0.006, 0.075)])]
    return parts


# ---------------------------------------------------------------- the wing (starboard)
WING_ROOT_X, WING_TIP_X = 3.55, 7.05
# Reference top view: the inner leading edge is almost unswept, then the clipped tip runs diagonally aft to the tip rib.
WING_KINK_X, WING_LE_ROOT, WING_LE_KINK, WING_LE_TIP = 5.75, 1.08, 1.13, 2.43
def wing_le(x):
    if x <= WING_KINK_X: return lerp(WING_LE_ROOT, WING_LE_KINK, (x - WING_ROOT_X) / (WING_KINK_X - WING_ROOT_X))
    return lerp(WING_LE_KINK, WING_LE_TIP, (x - WING_KINK_X) / (WING_TIP_X - WING_KINK_X))
def _le_line(x): return 1.25 + (x - WING_ROOT_X) * 0.415        # straight reference for the hinge line
def wing_te(x): return 6.85 - (x - WING_ROOT_X) * 1.03
def wing_y(x): return 0.04 + (x - WING_ROOT_X) * 0.012
def wing_t(x): return lerp(0.062, 0.040, (x - WING_ROOT_X) / (WING_TIP_X - WING_ROOT_X))
HINGE = 0.72            # chord fraction of the control surfaces' hinge
GAP = 0.016             # hinge gap, chord fraction
FLAP_X = (4.22, 5.30)
AILERON_X = (5.42, 6.62)
RING = 22


def hinge_frac(x):
    """Chord share of the control-surface hinge at x. The hinge line stays straight (the joint turns about one axis)
    although the leading edge kinks: it lies HINGE of the way along a straight leading-edge reference."""
    zh = lerp(_le_line(x), wing_te(x), HINGE)
    return (zh - wing_le(x)) / (wing_te(x) - wing_le(x))


def wing_section(x, a=0.0, b=1.0):
    le, te = [x, wing_y(x), wing_le(x)], [x, wing_y(x), wing_te(x)]
    return surface_section(le, te, [0, 1, 0], airfoil_ring(RING, wing_t(x), a, b))


def wing_fixed():
    secs = []
    cut = lambda x: hinge_frac(x)
    stations = [(WING_ROOT_X, 1), (FLAP_X[0] - 0.012, 1), (FLAP_X[0], cut), (FLAP_X[1], cut), (FLAP_X[1] + 0.012, 1),
                (AILERON_X[0] - 0.012, 1), (AILERON_X[0], cut), (WING_KINK_X, cut), (AILERON_X[1], cut),
                (AILERON_X[1] + 0.012, 1), (WING_TIP_X - 0.25, 1), (WING_TIP_X, 1)]
    for x, b in stations:
        secs.append(wing_section(x, 0.0, b(x) if callable(b) else b))
    return secs


def control_surface(x0, x1, n=4):
    """Loft sections of a wing control surface and its hinge line (two points, ship axes): the hinge runs through the
    centre of the surface's round nose."""
    from .geom import thickness
    xs = [lerp(x0 + 0.006, x1 - 0.006, i / (n - 1)) for i in range(n)]
    if x0 < WING_KINK_X < x1:
        xs = sorted(xs + [WING_KINK_X])
    secs = [wing_section(x, hinge_frac(x) + GAP, 1.0) for x in xs]
    def at(x):
        f = hinge_frac(x) + GAP + thickness(hinge_frac(x) + GAP, wing_t(x))
        return [x, wing_y(x), lerp(wing_le(x), wing_te(x), f)]
    return secs, [at(x0), at(x1)]


# ---------------------------------------------------------------- the canted fins and ventral fins (starboard)
FIN_ROOT = ([2.80, 0.44, 3.55], [2.80, 0.44, 7.36])     # leading, trailing at the root (inside the nacelle top)
FIN_TIP = ([1.78, 2.60, 6.22], [1.78, 2.60, 7.70])
FIN_T = (0.055, 0.042)
RUDDER = dict(span=(0.16, 0.86), hinge=0.70)
VENTRAL_ROOT = ([3.10, -0.58, 3.86], [3.10, -0.58, 6.72])
VENTRAL_TIP = ([3.30, -1.06, 5.58], [3.30, -1.06, 6.36])


def fin_frame(root, tip):
    span = sub([(tip[0][i] + tip[1][i]) / 2 for i in range(3)], [(root[0][i] + root[1][i]) / 2 for i in range(3)])
    normal = unit(cross([0, 0, 1], span))      # thickness direction, outboard of the fin plane
    return normal


def fin_section(root, tip, s, t, a=0.0, b=1.0):
    le = [lerp(root[0][i], tip[0][i], s) for i in range(3)]
    te = [lerp(root[1][i], tip[1][i], s) for i in range(3)]
    return surface_section(le, te, fin_frame(root, tip), airfoil_ring(RING, lerp(t[0], t[1], s), a, b))


def fin_fixed():
    r0, r1 = RUDDER['span']
    h = RUDDER['hinge']
    stations = ((0.0, 1), (r0 - 0.008, 1), (r0, h), (r1, h), (r1 + 0.008, 1), (0.96, 1), (1.0, 1))
    return [fin_section(FIN_ROOT, FIN_TIP, s, FIN_T, 0.0, b) for (s, b) in stations]


def rudder():
    r0, r1 = RUDDER['span']
    h = RUDDER['hinge'] + GAP
    secs = [fin_section(FIN_ROOT, FIN_TIP, lerp(r0 + 0.006, r1 - 0.006, i / 3), FIN_T, h, 1.0) for i in range(4)]
    def at(s):
        le = [lerp(FIN_ROOT[0][i], FIN_TIP[0][i], s) for i in range(3)]
        te = [lerp(FIN_ROOT[1][i], FIN_TIP[1][i], s) for i in range(3)]
        return [lerp(le[i], te[i], h) for i in range(3)]
    return secs, [at(r0), at(r1)]


def ventral():
    return [fin_section(VENTRAL_ROOT, VENTRAL_TIP, s, (0.05, 0.035)) for s in (0.0, 0.55, 0.92, 1.0)]


# ---------------------------------------------------------------- the beaver tail and its pitch flaps (starboard)
TAIL_ROOT_X, TAIL_OUT_X = 0.30, 2.25
def tail_le(x): return 5.90 + x * 0.10
def tail_te(x): return 8.62 - (x - TAIL_ROOT_X) * 0.30
def tail_y(x): return -0.02
TAIL_HINGE = 7.48
TAIL_FLAP_X = (0.52, 1.98)


def tail_section(x, a=0.0, b=1.0):
    le, te = [x, tail_y(x), tail_le(x)], [x, tail_y(x), tail_te(x)]
    return surface_section(le, te, [0, 1, 0], airfoil_ring(RING, 0.05, a, b))


def tail_frac(x): return (TAIL_HINGE - tail_le(x)) / (tail_te(x) - tail_le(x))


def tail_fixed():
    out = []
    for x, cut in ((TAIL_ROOT_X, False), (TAIL_FLAP_X[0] - 0.012, False), (TAIL_FLAP_X[0], True), (TAIL_FLAP_X[1], True),
                   (TAIL_FLAP_X[1] + 0.012, False), (TAIL_OUT_X, False)):
        out.append(tail_section(x, 0.0, tail_frac(x) if cut else 1.0))
    return out


def tail_flap():
    xs = [lerp(TAIL_FLAP_X[0] + 0.006, TAIL_FLAP_X[1] - 0.006, i / 3) for i in range(4)]
    secs = [tail_section(x, tail_frac(x) + GAP, 1.0) for x in xs]
    hinge = [[x, tail_y(x), TAIL_HINGE + 0.02] for x in TAIL_FLAP_X]
    return secs, hinge


# ---------------------------------------------------------------- nozzles (starboard)
NOZZLE_Z = 7.22
NOZZLE_R = 0.70
PETALS = 16


def nozzle_parts():
    """Shroud, convergent-divergent petals with seals between, the dark throat, flame-holder rings and tail cone."""
    c = [NAC_X, NAC_Y]
    parts = [
        dict(name="nozzle_shroud", shape="lathe", at=[c[0], c[1], NOZZLE_Z], rot=[90, 0, 0], seg=48, material="heat_metal",
             profile=[[0.700, 0.0], [0.712, 0.06], [0.705, 0.20], [0.680, 0.27], [0.630, 0.29], [0.610, 0.24], [0.612, 0.0]]),
        dict(name="nozzle_throat", shape="lathe", at=[c[0], c[1], NOZZLE_Z - 0.35], rot=[90, 0, 0], seg=48, material="soot",
             profile=[[0.620, 0.0], [0.560, 0.20], [0.470, 0.45], [0.440, 0.55], [0.452, 0.62]]),
        dict(name="flame_cone", shape="lathe", at=[c[0], c[1], NOZZLE_Z - 0.40], rot=[90, 0, 0], seg=32, material="heat_metal",
             profile=[[0.0, 0.62], [0.08, 0.58], [0.16, 0.44], [0.20, 0.24], [0.20, 0.0]]),
    ]
    for k, rr in enumerate((0.36, 0.25)):
        # Revolve a closed hexagonal profile. Sweeping a capped tube back onto
        # its first point leaves two cap fans on top of each other at the join.
        profile = [r3([rr + 0.018 * math.cos(j * math.pi / 3), 0.018 * math.sin(j * math.pi / 3)])
                   for j in range(7)]
        parts.append(dict(name="flame_holder_%d" % k, shape="lathe", profile=profile, seg=24,
                          at=[c[0], c[1], NOZZLE_Z - 0.05 - 0.04 * k], rot=[90, 0, 0], material="heat_metal"))
    # petals: thin curved plates from the shroud lip aft, slightly convergent then divergent
    for i in range(PETALS):
        a0 = 2 * math.pi * (i + 0.04) / PETALS; a1 = 2 * math.pi * (i + 0.96) / PETALS
        secs = []
        for (z, r) in ((NOZZLE_Z + 0.22, 0.640), (NOZZLE_Z + 0.42, 0.600), (NOZZLE_Z + 0.70, 0.585)):
            ring = []
            for j in range(5):
                a = lerp(a0, a1, j / 4); ring.append(r3([c[0] + (r + 0.022) * math.sin(a), c[1] + (r + 0.022) * math.cos(a), z]))
            for j in range(4, -1, -1):
                a = lerp(a0, a1, j / 4); ring.append(r3([c[0] + r * math.sin(a), c[1] + r * math.cos(a), z]))
            secs.append(ring)
        parts.append(dict(name="petal_%d" % i, shape="loft", sections=secs, material="heat_metal", smooth=25))
        am = 2 * math.pi * i / PETALS     # the seal under each petal joint
        parts.append(dict(name="petal_seal_%d" % i, shape="tube", material="soot", radius=0.012, seg=5,
                          path=[r3([c[0] + 0.615 * math.sin(am), c[1] + 0.615 * math.cos(am), NOZZLE_Z + 0.24]),
                                r3([c[0] + 0.575 * math.sin(am), c[1] + 0.575 * math.cos(am), NOZZLE_Z + 0.68])]))
    # actuator rods round the shroud (visible mechanism)
    for i in range(4):
        a = math.pi / 4 + i * math.pi / 2
        parts.append(dict(name="nozzle_actuator_%d" % i, shape="tube", material="metal", radius=0.022, seg=8,
                          path=[r3([c[0] + 0.69 * math.sin(a), c[1] + 0.69 * math.cos(a), NOZZLE_Z - 0.20]),
                                r3([c[0] + 0.665 * math.sin(a), c[1] + 0.665 * math.cos(a), NOZZLE_Z + 0.45])]))
    return parts


# ---------------------------------------------------------------- the canopy surface
CANOPY_TOP = curve([(CANOPY_Z[0], 0.74), (-5.45, 0.86), (-5.0, 1.08), (-4.5, 1.24), (-4.0, 1.30), (-3.5, 1.27),
                    (-3.2, 1.18), (CANOPY_Z[1], 1.02)])
CANOPY_EXP = 2.5


def canopy_point(z, u, lift=0.0):
    """The canopy surface at z and u in -1..1 across (port to starboard): an arch from the cockpit opening's edges,
    blended at both ends into the body's own surface so the bubble rises out of the nose and sinks into the spine."""
    pts, yc = body_section(z)
    th = u * CANOPY_THETA
    bx, by = ray_hit(pts, yc, th)
    sx, sy = ray_hit(pts, yc, CANOPY_THETA)
    phi = u * math.pi / 2
    s = math.sin(phi); co = math.cos(phi)
    ax = sx * math.copysign(abs(s) ** (2 / CANOPY_EXP), s)
    ay = sy + (CANOPY_TOP(z) - sy) * abs(co) ** (2 / CANOPY_EXP)
    k = smooth((z - CANOPY_Z[0]) / 0.42) * smooth((CANOPY_Z[1] - z) / 0.30)
    x, y = lerp(bx, ax, k), lerp(by, ay, k)
    if lift:
        n = canopy_normal(z, u)
        return [x + n[0] * lift, y + n[1] * lift, z + n[2] * lift]
    return [x, y, z]


def canopy_normal(z, u, e=1e-3):
    a = canopy_point(z, min(u + e, 1)); b = canopy_point(z, max(u - e, -1))
    c = canopy_point(min(z + e, CANOPY_Z[1]), u); d = canopy_point(max(z - e, CANOPY_Z[0]), u)
    return unit(cross(sub(c, d), sub(a, b)))


def band(z0, z1, u0, u1, out=0.035, inn=0.0, nz=6, nu=6):
    """A frame member lying on the canopy surface over z0..z1 and u0..u1, `out` metres proud and `inn` below it."""
    if u1 - u0 > 1:
        # Loft a narrow bow across the arch. Capping the full arch at either
        # end of its z span would fan triangles through the pilot's sightline.
        secs = []
        for j in range(nu):
            u = lerp(u0, u1, j / (nu - 1))
            secs.append([r3(canopy_point(z, u, lift)) for z, lift in
                         ((z0, out), (z1, out), (z1, -inn), (z0, -inn))])
        return secs
    secs = []
    for i in range(nz):
        z = lerp(z0, z1, i / (nz - 1))
        ring = [r3(canopy_point(z, lerp(u0, u1, j / (nu - 1)), out)) for j in range(nu)]
        ring += [r3(canopy_point(z, lerp(u1, u0, j / (nu - 1)), -inn)) for j in range(nu)]
        secs.append(ring)
    return secs


def glass_sheet(z0, z1, u0, u1, lift=0.012, nz=10, nu=14):
    secs = []
    for i in range(nz):
        z = lerp(z0, z1, i / (nz - 1))
        secs.append([r3(canopy_point(z, lerp(u0, u1, j / (nu - 1)), lift)) for j in range(nu)])
    return secs
