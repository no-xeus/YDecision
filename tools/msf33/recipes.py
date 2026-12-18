"""Generate the study's fixed skin and hinge-local pieces in native yd-asset format."""
from . import airframe as a
from . import canopy as cn
from . import doors
from .geom import mirror_x, r3, sub, unit

PAINT = {"preset": "painted_black", "albedo": [0.085, 0.092, 0.102], "rough": 0.58}
MATERIALS = {
    "graphite": PAINT,
    "radome": dict(PAINT, albedo=[0.034, 0.036, 0.04], rough=0.72),
    "panel": dict(PAINT, albedo=[0.115, 0.123, 0.135]),
    "heat_metal": {"preset": "bare_steel", "rough": 0.59},
    "metal": "bare_steel",
    "soot": {"preset": "painted_black", "rough": 0.86},
    # Bay and door interiors: a pale primer, dulled where the wheels throw dirt.
    "bay": {"preset": "painted_steel_blue", "albedo": [0.30, 0.31, 0.30], "rough": 0.66,
            "layers": [{"type": "grime", "amount": 0.5, "to": "dirt", "power": 2.0, "scale": 0.4}]},
    "rubber": {"preset": "rubber", "albedo": [0.022, 0.022, 0.024], "rough": 0.8},
    "glass": cn.GLASS,
}
# Factory-fresh paint, as on the production line: no wear, no grime, an even film whose only structure is a fine
# orange peel (about 4 mm, under a degree of slope) and a 3% sheen variation, drawn by the detail slot at 2,048 px/m
# over the 128 px/m trim sheet (yda.detail, procedural: nothing fetched).
PAINTED = ("graphite", "panel", "radome")
DETAIL = {"procedural": {"preset": "painted_black", "variation": 0.03, "scale": 0.03,
                         "layers": [{"type": "height", "kind": "fbm", "scale": 0.004, "amp": 6e-5, "octaves": 3}]},
          "tile_m": 0.25, "size": 512}


def localise(parts, origin):
    """Parts authored in ship space moved into a hinge-local recipe (its origin on the hinge line)."""
    out = []
    for p in parts:
        q = dict(p)
        if "sections" in q:
            q["sections"] = [[r3(sub(v, origin)) for v in ring] for ring in q["sections"]]
        if "path" in q:
            q["path"] = [r3(sub(v, origin)) for v in q["path"]]
        if "at" in q:
            q["at"] = r3(sub(q["at"], origin))
        out.append(q)
    return out


def recipe(name, parts, provenance, surface=None):
    mats = {p["material"]: MATERIALS[p["material"]] for p in parts}
    # The long fuselage and nacelles need a wider strip than the nozzle rods.
    weights = {"graphite": 4, "panel": 4, "radome": 2}
    total = sum(weights.get(m, 1) for m in mats)
    strips = {}
    row = 0
    for m in mats:
        end = row + weights.get(m, 1)
        strips[m] = [row / total, end / total]
        row = end
    out = {"id": name, "class": "hull", "pivot": "origin", "provenance": provenance,
           "materials": mats, "parts": parts, "collision": {"mode": "none"},
           "texture": {"mode": "trim", "size": 1024, "density": 128, "strips": strips},
           "lod": {"ratios": [1, 0.5, 0.25]}}
    if surface:
        out["surface"] = surface
    painted = [m for m in mats if m in PAINTED]
    if painted and not surface:
        out["detail"] = dict(DETAIL, materials=painted)
    return out


def loft(name, sections, material="graphite"):
    return {"name": name, "shape": "loft", "sections": sections, "material": material}


def frame(name, front, back):
    # Side rails terminate against the bows. Sample bows across the full opening.
    width = 0.05
    parts = [loft(name + "_bow_" + end, a.band(z, z + width, -1, 1, nz=3, nu=23), "panel")
             for end, z in (("front", front), ("aft", back - width))]
    for side, u in (("port", -1.0), ("starboard", 0.90)):
        parts.append(loft(name + "_rail_" + side,
                          a.band(front + width + 0.001, back - width - 0.001, u, u + 0.10, nz=16, nu=3)))
    return parts


def exterior(provenance):
    """Yield (recipe, ship-space pivot, hinge axis or None). Local origin is on the hinge line."""
    body = a.body_hull()
    fixed = [dict(name="fuselage", shape="hull", of="body", emit="solid", material="graphite",
                  cut={"axis": "z", "keep": "above", "at": a.Z_RADOME}),
             dict(name="radome", shape="hull", of="body", emit="solid", material="radome",
                  cut={"axis": "z", "keep": "below", "at": a.Z_RADOME}),
             dict(name="nacelle", shape="hull", emit="solid", material="panel", mirror="x", **a.nacelle_hull())]
    for name, sections in (("wing", a.wing_fixed()), ("fin", a.fin_fixed()),
                           ("ventral_fin", a.ventral()), ("tail", a.tail_fixed())):
        fixed.append(dict(loft(name, sections), mirror="x"))
    fixed.extend(dict(p, mirror="x") for p in a.nozzle_parts())
    fixed.extend(dict(p, mirror="x") for p in a.intake_parts())
    fixed.extend(frame("windscreen", a.CANOPY_Z[0], a.WINDSCREEN_Z))
    fixed.extend(doors.wells())
    fixed.extend(cn.sill_seals())
    fixed.extend(cn.hinge_brackets())
    shell = recipe("msf33_exterior", fixed, provenance)
    shell["hulls"] = {"body": body}
    yield shell, [0, 0, 0], None
    windscreen, hood = cn.glazing()
    yield recipe("msf33_windscreen_glass", windscreen, provenance, cn.GLAZING), [0, 0, 0], None

    for name, (sections, hinge) in (("flap", a.control_surface(*a.FLAP_X)),
                                    ("aileron", a.control_surface(*a.AILERON_X)),
                                    ("rudder", a.rudder()), ("pitch", a.tail_flap())):
        for side, sign in (("port", -1), ("starboard", 1)):
            def point(p):
                return mirror_x(p) if sign < 0 else p

            origin = r3(point(hinge[0]))
            axis = r3(unit(sub(point(hinge[1]), point(hinge[0]))), 8)
            rings = [[r3(sub(point(p), origin)) for p in ring] for ring in sections]
            # box projection, not the loft's parameter grid: on these tapered, swept surfaces the grid shears and
            # stretched 71-82% of the flaps' and ailerons' surface past 2:1 (creator decision, 2026-12-18)
            yield recipe(f"msf33_{name}_{side}", [dict(loft(name, rings, "panel"), uv="box")], provenance), origin, axis

    origin = r3(a.canopy_point(a.CANOPY_Z[1], 0))
    yield recipe("msf33_canopy_glass", localise(hood, origin), provenance, cn.GLAZING), origin, [1, 0, 0]
    parts = frame("canopy", a.WINDSCREEN_Z + 0.012, a.CANOPY_Z[1]) + cn.canopy_extras()
    # Narrow longitudinal bars carry the crown over the seat between the bows.
    for side, u in (("port", -0.55), ("starboard", 0.51)):
        parts.append(loft("canopy_crown_" + side,
                          a.band(a.WINDSCREEN_Z + 0.063, a.CANOPY_Z[1] - 0.051, u, u + 0.04, nz=19, nu=3)))
    yield recipe("msf33_canopy", localise(parts, origin), provenance), origin, [1, 0, 0]
