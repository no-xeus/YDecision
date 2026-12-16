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
