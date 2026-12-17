"""Pack the three gear legs into the study's hull openings. Dimensions in ship metres."""
from .airframe import MAIN_BAY, MAIN_X, NOSE_BAY
from .geom import r3

GROUND = -1.78
# Wheel centre in the original gear recipe is 0.06 m aft of the strut.
WHEEL_Z = 0.06
WHEEL_BOTTOM = 1.19
STRETCH = 1.25


def install(ship, gear):
    """Use one wheelset mesh. SDK component boxes start at their bottom centre."""
    height = WHEEL_BOTTOM * STRETCH
    for part in gear["parts"]:
        if part["name"] == "brace":
            part["path"][0][2] = -0.03     # brace top aft of the nose well's shelf under the cockpit floor
        part.update(scale=[0.55, STRETCH, 1], at=[0, height, -WHEEL_Z])
    gear["description"] = "Twin wheelset and strut in ground-contact component coordinates."
    types = {t["id"]: t for t in ship["types"]}
    types["msf_gear"]["size"] = [0.334, 1.495, 0.542]
    types["msf_actuator"]["capabilities"] = {"drive": "manual", "torque_nm": 2000, "speed": 32}
    types["msf_tank"]["size"][2] = 1.5
    parts = {c["id"]: c for c in ship["components"]}
    ship["joints"] = []
    for side, x in (("nose", 0), ("port", -MAIN_X), ("starboard", MAIN_X)):
        nose = side == "nose"
        z = NOSE_BAY["z"][0] + 0.23 if nose else MAIN_BAY["z"][1] - 0.26   # nose strut clear of the well bulkhead
        name = "gear_" + side
        pivot = r3([x, GROUND + height, z])
        parts[name].update(at=r3([x, GROUND, z + WHEEL_Z]), joint=name + "_hinge")
        parts[name + "_drive"]["at"] = r3([x + (-0.34 if x < 0 else 0.34), pivot[1], z])
        ship["joints"].append({"id": name + "_hinge", "kind": "hinge", "at": pivot, "axis": [1, 0, 0],
                               "limits": [-98, 0] if nose else [0, 87], "rest": 0, "actuator": name + "_drive"})
        if not nose:
            # Propellant in the deep body between the fuselage and the main bays, ahead of the main wheels:
            # the centre of mass then lies ahead of them (nose leg about 17 % of the weight).
            parts["tank_" + side]["at"] = [-0.9 if x < 0 else 0.9, -0.48, 0.3]

    # Route the longitudinal keel around the nose bay with side rails. Distribute its
    # original mass over the remaining keel elements by volume.
    keel = next(s for s in ship["structure"] if s["id"] == "keel")
    lo, hi = keel["box"]["min"], keel["box"]["max"]
    z0, z1 = NOSE_BAY["z"]
    spans = [("keel", lo, [hi[0], hi[1], z0]),
             ("keel_aft", [lo[0], lo[1], z1], hi),
             ("bay_rail_port", [lo[0], lo[1], z0], [-0.29, hi[1], z1]),
             ("bay_rail_starboard", [0.29, lo[1], z0], [hi[0], hi[1], z1])]
    volumes = [(b[0]-a[0]) * (b[1]-a[1]) * (b[2]-a[2]) for _, a, b in spans]
    ship["structure"].remove(keel)
    for (name, a, b), volume in zip(spans, volumes):
        ship["structure"].append({"id": name, "box": {"min": a, "max": b},
                                  "mass_kg": round(keel["mass_kg"] * volume / sum(volumes), 3)})
