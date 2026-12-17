"""MSF-33 onboard systems (P5) as SDK components, connections and actuators. Every value is provisional: chosen to make
the start-up, the failures and the recoveries behave plausibly in the SDK's model, not taken from any real aircraft.

Power: the main battery and the APU feed the main bus; the essential and avionics buses hang off it through their
own switches (distributors), so either can be shed. The engines are started from the main bus (their starters draw
`power_w` until lit at `idle_share`, more than the battery alone can give with the loads on); once lit each turns its
own generator (a reactor `driven_by` it) and needs no power to keep running. The APU burns its own fuel and heats
fast: it lives on the coolant loop with the computers.

Propellant: each tank feeds its engine through a shut-off valve (tank select) and a boost pump; a crossfeed valve joins
the two lines. Hydraulics: one electric pump drives every surface actuator and the gear legs (no pump, no movement).
Cooling: two coolant pumps, one radiator. Cabin: an air handler and an oxygen recycler (the SDK cannot pressurise a
room: the canopy's seal holds what air there is). Attitude in vacuum: two reaction wheel units. Lights and radio.

Placement: small boxes in the spine aft of the cockpit and between the engines, kept clear of the hull's own boxes.
"""
from .geom import r3

# type id -> (family, mass kg, size, power_w, idle_w, caps, ports, extra)
POWER = [{"id": "p", "network": "power", "dir": "in"}]
SOURCE = [{"id": "p", "network": "power", "dir": "out"}]
BOTH = [{"id": "p", "network": "power", "dir": "both"}]
HYD_IN = [{"id": "h", "network": "hydraulic", "dir": "in"}]
COOL = [{"id": "c", "network": "coolant", "dir": "both"}]


def _type(id, family, mass, size, caps=None, ports=(), **kw):
    t = {"id": id, "family": family, "mass_kg": mass, "size": size, "capabilities": caps or {}}
    if ports:
        t["ports"] = list(ports)
    t.update(kw)
    return t


TYPES = [
    _type("msf_battery", "battery", 46, [0.32, 0.22, 0.30], {"capacity_j": 1.44e7, "max_power_w": 12000, "efficiency": 0.92}, BOTH),
    _type("msf_bus", "distributor", 4, [0.20, 0.10, 0.16], {"max_power_w": 60000}, BOTH),
    _type("msf_apu", "reactor", 68, [0.50, 0.36, 0.62], {"output_w": 16000, "efficiency": 0.28, "fuel_kg_per_j": 1.6e-8, "start_s": 18,
                                                         "min_share": 0.1}, SOURCE + [{"id": "fuel", "network": "reactor_fuel", "dir": "in"}] + COOL,
          max_temp_k=900),
    _type("msf_apu_tank", "tank", 8, [0.40, 0.22, 0.40], {"capacity_kg": 32, "contents": "reactor_fuel"},
          [{"id": "out", "network": "reactor_fuel", "dir": "out"}]),
    _type("msf_generator", "reactor", 22, [0.26, 0.24, 0.30], {"output_w": 30000, "efficiency": 0.92}, SOURCE),   # driven_by per part
    _type("msf_exciter", "computer", 3, [0.16, 0.08, 0.12], {}, POWER, power_w=150),
    _type("msf_boost_pump", "pump", 9, [0.20, 0.18, 0.26], {"flow_kg_s": 26},
          POWER + [{"id": "in", "network": "propellant", "dir": "in"}, {"id": "out", "network": "propellant", "dir": "out"}], power_w=1500),
    _type("msf_valve", "valve", 2, [0.10, 0.10, 0.12], {"fail": "as_is"},
          POWER + [{"id": "a", "network": "propellant", "dir": "both"}, {"id": "b", "network": "propellant", "dir": "both"}], idle_w=15),
    _type("msf_fcc", "computer", 7, [0.26, 0.10, 0.30], {}, POWER + COOL, power_w=380, max_temp_k=358),
    _type("msf_nav", "computer", 5, [0.22, 0.10, 0.26], {}, POWER + COOL, power_w=220, max_temp_k=358),
    _type("msf_display_unit", "computer", 3, [0.18, 0.08, 0.20], {}, POWER + COOL, power_w=140, max_temp_k=358),
    _type("msf_hud_unit", "computer", 3, [0.16, 0.08, 0.18], {}, POWER, power_w=110),
    _type("msf_instruments", "computer", 2, [0.14, 0.06, 0.14], {}, POWER, power_w=60),
    _type("msf_warning_panel", "computer", 1, [0.10, 0.05, 0.10], {}, POWER, power_w=20),
    _type("msf_radio", "sensor", 4, [0.18, 0.08, 0.20], {"kind": "radio", "range_m": 300000}, POWER, power_w=70),
    _type("msf_hyd_pump", "hydraulic_pump", 26, [0.30, 0.24, 0.36], {"pressure_pa": 2.1e7, "flow_m3_s": 0.0012},
          POWER + [{"id": "h", "network": "hydraulic", "dir": "out"}], power_w=3200),
    _type("msf_surface_actuator", "actuator", 6, [0.12, 0.10, 0.20], {"drive": "hydraulic", "torque_nm": 6000, "speed": 60}, HYD_IN),
    _type("msf_coolant_pump", "pump", 6, [0.18, 0.16, 0.22], {"flow_kg_s": 0.6}, POWER + COOL, power_w=280),
    _type("msf_radiator", "radiator", 18, [0.80, 0.04, 1.20], {"area_m2": 2.4, "emissivity": 0.86, "convection_w_m2k": 28}, COOL),
    _type("msf_air_handler", "air_handler", 8, [0.26, 0.16, 0.26], {"flow_m3_s": 0.08}, POWER, power_w=260),
    _type("msf_o2_recycler", "oxygen_recycler", 9, [0.24, 0.16, 0.24], {"o2_kg_s": 2e-5, "recovery": 0.97}, POWER, power_w=120),
    _type("msf_reaction_wheels", "reaction_wheel", 34, [0.34, 0.30, 0.34], {"torque_nm": 9000, "momentum_nms": 40000}, POWER, power_w=900, idle_w=120),
    _type("msf_lamps", "furnishing", 1, [0.10, 0.04, 0.10], {"use": "lighting"}, POWER, power_w=40),
]

# Parts: id, type, at (bottom centre), compartment, extra fields
SPINE = (-2.95, -2.0)        # z range aft of the cockpit's rear bulkhead (cockpit ends at -3.25)


def _grid(i, row=4):
    """A place in the avionics spine: rows across x, layers along z, all above the keel."""
    x = -0.30 + 0.20 * (i % row)
    z = SPINE[0] + 0.32 * (i // row)
    return [x, 0.22, z]


AVIONICS = ["fcc", "nav", "dsp_port", "dsp_starboard", "hud_unit", "instruments", "warning_panel", "radio", "exciter",
            "bus_essential", "bus_avionics", "air_handler", "o2_recycler", "coolant_pump", "coolant_pump_b", "bus_main"]
TYPE_OF = {"fcc": "msf_fcc", "nav": "msf_nav", "dsp_port": "msf_display_unit", "dsp_starboard": "msf_display_unit", "hud_unit": "msf_hud_unit",
           "instruments": "msf_instruments", "warning_panel": "msf_warning_panel", "radio": "msf_radio", "exciter": "msf_exciter",
           "bus_essential": "msf_bus", "bus_avionics": "msf_bus", "bus_main": "msf_bus", "air_handler": "msf_air_handler",
           "o2_recycler": "msf_o2_recycler", "coolant_pump": "msf_coolant_pump", "coolant_pump_b": "msf_coolant_pump",
           "panel_lamps": "msf_lamps", "flood_lamps": "msf_lamps"}

# Bus of each consumer: main, essential or avionics.
BUS = {"essential": ["fcc", "instruments", "warning_panel", "exciter", "radio", "panel_lamps", "o2_recycler", "valve_port",
                     "valve_starboard", "crossfeed"],
       "avionics": ["nav", "dsp_port", "dsp_starboard", "hud_unit", "flood_lamps"],
       "main": ["engine_port", "engine_starboard", "hyd_pump", "pump_port", "pump_starboard", "rw_a", "rw_b", "coolant_pump",
                "coolant_pump_b", "air_handler", "nav_lights", "beacon"]}
COOLED = ["apu", "fcc", "nav", "dsp_port", "dsp_starboard"]
SURFACES = ["flap_port", "flap_starboard", "aileron_port", "aileron_starboard", "rudder_port", "rudder_starboard", "pitch_port", "pitch_starboard"]

ENGINE_START = {"power_w": 14000, "idle_w": 0, "idle_share": 0.08, "start_s": 22}


def _box(at, size, slack=0.01):
    """Bottom-centre placed box, grown by `slack` on every side."""
    return ([at[0] - size[0] / 2 - slack, at[1] - slack, at[2] - size[2] / 2 - slack],
            [at[0] + size[0] / 2 + slack, at[1] + size[1] + slack, at[2] + size[2] / 2 + slack])


def _free(at, size, boxes, step=0.05, most=40):
    """The nearest place to `at` (searching outwards on a grid, sideways and along first) where the box meets none."""
    def clear(p):
        lo, hi = _box(p, size)
        return all(any(hi[k] <= b[0][k] or lo[k] >= b[1][k] for k in range(3)) for b in boxes)
    if clear(at):
        return r3(at)
    tries = sorted(((dx, dy, dz) for dx in range(-most, most + 1) for dz in range(-most, most + 1) for dy in range(-4, 5)),
                   key=lambda d: d[0] ** 2 + d[2] ** 2 + 4 * d[1] ** 2)
    for dx, dy, dz in tries:
        p = [at[0] + dx * step, at[1] + dy * step, at[2] + dz * step]
        if clear(p):
            return r3(p)
    raise ValueError(f"no free place near {at} for a {size} box")


def install(ship):
    """Adds the systems to the ship (after the gear, controls and cockpit are installed). Returns the part ids."""
    types = {t["id"]: t for t in ship["types"]}
    ship["types"] += TYPES
    eng = types["msf_engine"]
    eng["power_w"] = ENGINE_START["power_w"]
    eng["capabilities"].update(idle_share=ENGINE_START["idle_share"], start_s=ENGINE_START["start_s"], spool_s=4.0)
    eng["ports"] = [{"id": "propellant", "network": "propellant", "dir": "in"}] + POWER
    types["msf_actuator"]["capabilities"] = {"drive": "hydraulic", "torque_nm": 2000, "speed": 32}   # the gear legs
    types["msf_actuator"]["ports"] = HYD_IN
    parts = {c["id"]: c for c in ship["components"]}
    add = []
    for i, name in enumerate(AVIONICS):
        add.append({"id": name, "type": TYPE_OF[name], "at": r3(_grid(i))})
    add += [
        {"id": "battery_main", "type": "msf_battery", "at": [0.0, -0.45, -1.7]},
        {"id": "apu", "type": "msf_apu", "at": [0.0, -0.35, 4.6]},
        {"id": "apu_fuel", "type": "msf_apu_tank", "at": [0.0, -0.35, 3.8]},
        {"id": "gen_port", "type": "msf_generator", "at": [-2.4, -0.30, 4.7], "params": {"driven_by": "engine_port"}},
        {"id": "gen_starboard", "type": "msf_generator", "at": [2.4, -0.30, 4.7], "params": {"driven_by": "engine_starboard"}},
        {"id": "pump_port", "type": "msf_boost_pump", "at": [-1.2, -0.45, 1.5]},
        {"id": "pump_starboard", "type": "msf_boost_pump", "at": [1.2, -0.45, 1.5]},
        {"id": "valve_port", "type": "msf_valve", "at": [-0.9, -0.45, 1.15]},
        {"id": "valve_starboard", "type": "msf_valve", "at": [0.9, -0.45, 1.15]},
        {"id": "crossfeed", "type": "msf_valve", "at": [0.0, -0.45, 1.5]},
        {"id": "hyd_pump", "type": "msf_hyd_pump", "at": [0.0, -0.40, 2.3]},
        {"id": "radiator", "type": "msf_radiator", "at": [0.0, 0.50, 3.2]},
        {"id": "rw_a", "type": "msf_reaction_wheels", "at": [-0.4, -0.40, 0.6]},
        {"id": "rw_b", "type": "msf_reaction_wheels", "at": [0.4, -0.40, 0.6]},
        # The cockpit's own lamps (they light the glazed room in the game: Vessel::pieces), aft on the canopy sills.
        {"id": "panel_lamps", "type": "msf_lamps", "at": [-0.62, 0.42, -3.45], "compartment": "cockpit"},
        {"id": "flood_lamps", "type": "msf_lamps", "at": [0.62, 0.42, -3.45], "compartment": "cockpit"},
        {"id": "nav_lights", "type": "msf_lamps", "at": [0.0, 0.62, 6.6]},
        {"id": "beacon", "type": "msf_lamps", "at": [0.0, 0.62, 1.0]},
    ]
    for s in SURFACES:
        hinge = next(j for j in ship["joints"] if j["id"] == s + "_hinge")
        # Ahead of its hinge, inside the fixed surface's root, out of the moving surface's sweep.
        add.append({"id": s + "_drive", "type": "msf_surface_actuator", "at": r3([hinge["at"][0], hinge["at"][1] - 0.05, hinge["at"][2] - 0.35])})
        hinge["actuator"] = s + "_drive"
    # Each new part goes to the nearest free place to where it is meant to be (the SDK refuses overlapping boxes).
    sizes = {t["id"]: t["size"] for t in ship["types"]}
    boxes = [_box(c["at"], sizes[c["type"]]) for c in ship["components"]]
    # The nose leg swings aft and up into the well under the cockpit: keep its whole arc clear.
    nose = next(j for j in ship["joints"] if j["id"] == "gear_nose_hinge")
    leg = sizes["msf_gear"][1] + 0.35
    px, py, pz = nose["at"]
    boxes.append(([px - 0.45, py - leg, pz - 0.4], [px + 0.45, py + 0.9, pz + leg]))
    for c in add:
        c["at"] = _free(c["at"], sizes[c["type"]], boxes)
        boxes.append(_box(c["at"], sizes[c["type"]]))
    ship["components"] += add
    # Generators: driven_by is a type tag in the SDK (capabilities), so each side gets its own type.
    for side in ("port", "starboard"):
        t = dict(next(t for t in TYPES if t["id"] == "msf_generator"))
        t["id"] = "msf_generator_" + side
        t["capabilities"] = dict(t["capabilities"], driven_by="engine_" + side)
        ship["types"].append(t)
        g = next(c for c in ship["components"] if c["id"] == "gen_" + side)
        g["type"], _ = t["id"], g.pop("params")
    ship["types"] = [t for t in ship["types"] if t["id"] != "msf_generator"]

    conns = ship.setdefault("connections", [])
    conns[:] = [c for c in conns if c["network"] != "propellant"]
    link = lambda id, net, a, b: conns.append({"id": id, "network": net, "from": a, "to": b, "concealed": True})
    # Power.
    link("battery_main_bus", "power", "battery_main.p", "bus_main.p")
    link("apu_main_bus", "power", "apu.p", "bus_main.p")
    for side in ("port", "starboard"):
        link(f"gen_{side}_bus", "power", f"gen_{side}.p", "bus_main.p")
    link("main_essential", "power", "bus_main.p", "bus_essential.p")
    link("main_avionics", "power", "bus_main.p", "bus_avionics.p")
    for bus, loads in BUS.items():
        for p in loads:
            link(f"{p}_power", "power", f"bus_{bus}.p", f"{p}.p")
    # Propellant: tank -> shut-off valve -> boost pump -> engine; crossfeed between the pump outlets.
    for side in ("port", "starboard"):
        link(f"tank_{side}_valve", "propellant", f"tank_{side}.out", f"valve_{side}.a")
        link(f"valve_{side}_pump", "propellant", f"valve_{side}.b", f"pump_{side}.in")
        link(f"pump_{side}_engine", "propellant", f"pump_{side}.out", f"engine_{side}.propellant")
    link("crossfeed_port", "propellant", "pump_port.out", "crossfeed.a")
    link("crossfeed_starboard", "propellant", "pump_starboard.out", "crossfeed.b")
    link("apu_feed", "reactor_fuel", "apu_fuel.out", "apu.fuel")
    # Hydraulics: one pump, every actuator.
    for a in [s + "_drive" for s in SURFACES] + ["gear_nose_drive", "gear_port_drive", "gear_starboard_drive"]:
        link(a + "_hydraulic", "hydraulic", "hyd_pump.h", a + ".h")
    # Coolant: the pumps, the cooled parts and the radiator on one loop.
    for p in ["coolant_pump", "coolant_pump_b"] + COOLED:
        link(p + "_coolant", "coolant", p + ".c", "radiator.c")
    return [c["id"] for c in add]
