# Spacecraft SDK — contract and reference

Implementation record for [SpacecraftSDKHandoff.md](SpacecraftSDKHandoff.md) S0–S10 against the creator
requirements in [SpacecraftDesign.md](SpacecraftDesign.md). Branch `feature/spacecraft-sdk`, baseline `767f40c`
(engine `f1eb926`, P0–P7 and A0–A7). Everything named here as a format, tool or field is PROPOSED until reviewed;
the creator decisions stay in SpacecraftDesign.md. Progress and the next task: [SpacecraftSDKProgress.md](SpacecraftSDKProgress.md).

## S0 — baseline map (checkout evidence, 2026-12-16)

### What exists

| Concern | Source and symbols | Behaviour, limit |
|---|---|---|
| Machine | `src/ship.h/.cpp` namespace `ship` | One craft. Constants `MASS` 24 t, `INERTIA`, room box, `SEAT*`, ramp/door/legs. `hull()` collision boxes, `air_push` (hull, wings, fins, flaps), `thrusters(com)`, `Computer::step` (assist: hold velocity/attitude/position; null pilot keeps course). Axes x right, y up, z back, floor y = 0 |
| Physics | `src/sim.h/.cpp` `Sim`, `Impl::Ship`, `step_ship`, `after_ship`, `move_doors`, `sit`, `stand_up` | 120 Hz fixed step, Jolt double precision. Ship is a Jolt body in the world space; interior is a separate Jolt `room` with constant 9.81 m/s² floor gravity (no acceleration felt aboard beyond `pull` on loose mass). Load from items/person shifts mass and torque. Crash detection on planets. `ShipState` snapshot (`ship()`, `ship_now()`) |
| Travel | `src/travel.h/.cpp` `Spot`, `travel`, `call_ship`, `right_ship`, `load_spots/save_spots` | Direct teleport to a Spot with everyone aboard; `Computer::forget` after a jump. No route, clock, arrival event, gate or jump-drive model |
| Instruments | `src/instruments.h` `panel(ShipState)` | Six truthful read-only displays (speed, assist, AGL, engine, gear, door). No route source exists, so no route display |
| Rendering | `src/hull.h/.cpp` `Hull`, `shaders/ship.*`, `models/ship.mesh` (LFS, from `models/ship.py`) | Fixed pieces (body, ramp, door, 4 struts, 4 feet, glass). `ShipData` 656 bytes asserted (`offsetof(panel) == 416`). 2048² ship shadow map |
| Assets | `asset/` (`yd-asset`, `yda/*.py`, `runtime/yda*.h`), `src/assets.*`, `src/proxy.*`, `src/yard.*` | Recipes → `.yda`; assemblies → `.yds` (`yds1`, socket attach, stable instance keys). Stream budget 256 resident texture sets; mesh shadows within 64 m; assembly instances fixed (static) only at scale 1; no merged assembly LOD |
| Persistence | `look`, `residents` (wardrobe files), dispatch integer file, `travel` spots, ecology archive (`main.cpp` ~1716) | No ship state is saved. Thruster faults (K) and switches are memory only |
| Input | `src/main.cpp`: `Sim::fly` seated, `Sim::want` on foot, X stand, T view, Alt look, `Sim::use` (seat/door/ramp) | Standing clears pilot commands; the computer flies on with assist |

### Creator-confirmed activities vs. this checkout

| Activity | Status here |
|---|---|
| Autopilot while away from the helm | Partial: assist holds course/attitude/position. No route following |
| Walking during travel | Verified (ship_test "Aboard while it moves") |
| Sleep / time skip | Missing |
| Component repair | Missing (K diagnostic toggles a thruster only) |
| Passenger interaction | Missing aboard (`Residents::facing` excludes aboard) |
| Arrival exactly once, mid-route save | Missing |

These are confirmed design and must be built, not assumed present; the SDK runtime (S5–S8) provides route state,
component condition and repair, and S6 wires sleep/arrival into the existing loop without changing on-foot controls.

### Baseline tests (worktree build, cached dependency sources)

`cmake --build build -j12` 22 s wall from clean objects. `ctest -j8`: **19/19 pass, 11.8 s** — world, sim, ship, grip,
figure, site, ecology, weather, fauna, civilisation, conflict, proxy, asset_fixture, asset_assembly, asset,
asset_stream, asset_damage, asset_py, asset_blender (Blender present at /usr/bin/blender). GPU tests
(`world_gpu_test`, `--shots`) not run in S0; a render node exists (`/dev/dri/renderD128`) but no `vulkaninfo`.

### GPU and frame layout contracts that the SDK must not disturb

`ShipData` (hull.cpp), `FrameData` offsets (sky.cpp: props 1188, weather 1244, size 1292 + CloudMap), asset
`InstanceData` 64 B / `FrameData` 40 B (assets.cpp), `Thing` kinds (Proxy = 7) and `ThingData` 64 B. New ship
rendering goes through the existing asset path (`.yda` instances), not new layouts, until S9 measures a need.

## Contract (S0, proposed)

* **Units.** SI throughout: m, kg, s, N, N·m, W, J, K, Pa, m³, kg/s. Authored angles in degrees (as yda `rot`),
  radians internally. Temperatures in K. No unit suffixes in values; field names carry the unit where ambiguous
  (`power_w`, `mass_kg`).
* **Axes.** Ship-local: x right (starboard), y up, z back; the nose points to −z. Identical to `ship.h` and yda recipes,
  so assets and the legacy craft need no conversion. Origin: the ship's datum (authored; recommended midship
  centreline on the main deck floor). World positions stay `dvec3`; ship-local geometry may be float in GPU data only.
* **Stable IDs.** Lowercase snake_case, unique per kind within a ship. Kinds: ship, sector, deck, compartment,
  assembly, component, port, connection (network link), joint, damage region. Reference form `kind:id` where
  ambiguous. Persistent state is keyed by these strings, never by array order; a 64-bit digest of `ship_id/kind:id` is
  the runtime handle. Replacing a component keeps its slot ID; the new part gets a new serial in state.
* **Three layers.** *Definition*: immutable, authored, validated, compiled (content-digested). *Instance state*:
  persistent per ship (tank contents, switches, condition, damage, compartment gas, route). *Snapshot*: per-step
  read-only view for instruments, renderer and UI. Rendering never writes state.
* **Format.** Ship definition JSON with `"format": "ydship/1"`. Compiled manifest references `.yda`/`.yds` by
  content digest. Instance state `"format": "ydship-state/1"`. Readers refuse unknown major versions with a stable
  code; minor additions are ignored by older readers only where marked optional.
* **Libraries.** `craft` (C++20, `src/craft/`): schema, validation, graphs, simulation, flight, articulation, damage.
  Links glm only; no Vulkan, no Jolt (sim integrates it). Geometry authoring stays in Python `asset/yda` (S2).
  One agent CLI `yd-craft` (C++) for schema/validate/inspect/simulate; geometry through `yd-asset`.
* **Compatibility.** `ship::`, `models/ship.mesh`, `ShipState`, saves and controls stay as they are. The legacy craft is
  described by a definition fixture whose values are checked against `ship.h`; it is not migrated. Any change of
  the playable craft or saves needs an explicit decision.
* **Balance.** All numeric parameters in fixtures are labelled test presets (`"preset": "test"`), not lore.

## S1 — schema and component registry

Sources: `src/craft/json.*` (strict reader with line/column, order-keeping writer), `schema.*` (the format as data:
one table drives validation and discovery), `def.*` (typed definition, loader, semantic checks, mass properties,
stable handles, content digest), `state.*` (instance state), `tools/yd_craft.cpp`. Fixtures: `craft/catalog/test_parts.json`,
`craft/ships/legacy_utility.ship.json`, `craft/ships/test_tug.ship.json`.

```
build/yd-craft schema [ship|type|catalog|state|families|networks|sizes|codes|conventions]
build/yd-craft validate SHIP.json [--text]        # {"ok","digest","errors","warnings","diagnostics":[{code,severity,path,message,file,line,col}]}
build/yd-craft inspect SHIP.json [summary|mass|components|compartments|connections|ids|component ID]
build/yd-craft state SHIP.json [--fill F]         # fresh ydship-state/1
build/yd-craft state-check SHIP.json STATE.json
```

* **Definition** (`ydship/1`): id, preset, provenance, free-form `profile` (faction, manufacturer, style tags; all
  optional, nothing invented), environment, dimensions, size class, crew, distributed `structure` masses (solid or
  hollow boxes), `declared` figures checked against the derived ones, `catalogs` and inline `types`, sectors, decks,
  compartments (unions of boxes; kind; pressurised; walkable; access metadata), openings (between two compartments or
  `exterior`; seals; normal and unpowered state; joint; drive), joints, components (type, placement, compartment,
  joint, parameter overrides), typed connections `component.port` with optional route polyline, concealment and
  isolator, layered damage regions covering components and connections, asset references.
* **Registry** (`ydcomp/1` catalogs): component types with family, dry mass, size, typed capabilities in SI units,
  power and heat, temperature limit, typed ports (network, direction, capacity), service access (exposed, panel,
  internal), clearance box, removal direction and replacement time, asset, provenance. 25 families; `role_system`
  accepts any numeric capability for role-specific equipment. Networks: power, data, coolant, propellant,
  reactor_fuel, hydraulic, air, water.
* **Checks**: JSON syntax, format version, unknown keys (allowed ones listed), required keys, types, ranges and
  strict positivity, enums, item counts, ID form, duplicates per kind, references, ports, port network and
  direction, family capabilities, box order, joint limits, size class and envelope (warnings), content beyond the
  declared dimensions, declared mass/centre/inertia. 26 stable codes (`yd-craft schema codes`).
* **Mass properties** from structure, components and, with state, tank contents and cargo: mass, centre, inertia and
  products of inertia about the centre.
* **Digest**: FNV-1a over the canonical (key-sorted) definition and every catalog; spacing and key order do not count.
* **State** (`ydship-state/1`): per component serial, condition, on, fill, temperature; switches (gravity,
  oxygen_recycling); per compartment gas masses and temperature; joint positions; per region layer integrity;
  cargo. Keyed by ID; things the definition no longer has are kept as `orphans` and reported (STATE_ORPHAN), a
  different definition digest is a warning, values that cannot apply are errors.

Evidence (CPU): `craft` 59 checks pass, including the legacy fixture reproducing `ship::MASS` exactly, `ship::INERTIA`
within 0.5 % and the per-direction thrust of `ship::thrusters()`; 18 malformed cases each give their code with a
location; byte-identical state round trip, application after reordering and orphan carry-over. CTest 22/22.

## S2 — layered hull construction

`asset/yda/hull.py` adds the recipe shape `hull` (module docstring is the reference). A recipe names a hull once in
`"hulls"` and each part takes one view of it with `"of"` and `"emit"`, so every surface comes from one editable
source. Stations along z carry sections: super-ellipses with independent port/starboard/top/bottom halves and
top/bottom exponents (asymmetric hulls), or explicit star-shaped points; parameters between stations follow a
monotone cubic. All surfaces share one (z, theta) grid, so:

* **Layers** (armour, structure, utility, insulation, finish; outside first, as damage regions) are inward offsets in
  the section plane; `layer:<kind>` emits any of them. Total thickness over 45 % of a section's half size is refused.
* **Cutouts** (`z` range with `theta` range, or `side` and `y` range) are exact grid holes; `reveals` join skin and
  interior around them; `ends` close the layers at the end stations; `solid` (skin, interior, reveals, ends) is one
  closed, consistently outward shell. `caps` are interior bulkheads.
* **Frames** (`frames` list or `frame_step`) are closed ribs inside the innermost surface, interrupted at cutouts.
  **Seams** (`seams.z`, `seams.theta`) are grooves in the skin. **Panels** (`panel`, default 1.8 m) split the UVs into
  bands so trim strips keep their texel density on large hulls.
* `"cut": {"axis", "keep", "at"}` trims any emit for cutaway pictures. Class `hull` (256 px/m trim, 200 k LOD 0 faces).
  `hull.py` is part of the geometry cache key. Bespoke Blender or glTF geometry joins the same recipe through the
  existing `import` shape (not yet exercised together with a hull).

`yd-asset hull RECIPE [--hull NAME] [--rings OUT.json] [--every M]` reports size, bounds, grid, layers, thickness,
interior volume, outer area, cutouts and closure (exit 1 if the shell is open) and writes `ydhull/1` interior rings
with their centres and the cutouts. A ship definition's `"hull": {"rings", "clearance"}` makes `yd-craft` check that
every room's box (corners and edges every 0.25 m) lies inside the inner surface with that clearance (HULL_FIT) and that
every exterior opening is at a cutout (HULL_OPENING); the rings join the definition digest.

Fixtures: `asset/recipes/ships/test_tug_hull.json` (13 m pressure hull of the tug: five layers, canopy and port airlock
cutouts, 9 frames, seams) and `test_tug_hull_cutaway.json` (port half, a material per layer, inspection only);
`craft/ships/test_tug.hull.json` is generated from the first and CTest checks it is current.

Evidence (CPU): `test_hull.py` 12 tests (closure and orientation for symmetric, cut, seamed, asymmetric and point
hulls; thickness exact; interior and shell volume within 0.3 % of a cylinder; cutouts exact, reveal area within 6 %
of perimeter × thickness; frames closed; panel bands; errors name the key; deterministic). `craft` adds 12 fit checks.
Full builds: `test_tug_hull` PASS 22/22 checks (27.5 k LOD 0 faces, 248 px/m median at 1024 px trim, 7 s with cached
stages); cutaway WARN only for its intentionally open cut edges. The CPU preview (build/assets/ships/*.preview.png)
shows the shell, cutouts, reveals, frames and layer rims. This is representative construction for tool testing:
materials and form are not final art, and no Vulkan capture was made.

## S3 — spatial architecture

`src/craft/layout.*` checks the ship as a place to walk and service, on every load. Rooms are compartments (unions
of boxes, one floor height each); openings join two rooms or a room and the exterior. Opening kinds add `stair`,
`ladder` and `lift` between decks; `passage` says what passes (`people`, `equipment` for removal hatches,
`gas` for vents). Rooms may be `crawl` (maintenance crawlways) and declare a `cargo_clearance`. `bodies` lists the
people the layout must admit; by default the player capsule of src/sim.h (1.8 m, radius 0.3 m) and a suited test
preset (1.95 m, 0.35 m). Component boxes stand on their mounting point (bottom centre), as yda props.

| Code | Check |
|---|---|
| OVERLAP | No two rooms share space |
| OPENING_FIT | An opening lies on the boundary of what it joins (slack for walls, hull and stairwells) |
| NAV_CLEARANCE, NAV_HEADROOM | Every body fits every people opening (upright through doors, ramps, stairs, lifts; lengthwise through hatches and ladders) and stands in every walkable room (or crawls in crawlways) |
| NAV_UNREACHABLE, NAV_EGRESS | Every walkable room reachable from outside by every body; warning where only lifts lead out (lifts fail unpowered) |
| NAV_BLOCKED | Inside each room the openings share one connected free floor area at 0.1 m for every body, clear of walls and of equipment between floor and head height |
| COMPONENT_FIT, COMPONENT_OVERLAP | Equipment within its room; no two pieces in one place |
| SERVICE_BLOCKED, SERVICE_REMOVAL | Service clearance inside the room and free; every replaceable part (panel or exposed, with a replacement time) has a way out through openings its section fits |
| CARGO_PATH | The declared load reaches the room from outside |
| DECK_FLOOR | Warning: room floor away from its deck |

Queries: `yd-craft inspect SHIP reach` (way out per room and body, lift-only flag), `route FROM [TO|exterior] [BODY]`
(rooms, openings and metres), `room ID`, `deck ID` (boxes, openings with sizes and passage, equipment boxes).
Routes are Dijkstra over openings with distances between opening centres.

Fixture `craft/ships/test_two_deck.ship.json`: hold with ramp and cargo clearance, two corridors joined by a stair and
a lift, engine room with an equipment hatch, a crawlway, quarters and bridge with a vent. The tug gained a reactor
removal hatch and the matching hull cutout; its equipment and the legacy fixture moved to fit the new checks (the
legacy fixture's generator is `tools/craft_legacy_fixture.py`).

Evidence (CPU): craft_test 101 checks, including 14 S3 cases each giving its code; route bridge → exterior for the suited
body 16.7 m via door, stair, door, ramp. CTest 25/25. Not covered: stairs and ladders as geometry, sloped or stepped
floors, Jolt capsule traversal and both cameras in the running game (S6/S7, S9).

## S4 — functional equipment and routing

`src/craft/network.*`, checked on every load after the layout. Component types are the reusable families of S1 with
three additions: `mount` (the mount kind a type needs: floor, wall, rack, thruster_hardpoint…; free-form),
`needs` (networks whose in ports must be connected; default power when `power_w` > 0, propellant for thrusters,
reactor fuel for fuelled reactors; `[]` for descriptive parts such as the legacy craft) and `critical`. Ports carry an
`at` on the type, so `port_position` follows the component. Ships gain typed `mounts` in the structure (id, kind, at,
rot, compartment); a component on a mount takes its place, turn and room unless it overrides them. `profile.access`
(`exposed` military, `panel` civilian, `mixed`) states the service style.

Graph model: a network is the components joined by its connections; a component passes its network on unless it is
failed or removed. `Cut` names isolated links (shut valve, open breaker, burst pipe) and out-of-service parts; a failed
isolator component isolates its link. Sources: reactors and batteries (power), tanks whose `contents` tag names the
network (propellant, reactor fuel, water), hydraulic pumps. Queries: `reach(net)`, `starved(cut)`.

| Code | Check |
|---|---|
| PLACEMENT, MOUNT_KIND, MOUNT_TAKEN | A component has `at` or a mount; the mount is the kind its type needs; one part per mount |
| NET_UNCONNECTED | Every needed network reaches an in port of the component |
| NET_SOURCE | Every consumer reaches a source of each needed network |
| NET_LOOP | A coolant-ported part's loop has a radiator (or heat exchanger) and a pump |
| ROUTE_ENDS | A route starts and ends within 0.35 m of its ports |
| ROUTE_PATH | Visible routes stay in rooms (not buried in the hull outside any room); concealed ones avoid open room space |
| ROUTE_COLLISION | No route passes through equipment other than its ends |
| ACCESS_STYLE | Warning: an exposed-service design with a critical part sealed `internal` |

CLI: `yd-craft inspect SHIP isolate ID...` (connections or components out of service → starved consumers per
network); `yd-craft routes SHIP OUT.json` writes the routed connections as a yd-asset recipe of tubes with bends of four
radii (radius and finish per network are picture presets, not engineering sizes; exit 1 `NO_ROUTES` if nothing is
routed). `tools/craft_format.py` keeps definitions and catalogs in a compact layout (one item per line, number
spelling kept, digest unchanged); the legacy generator writes through it.

Fixture: the tug now has 20 connections (power 11, coolant 4, propellant 3, reactor fuel 1, data 1), five routed
and six concealed, a feed valve as isolator, port positions on the catalog types; test_two_deck's reactor is a
layout mockup (`structure` family) since it has no systems.

Evidence (CPU): craft_test 124 checks, 24 for S4: shared power network; nothing starved in service; a failed bus starves
everything behind it; a shut feed valve isolates the engine; one tank isolated still feeds, both starve; reactor cut
leaves the battery feeding; 11 malformed cases each give their code; replacing the reactor by another type keeps every
component ID and handle, applies the old state slot with a new serial and changes the mass by exactly the part's
difference. CTest 28/28 (new: craft_routes, craft_routes_asset — the tug's routes build as a `.yda` with 4 LODs —
and craft_format). Not covered: capacities (flow, current) are declared but not enforced until the S5 simulation; route
geometry is not yet placed in the game.

## S5 — ship systems on the fixed CPU step

`src/craft/systems.*` (`craft::Systems`): CPU only, no Jolt or Vulkan; `step()` is one 1/120 s step and `advance(s)`
takes 1 s steps while nothing fast happens (no thrust, breach, moving door, reactor start or pressure difference over
50 Pa). Everything persistent is in `ydship-state/1`, which gains optional `level` per part, `openings` (pos,
target), `breaches`, `occupants`, `hull_temp_k` and `ledger`; older states read with defaults; batteries hold `fill`.
The snapshot (per part, per room, power, thrust and torque, alerts) is rebuilt every step and never written back.
Every coefficient is in `Tuning` and is a labelled test preset; the model is simplified, not engineering.

| System | Model |
|---|---|
| Power | Islands over power links (distributors pass only when on; a failed isolator cuts). Reactors: start over `start_s`, output × condition × thermal derate, never below `min_share` while running; surplus charges batteries (round-trip `efficiency`), the rest is dumped as heat. Demand served by priority (life support, computers, pumps/valves/actuators, thrusters, other, gravity last; `priority` capability overrides) within distributor limits; shed parts raise POWER_SHED. Reactor fuel from reachable fuel tanks, `fuel_kg_per_j` of thermal energy |
| Propulsion | Thrust along the part's local −z, `thrust_n` × spool level × condition × derate × (1 − (1 − `sea_level_share`) × p/1 atm); flow = vacuum thrust / exhaust velocity, limited by pumps and tank contents, drawn in proportion from reachable tanks. Valves pass when on and powered, otherwise by their `fail` |
| Heat | Every part, each room's air and the structure are thermal nodes. Coolant loops solve their temperature each step (no coolant mass): cooled parts → loop → radiators (radiation to the sky, convection in air) or heat exchangers (to room air, thermostat around `setpoint_k`). Parts are jacketed against room air; open doorways mix air; the structure radiates and convects outside. Derate from 92 % of `max_temp_k`; above it the part trips and wears |
| Gas | O2, N2, CO2, H2O by mass per room; ideal gas. Compressible orifice flow (choked or not) through open openings (shut non-sealing ones leak 2 %) and breaches, limited to half of equalisation per step; upstream composition and temperature carried |
| Life | 0.84 kg O2 and 1.0 kg CO2 a day, 100 W per person. Recyclers serve the rooms sharing air with theirs: remove CO2 within capacity and restore `recovery` of the oxygen breathed; the remainder is ledgered waste |
| Isolation | With a working, powered systems computer, a sealing opening with a working, powered drive shuts between a breached and an unbreached room. Unpowered drives move by their `fail`; doors without drive move by hand on command. Opening a sealing door across more than 5 kPa is refused (EQUALIZE) unless forced |
| Alerts | BREACH / BREACH_ISOLATED, LIFE_SUPPORT, OVERHEAT, POWER_SHED, NO_PROPELLANT. Timers from the state: air lost to vacuum decays about exponentially, t = τ ln(x / limit) for O2 partial pressure and total pressure; CO2 and O2 trends for rooms no recycler serves; time to limit for hot parts |
| Breathability | Separate from pressure: vacuum (< 6.3 kPa), hypoxic (< 16 kPa O2), hyperoxic, CO2 (> 3 kPa), cold, hot |
| Gravity | Generators on and powered with the `gravity` switch give their field to `covers` (or every walkable room). It does not cancel acceleration (S6) |

Ledger keys (cumulative): propellant_kg, reactor_fuel_kg, electric_generated/served/dumped_j, battery_charged/discharged/loss_j,
heat_generated/reactor/thruster/people/rejected_j, energy_vented/admitted_j, gas_energy_exchange_j, gas_vented/admitted_kg,
o2_consumed/restored_kg, co2_produced/removed_kg, recycler_waste_kg.

CLI: `yd-craft simulate SHIP [--state S] [--seconds 60] [--throttle X] [--env vacuum|sea_level] [--occupants ROOM:N]
[--breach ROOM:AREA] [--off ID] [--condition ID:C] [--switch NAME:0|1] [--save OUT]` → rooms, power, thrust, hot parts,
alerts with timers and the ledger.

Fixture changes (test presets): the tug's hot loop has two 48 m² radiators in series (one 12 m² panel cannot reject the
reactor's ~220 kW waste heat at its floor output); a low-temperature loop (pump, cabin and engine-room exchangers, 20 m²
radiator) conditions the rooms; the feed pump passes 60 kg/s (the engine needs 56).

Evidence (CPU, systems_test 49 checks, 5 s): a day in vacuum with two aboard in 86 k steps (1.6 s): 1.68 kg O2 breathed,
8 g net O2 lost, CO2 39 Pa, rooms 290–293 K, no alerts; heat, gas and electrical ledgers balance to 1e-12, 1e-12 and 6e-7
relative. Full thrust 180 kN after spooling, mass flow = thrust / 3200 m/s, 85 % at sea level, tanks drawn evenly, a shut
feed valve starves the engine. Breach in the engine room: 1 cm² gives a 34 min timer, 500 cm² 4 s (ratio 1.006 × the
area ratio); the engine door shuts and isolates it, the cabin keeps 94.6 kPa; without a computer it stays open with a
finite timer; a failed fail-shut drive still closes; after sealing, the door refuses across the difference, opens when
forced and the rooms equalise. Reactor lost: the battery carries all 52.6 kW; a weak battery sheds gravity before life
support; no power: life-support timer 1.0 day from the CO2 trend (the doors fail shut, leaving the 40 m³ cabin); a
replaced reactor restarts. Gravity off removes the field and 40 kW. A pump at 10 % runs the reactor 46 K hotter; pump off:
the reactor reaches its derate band and recovers when it is back. Two runs byte-identical; save, reload and continue
byte-identical to never saving; 30 quiet minutes in 2 k coarse steps differ from 216 k fine steps by 0.04 K at most.
CTest 30/30. Not covered: make-up gas tanks (a sealed room cannot be repressurised, only equalised), humidity, the
aerodynamic model and occupant acceleration (S6), joints and articulated doors as geometry (S7), damage regions and
repair (S8), game integration.

## S6 — flight and continuous travel (craft library; game wiring is S6b)

`src/craft/flight.*`, CPU only. `forces(systems, motion, medium, controls)` → force (frame axes, gravity included),
torque about the centre of mass, accelerations, lift, drag, thrust, dynamic pressure, stagnation heating, airspeed and
angle of attack; `integrate()` (semi-implicit Euler, double precision; `translate` off while a jump moves the ship);
`felt(at, field)` = gravity − frame acceleration − α×r − ω×(ω×r) + the room's artificial field. Mass, centre and inertia
come from `mass_properties(d, &state)`, so they follow tank contents. The medium (density, pressure, gravity, wind) is the
caller's: the game owns planets, so no atmosphere model is baked in.

**SIMPLIFIED aerodynamic model** (validates a game flight envelope, certifies nothing): each `aero_surface` is a flat
lifting surface at its part, normal turned by the part, local airflow including ω×r; lift slope to `stall_deg`, then
flat-plate lift and drag; drag `cd0` + induced CL²/(π e AR); `control` pitch/roll/yaw/flap deflects by `control_deg`.
Hull drag per ship axis from the definition's optional `aero` block or the dimension box (test presets). Thrust acts along
each engine's axis through its middle; with `gimbal_deg` and the `gimbal_trim` assist (default on, like the legacy
computer's assist) it aims through the centre of mass within the gimbal. Nothing gives lift without airflow.

Envelope alerts: ENVELOPE_ENVIRONMENT (vacuum-only above 1 kPa, atmosphere-only below), ENVELOPE_Q (60 kPa),
ENVELOPE_HEATING (Sutton–Graves, 1 m nose, 150 kW/m²), ENVELOPE_STALL, ENVELOPE_LIFT (working thrust plus present lift
below weight). All limits are test presets.

Travel, persisted in `State::route` (`kind` cruise|jump|gate, `phase` spool|transit|cruise|arrived|dropped, origin,
target, spooled, travelled, speed, `reported`) and `State::motion` (frame, pos, vel, rot, omega). `plan_jump` checks the
drive's `range_m` and `min_m` (JUMP_RANGE, JUMP_SHORT, NO_JUMP_DRIVE); the drive draws full power only while the route
spools (Systems reads the phase, so reloads agree) and an interrupted spool restarts; transit moves the ship in real time
at the drive's `speed_m_s`, keeping its velocity, ending exactly on the target; a drive failing in transit drops the ship
out where it is. `plan_gate` needs the ship within the gate's capture radius (GATE_FAR), no drive, and moves at the gate's
speed. `plan_cruise` watches conventional flight and arrives within 50 m. `travel()` returns ARRIVED or DROPPED exactly
once (`reported` is saved). `route_view` gives truthful remaining distance, spool time and ETA. Jump and gate theory,
speeds and ranges are open: the fixture numbers are test presets.

Fixtures: `test_aircraft.ship.json` (12 m, atmosphere only: wings, ailerons, tail, fin, one 28 kN engine, 1 t tank; aero
block); the tug gains a test jump drive (5e9 m range, 2e7 m/s, 20 s spool, 250 kW) and a 6° gimbal on its main engine.

Evidence (CPU, flight_test 37 checks, 1.6 s): lift ∝ v² and ρ exactly; no airflow → falls at g; 25° stalls; atmosphere-only
in vacuum flagged. A minute of hands-off powered flight stays within 15° of pitch at 115 m/s, no stall; engine off it
glides 1 km down; roll, pitch and yaw inputs turn it the right way. Tug, a minute at full thrust in vacuum: Δv equals the
rocket equation within 0.02 %, gimbal trim keeps it from tumbling (1.6 % sideways from the 3° trim), the centre of mass
moves 0.27 m forward as the aft tanks drain; occupants feel the burn aft, artificial gravity adds exactly 9.81 m/s² down
and cancels none of it; spinning flings them out by ω²r. Tug at sea level: environment and lift flagged, and nose up at
full thrust (153 kN against 343 kN) it still falls; 3 km/s at 20 km flags heating. Jump of 3e9 m from 1e11 m: arrival
announced once with or without a save and reload mid-transit, byte-identical states, exactly on the target; ETA at transit
start 150 s = distance / speed; 248 kW more demand only while spooling; gate transit 30 s, without a working drive;
cruise ETA from closing speed and one arrival. CTest 32/32.
Not yet: the game. S6b wires this into `Sim`/`travel` for SDK ships and keeps the legacy craft on `ship::`.

## S7 — articulation

`src/craft/joints.*`, used by systems (doors, ramps, joints of their own, vectored thrust), flight (posed thrusters and
surfaces) and validation. One joint state (`State::joints`) for pictures and physics: `joint_poses` composes parent
chains (hinges turn about `axis` through `at`, sliders and pistons move along it; geometry is authored at `rest`),
`posed_box` gives a part's box as posed; the renderer reads the same state (S9). An opening with a joint maps its open
share onto it: 0 at rest, 1 at the limit farther from rest. Joints of their own (gear, tilting engines, cranes) take
`Systems::command_joint`; targets persist in `joint_targets`.

`drive()`: electric actuators need power, hydraulic ones a working, powered hydraulic pump on their hydraulic network,
manual ones (or none) someone by hand (test presets 45 °/s, 0.4 m/s, 150 N m, 250 N). Speed (°/s for hinges, m/s
otherwise; S5 had treated it as m/s for every door) and torque or force scale with condition. A move stops
(JOINT_BLOCKED) when a moving part would hit a fixed part, cargo (0.6 m crates, test preset) or an obstacle
(`set_obstacle`, e.g. a person), when something stands in a doorway being shut, or when it would raise the moving mass
(gain potential energy) beyond the actuator's strength under `Environment::load_g`; lowering is gravity's work. A
commanded joint without a working drive raises JOINT_STUCK with the reason (NO_ACTUATOR_POWER, NO_HYDRAULICS,
ACTUATOR_FAILED). `remove()` / `install()` take a part out and back through the ship: a way out its section fits
(REMOVAL_PATH) with every opening on it open (REMOVAL_SHUT:<opening>); removed parts drop out of mass and service.

Definition checks: JOINT_ACTUATOR, JOINT_SUPPLY (hydraulic actuator reaching no pump), JOINT_SWEEP (warning: moving parts
pass through a fixed part in nine samples of the range), GEAR_LOAD (warning: gear below the full weight at 1 g).

Fixture `test_lander.ship.json`: hold and cockpit; 3 × 2.5 m hydraulic ramp carrying a 600 kg leaf on a 95° hinge; sliding
electric cockpit door; three electric gear legs on 1.1 m sliders; a 60 kN thruster on a 90° electric tilt hinge;
removable battery. On first validation the sweep check caught the nose leg retracting into the helm; the leg moved.

Evidence (CPU, joints_test 33 checks): the ramp swings at 20 °/s to 95°, the leaf lies behind the hold with its edge on
the ground; hinge load 7.29 kN m open (600 kg × 1.25 m), small shut; pump off: stuck with NO_HYDRAULICS; a 20 % actuator
lowers it but cannot raise it at 1 g, and closes it weightless; a crate stops it at 40°; a person in the doorway keeps
the door open until they leave; a 10 % open ramp vents the hold in vacuum, shut it holds. Battery: refused with the ramp
shut, out through the open ramp (ship 400 kg lighter), then the hydraulic pump has no power and the ramp cannot close;
a new battery goes in the same way and the ramp closes. Gear retracts at 0.4 m/s by 1.1 m; a failed actuator leaves its
leg down. Thrust turns with the tilt joint (forward, then up). Save and reload mid-motion is identical. CTest 34/34.
Not covered: joint geometry in the renderer and Jolt (S9), landing-gear contact forces (S9 with the game's ground), hand
reach to controls in the running game.

## S8 — damage and repairs

`src/craft/damage.*` over the systems state. An `Impact` (kinetic, thermal or explosive; ship-axis point; joules) lands
on the damage region whose box holds it (or a named one; else NO_REGION) and is absorbed layer by layer from the outside:
each layer takes up to `thickness × J/m` of its kind (test presets: armour 4e8, structure 2.5e8, utility 2e7, insulation
and finish 5e6 J/m). Thermal energy is resisted fourfold but scorches the finish. Energy past the structure (the pressure
boundary) opens one bounded breach per region (`dmg_<region>`, into its room; repeat hits enlarge it, capped at a quarter
of the region's largest face; blasts make larger holes) and wears the parts the region covers. Utility integrity below a
quarter breaks the region's routed connections (`State::broken`): every network treats them as cut, and systems raise
HAZARD_FUEL / COOLANT / HYDRAULIC while the line holds fluid and HAZARD_ELECTRICAL while the cable is energised.
`damage_view` gives per-layer integrity, hole, scorch and the deepest exposed layer from the same state, so pictures and
function agree. No mesh fracture.

Repairs. By hand: `patch` closes the region's hole and sets the structure to 0.5 (NO_BREACH otherwise), `reconnect`
mends a line (NOT_BROKEN); `replace` / `install` (S5, S7) swap parts. Nanotech: a powered, working `repair_system`
restores damaged critical parts at `rate_per_s` (scaled by its own condition) and the structure layer, where no hole is
open, at `structure_rate_per_s` up to `structure_cap` (0.75); armour and finish are not restored (full restoration is a
service; open creator decision). Failed parts stay failed unless `revive`. With `feedstock_kg_per_unit` > 0 it draws
from `repair_feedstock` tanks anywhere aboard (no routed network, simplification) and raises REPAIR_NO_FEEDSTOCK when
empty. Parts being mended carry `repairing`, the visual cue. Rates, caps and resources are test presets.

Fixture: the tug's port engine-room region (armour 20 mm, structure 12, utility 100, insulation 50, finish 10) covers the
fuel cell, coolant pump, fuel feed, a coolant line and the pump's cable; a `nanotech` unit; reactor and coolant pumps
critical. Catalog: `test_feedstock_bin` (0.2 kg) for policy tests.

Evidence (CPU, damage_test 38 checks): 2 MJ dents the armour by a quarter, no hole; 6 MJ of heat scorches the finish
0.3; a 14 MJ hit leaves 0.7 MJ past the structure: a 0.14 m² hole, fuel feed, coolant line and cable cut, covered parts
to 0.825, three hazards; the engine door shuts on the hole; the reactor starves and the battery carries; the pump loses
its cable; the bus off kills the electrical hazard. Repeat hits grow the same breach, capped at 2.72 m². Patch and
reconnect: the reactor runs, hazards clear. Nanotech restores the pump 0.05 in 100 s with the cue, leaves the fuel cell
(not critical), stops structure at 0.75; unpowered it does nothing; a failed part is not revived by default, is with
`revive`; 0.2 kg of feedstock at 10 kg/unit buys exactly 0.02, then REPAIR_NO_FEEDSTOCK, and a refill resumes it.
Save and reload after damage is byte-identical. CTest 35/35.
Not covered: damage decals and cutaway pictures (renderer, S9/S10), impacts from the game's collisions and weapons (S9
wiring), professional service flows.

## S9 — compiler and runtime (part 1: CPU library and CLI)

`src/craft/compile.*`: a validated definition becomes `ydship-manifest/1` (`<ship>.manifest.json`) plus one
`ydship-sector/1` chunk per sector (and `unsectored`), deterministic (sorted, relative paths, no clocks); `write()`
leaves files whose bytes would not change, so a sector edit rewrites that chunk and the manifest only. Assets are
referenced by path and content digest (fnv1a of the file), never copied. Contents:
* **parts**: stable handle (`handle()`), type, asset, rest transform, box, room, joint — the assembly.
* **collision** (ship axes): each room box's six faces as 0.1 m slabs, less faces shared within the room, faces a
  lower-indexed room already walls, and every opening's aperture on the face it sits in (nearest room plane within
  0.6 m, so outer hatches through the hull cut the ceiling); opening **leaves** (none for stairs, ladders, lifts);
  part boxes (`joint_part` when carried by a joint); structure boxes as the exterior fallback until hull asset
  collision (yda COLL) is bound in the game. PORTAL_FACE warns when an opening lies on no room face.
* **nav**: each opening joined to its two sides with the length from the room's floor middle.
* **lod**: ship → sectors → rooms, parts on the room (or sector for hull-mounted parts); bounds folded upward.
* **portals, joints, damage regions, connections** (per sector) for renderer, physics and overlays.
* **budget**: distinct texture sets, and the worst single view (a room plus three portals, every door open) against
  the stream's 256-set cap (BUDGET_VIEW warning). SECTOR_NONE and ASSET_MISSING are warnings.

`src/craft/runtime.*`: `ShipFrame` (world = pos + rot·local; occupants keep ship-local positions, `rebase` moves the
world only; `velocity_at` includes the ship's turn; `frame_of` converts motion's ship-axis spin). `visible`: rooms from
an eye by breadth-first search through openings at least 1 % open (stairs, ladders, lifts always), and whether the
outside shows; from outside, rooms behind open exterior openings. `plan_residency`: sets of parts in visible rooms
within 30 m and exterior assets while the outside shows are **required and never dropped**; the rest by distance up to
the cap; required beyond the cap is reported (BUDGET_REQUIRED) instead of hidden. `active_collision`: leaves only while
under 90 % open, jointed parts at posed boxes. `select_lod`: from outside, descend while a node covers more than 96 px
(else its stand-in); inside, the visible rooms at full detail.

CLI: `yd-craft compile SHIP OUT_DIR` (written/unchanged, shapes, nodes, sets, worst view, ms, diagnostics) and
`yd-craft view SHIP X,Y,Z [--state S] [--sets N]` (rooms, portals, residency, draws; exit 1 when over budget).

Evidence (CPU, compile_test 45 checks): all five fixtures compile deterministically without errors; the tug's cockpit
wall stands with its doorway open and the leaf filling it, the reactor hatch cuts the engine-room ceiling 0.4 m under
the hull, no wall between the engine room's boxes, shared walls built once, IDs unique; ten nav edges; LOD over fore,
aft and unsectored; first write four files, again none, moving a part in aft rewrites that chunk and the manifest; no
absolute paths. Doors shut: the cabin alone; cockpit door open adds the cockpit; both airlock doors open show the
outside; from outside, the airlock. Residency at cap 0 keeps the required set and reports it. Leaves toggle with the
door; the lander's ramp-leaf box follows its hinge; gear legs are joint parts; the two-deck stairwell is always open.
Frame round trip at 4e9 m 5e-8 m, rebasing leaves the occupant's local position. 100 km out: one stand-in; 15 m: sectors
and hull parts; inside with doors shut: the cabin only. CTest 37/37 (with `craft_cli_compile`).
Not yet: binding to Jolt (moving compound body for the ship-local shapes), the asset stream and the renderer; merged
sector stand-in meshes (the tree marks where they go; `yd-asset assemble` is the intended builder); measurements at
benchmark scale (S10 fixtures).

## S9 part 2 — Jolt binding (`src/craft_jolt.*`, library `craft_jolt`)

`CraftBody(definition, compiled)`: the interior is its own Jolt space in ship axes (as `Sim`'s room is for the legacy
craft), so what is aboard keeps ship-local positions through flight and origin rebasing. Walls, floors and fixed parts
are one static compound; opening leaves and jointed parts are kinematic bodies that `sync(State)` adds, removes and
poses. No uniform room gravity: `step(dt, felt)` gives each loose body what it feels at its place (`craft::felt`), so
artificial gravity off, thrust and turns act on cargo. `exterior()` is a compound of structure boxes and hull-mounted
parts for a world-space body (until hull asset collision is bound). Compiler change with it: slabs that border no other
room now lie outside the room (floors at the authored floor height); walls between rooms stay centred.

Evidence (CPU Jolt, craft_jolt_test 11 checks): 65 static shapes, five leaves, an exterior; a ray through the shut
cockpit door stops, open passes; floor and wall beside the door solid; a crate settles on the cabin floor (centre
0.15 m) under 1 g, slides to the rear wall (z −1.2) when the ship accelerates forward at 3 m/s²; with nothing felt it
floats in place; a thrown ball stops at the shut door and goes through the open one; the lander's leaf, engine and
three gear legs are kinematic and the open leaf lies where the hinge puts it. CTest 38/38.

Not wired into the playable game. `Sim` owns one legacy craft with constants from `ship.h`; putting an SDK ship in
the world (which ship, where, replacing or beside the legacy craft), sleep through `Systems::advance`, route
instruments and the person's character in a `CraftBody` room need a creator decision first (see Decisions.md), and
then Vulkan checks this machine cannot run.

## S10 — agent tools, benchmark fixtures, acceptance (part 1)

CLI additions (`yd-craft`, JSON on stdout, stable codes):
* `create ID OUT.json [--environment E]`: a minimal valid ship (cockpit, airlock, helm, computer, battery, bus) that
  validates clean, catalog path made relative to OUT; refuses to overwrite.
* `search SHIP [--family F] [--network N] [--text T] [--min CAP=V]`: the component types a ship can use (inline and its
  catalogs) with size, mass, power, capabilities, ports and how many are installed.
* `render SHIP OUT.png [--overlay O] [--deck D] [--side] [--width PX] [--state S] [--seconds T]`: plan pictures
  (`src/craft/plan.*`, PNG without a compression library, same bytes for the same input). Always z across, nose left;
  top view starboard down, side view up. Overlays: rooms, pressure (from a systems snapshot after T s), power (powered
  parts lit), coolant, propellant, reactor_fuel, data, hydraulic (runs; cut lines magenta), collision, nav, lod, damage.
  Slabs facing the viewer are left out; openings drawn at their compiled apertures (green open, red shut, blue
  stairs and lifts).
* `benchmark SHIP [--steps N]`: load and validate, compile, chunk sizes, shapes, LOD nodes, texture sets, systems
  step, one-hour advance, flight forces, save/read, visibility per room. CPU, one thread, this machine.

Blender hook `tools/craft_blender.py` (Blender 5.0 here): from a compiled manifest it builds collections SDK Rooms,
Parts (handle, type, asset, joint as custom properties), Openings, Routes (curves per network), Damage, Collision
(hidden), in Blender axes (x, −z, y). `--model FILE.blend` appends a bespoke model and reports any mesh reaching more than
5 cm into a walkable room; `--self-test` checks that with a cube inside and one outside. The reference scene is
derived; the definition stays the source.

Benchmark fixtures. ~12 m atmosphere-only: `test_aircraft`; ~22 m vacuum-only: `test_tug`; generated by
`tools/craft_bench.py` (CTest checks the committed copies are current and valid):
* `bench_hybrid_40`: 40 m dual-environment, keel crawlway and two decks (cockpit, quarters ×2, mess, galley, medical,
  airlock, engine room with two reactor plants, ramp hold), wings, fin and elevator, two main engines, jump drive,
  gravity, oxygen recycling, nanotech. 12 rooms, 15 openings, 34 parts, 41 connections.
* `bench_capital_400`: 400 × 88 × 40 m, eight 50 m sectors, four decks plus a keel maintenance tunnel through every
  sector; corridors joined by sealing bulkheads, stairs and lifts per sector; representative side rooms (quarters,
  galley, mess, medical, storage, armouries, ammunition stores, bridge); a two-deck hangar (14 × 5 × 18 m cargo clearance)
  with a 40 × 6 m space door; two engineering rooms with removal hatches, four reactor plants, four main engines, a
  distribution bus per sector. 160 rooms, 217 openings, 330 parts, 105 connections. **Representative spaces only**: most
  of the hull volume is structure; this is a scale and architecture benchmark, not capital art or a finished interior.
Both validate with no errors and no warnings: every walkable room reachable from outside, openings admit the standard
and suited bodies, service spaces clear, reactors removable (the validator first caught pumps in each other's service
space, reactors with no way out and radiators beyond the declared width).

Measurements (CPU, `yd-craft benchmark --steps 240`, one thread):

| ship | load+validate | compile | shapes | step | 1 h advance | state | visibility/room |
|---|---|---|---|---|---|---|---|
| test_tug 22 m | 1.2 ms | 0.4 ms | 74 | 21 µs | 77 ms (3616 steps) | 4.3 kB | 1.1 µs |
| bench_hybrid_40 | 1.2 ms | 0.7 ms | 163 | 28 µs | 126 ms (4547) | 6.8 kB | 1.8 µs |
| bench_capital_400 | 55 ms | 8.1 ms | 2097 | 357 µs | 3.1 s (7169) | 74 kB | 38 µs |

A capital-ship step is 4.3 % of a 120 Hz frame on one thread; a one-hour sleep aboard it costs 3.1 s of CPU, because
occupied rooms keep `advance` on fine steps for part of the hour. Both are bounded but are the first targets if many
capital ships are simulated near the player (distant ones use `advance`). With every door open the widest view from a
capital corridor reaches all 160 rooms, so portal visibility needs door state (or distance limits) to stay small;
texture-set pressure cannot be measured yet because the fixtures reference no built assets (0 sets).

### Acceptance record (2026-12-16, feature/spacecraft-sdk 7df5cbc and after)

Verified, CPU: CTest 44/44 in the worktree; a fresh clone of the pushed branch (LFS objects from the local store,
cached dependency sources) builds and passes 44/44 in 12 s. New deterministic ship tests: systems, flight and routes,
joints, damage and repair, compile and runtime, Jolt interior, Blender hook self-test, benchmark fixtures current and
valid, CLI on every fixture. Weather, conflict, ecology, asset and proxy regressions are in that run.

Verified, GPU (AMD RX 9070 XT, RADV): `world_gpu_test` 0 errors across 20480 terrain samples (CPU and shader terrain
agree); `yd --validate --shots DIR --only ship --size 800x450`: seven legacy-craft pictures (planet, moon, flight,
technician aboard), no validation messages, the craft drawn as before. Earlier notes that Vulkan could not run here
were wrong: `vulkaninfo` is missing, the driver and validation layer are present.

Superseded by the S6b/S9/S10 integration below. At the time: SDK ships were not in the playable game (pending the S9 decision), so there are no exterior,
cockpit, interior, cutaway, maintenance, breach/repair or atmospheric/vacuum/jump captures of SDK ships, no frame
p50/p95/p99, per-pass GPU, VRAM, draw count or streaming latency for them, and no live-gameplay test of boarding,
walking during manoeuvres, docking or route continuity in the running game. Those are CPU-tested in the libraries
(route continuity and reload, felt acceleration, rebasing, persistence, articulation, repairs). Texture-set pressure
at capital scale needs built assets for the fixtures. The plan pictures are diagrams for checking layout, not art.

## S6b, S9 part 3, S10 part 2: SDK ships in the playable game (2026-12-16)

The request to integrate the SDK ships beside the legacy craft settled the S9 decision. The legacy craft (`ship.h`, `sim.cpp` room, `hull.cpp`, its saves and keys) is untouched. One SDK ship exists at a time, beside it.

**Simulation, CPU** (`src/vessel.*`, `Sim::put_craft` …; no Vulkan):
* A `Vessel` owns one ship's definition, compiled data, `Systems`, route, joints, damage and its `CraftBody` interior. On the game's fixed 120 Hz step it runs, in order: air and gravity from `World`, the helm (throttle, stick, flaps, assist as rate damping), `Systems::step`, `travel`, `forces`, ground contact, then `integrate`. Positions are world doubles. The ground is `Body::altitude`, the same function the pictures and physics use, pressed on by the hull's lowest box corners with a stiff spring and damper. Friction is 0.8; with lifting surfaces and the throttle open, ships roll lengthwise at 0.03. A ship at rest with nothing pushing parks, so it does not jitter.
* Attitude in vacuum: the new family `reaction_wheel` (`torque_nm`, `momentum_nms`) answers `Controls::attitude`. Each has a catalog type `test_reaction_wheel`; the tug, hybrid and capital fixtures each carry one (flight_test: pitch, yaw and roll signs, no linear push, no propellant).
* The exterior is a kinematic Jolt body in the game's world (`craft_ext`, layer MOVING). It teleports for jumps of more than 50 m. People inside walk in the ship's own Jolt space (`CraftBody`), anchored to the deck, with felt gravity from `craft::felt` (planet, acceleration, turn, and the room's artificial field).
* Boarding: E in an open exterior opening (`board_craft`/`leave_craft`). Airlocks cycle: the lock's other doors shut, then the door opens through its valve. Other sealing doors keep the interlock until a second E, then equalise through the opening.
* Interactions (`Vessel::reach/use/repair/hit`): seats, the helm, beds, openings, parts (on and off), damage regions (patch, reconnect), worn parts (replace). Work passes ship time (`Vessel::pass`), and the world's ecology clock goes on by as much.
* Sleep is allowed parked, underway on a route (spool, transit, cruise) or coasting out of the air with the engine quiet, and stops early at an arrival. It is refused under power or in air without a route.
* Jumps: `plan_jump` to the other body. The drive spools for 20 s, then transit and arrival happen in real time, with no loading screen (tug, hybrid and capital: 21.9–22.0 s from the key to arrival).
* Instruments (`Vessel::readings`): speed and vertical speed over the nearest body, clearance, airspeed, AoA, q, mass, thrust, propellant, power, battery, felt g at the helm, gravity generator, envelope and alerts, and the route view. All are read from the state and the last step, never invented.
* Saves: `craft/<id>.state.json` (`ydship-state/1`, byte-identical on reload) and `craft/<id>.aboard.txt` (where the person stands) in the pref folder. These are new files; `person.txt`, the ecology and the other saves are not touched.

**Benchmark geometry, art and pipeline** (`tools/craft_assets.py`, target `craft_assets`, in ALL):
* From each compiled ship, yd-asset recipes and `.yda` files go to `build/assets/craft/<ship>/` with `dressing.json` (`ydship-dressing/1`). They are rooms from the compiled collision slabs, exterior plating per sector, merged stand-ins per sector and for the whole ship (in pieces of 200 m or less), component types, and door leaves.
* Asset counts and sizes: aircraft 12 (4.6 MiB), tug 33 (15 MiB, its own authored hull recipe), hybrid 46 (14 MiB), capital 206 (63 MiB).
* Ship-space pieces are built round their own middle, placed back through `offsets`. The runtime refuses vertices more than 200 m from an asset's origin, and small coordinates keep float precision.
* Cockpit and bridge shells have a window band in the forward wall. This is visual only: the collision stays whole.
* Materials are flat painted colours with 5 % albedo noise. Grime is dropped on surfaces over 30 m, where yd-asset's cavity term goes NaN.
* **It is benchmark geometry, not production art.** It shows scale, layout and streaming, and lives in the build tree, apart from authored art.
* Interiors are lit by cabin lamps (`Prop::glow`, a branch in `asset.frag`): 1.0 with power, 0.06 dark. The sun and sky do not reach through the hull.
* Damage is drawn with the engine's own boxes (`Vessel::marks`): a dark hole through the plating, inside and out, scorch, a pale patch after repair, venting air while the room holds pressure, and a red lamp on a failed part.

**Hierarchical LOD and compartment streaming** (`Vessel::pieces`):
* Portal visibility from the eye's room (doors by their state) chooses the rooms drawn, and `select_lod` chooses the exterior: the whole-ship stand-in, sector stand-ins or sector plating.
* Pieces within 30 m of the eye, by their own boxes, are *required*. The bench waits for them before each picture.
* The ship and the person are drawn at the same interpolated moment (`Sim::blend`, `frame_between`). Otherwise the eye is 130 m out of an orbiting ship for a frame.
* Capital counts:

  | Distance | Pieces | Sets |
  |---|---|---|
  | 6 km | 2 (the stand-in) | 2 |
  | 2 km | 13 | 10 |
  | 700 m | 35 | 14 |
  | 250 m | 40 | 21 |
  | From the fore corridor | 324–343 | 108–118 |

**Captures and measurements** (`yd --validate --craft-bench DIR`, RX 9070 XT, RADV, 1600×900):
* Every ship is placed through the same path as play (`CraftPlay`, `Sim`, the asset stream) and taken through these scenes:
  * exterior near and far (capital: 6000/2000/700/250 m)
  * boarding through an exterior door, the airlock, walking the deck for 2 s
  * sleep in a bed, the helm view
  * maintenance (a part switched off and on), a hit through the structure (inside and outside), repair (inside and outside)
  * flight or a burn, landing (the last 8 m onto the springs: planet for aircraft and hybrid, moon for the tug)
  * jump spool and arrival (outside and at the helm)
  * a walkthrough along the length at eye height, then round the outside, closing from 3× to 0.6× its length
* The capital runs twice: with the normal 256 texture-set slots, and with 64 (`Assets::limit_sets`) for descriptor pressure.
* Results go to `DIR/craft_bench.jsonl`. Each scene records:
  * timing: frame, CPU (thread time) and GPU percentiles, and the GPU passes (terrain, flora compute, flora, water, assets)
  * drawing: draws, calls, triangles, pieces (and required), rooms, sets
  * memory and streaming: resident and retiring MiB, device memory, streaming latency
  * the instrument readings
* The aircraft fixture has no damage region, so its damage and repair are not pictured. The flight instruments are ImGui and are not in the offscreen pictures; their readings are in the JSON.

| run | assets / disk | frame p50 / p95 / p99 / max (ms) | CPU p50 / p99 | GPU p50 / p99 | peak resident | device (start → peak) | peak sets | peak draws | latency p50 / p95 / max (n) |
|---|---|---|---|---|---|---|---|---|---|
| test_aircraft | 12 / 4.6 MiB | 3.48 / 8.60 / 10.28 / 13.3 | 2.60 / 4.22 | 3.46 / 9.78 | 4.5 MiB | 1364 → 1452 MiB | 10 of 256 | 12 | 16 / 23 / 23 (10) |
| test_tug | 33 / 15.0 MiB | 2.87 / 4.76 / 6.26 / 9.5 | 2.60 / 4.00 | 2.45 / 5.12 | 18.9 MiB | 1364 → 1453 MiB | 30 of 256 | 19 | 18 / 2009 / 2562 (59) |
| bench_hybrid_40 | 46 / 14.3 MiB | 2.87 / 6.73 / 8.75 / 14.2 | 2.05 / 3.73 | 2.22 / 8.48 | 15.9 MiB | 1364 → 1453 MiB | 38 of 256 | 46 | 23 / 26 / 26 (38) |
| bench_capital_400 | 206 / 63.1 MiB | 1.84 / 3.56 / 5.12 / 10.9 | 0.39 / 2.04 | 1.56 / 4.66 | 31.6 MiB | 1364 → 1453 MiB | 73 of 256 | 106 | 383 / 3487 / 44492 (424) |
| bench_capital_400_cap64 | 206 / 63.1 MiB | 1.84 / 3.59 / 4.52 / 10.3 | 0.37 / 2.15 | 1.52 / 4.60 | 29.1 MiB | 1364 → 1453 MiB | 64 of 64 | 106 | 416 / 3472 / 44502 (489) |

| run | walkthrough frames | frame p50 / p95 / p99 / max | CPU p50 / p99 / max | GPU p50 / p99 / max | sets taken / given back |
|---|---|---|---|---|---|
| test_aircraft | 1200 | 3.07 / 3.58 / 3.73 / 4.9 | 2.58 / 3.04 / 4.17 | 3.05 / 3.58 / 3.60 | 10 / 1 |
| test_tug | 1200 | 1.48 / 3.76 / 4.02 / 5.4 | 0.28 / 0.54 / 0.96 | 1.47 / 3.78 / 4.86 | 59 / 29 |
| bench_hybrid_40 | 1200 | 1.02 / 1.83 / 2.03 / 2.5 | 0.25 / 0.44 / 1.14 | 1.01 / 1.98 / 2.61 | 38 / 2 |
| bench_capital_400 | 3600 | 0.91 / 1.63 / 1.77 / 3.9 | 0.44 / 0.67 / 2.77 | 0.90 / 1.76 / 3.64 | 183 / 124 |
| bench_capital_400_cap64 | 3600 | 0.93 / 1.64 / 1.80 / 3.9 | 0.44 / 0.73 / 2.97 | 0.90 / 1.76 / 3.51 | 228 / 169 |

| run | scene | ready ms | frame p99 | GPU p50 | passes p50 terrain/flora-c/flora/water/assets | draws | pieces (req) | rooms | sets | resident | note |
|---|---|---|---|---|---|---|---|---|---|---|---|
| test_aircraft | exterior | 433 | 8.45 | 5.60 | 2.71/0.50/0.56/0.00/0.07 | 8 | 10 (10) | 0 | 8 | 3.6 | on the planet, in air |
| test_aircraft | exterior_far | 307 | 8.70 | 6.89 | 4.11/0.22/0.59/0.00/0.02 | 8 | 10 (0) | 0 | 8 | 3.6 | LOD at distance |
| test_aircraft | boarding | 306 | 5.91 | 5.14 | 3.21/0.21/0.49/0.00/0.19 | 5 | 12 (12) | 1 | 10 | 4.4 | E at canopy: canopy opening (open after 1.4 s) |
| test_aircraft | interior | 3 | 3.62 | 3.15 | 1.11/0.18/0.36/0.00/0.17 | 8 | 12 (12) | 1 | 10 | 4.4 | walked 0.18 m on the deck in 2 s |
| test_aircraft | cockpit | 303 | 3.67 | 3.46 | 1.22/0.24/0.41/0.00/0.28 | 3 | 12 (12) | 1 | 10 | 4.4 | at the helm |
| test_aircraft | flight | 311 | 10.67 | 6.83 | 4.62/0.19/0.62/0.00/0.03 | 9 | 12 (12) | 1 | 9 | 4.3 | takeoff on the wings, throttle full |
| test_aircraft | flight_cockpit | 302 | 2.90 | 1.83 | 0.68/0.13/0.02/0.00/0.15 | 3 | 12 (12) | 1 | 9 | 4.3 | at the helm in climb |
| test_aircraft | landing | 303 | 6.88 | 2.98 | 1.50/0.13/0.34/0.00/0.03 | 9 | 12 (12) | 1 | 9 | 4.3 | touchdown from 8 m at 2.5 m/s |
| test_tug | exterior | 356 | 9.34 | 3.35 | 2.16/0.00/0.00/0.00/0.08 | 14 | 17 (17) | 0 | 14 | 3.3 | on the moon, vacuum |
| test_tug | exterior_far | 307 | 6.47 | 4.77 | 3.75/0.00/0.00/0.00/0.02 | 11 | 14 (0) | 0 | 14 | 3.3 | LOD at distance |
| test_tug | boarding | 311 | 4.17 | 2.61 | 1.33/0.00/0.00/0.00/0.29 | 15 | 18 (18) | 1 | 16 | 10.8 | E at lock_outer: lock_outer: cycling the airlock (open after 1.4 s) |
| test_tug | airlock | 319 | 4.42 | 2.04 | 0.70/0.00/0.00/0.00/0.40 | 8 | 19 (19) | 4 | 30 | 15.7 | lock_inner: cycling the airlock (lock_outer shutting first); through after 2.9 s |
| test_tug | interior | 6 | 3.07 | 1.88 | 0.59/0.00/0.00/0.00/0.36 | 16 | 19 (19) | 4 | 30 | 16.4 | walked 4.33 m on the deck in 2 s |
| test_tug | sleep | 305 | 3.01 | 1.97 | 0.64/0.00/0.00/0.00/0.40 | 5 | 19 (19) | 4 | 17 | 6.1 | slept 8 h (ship clock 8 h on) |
| test_tug | cockpit | 303 | 4.34 | 3.46 | 2.27/0.00/0.00/0.00/0.09 | 2 | 19 (19) | 4 | 17 | 6.1 | at the helm |
| test_tug | maintenance | 4 | 3.68 | 1.81 | 0.61/0.00/0.00/0.00/0.27 | 8 | 19 (19) | 4 | 17 | 6.1 | reactor switched off; reactor switched on |
| test_tug | damage_inside | 7 | 3.66 | 1.84 | 0.61/0.00/0.00/0.00/0.29 | 8 | 20 (20) | 4 | 18 | 6.2 | hit engine_room_port: through the structure, hole 2.3400 m2, 2 parts, 3 lines |
| test_tug | damage_outside | 315 | 4.72 | 2.64 | 1.43/0.00/0.00/0.00/0.20 | 14 | 17 (17) | 0 | 30 | 15.7 | hit engine_room_port: through the structure, hole 2.3400 m2, 2 parts, 3 lines |
| test_tug | repair_inside | 4 | 3.61 | 1.94 | 0.75/0.00/0.00/0.00/0.25 | 6 | 10 (10) | 1 | 30 | 15.7 | engine_room_port: breach patched; engine_room_port: 3 connections restored (45 min of work |
| test_tug | repair_outside | 4 | 3.62 | 2.56 | 1.44/0.00/0.00/0.00/0.11 | 14 | 17 (17) | 0 | 28 | 14.9 | engine_room_port: breach patched; engine_room_port: 3 connections restored (45 min of work |
| test_tug | landing | 304 | 4.32 | 3.58 | 2.59/0.00/0.00/0.00/0.06 | 14 | 17 (17) | 0 | 23 | 12.9 | moon touchdown from 8 m at 1.5 m/s |
| test_tug | burn | 16 | 1.18 | 0.87 | 0.04/0.00/0.00/0.00/0.04 | 14 | 17 (17) | 0 | 23 | 12.9 | in orbit: main engine at 60%, wheels pitching |
| test_tug | jump_spool | 1 | 1.58 | 1.24 | 0.02/0.00/0.00/0.00/0.06 | 14 | 17 (17) | 0 | 14 | 9.7 | jump drive spooling |
| test_tug | jump_arrival | 76 | 7.49 | 4.84 | 2.44/0.00/0.00/0.00/0.05 | 14 | 17 (17) | 0 | 14 | 3.6 | ARRIVED after 21.9 s of real time, now over Planet |
| test_tug | jump_arrival_cockpit | 302 | 4.57 | 4.11 | 2.54/0.00/0.00/0.00/0.09 | 2 | 11 (11) | 3 | 23 | 6.9 | ARRIVED after 21.9 s of real time, now over Planet |
| bench_hybrid_40 | exterior | 429 | 7.29 | 5.48 | 2.71/0.43/0.47/0.00/0.10 | 14 | 20 (0) | 0 | 14 | 5.0 | on the planet, in air |
| bench_hybrid_40 | exterior_far | 102 | 11.26 | 8.66 | 5.80/0.50/0.46/0.00/0.02 | 12 | 19 (0) | 0 | 15 | 5.4 | LOD at distance |
| bench_hybrid_40 | boarding | 305 | 9.32 | 4.03 | 1.49/0.24/0.21/0.00/0.84 | 35 | 72 (55) | 10 | 38 | 12.5 | E at ramp: ramp opening (open after 1.4 s) |
| bench_hybrid_40 | interior | 72 | 2.91 | 2.52 | 0.60/0.51/0.03/0.00/0.46 | 10 | 72 (72) | 10 | 38 | 15.1 | walked 6.02 m on the deck in 2 s |
| bench_hybrid_40 | sleep | 20 | 4.54 | 2.43 | 0.61/0.24/0.09/0.00/0.55 | 9 | 72 (72) | 10 | 36 | 15.3 | slept 8 h (ship clock 8 h on) |
| bench_hybrid_40 | cockpit | 304 | 3.70 | 2.04 | 0.61/0.24/0.03/0.00/0.24 | 3 | 72 (66) | 10 | 36 | 12.7 | at the helm |
| bench_hybrid_40 | maintenance | 9 | 4.55 | 2.21 | 0.62/0.21/0.03/0.00/0.40 | 10 | 72 (72) | 10 | 36 | 14.6 | reactor_b switched off; reactor_b switched on |
| bench_hybrid_40 | damage_inside | 4 | 3.49 | 2.31 | 0.62/0.21/0.04/0.00/0.44 | 10 | 72 (72) | 10 | 36 | 14.6 | hit engine_room_starboard: through the structure, hole 2.3400 m2, 1 parts, 1 lines |
| bench_hybrid_40 | damage_outside | 304 | 4.09 | 3.27 | 1.00/0.21/0.14/0.00/0.55 | 35 | 72 (71) | 10 | 36 | 14.6 | hit engine_room_starboard: through the structure, hole 2.3400 m2, 1 parts, 1 lines |
| bench_hybrid_40 | repair_inside | 305 | 3.50 | 2.36 | 0.62/0.21/0.04/0.00/0.51 | 10 | 72 (72) | 10 | 36 | 14.0 | engine_room_starboard: breach patched; engine_room_starboard: 1 connections restored (25 m |
| bench_hybrid_40 | repair_outside | 304 | 4.32 | 3.27 | 1.00/0.21/0.14/0.00/0.55 | 35 | 72 (71) | 10 | 36 | 14.0 | engine_room_starboard: breach patched; engine_room_starboard: 1 connections restored (25 m |
| bench_hybrid_40 | flight | 308 | 10.12 | 6.25 | 3.24/0.23/1.28/0.00/0.08 | 35 | 72 (0) | 10 | 36 | 12.4 | takeoff on the wings, throttle full |
| bench_hybrid_40 | flight_cockpit | 305 | 3.35 | 1.73 | 0.35/0.19/0.01/0.00/0.35 | 3 | 72 (66) | 10 | 36 | 11.2 | at the helm in climb |
| bench_hybrid_40 | landing | 304 | 11.09 | 4.51 | 2.54/0.17/0.33/0.00/0.07 | 36 | 72 (0) | 10 | 36 | 11.2 | touchdown from 8 m at 2.5 m/s |
| bench_hybrid_40 | burn | 27 | 2.66 | 2.02 | 0.89/0.00/0.00/0.00/0.03 | 35 | 72 (0) | 10 | 36 | 11.2 | in orbit: main engine at 60%, wheels pitching |
| bench_hybrid_40 | jump_spool | 1 | 2.69 | 1.69 | 0.70/0.00/0.00/0.00/0.03 | 35 | 72 (0) | 10 | 36 | 9.8 | jump drive spooling |
| bench_hybrid_40 | jump_arrival | 66 | 3.25 | 0.90 | 0.06/0.00/0.00/0.00/0.05 | 36 | 72 (1) | 10 | 36 | 10.5 | ARRIVED after 22.0 s of real time, now over Moon |
| bench_hybrid_40 | jump_arrival_cockpit | 306 | 3.18 | 1.36 | 0.12/0.00/0.00/0.00/0.34 | 3 | 72 (66) | 10 | 36 | 11.8 | ARRIVED after 22.0 s of real time, now over Moon |
| bench_capital_400 | exterior_6000m | 81 | 9.75 | 3.25 | 1.20/0.00/0.00/0.00/0.01 | 2 | 2 (0) | 0 | 2 | 0.8 | in orbit, vacuum |
| bench_capital_400 | exterior_2000m | 8 | 4.11 | 3.22 | 1.56/0.00/0.00/0.00/0.01 | 10 | 13 (0) | 0 | 10 | 1.3 | in orbit, vacuum |
| bench_capital_400 | exterior_700m | 12 | 4.70 | 3.19 | 1.51/0.00/0.00/0.00/0.02 | 11 | 35 (0) | 0 | 14 | 5.5 | in orbit, vacuum |
| bench_capital_400 | exterior_250m | 16 | 4.16 | 3.18 | 1.50/0.00/0.00/0.00/0.05 | 16 | 40 (0) | 0 | 21 | 9.6 | in orbit, vacuum |
| bench_capital_400 | boarding | 304 | 3.64 | 3.27 | 1.09/0.00/0.00/0.00/0.67 | 5 | 41 (3) | 1 | 23 | 10.1 | E at lock_fore_outer: lock_fore_outer: cycling the airlock (open after 1.4 s) |
| bench_capital_400 | airlock | 37 | 10.92 | 1.34 | 0.04/0.00/0.00/0.00/0.42 | 86 | 265 (69) | 88 | 61 | 23.9 | lock_fore_inner: cycling the airlock (lock_fore_outer shutting first); through after 2.9 s |
| bench_capital_400 | interior | 2 | 1.44 | 1.36 | 0.02/0.00/0.00/0.00/0.47 | 18 | 265 (100) | 88 | 57 | 23.0 | walked 6.02 m on the deck in 2 s |
| bench_capital_400 | sleep | 64 | 5.12 | 1.34 | 0.03/0.00/0.00/0.00/0.30 | 7 | 214 (37) | 70 | 39 | 13.6 | slept 8 h (ship clock 8 h on) |
| bench_capital_400 | cockpit | 307 | 3.50 | 1.90 | 0.31/0.00/0.00/0.00/0.41 | 7 | 239 (42) | 75 | 39 | 14.5 | at the helm |
| bench_capital_400 | maintenance | 23 | 6.73 | 1.30 | 0.03/0.00/0.00/0.00/0.38 | 59 | 192 (99) | 67 | 60 | 21.8 | in engine_port |
| bench_capital_400 | damage_inside | 2 | 2.59 | 1.40 | 0.03/0.00/0.00/0.00/0.42 | 59 | 192 (99) | 67 | 60 | 21.8 | hit engine_port_outboard: through the structure, hole 9.3400 m2, 0 parts, 0 lines |
| bench_capital_400 | damage_outside | 15 | 3.85 | 1.35 | 0.01/0.00/0.00/0.00/0.17 | 11 | 40 (4) | 0 | 73 | 29.4 | hit engine_port_outboard: through the structure, hole 9.3400 m2, 0 parts, 0 lines |
| bench_capital_400 | repair_inside | 56 | 5.92 | 1.62 | 0.18/0.00/0.00/0.00/0.40 | 59 | 192 (99) | 67 | 42 | 14.4 | engine_port_outboard: breach patched (15 min of work) |
| bench_capital_400 | repair_outside | 11 | 4.01 | 1.81 | 0.47/0.00/0.00/0.00/0.13 | 11 | 40 (4) | 0 | 56 | 21.9 | engine_port_outboard: breach patched (15 min of work) |
| bench_capital_400 | burn | 4 | 2.18 | 0.92 | 0.00/0.00/0.00/0.00/0.04 | 15 | 40 (0) | 0 | 56 | 21.9 | in orbit: main engine at 60%, wheels pitching |
| bench_capital_400 | jump_spool | 2 | 2.27 | 0.91 | 0.00/0.00/0.00/0.00/0.04 | 15 | 40 (0) | 0 | 56 | 21.9 | jump drive spooling |
| bench_capital_400 | jump_arrival | 67 | 3.39 | 1.03 | 0.07/0.00/0.00/0.00/0.04 | 16 | 38 (0) | 0 | 15 | 7.6 | ARRIVED after 22.0 s of real time, now over Moon |
| bench_capital_400 | jump_arrival_cockpit | 311 | 5.59 | 1.77 | 0.48/0.00/0.00/0.00/0.43 | 7 | 239 (42) | 75 | 46 | 19.4 | ARRIVED after 22.0 s of real time, now over Moon |
| bench_capital_400_cap64 | exterior_6000m | 81 | 9.87 | 3.24 | 1.25/0.00/0.00/0.00/0.01 | 2 | 2 (0) | 0 | 2 | 0.8 | in orbit, vacuum |
| bench_capital_400_cap64 | exterior_2000m | 7 | 3.74 | 3.21 | 1.54/0.00/0.00/0.00/0.01 | 10 | 13 (0) | 0 | 10 | 1.3 | in orbit, vacuum |
| bench_capital_400_cap64 | exterior_700m | 15 | 4.43 | 3.19 | 1.51/0.00/0.00/0.00/0.02 | 11 | 35 (0) | 0 | 14 | 5.5 | in orbit, vacuum |
| bench_capital_400_cap64 | exterior_250m | 16 | 4.25 | 3.21 | 1.52/0.00/0.00/0.00/0.05 | 16 | 40 (0) | 0 | 21 | 9.6 | in orbit, vacuum |
| bench_capital_400_cap64 | boarding | 304 | 3.85 | 3.28 | 1.09/0.00/0.00/0.00/0.68 | 5 | 41 (3) | 1 | 23 | 10.1 | E at lock_fore_outer: lock_fore_outer: cycling the airlock (open after 1.4 s) |
| bench_capital_400_cap64 | airlock | 39 | 10.33 | 1.36 | 0.04/0.00/0.00/0.00/0.42 | 86 | 265 (69) | 88 | 61 | 23.9 | lock_fore_inner: cycling the airlock (lock_fore_outer shutting first); through after 2.9 s |
| bench_capital_400_cap64 | interior | 2 | 1.43 | 1.36 | 0.02/0.00/0.00/0.00/0.48 | 18 | 265 (100) | 88 | 57 | 23.0 | walked 6.02 m on the deck in 2 s |
| bench_capital_400_cap64 | sleep | 60 | 4.98 | 1.34 | 0.03/0.00/0.00/0.00/0.30 | 7 | 214 (37) | 70 | 39 | 13.6 | slept 8 h (ship clock 8 h on) |
| bench_capital_400_cap64 | cockpit | 308 | 3.65 | 1.90 | 0.31/0.00/0.00/0.00/0.41 | 7 | 239 (42) | 75 | 39 | 14.5 | at the helm |
| bench_capital_400_cap64 | maintenance | 24 | 6.23 | 1.29 | 0.03/0.00/0.00/0.00/0.37 | 59 | 192 (99) | 67 | 60 | 21.8 | in engine_port |
| bench_capital_400_cap64 | damage_inside | 2 | 2.56 | 1.40 | 0.03/0.00/0.00/0.00/0.42 | 59 | 192 (99) | 67 | 60 | 21.8 | hit engine_port_outboard: through the structure, hole 9.3400 m2, 0 parts, 0 lines |
| bench_capital_400_cap64 | damage_outside | 15 | 3.18 | 1.03 | 0.01/0.00/0.00/0.00/0.13 | 11 | 40 (4) | 0 | 64 | 26.0 | hit engine_port_outboard: through the structure, hole 9.3400 m2, 0 parts, 0 lines |
| bench_capital_400_cap64 | repair_inside | 56 | 6.44 | 1.63 | 0.20/0.00/0.00/0.00/0.41 | 59 | 192 (99) | 67 | 42 | 14.4 | engine_port_outboard: breach patched (15 min of work) |
| bench_capital_400_cap64 | repair_outside | 11 | 4.01 | 1.81 | 0.47/0.00/0.00/0.00/0.13 | 11 | 40 (4) | 0 | 56 | 21.9 | engine_port_outboard: breach patched (15 min of work) |
| bench_capital_400_cap64 | burn | 4 | 1.76 | 0.92 | 0.00/0.00/0.00/0.00/0.04 | 15 | 40 (0) | 0 | 56 | 21.9 | in orbit: main engine at 60%, wheels pitching |
| bench_capital_400_cap64 | jump_spool | 2 | 1.82 | 0.91 | 0.00/0.00/0.00/0.00/0.04 | 15 | 40 (0) | 0 | 56 | 21.9 | jump drive spooling |
| bench_capital_400_cap64 | jump_arrival | 68 | 3.50 | 1.05 | 0.07/0.00/0.00/0.00/0.04 | 16 | 38 (0) | 0 | 15 | 7.6 | ARRIVED after 22.0 s of real time, now over Moon |
| bench_capital_400_cap64 | jump_arrival_cockpit | 311 | 4.88 | 1.77 | 0.48/0.00/0.00/0.00/0.43 | 7 | 239 (42) | 75 | 46 | 19.4 | ARRIVED after 22.0 s of real time, now over Moon |

Pictures (a selection), the full JSON and the log: [evidence/spacecraft-sdk-bench](evidence/spacecraft-sdk-bench/). Regenerate them with `./build/yd --validate --craft-bench build/craft-bench`.

What the numbers say:
* **Readiness.** Every required piece was drawable within 433 ms of a new scene (most within 310 ms), in every scene and both capital runs. No scene ended with a required piece missing. 0 validation messages.
* **Frame time.** The capital costs less per frame than the small ships, because its interior views are portal-limited and its exterior is stand-ins. The aircraft's 3 ms walkthrough is dominated by terrain and flora in open air.
* **Texture-set pressure at capital scale.** Up to 73 of 256 slots are used at once. With 64 slots the stream recycles (228 taken, 169 given back in the walkthrough), and frame tails and readiness are unchanged.
* **VRAM** grows by about 89 MiB of device memory over the empty renderer for every ship, the same for all sizes. Ship assets resident peak at 4.5 / 19 / 16 / 32 MiB.
* **Streaming latency**, from first asked to drawable as the game sees it:
  * p50 is tens of milliseconds for the small ships and about 0.4 s for the capital.
  * The long p95 and max (seconds) are pieces asked for while out of view or far away, which the stream rightly serves last. They are not required pieces.

Not done or limited (open):
* Docking, and the ship's own exterior seen through a cockpit window (the shell window shows the world but not your own hull).
* Production art, collision with ecology trees (the SDK ship ignores them; they are drawn only), and more than one SDK ship at once.
* An in-window live play session was not recorded. The bench drives the same code paths offscreen, and the game build runs the same `CraftPlay`.

## Stabilization pass (2026-12-17)

* **Vegetation collision.** `src/vegetation.*` (CPU, no Vulkan) finds the trees that `shaders/flora.comp` draws, from the same inputs:
  * the cell hash;
  * cover, slope and scars at the finest terrain patch;
  * the soil's productivity;
  * the ecology's edits.

  `Vessel` makes trunks solid against the hull boxes (structure and large outside parts) with a stiff spring and damper. A trunk pushed past its bending strength (40 MPa wood, test preset) is felled through `Ecology::disturb`, so it is also gone from the picture and from the ecology save. Leaves and shrubs give way. Spawning looks for a spot with no trunk inside the hull and clears its own spot only if none is found within about 200 m.
  * CPU (vessel_test):
    * 91 trees within 40 m of a temperate wood, found in 3.9 ms (0.13 ms from the cache);
    * a fresh finder gives the same trees;
    * a felled tree is gone;
    * the light aircraft under 35 % throttle is held by a trunk, at 2.0 m and 0 m/s;
    * the 94 t hybrid at 25 m/s fells two trees.
  * GPU parity (the bench reads back the plants the card drew; `Flora::readable`, bench only): 11 of 11 drawn trees within 45 m matched the CPU to 0.000 m with the same height and kind, and 5 of 5 CPU trees in view were drawn.
  * Exact agreement holds on the finest patches, within about 60 m of the camera. Further off, trees drawn on coarser, changing-over patches can shift.
* **Cavity/AO NaN on large surfaces.** In `asset/yda/bake.py`, once a voxel was a third of the AO reach or coarser (meshes over about 44 m), the march ran backwards. AO then exceeded 1, and the grime layer's `(1-ao)**power` went NaN.
  * The reach is now at least 3 voxels, and visibility is clamped. `material.Ctx` clamps AO to 0..1.
  * Meshes up to about 44 m bake exactly as before (`asset/tests/test_bake.py`).
  * The benchmark dressing's "no grime over 30 m" workaround is removed, and all 297 benchmark assets build and validate with grime.
* **Streaming under sudden views.** `Prop::hold` keeps an asset on the card at the LOD its distance asks for, without drawing it or casting its shadow. While the eye is within 1.5 km of a ship, `Vessel::pieces` holds every piece not on screen.
  * `--craft-bench` adds three passes:
    * 200 random cuts inside and outside (two frames each);
    * a run down the length inside at 15 m/s;
    * a pass along the hull outside at six lengths in two s, which is 1.2 km/s past the capital.
  * Each pass, the walkthrough and the summary record the frames in which a required piece (visible, within 30 m) could not be drawn.
  * Aircraft: 0 such frames in all three passes.
* **test_aircraft damage.** Two regions, `tank_bay` and `engine_bay`, with light test layers and the shared test catalog. A region with no room has no breach: its hole is the lost structure layer (`damage_view`), and `patch` mends it.
  * Outside, `reach` now finds hull-mounted parts and damage looked at, while a door one stands at still comes first. E, R and K work from the ground.
  * CPU: a 25 MJ hit opens 0.88 m² and bursts the feed; patching and reconnecting from the ground takes 25 min of ship time.
  * The bench services the aircraft from the ground (maintenance, damage and repair scenes).

Not re-run in this pass: the validated five-run bench, and the bench with the aircraft serviced from the ground (stopped before it finished). The aircraft tree, parity and stress numbers above come from an unvalidated aircraft-only run made before that change. CTest 45/45 passed after all changes.

## Articulated assets (MSF-33 P1, 2026-12-17)

Reusable SDK features for production assets whose meshes move. Fixture `craft/ships/test_articulated.ship.json`, test `craft_articulation` (`tests/articulation_test.cpp`). The generated MSF-33 is checked by `msf33_definition`.

**Flight-control joints.** A joint may carry `control` (`pitch`, `roll`, `yaw` or `flap`) and `gain` (joint units per unit command, signed).
* Each step, `Systems` commands it to `rest + gain × command` within its limits (`control_target`). It moves through its drive like any joint: a hydraulic surface without pressure does not move (JOINT_STUCK); a manual one is a mechanical linkage.
* Flight takes a lifting surface's deflection from its pose when the surface sits on such a joint (`controlled()`), and adds no `control_deg` on top. What is drawn is what flies.
* In level flight a pose-deflected aileron gives the tag-deflected one's roll torque within 0.1 %. The test bound is 3 %.

Definition checks:
* CONTROL_GAIN (error): no gain.
* CONTROL_SURFACE (warning): the joint moves no lifting surface.
* CONTROL_SURFACE_TAG (error): a surface on a control joint keeps its own control tag, so it would deflect twice.
* CONTROL_SENSE (error): +1 command turns the ship the wrong way in forward flight. The check recomputes the torque from the posed normals: pitch must raise the nose, roll must roll right, yaw must turn the nose right, flap must add lift. It catches a flipped aileron or rudder gain (test and MSF-33 trial).

**Joint-bound meshes.** `assets[].joint` names the joint a mesh follows. The mesh is authored at the joint's rest, with its origin at `assets[].at`. `Vessel::pieces` poses the dressing file `<asset id>.yda` by that joint, for drawn and held pieces. The definition is the one source of hinge lines, limits and gains; `hinges.json` is retired. An opening's `joint` already maps its open share onto the joint, so a canopy mesh bound to the canopy opening's joint opens and shuts with it.

**Landing gear on its posed wheels.** `Vessel` builds its ground contacts every step:
* the structure's lowest box corners, as before;
* the wheel of every landing-gear leg that is down and locked (joint within 0.5° or 5 mm of rest) and not destroyed, at its posed place (`part_pose` of the component's bottom centre).
* Wheels push with the type's `spring_n_m` and `damping_n_s_m` over `travel_m`, then with the structure's stiff spring as a hard stop.
* A leg that is moving, failed or unlocked carries nothing, so a retracted or collapsed ship rests on its belly.
* `set_down` places the lowest contact on the ground.

Gear control:
* `Vessel::gear(down)` commands every leg's joint to rest (down) or to its far limit (up) through the leg's actuator.
* Gear up is refused with weight on the wheels (`WEIGHT_ON_WHEELS`).
* `gear_down()` reads the saved joint targets.
* `Readings::gear` gives each leg's down share, locked, moving and stuck flags, compression, travel and load, plus `weight_on_wheels`.
* In play, L at the helm toggles the gear.

CPU evidence (`craft_articulation`, 26 checks):
* The fixture's ailerons reach 4.5° in 0.1 s and ±15° at their stops, then return to neutral.
* Dropped from 1 m it stands on three locked legs carrying 48 kN, its weight, with 0.06–0.14 m compression.
* Gear up is refused on the ground. It retracts in the air within 4 s. With the gear up it settles on its belly.
* A failed nose actuator leaves the nose up and stuck while the mains lock down.

**Ship catalog in play.** `CraftPlay::catalog()` lists the four benchmark vessels, then every other ship with a built dressing folder. Its definition comes from `<dressing>/<id>.ship.json` if generated there, or else `craft/ships/<id>.ship.json`. The info panel offers each one (ground, orbit, resume), saves are by ship id, and `--craft-bench` runs catalog ships beyond the four as aircraft (`--craft-only ID`).

**Dependent joints (P2).** A joint may carry `follows: {joint, schedule: [[leader, own], ...], tolerance}` (gear doors, canopy latches).
* Its target is the schedule read at where its leader is about to be: piecewise linear, clamped, with leader values increasing over the leader's whole range.
* Each step the leader moves only once every follower stands within `tolerance` of the schedule at that next value. The default tolerance is 2° or 0.01 m. So a door opens before its leg leaves the bay, and a latch clears before the canopy lifts, without any timers.
* A follower that cannot get there (failed or unpowered drive, blocked) holds its leader and raises JOINT_WAIT naming it. `Readings::gear` then reports the leg stuck, with `why` and `doors`, the least open share of its dependents.
* `rest` stays the authored pose. `fresh()` starts each follower at its schedule, so a door that is open with the gear down starts open. `command_joint` refuses a follower (FOLLOWS). A follower may itself lead.
* Leaders bound to openings (a canopy) wait the same way.
* Definition checks:
  * FOLLOW_SCHEDULE: under two points, not increasing, short of the leader's limits, or own values outside its own limits;
  * FOLLOW_CYCLE;
  * FOLLOW_DRIVEN: a follower with a flight control or an opening.

**Glazed openings (P2).** `openings[].glazed: true` marks an opening the eye sees through when shut, such as a canopy or a window. `visible()` passes through it, so from a sealed cockpit the exterior, the canopy and its glazing are still drawn. Air and people still do not pass, and pressure and the EQUALIZE interlock are unchanged. Glass itself is an asset whose recipe says `"surface": {"kind": "glazing"}` (AssetAuthoring.md, Recipes). It is drawn in its own blended pass after the opaque scene.

**Inceptors (P3).** A joint with `input` (pitch, roll, yaw, flap, throttle or gear) is a cockpit control under the pilot's hand: a stick, pedals, a throttle or a gear selector.
* Each step, Systems puts it at `rest + gain × command`, clamped, at once. The command is:
  * the hand (`Controls::hand`, set by Vessel from `helm.stick` before rate damping), so the stick shows what the pilot holds, not the augmented command;
  * the surface command when no hand is given;
  * the throttle, 0..1;
  * the gear selection, 1 when any leg's commanded target is away from its rest.
* Inceptors move nothing else, and `command_joint` refuses one (INPUT).
* Inceptors nest like any joint: a stick's roll joint on its pitch joint.
* Author the mesh in its rest pose. A throttle that rests at idle is drawn at idle.
* A handle linked to a mechanism, such as a canopy release, is a dependent joint (`follows`) instead, so it shows the mechanism, not a command.
* Definition checks:
  * INPUT_DRIVEN: an inceptor with a control, leader, actuator or opening;
  * INPUT_GAIN;
  * INPUT_SURFACE: an inceptor carrying a lifting surface, where a control belongs.
* `rest` defaults to the lower limit, as for every joint, so a centred stick needs `"rest": 0`.

**Rooms of several pieces (P3).** `dressing.json` `rooms` may name a list of files per compartment, for example a fixed cockpit, its glass and its moving controls. Each piece is drawn with the room, lit by its lamps, posed by its `assets[].joint` and held like the room. A single file still works.

**Inspecting a ship in the engine.** `./build/yd --craft-inspect DIR --craft-only ID [--validate]` parks one catalog ship on the clearest of 40 open places near the transit district and pictures it with the real renderer:
* from round about and below;
* gear bays and doors;
* the canopy shut, unlatching and open, worked by E as a player would, twice where the pressure interlock asks;
* the helm view with the canopy open and shut;
* the gear retracting at 600 m.

Each picture's line in `DIR/craft_inspect.jsonl` gives frames, card times, draws (glazed ones apart), triangles, residency, every non-control joint's value and Vulkan validation messages. It does no take-off search: use `--craft-bench` for flight.

CPU evidence (`craft_articulation` 35 checks; `msf33_definition` 24, the generated ship among them):
* A door following the fixture's nose leg is open before the leg has moved 2.5° and stays open, within its tolerance, while the leg swings.
* It shuts once the leg is stowed.
* With its actuator failed, the leg stays in its bay with JOINT_WAIT. Repaired, the leg comes down.
* On the MSF-33: parked doors are open; 6 s after gear up every leg is stowed and every door shut. The canopy latches clear within its first 0.75° and are engaged once it is shut. The shut glazed canopy shows the outside from the cockpit.

Not yet:
* Strut compression is not drawn: the gear mesh is one piece.
* Aerodynamic hinge moments on actuators.
* Brakes and steering: wheels roll lengthwise only while the throttle is open, as before.
* Inceptors take the pilot's command only. Trim positions, force feel and a throttle held where it was left are not modelled.
* Door and latch actuators are manual linkages. Powered hydraulic or electric drives come with the systems work (P5).
* Glazing is one sheet per asset, sorted only by pass. Overlapping panes are not depth-sorted against each other.

## Cockpit panels (MSF-33 P4/P5, 2026-12-17)

What a pilot operates and reads, as definition data checked like the rest of the ship (`src/craft/panel.{h,cpp}`).
It is reusable by any ship; fixture `craft/ships/test_panel.ship.json`, tests `craft_panel`, `cockpit_displays`, `msf33_systems`.

**Definition.**
* `controls[]`: each has an id, a kind and a touch sphere `at`/`reach`, in a `compartment`.
  * Kinds: toggle, guarded, rotary, button, breaker, lever.
  * Fields: `positions`, `initial` and `momentary` (buttons by default).
  * `enable` is an expression. It gates only moves away from the initial position, so a part can always be switched off.
  * `effects[]` with a `when` position list:
    * `part`: the component is on only while every owning effect holds (a switch in series with its breaker);
    * `switch`: a systems switch;
    * `procedure`: a momentary press starts it, or stops it while it runs;
    * `command`: `flap` or `assist`, read through `Vessel::commanded`.
* `indicators[]`: lamps with `when` and `power` expressions.
* `displays[]`: kinds mfd, hud and panel. Each has a centre with right/up half extents, `pixels`, `power`, `pages` and a `page_control`.
* `procedures[]`: steps with `text`, an optional `control`/`position`, and `needs`, `done` and `wait_s`.
* Joints can `shows` a control's position (`id` or `id.guard`): value = rest + gain × position.
* Joints can `reads` a gauge: `value` expression, increasing `scale` (value to degrees or metres), `power`, `off` and `rate` (slew).
* Codes: PANEL_EXPR, PANEL_REF, PANEL_POSITION and PANEL_OWNER (a panel-posed joint cannot also be driven), plus FOLLOW_SCHEDULE.

**Expressions.**
* `|` of `&` terms; each term is `[!]name[:subject][op number]`.
* Component values: on, powered, working, level, temp, fill, condition, output, draw, generated.
* Room values: pressure, room_temp, o2, co2.
* Other subjects: joint, open/shut, control/guard, switch, alert (a count by code), running/done (procedures).
* Ship values: generated_w, demand_w, served_w, battery_w, battery, alerts, time, clock_s, clock_m.
* Flight values from the game's last step (`craft::Flight`): airspeed, altitude, clearance, vertical_speed, heading, pitch, roll, aoa, g, q, mass, thrust, propellant, outside_pa, speed, seated, weight_on_wheels.

**State.** `ydship-state/1` gains `controls` (positions and guards), written only when non-empty, so ships without a panel save byte-identically.

**Procedures.** An assisted run (`Panel::run`):
* skips steps already done;
* waits for each step's needs, and fails after `wait_s` with "<text>: <term> not met";
* operates the step's control, at most one every `pace_s` (0.6 s);
* waits for `done`, failing with "... not reached";
* reports "<name> complete".

A step also counts as done when a later step on the same control is done and that later step was reached (the step before it is done too). For example, "APU start" is satisfied by "APU off" once the generators are on, but not by a cold APU that is merely off. `Vessel::ready()` runs `startup` to the end: the game uses it for an orbit spawn and the benches, and a ground spawn stays cold and dark.

**Systems changes that came with it.**
* Thrusters gain `idle_share` (once lit, they run at this level with the throttle closed) and `start_s`.
* An engine with an idle draws its full `power_w` (the starter) until lit, then only `idle_w`. Once lit it needs no power to keep running.
* Reactors gain `driven_by` (a thruster): a shaft generator giving output × min(1, level / idle_share), with no fuel of its own.
* `Snapshot::Part::generated_w`.
* `Systems::set_fill` (refuel, tests).

**In the game (not ImGui).**
* `src/cockpit_displays.{h,cpp}` paints display pages on the CPU from the ship's state, the panel and the last Flight.
  * Pages: flight, engine, systems, checklist, nav, alerts.
  * `hud` is conformal: the horizon, pitch ladder, flight-path marker and boresight are projected from the design eye (the helm seat's eyes) through the combiner plane.
* `src/screens.{h,cpp}` (shaders `screen.vert/frag`) copies the pictures into a 2048×1024 sRGB atlas of 512² tiles, only when they change. It draws them as emissive quads on their surfaces in the opaque pass. Screens cover what is behind them; the combiner only adds light (alpha 0).
* Lit lamps are thin emissive boxes on their lens (`Thing::Lamp`).
* Pages repaint at 20 Hz in play. The benches repaint by simulated time.
* At the helm of a ship with a panel the ImGui overlay shows only the crosshair, the mouse stick's ring, the control hint and the keys.
* Controls: E / Shift+E on foot, click / right-click while seated (`CraftPlay::click`).
* Shared meshes: the dressing's `instances` (`{asset id: {file, room}}`) draw one file at many `assets[].at/rot`, each posed by its own joint (switch levers, guards, knobs, caps, breakers, needles).
