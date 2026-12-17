"""MSF-33 cockpit panel (P4/P5): what each switch, knob, button, breaker, lamp, gauge and display does, as SDK panel
content (craft/panel.h): controls with their effects on real parts, indicators lit from state, gauges whose needles
read state, the two retrofitted displays and the head-up combiner, and the start-up and shut-down procedures.

The moving pieces (levers, guards, knobs, caps, breaker buttons, needles) come out of the fixed cockpit
(cockpit.moving_piece) and are drawn from a few shared recipes, each authored at its rest pose in its plate's own axes
(x along u, y along v, z out of the plate), placed per instance by an asset entry (at, rot) and posed by its joint.
Rest poses: a toggle leans down (OFF), a guard is shut, a pointer points up, a cap and a breaker button are out.
Selectors whose effect the SDK does not model say so here (NOT_MODELLED); they still move and show their position.
"""
import math

from . import cockpit as c
from .geom import r3

COCKPIT = "cockpit"
GREEN, AMBER, RED, WHITE = [0.25, 1.0, 0.35], [1.0, 0.62, 0.08], [1.0, 0.12, 0.08], [0.9, 0.95, 1.0]
LEAN = math.degrees(math.atan(0.45))          # the toggle's lean either side of the plate's normal
GUARD_OPEN = 100.0
PRESS = 0.003                                 # how far a cap goes in
POP = 0.005                                   # how far a tripped breaker stands out

# Not modelled by the SDK: they move, show their position and read on the displays, nothing else.
NOT_MODELLED = {"channel": "radio channel", "coolant_mode": "coolant mode", "cabin_temp": "cabin temperature selector",
                "meter_select": "selects the source the systems page meters"}

OFF_ON = ["OFF", "ON"]
# id -> (positions, effects, extra). Effects: (kind, name, when) with when None for every position but the first.
CONTROLS = {
    # ENGINE START
    "start_port": (["OFF", "START"], [("part", "engine_port", None)], {"enable": "working:exciter"}),
    "start_starboard": (["OFF", "START"], [("part", "engine_starboard", None)], {"enable": "working:exciter"}),
    "ignition": (OFF_ON, [("part", "exciter", None)], {}),
    "apu": (["OFF", "START"], [("part", "apu", None)], {"enable": "on:battery_main"}),
    # PROPELLANT
    "pump_port": (OFF_ON, [("part", "pump_port", None)], {}),
    "pump_starboard": (OFF_ON, [("part", "pump_starboard", None)], {}),
    "crossfeed": (["SHUT", "OPEN"], [("part", "crossfeed", None)], {}),
    "tank_select": (["OFF", "BOTH", "PORT", "STBD"], [("part", "valve_port", [1, 2]), ("part", "valve_starboard", [1, 3])], {}),
    # FLIGHT CONTROL
    "hydraulics": (OFF_ON, [("part", "hyd_pump", None)], {}),
    "control_augment": (OFF_ON, [("command", "assist", None)], {"enable": "working:fcc"}),
    "flaps": (["UP", "TO", "LDG"], [("command", "flap", None)], {}),
    # RCS (reaction wheels)
    "rcs_arm": (["SAFE", "ARM"], [("part", "rw_a", None), ("part", "rw_b", None)], {}),
    "rcs_mode": (["SINGLE", "DUAL"], [("part", "rw_b", None)], {}),
    # LIGHTS
    "panel_lights": (["OFF", "DIM", "BRT"], [("part", "panel_lamps", None)], {}),
    "flood_lights": (["OFF", "DIM", "BRT"], [("part", "flood_lamps", None)], {}),
    "nav_lights": (OFF_ON, [("part", "nav_lights", None)], {}),
    "beacon": (OFF_ON, [("part", "beacon", None)], {}),
    # COMMS
    "volume": (["OFF", "LOW", "MED", "HIGH"], [("part", "radio", None)], {}),
    "channel": (["1", "2", "3", "4", "5", "6"], [], {}),
    "ident": (["OFF", "IDENT"], [("switch", "ident", None)], {}),
    # ELECTRICAL
    "battery": (OFF_ON, [("part", "battery_main", None)], {}),
    "generator_port": (OFF_ON, [("part", "gen_port", None)], {}),
    "generator_starboard": (OFF_ON, [("part", "gen_starboard", None)], {}),
    # DISTRIBUTION
    "avionics_bus": (OFF_ON, [("part", "bus_avionics", None)], {}),
    "essential_bus": (OFF_ON, [("part", "bus_essential", None)], {}),
    "meter_select": (["BATT", "GEN P", "GEN S", "APU"], [], {}),
    # COMPUTER
    "flight_computer": (OFF_ON, [("part", "fcc", None)], {}),
    "nav_computer": (OFF_ON, [("part", "nav", None)], {}),
    "align": (["OFF", "ALIGN"], [("switch", "nav_align", None)], {}),
    # COOLING
    "coolant_pump": (OFF_ON, [("part", "coolant_pump", None)], {}),
    "radiator": (["NORM", "HIGH"], [("part", "coolant_pump_b", None)], {}),
    "coolant_mode": (["AUTO", "MAN"], [], {}),
    # ENVIRONMENT
    "cabin_air": (OFF_ON, [("part", "air_handler", None)], {}),
    "cabin_temp": (["COLD", "NORM", "WARM"], [], {"initial": 1}),
    "oxygen": (OFF_ON, [("part", "o2_recycler", None), ("switch", "oxygen_recycling", None)], {}),
    # STARTUP
    "assisted_start": (["OFF", "START"], [("procedure", "startup", None)], {}),
    "master_off": (["NORM", "OFF"], [("procedure", "shutdown", None)], {"momentary": True}),
    # Panel
    "master_warning": (["OFF", "TEST"], [("switch", "lamp_test", None)], {}),
    "master_caution": (["OFF", "TEST"], [("switch", "lamp_test", None)], {}),
}
# The breakers (4 x 2 on each of two panels), each in series with the part's own switch.
BREAKERS = {"breakers_a": ["fcc", "nav", "dsp_port", "dsp_starboard", "hud_unit", "instruments", "exciter", "radio"],
            "breakers_b": ["hyd_pump", "pump_port", "pump_starboard", "coolant_pump", "air_handler", "o2_recycler", "rw_a", "warning_panel"]}

# Gauges: what each needle reads (SDK expression), its scale (value -> degrees, clockwise) and its slew (deg/s).
GAUGE_READS = {
    "attitude": [("roll", [[-90, 90], [90, -90]], 120)],
    "heading": [("heading", [[0, 0], [360, 360]], 90)],
    "airspeed": [("airspeed", [[0, 0], [320, 320]], 120)],
    "vertical_speed": [("vertical_speed", [[-100, -240], [0, -90], [100, 60]], 120)],
    "altitude": [("altitude", [[0, 0], [1000, 360]], 120), ("altitude", [[0, 0], [20000, 360]], 60)],
    "accelerometer": [("g", [[-3, -120], [9, 120]], 180)],
    "thrust_port": [("level:engine_port", [[0, 0], [1, 300]], 90)],
    "thrust_starboard": [("level:engine_starboard", [[0, 0], [1, 300]], 90)],
    "temp_port": [("temp:engine_port", [[250, 0], [900, 300]], 30)],
    "temp_starboard": [("temp:engine_starboard", [[250, 0], [900, 300]], 30)],
    "hydraulic": [("working:hyd_pump", [[0, 0], [1, 250]], 60)],
    "clock": [("clock_m", [[0, 0], [60, 360]], 720), ("clock_s", [[0, 0], [60, 360]], 720)],
    "propellant": [("fill:tank_port", [[0, -135], [1, 135]], 30), ("fill:tank_starboard", [[0, -135], [1, 135]], 30)],
}
GAUGE_POWER = "powered:instruments"
LAMP_POWER = "powered:warning_panel"
TEST = " | switch:lamp_test"

# Lamps: id -> (label, colour, when). Console lamps by their layout id; panel lamps by their part names.
LAMPS = {
    "start_ready": ("START READY", GREEN, "working:exciter & working:apu & level:apu>=0.99"),
    "fcs_ready": ("FCS", GREEN, "working:fcc & working:hyd_pump"),
    "rcs_ready": ("RCS", GREEN, "working:rw_a"),
    "bus_ok": ("BUS", GREEN, "on:bus_main & served_w>0 & !alert:POWER_SHED"),
    "computer_ready": ("CMPTR", GREEN, "working:fcc & working:nav"),
    "coolant_ok": ("COOL", GREEN, "working:coolant_pump & !alert:OVERHEAT"),
    "pressure_ok": ("CABIN", GREEN, "pressure:cockpit>70000 & o2:cockpit>16000"),
    "flight_ready": ("FLIGHT READY", GREEN, "done:startup"),
    "annunciator_0": ("APU RUN", GREEN, "working:apu"),
    "annunciator_1": ("GEN OFF", AMBER, "!working:gen_port | !working:gen_starboard"),
    "annunciator_2": ("HYD", GREEN, "working:hyd_pump"),
    "annunciator_3": ("LOW FUEL", AMBER, "fill:tank_port<0.15 | fill:tank_starboard<0.15"),
    "annunciator_4": ("CANOPY", GREEN, "shut:canopy"),
    "annunciator_5": ("BATT DISCH", AMBER, "battery_w>200"),
    "master_warning": ("WARNING", RED, "alert:BREACH | alert:LIFE_SUPPORT | alert:OVERHEAT | alert:NO_PROPELLANT"),
    "master_caution": ("CAUTION", AMBER, "alert:POWER_SHED | alert:JOINT_STUCK | battery<0.25"),
}

STEPS_UP = [  # text, control, position, needs, done, wait
    ("Canopy closed", None, None, "", "shut:canopy", 120),
    ("Battery on", "battery", 1, "", "on:battery_main", 10),
    ("Essential bus on", "essential_bus", 1, "on:battery_main", "on:bus_essential & powered:warning_panel", 10),
    ("Avionics bus on", "avionics_bus", 1, "on:bus_essential", "on:bus_avionics", 10),
    ("Flight computer on", "flight_computer", 1, "on:bus_essential", "working:fcc", 10),
    ("Nav computer on", "nav_computer", 1, "on:bus_avionics", "working:nav", 10),
    ("Coolant pump on", "coolant_pump", 1, "", "working:coolant_pump", 10),
    ("Cabin air on", "cabin_air", 1, "", "working:air_handler", 10),
    ("Oxygen on", "oxygen", 1, "on:bus_essential", "working:o2_recycler", 10),
    ("APU start", "apu", 1, "on:battery_main", "working:apu & level:apu>=0.99", 40),
    ("Hydraulics on", "hydraulics", 1, "", "working:hyd_pump", 10),
    ("Boost pump port on", "pump_port", 1, "", "on:pump_port", 10),
    ("Boost pump stbd on", "pump_starboard", 1, "", "on:pump_starboard", 10),
    ("Tanks both", "tank_select", 1, "", "on:valve_port & on:valve_starboard", 10),
    ("Ignition on", "ignition", 1, "on:bus_essential", "working:exciter", 10),
    ("Start port engine", "start_port", 1, "working:exciter & working:apu", "level:engine_port>=0.0799", 45),
    ("Generator port on", "generator_port", 1, "level:engine_port>=0.0799", "working:gen_port", 10),
    ("Start stbd engine", "start_starboard", 1, "working:exciter", "level:engine_starboard>=0.0799", 45),
    ("Generator stbd on", "generator_starboard", 1, "level:engine_starboard>=0.0799", "working:gen_starboard", 10),
    ("APU off", "apu", 0, "working:gen_port | working:gen_starboard", "!on:apu", 10),
    ("RCS arm", "rcs_arm", 1, "", "working:rw_a", 10),
    ("Control augment on", "control_augment", 1, "working:fcc", "control:control_augment", 10),
    ("Nav lights on", "nav_lights", 1, "", "on:nav_lights", 10),
]
STEPS_DOWN = [
    ("Control augment off", "control_augment", 0, "", "!control:control_augment", 10),
    ("RCS safe", "rcs_arm", 0, "", "!on:rw_a", 10),
    ("Port engine off", "start_port", 0, "", "!on:engine_port", 10),
    ("Stbd engine off", "start_starboard", 0, "", "!on:engine_starboard", 10),
    ("Generators off", "generator_port", 0, "", "!on:gen_port", 10),
    ("Generator stbd off", "generator_starboard", 0, "", "!on:gen_starboard", 10),
    ("APU off", "apu", 0, "", "!on:apu", 10),
    ("Ignition off", "ignition", 0, "", "!on:exciter", 10),
    ("Tanks off", "tank_select", 0, "", "!on:valve_port & !on:valve_starboard", 10),
    ("Boost pumps off", "pump_port", 0, "", "!on:pump_port", 10),
    ("Boost pump stbd off", "pump_starboard", 0, "", "!on:pump_starboard", 10),
    ("Hydraulics off", "hydraulics", 0, "", "!on:hyd_pump", 10),
    ("Nav lights off", "nav_lights", 0, "", "!on:nav_lights", 10),
    ("Oxygen off", "oxygen", 0, "", "!on:o2_recycler", 10),
    ("Cabin air off", "cabin_air", 0, "", "!on:air_handler", 10),
    ("Coolant pump off", "coolant_pump", 0, "", "!on:coolant_pump", 10),
    ("Nav computer off", "nav_computer", 0, "", "!on:nav", 10),
    ("Flight computer off", "flight_computer", 0, "", "!on:fcc", 10),
    ("Avionics bus off", "avionics_bus", 0, "", "!on:bus_avionics", 10),
    ("Essential bus off", "essential_bus", 0, "", "!on:bus_essential", 10),
    ("Battery off", "battery", 0, "", "!on:battery_main", 10),
]

# The MFDs: pages, the rocker that pages them (left) and the one that powers them (right).
MFD_PAGES = {"port": ["flight", "nav", "checklist", "alerts"], "starboard": ["engine", "systems", "checklist", "alerts"]}
MFD_PIXELS = 384


# ---------------------------------------------------------------- shared moving-piece recipes (plate-local)
ORIGIN = c.Plate([0, 0, 0], [0, 0, 0])


def _only_moving(parts):
    return [p for p in parts if c.moving_piece(p["name"])]


def _lift(parts, dz):
    """Moves recipe parts out of the plate by dz (paths and points)."""
    out = []
    for p in parts:
        q = dict(p)
        if "at" in q:
            q["at"] = r3([q["at"][0], q["at"][1], q["at"][2] + dz])
        if "path" in q:
            q["path"] = [r3([v[0], v[1], v[2] + dz]) for v in q["path"]]
        out.append(q)
    return out


GUARD_HINGE = (0.0, 0.024, 0.028)


def piece_recipes():
    """name -> parts, each about its own pivot at the origin."""
    gx, gy, gz = GUARD_HINGE
    guard = [dict(p, at=r3([p["at"][0] - gx, p["at"][1] - gy, p["at"][2] - gz])) for p in _only_moving(c.toggle(ORIGIN, "g", 0, 0, guarded=True))
             if "_guard" in p["name"]]
    rec = {"lever": _only_moving(c.toggle(ORIGIN, "lever", 0, 0, up=False)),
           "guard": guard,
           "knob": _only_moving(c.rotary(ORIGIN, "knob", 0, 0, big=True)),
           "small_knob": _only_moving(c.rotary(ORIGIN, "knob", 0, 0)),
           "cap": _only_moving(c.button(ORIGIN, "cap", 0, 0)),
           # The button and its plunger, which runs back into the breaker body behind the panel (unseen, but it is
           # what moves; it also keeps the piece over the asset checker's one-centimetre floor).
           "breaker": _lift(_only_moving(c.breaker(ORIGIN, "breaker", 0, 0)), POP)
                      + [ORIGIN.stud("breaker_plunger", 0, 0, 0.0028, 0.018, "metal", seg=8, out=-0.016)]}
    for colour in ("red", "amber"):
        rec["cap_" + colour] = [dict(p, material=colour) for p in rec["cap"]]
    for d in sorted({g[3] for g in c.GAUGES}):
        r = d / 2
        # The needle on its spindle, which runs back through the dial into the movement.
        rec[f"needle_{int(round(d * 1000))}"] = [ORIGIN.part("needle", "box", 0, 0.33 * r, 0.0121, "ivory", size=[0.0028, 0.66 * r, 0.0009]),
                                                ORIGIN.stud("spindle", 0, 0, 0.0012, 0.026, "metal", seg=6, out=-0.014)]
    return rec


# ---------------------------------------------------------------- places on the plates
def _places():
    """Every control's plate, u, v and kind: id -> (plate, u, v, kind, piece)."""
    out = {}
    for (side, k), (title, items) in c.CONSOLE_LAYOUT.items():
        p = c.console_plate(side, k)
        if items and items[0][0] == "breakers":
            for n, (i, j) in enumerate(c.breaker_grid()):
                u, v = c.breaker_uv(i, j)
                out[f"{items[0][1]}_{i}_{j}"] = (p, u, v, "breaker", "breaker", BREAKERS[items[0][1]][n])
            continue
        n = len(items)
        for i, (kind, cid) in enumerate(items):
            u = -0.105 + i * (0.21 / max(n - 1, 1))
            piece = {"toggle": "lever", "guarded": "lever", "rotary": "knob", "button": "cap", "lamp": None}[kind]
            out[cid] = (p, u, -0.012, kind, piece, None)
    p = c.panel_plate()
    out["master_warning"] = (p, -0.142, 0.14, "button", "cap_red", None)
    out["master_caution"] = (p, 0.142, 0.14, "button", "cap_amber", None)
    for side, s in (("port", -1), ("starboard", 1)):
        u, v, w = s * c.MFD["u"], c.MFD["v"], c.MFD["size"]
        for k, du in enumerate((-0.06, 0.06)):
            rp = c.Plate(p.at(u + du, v - w * 0.5 - 0.004, 0.007), p.rot)
            out[f"mfd_{side}_{'page' if k == 0 else 'power'}"] = (rp, 0, 0, "rotary", "small_knob", None)
    return out


def _effect(kind, name, when):
    e = {"kind": kind, "name": name}
    if when is not None:
        e["when"] = when
    return e


def _hinge(id, at, axis, limits, rest=0, **kw):
    return dict(id=id, kind="hinge", at=r3(at), axis=r3(axis, 6), limits=r3(limits, 3), rest=rest, **kw)


def install(ship, local_recipe, assets, instances):
    """Adds the panel content and the moving pieces to the ship. `local_recipe(name, parts)` writes a shared recipe and
    returns its file; `assets` and `instances` are the asset list and the dressing's instance map to extend."""
    files = {name: local_recipe("msf33_piece_" + name, parts) for name, parts in piece_recipes().items()}
    places = _places()
    controls, joints, indicators = [], [], []

    def instance(aid, piece, plate, at, joint):
        assets.append({"id": aid, "role": "interior", "file": files[piece], "at": r3(at), "rot": plate.rot, "joint": joint})
        instances[aid] = {"file": files[piece].rsplit("/", 1)[-1].replace(".json", ".yda"), "room": COCKPIT}

    for cid, (p, u, v, kind, piece, owns) in places.items():
        if kind == "lamp":
            continue
        touch = p.at(u, v, 0.015)
        if kind == "breaker":
            positions, effects, extra = ["OUT", "IN"], [{"kind": "part", "name": owns}], {"initial": 1}
            ctl_kind = "breaker"
        else:
            positions, effects, extra = CONTROLS.get(cid, (["1", "2", "3", "4"] if cid.endswith("_page") else OFF_ON, [], {}))
            effects = [_effect(*e) for e in effects]
            ctl_kind = kind
        ctl = {"id": cid, "kind": ctl_kind, "at": r3(touch), "reach": 0.022 if kind != "breaker" else 0.016, "compartment": COCKPIT,
               "positions": positions}
        if effects:
            ctl["effects"] = effects
        ctl.update(extra)
        if cid.endswith("_page"):
            ctl["positions"] = [x.upper()[:4] for x in MFD_PAGES[cid.split("_")[1]]]
        if cid.endswith("_power"):
            side = cid.split("_")[1]
            ctl.update(positions=["OFF", "ON"], initial=1, effects=[{"kind": "part", "name": "dsp_" + side}])
        controls.append(ctl)
        jid = "sw_" + cid
        pivot = p.at(u, v, 0)
        if piece == "lever":
            joints.append(_hinge(jid, pivot, p.u, [-2 * LEAN, 0], gain=round(-2 * LEAN, 3), shows=cid))
        elif piece in ("knob", "small_knob"):
            n = len(ctl["positions"])
            step = 45.0 if n <= 6 else 300.0 / (n - 1)
            joints.append(_hinge(jid, pivot, p.n, [-step * (n - 1), 0], gain=-step, shows=cid))
        elif piece.startswith("cap"):
            joints.append(dict(id=jid, kind="slider", at=r3(pivot), axis=r3([-x for x in p.n], 6), limits=[0, PRESS], rest=0, gain=PRESS, shows=cid))
        elif piece == "breaker":   # authored out: IN (1) pushes it in
            joints.append(dict(id=jid, kind="slider", at=r3(pivot), axis=r3([-x for x in p.n], 6), limits=[0, POP], rest=0, gain=POP, shows=cid))
        instance("piece_" + cid, piece, p, pivot, jid)
        if kind == "guarded":
            hinge = p.at(u + GUARD_HINGE[0], v + GUARD_HINGE[1], GUARD_HINGE[2])
            joints.append(_hinge(jid + "_guard", hinge, p.u, [-GUARD_OPEN, 0], gain=-GUARD_OPEN, shows=cid + ".guard"))
            instance("piece_" + cid + "_guard", "guard", p, hinge, jid + "_guard")

    # Needles: clockwise is about -n.
    pp = c.panel_plate()
    for name, u, v, d, n in c.GAUGES:
        for k, (value, scale, rate) in enumerate(GAUGE_READS[name]):
            jid = f"needle_{name}_{k}"
            lo, hi = min(y for _, y in scale), max(y for _, y in scale)
            pivot = pp.at(u, v, 0.001 * k)
            joints.append(_hinge(jid, pivot, [-x for x in pp.n], [min(lo, 0), max(hi, 0)],
                                 reads={"value": value, "scale": scale, "power": GAUGE_POWER, "rate": rate}))
            instance("piece_" + jid, f"needle_{int(round(d * 1000))}", pp, pivot, jid)

    # Lamps: console lamps on their lens, panel annunciators, gear lamps, and the master buttons' caps.
    for cid, (p, u, v, kind, piece, _) in places.items():
        if kind == "lamp":
            label, colour, when = LAMPS[cid]
            indicators.append(_lamp(cid, label, p, u, v, 0.0078, 0.0045, colour, when))
    for k in range(6):
        label, colour, when = LAMPS[f"annunciator_{k}"]
        indicators.append(_lamp(f"annunciator_{k}", label, pp, -0.10 + k * 0.04, 0.140, 0.0078, 0.0045, colour, when))
    for name in ("master_warning", "master_caution"):
        label, colour, when = LAMPS[name]
        u = -0.142 if name == "master_warning" else 0.142
        indicators.append(_lamp(name + "_lamp", label, pp, u, 0.14, 0.0125, 0.0065, colour, when))
    gear = {j["id"]: j for j in ship["joints"] if j["id"].startswith("gear_") and j["id"].endswith("_hinge")}
    for k, (leg, (du, dv)) in enumerate(zip(("nose", "port", "starboard"), ((0, 0.018), (-0.02, 0), (0.02, 0)))):
        j = gear[f"gear_{leg}_hinge"]
        far = max(j["limits"], key=abs)
        down = f"joint:gear_{leg}_hinge{'>' if far < 0 else '<'}{-1 if far < 0 else 1}"
        indicators.append(_lamp(f"gear_lamp_{k}", f"GEAR {leg.upper()}", pp, c.GEAR_HANDLE["u"] + du, -0.105 + dv, 0.0078, 0.0045, GREEN, down))

    # Displays: the two MFD faces and the combiner.
    displays = []
    for side, s in (("port", -1), ("starboard", 1)):
        u, v, w = s * c.MFD["u"], c.MFD["v"], c.MFD["size"]
        half = w * 0.37
        displays.append({"id": f"mfd_{side}", "kind": "mfd", "at": r3(pp.at(u, v, 0.0445)), "right": r3([x * half for x in pp.u], 5),
                         "up": r3([x * half for x in pp.v], 5), "pixels": [MFD_PIXELS, MFD_PIXELS], "power": f"working:dsp_{side}",
                         "pages": MFD_PAGES[side], "page_control": f"mfd_{side}_page", "compartment": COCKPIT})
    x, y, z = c.HUD["at"]
    t = math.tan(math.radians(c.HUD["lean"]))
    h0, h1 = 0.012, c.HUD["h"]
    hm, hh = (h0 + h1) / 2, (h1 - h0) / 2
    right = c.HUD["w"] / 2 - 0.009
    up = [0, hh, hh * t]
    aspect = right / math.hypot(*up)
    displays.append({"id": "hud", "kind": "hud", "at": r3([x, y + 0.05 + hm, z + 0.03 + hm * t - 0.002]), "right": r3([right, 0, 0], 5),
                     "up": r3(up, 5), "pixels": [int(round(512 * aspect / 8) * 8), 512], "power": "working:hud_unit", "pages": ["hud"],
                     "compartment": COCKPIT})

    def steps(rows):
        out = []
        for text, cid, pos, needs, done, wait in rows:
            st = {"text": text, "done": done, "wait_s": wait}
            if cid:
                st.update(control=cid, position=pos)
            if needs:
                st["needs"] = needs
            out.append(st)
        return out

    ship["controls"] = controls
    ship["joints"] += joints
    ship["indicators"] = indicators
    ship["displays"] = displays
    ship["procedures"] = [{"id": "startup", "name": "Start-up", "steps": steps(STEPS_UP)},
                          {"id": "shutdown", "name": "Shut-down", "steps": steps(STEPS_DOWN)}]
    return files


def _lamp(id, label, p, u, v, out, size, colour, when):
    return {"id": id, "label": label, "at": r3(p.at(u, v, out)), "normal": r3(p.n, 5), "size": size, "colour": colour,
            "when": when + TEST, "power": LAMP_POWER, "compartment": COCKPIT}
