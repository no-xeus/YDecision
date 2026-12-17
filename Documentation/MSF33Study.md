# MSF-33 reference study (draft)
A bespoke native SDK mesh study reconstructed from the supplied three-view concept, not a production or canon design. Reference image intentionally not committed. Confirm concept rights before distribution. All dimensions and runtime parameters are provisional; no real aerospace performance claims.

## Geometry
18 m nose-to-tail, 14.1 m span (measured on the reference top view: 474 px span on 607 px length, 0.78), single seat. Ship axes x right, y up, -z forward. The supplied aircraft's clipped outer wing leading edges generally sweep aft, despite the earlier forward-sweep direction for another aircraft. A deep blended body between faceted trapezoid nacelles with blunt, swept intakes, a dorsal fairing behind the canopy, inward-canted fins and three gear legs are separate editable constructions. No downloaded model or textures. Since P2 the canopy and windscreen are glazed with native see-through assets. The cockpit has actual mesh switches, pedals, seat, HUD frame and three static display housings. These are geometry studies, not operational switches or state displays (P3 and P4).

## Build and inspect

```sh
cmake -S . -B build
cmake --build build --target yd-craft
python3 -B tools/build_msf33.py --views --check-fit
# with the local reference sheet cut and overlaid (cyan outline = reference silhouette), 1024 px tiles:
python3 -B tools/build_msf33.py --views --view-size 1024 --view-list front,top,left \
  --reference-sheet Spacecraft/References/msf33_threeview.png
```

The wrapper uses the tracked ship JSON as a template. It generates native recipes, a packaged ship definition, compiler collision, and dressing in `build/assets/craft/msf33_study/`. Use the generated definition with `yd-craft inspect` or `yd-craft validate`. The original exterior recipe is the baseline. The new shell comes from `tools/msf33/airframe.py` and `recipes.py`. Use `--texture-max 1024` for a higher-resolution bake. `--reference VIEW=PNG@METRES` overlays any local crop at its own span (`tools/msf33/reference.py` cuts the supplied sheet this way into `build/assets/craft/msf33_reference/`).

## Checkpoint 1 · 2026-12-17 (304db80, before the reference)

The 512 px package validates all 12 assets and the generated ship definition without warnings. The CPU sheets show the parked and retracted craft from eight angles, with a separate side view of the compiler collision. Exported bounds with gear down are 14.10 m wide × 4.31 m high × 17.85 m long.

The nose gear folds aft through 98° and the two mains fold forward through 87°. The wheel bottoms align at y = −1.780 m. Blender checked 275 sampled poses against the exported fixed mesh. At full stow the minimum measured vertical clearance was 48 mm for the nose and 41 mm for the mains. The cockpit mesh clears the exterior pieces at rest. The compiler uses approximate collision boxes and the game still uses structural ground contacts.

CMake built successfully. CTest passed 43 tests in the initial run. The two LeakSanitizer tests passed when rerun outside the sandbox with their fixtures. Vulkan and runtime performance were unmeasured. The original three-view sheet was unavailable for comparison.

Next SDK gates were posed wheel contact, gear doors, control-surface and canopy binding, glazing, live cockpit instrumentation and startup, then selector and flight checks. (P1 below replaced the old `hinges.json` with SDK joints.)

## P0 · reference match · 2026-12-17

The three-view arrived during this session. It is stored only as `Spacecraft/References/msf33_threeview.png` (ignored by git; not committed, not bundled). Overlays that contain it stay in the build tree.

How it was measured:
* The sheet draws each view at its own scale (span 532 px in the front view, 474 px in the top view). So `yd-asset views` now takes a span per picture (`VIEW=PNG@METRES`). It also outlines the reference silhouette in cyan over the model, so oversize parts show (`asset/tests/test_views.py`).
* Top and side views are treated as orthographic. The front view is a slight perspective from above, because the upper fuselage is visible. It was used for lateral positions only.

| Feature | Before | Reference | Now |
|---|---|---|---|
| Span / length | 14.1 / 17.85 m | 14.1 / 18.1 m | 14.1 / 17.85 m (kept) |
| Nose leg (wheel z) | −6.9, under the radome | about −3.45, under the canopy's aft end | −3.15 (0.3 m aft so its swing clears the seat box) |
| Main legs (x, wheel z) | ±2.63, 2.65, in the nacelles | about ±1.6, 2.5, between fuselage and nacelle | ±1.70, 2.50, in the body |
| Body between nacelles | thin chines, 0.30 m thick at x 1.7 | one deep blended mass, flat beneath | 1.13 m thick at x 1.7 (`BLEND`, `DEEP_*`) |
| Forebody belly | −0.76 | about −0.9 | −0.88 |
| Behind the canopy | spine at about 1.0 m | dorsal fairing at about 1.35 m | about 1.3 m |
| Nacelles | round pods with pointed noses | faceted inverted trapezoids, blunt intakes | trapezoids with chamfers, round only at the nozzle; dark intake face and lip; outer intake edge swept in plan |
| Wing leading edge | swept aft from the root | inner part almost unswept, clipped tip diagonal | inner 1.08→1.13 m to x 5.75, then the tip diagonal to 2.43 m; the control-surface hinge line stays straight (`hinge_frac`) |
| Fins (root / tip x, tip chord) | 3.02 / 1.86, 1.14 m | inboard, larger tip chord further aft | 2.80 / 1.78, 6.22–7.70 m (1.48 m) |

Gear re-validated (Blender, 275 poses, against the exported fixed skin):
* The nose leg clears at 99 poses. Its bay is deep, with 0.471 m stowed vertical clearance.
* The mains clear at 88 poses each, with 0.038 m clearance (before: 0.041 m in the nacelles).
* Wheel bottoms are at y −1.780 m. The cockpit clears the shell at rest.

Validation and tests:
* All 12 assets PASS. The definition and compiler report 0 warnings.
* Exported bounds are 14.10 × 4.39 × 17.85 m with gear down, 3.68 m high with gear up.
* CTest 45/45.
* Evidence (CPU, no reference): `Documentation/evidence/msf33/p0_parked_cpu.png` and `p0_retracted_cpu.png`.

Still different from the reference:
* The canopy has no glazing, so its bubble is missing from the silhouette. That is P2.
* The fin trailing edge is not kinked.
* The intake is a flat face, not a slanted caret.
* There are no panel details or markings yet.
* The nacelles and body read correctly in plan and side view. The faceting of the fuselage itself, the diamond chines seen in the reference front view, is still smooth.

## P1 · articulated assets · 2026-12-17

The SDK features are described in [SpacecraftSDK.md](SpacecraftSDK.md), under "Articulated assets". What they do on the MSF-33:

* **Hinges in the definition.** `tools/msf33/controls.py` turns every hinge-local mesh into an SDK joint with an asset bound to it. These are 2 flaps, 2 ailerons, 2 rudders, 2 pitch surfaces and the canopy, which is bound to the canopy opening and opens 42°. `hinges.json` is retired.
* **Control surfaces.** Each flap, aileron, rudder and pitch surface is its own lifting component on its joint. Gains are signed from how each trailing edge moves:
  * roll ±16°, pitch ±20°, yaw ±22°, flap 30° (provisional);
  * CONTROL_SENSE passes on all 8 joints;
  * a deliberately flipped aileron or rudder gain is refused.
* **Ground contact on the wheels.** The aircraft stands on its three posed, locked wheels: nose 12.3 kN, mains 26.8 and 25.9 kN, 0.05–0.09 m compression. Gear up is refused on the ground, and in the air every leg folds within 6 s. Both are checked by the `msf33_definition` CTest, which uses `build_msf33.py --definition-only` and refuses any warning.
* **Balance.** With the gear placed as in the reference, the propellant tanks at z 4.12 had put the centre of mass at the main wheels (tail-sitting). The tanks now sit in the deep body at x ±0.9, z 0.3.
* **In play.** The ship selector lists the MSF-33 once its package is built, and L at the helm works the gear.
* **Tests.** CTest 47/47.
* **Not yet:**
  * Vulkan captures: a `--craft-bench --craft-only msf33_study` run timed out after 15 min without output, possibly searching for a clear 2 km run for the 14.1 m span; a rerun was stopped for low memory;
  * drawn strut compression;
  * gear doors;
  * canopy glazing.

## P2 · doors, canopy assembly, glazing · 2026-12-17

The SDK features are described in [SpacecraftSDK.md](SpacecraftSDK.md) "Articulated assets" (dependent joints, glazed openings, `--craft-inspect`) and in [AssetAuthoring.md](AssetAuthoring.md) Recipes (`surface` glazing). On the MSF-33:

* **Bay wells** (`tools/msf33/doors.py`, in the fixed shell). Thin walls stand on the hull's inner face just inside each cutout, with a roof over the stowed leg, in pale bay primer with wheel grime.
  * The nose well's roof slopes with the stowed leg.
  * Its front is a low shelf under the cockpit floor (y −0.47), whose underside reaches z −3.30. Its full-height bulkhead stands at z −3.285.
* **Gear doors.** There are two nose doors, split on the centreline and hinged on the outer edges (88°), and one door per main bay, hinged outboard (95°).
  * Each door is cut from the body's own surface: flush, with a 6 mm gap and a 10 mm panel. Two spars, three ribs and three hinge knuckles sit on its inner face. The mains stow only 38 mm above the skin, so the panel and its stiffeners take 22 mm.
  * Each door is an SDK joint following its leg: open while the leg is down, open within the leg's first 2° when lowering, shut in its last 2° after retraction. Linkages run at 70°/s (provisional).
  * The actuators stand outboard of the well walls; the SDK sweep check had found them in the legs' path inside the bays.
* **Canopy assembly** (`tools/msf33/canopy.py`).
  * Frame (as before) and glazing: canopy and windscreen sheets set into the frame members, opacity 0.10.
  * Seals: rubber lips on both sills, and strips under the canopy rails that meet them.
  * Hinge: knuckles on the aft bow, fixed lugs on the dorsal fairing.
  * Latches: a latch on each sill, a shaft with two hooks over pins on the rail. The hooks are sized to the rail's inner face, which widens aft, and are kept outboard of the side consoles at x 0.79.
  * Each latch follows the canopy hinge and clears within its first 1°, so a jammed latch keeps the canopy shut.
  * The canopy opening is `glazed`, so a seated pilot keeps the canopy, nose and outside drawn. It seals, so opening it against a pressure difference asks for a second E (EQUALIZE). The engine run below saw this at one site: 102 kPa inside against 76 kPa outside.
* **Moved for clearance.** The nose leg is 0.06 m further aft (wheel z −3.09) and the nose bay 0.14 m longer aft (to z −1.62), so the strut clears the new bulkhead and the stowed wheel stays in the well. The brace's top is 0.07 m further aft.

Gear re-validated (Blender, against the exported fixed skin with the wells, and against each leg's doors posed by their schedule at every sampled angle):

| Leg | Fold | Poses | Stowed vertical clearance | Doors | Nearest door vertex |
|---|---|---|---|---|---|
| Nose | 98° aft | 99 | 0.504 m | 2, clear at every pose | 0.259 m |
| Port main | 87° forward | 88 | 0.038 m | 1, clear | 0.082 m |
| Starboard main | 87° forward | 88 | 0.038 m | 1, clear | 0.073 m |

* Wheel bottoms are at y −1.780 m.
* The cockpit clears the shell, wells, canopy, latches, doors and control surfaces at rest.
* The nearest-vertex distance is an upper bound on the gap. The BVH overlap test is the pass criterion.

Validation and tests:
* The package has 20 assets, all validating, with 18 joints. The definition and compiler report 0 errors and 0 warnings.
* Warnings: OPEN_EDGES on the two glazing sheets, which are open surfaces by design; LOD_CHAIN on the 88-triangle latches; MANIFOLD 1e-5 on the shell.
* Triangles per LOD: shell 104,200 / 52,099 / 26,050; canopy 1,816; each door 432; glazing 810 and 414; latches 88.
* CTest 47/47. That includes `craft_articulation` (35 checks), `msf33_definition` (24) and `asset_py`, which has new `test_surface` and a glazing case in `test_views`.

Rendered evidence (Vulkan, `./build/yd --validate --size 1600x900 --craft-inspect build/inspect_p2 --craft-only msf33_study`, RADV, 0 validation messages):
* Pictures: `Documentation/evidence/msf33/p2/p2_engine_sheet.png` (16 views) and full-width `p2_canopy_shut.png`, `p2_nose_bay.png`, `p2_gear_doors_shutting.png`, `p2_helm_shut.png`.
* Numbers per view: `p2_craft_inspect.jsonl`.
* CPU close-ups: `p2_parked_nose_bay_cpu.png`, `p2_parked_main_bay_cpu.png`, `p2_canopy_open_canopy_cpu.png`, `p2_retracted_cpu.png`.

Measured in that run, single samples on this machine:
* Card time p50 is 2.5–7.8 ms a view: about 31k triangles in 20–21 draws outside, 107–116k in close views.
* Two glazed draws whenever glazing is in view.
* 16.2 MiB of asset residency.
* The joint log confirms the sequencing in the engine. 0.35 s after E the latch is at 15.8° and the canopy still at 0°. 3.0 s after gear up the main leg is at 85.3° and its door at 69.3° and shutting. At 6 s the leg is stowed (87°) and the door at 0°.

Seen in the captures, still to fix:
* **Helm view (P3).** The seated eye looks straight into the top of the display housings, so the view over the nose is blocked. The eye point, seat height and coaming need the production cockpit.
* **Capture placement.** The low main-bay camera is screened by grass and a shrub. The two last gear-up frames show the airframe nosing over: it was dropped at 600 m with no airspeed. Gear-up pictures belong in a flight run (P6).
* **Glazing limits.** No refraction and no coloured transmission. Panes are not depth-sorted against each other, which suits this canopy, where they do not overlap in view.
* **Mechanisms.** Door and latch drives are manual linkages until the systems work (P5). The gear mesh is still the eight-sided study strut and wheel.

## P3 · production cockpit · 2026-12-17

Commit 20accb2 on `asset/msf33-reference-study`. P2 was 8ae89d5; P1 6854261; P0 f1cb6fa. Nothing is merged into `engine`.

The cockpit is generated by `tools/msf33/cockpit.py`. It replaces the P0 geometry study, but the checked-in `asset/recipes/ships/msf33_cockpit.json` stays as a record and supplies only its provenance. The theme is an older airframe's analog cockpit with retrofitted augmented-reality avionics.

**Laid out from one design eye.** The eye is at (0, 0.93, −3.98), with a 1.8 m pilot (estimate):
* The seat component sits where the SDK's seat formula puts the eye on that point (`seat_at()`, checked by the layout test). The seat moved 3 cm up and 3 cm aft.
* The panel moved from 0.81 m ahead of the eye to 0.70 m, tilted back 12°.
* The coaming is under the over-nose sightline: the coaming edge is 18.2° below the horizontal, the nose line 17.4°. The nose shows over the coaming, where before the eye looked into the display housings.
* The interaction metadata is `msf33_cockpit.controls.json` (ydcockpit/1) in the package. It lists the eye, sightline, pilot and 68 controls, each with kind, place, touch radius and reach from the shoulder.

**What is in it.**

Original aircraft:
* A grey-green tub: floor with heel mats; sidewalls with frames, a longeron and quilted insulation in the footwell.
* Pedal and rear bulkheads cut to the hull section.
* Black anti-glare coaming with a rubber lip.
* A black instrument panel with a raised lip.
* 13 analog gauges: bezels, faces, 12 graduations, needles (two on altimeter, clock and propellant), hubs and corner screws, each under its own glass. They are attitude, heading, airspeed, vertical speed, altitude, accelerometer, two thrust, two temperature, hydraulic, propellant and clock.
* Master warning and caution, six annunciator lamps, and three gear lamps over a gear handle running in a slotted plate.
* Two side consoles with eight fastened panels each, titled and laid out by system (`CONSOLE_LAYOUT`):
  * port: engine start, propellant, throttle quadrant, flight control, RCS, lights, comms;
  * starboard: electrical, distribution, computer, cooling, environment, two breaker panels, startup.
* Toggles, guarded red toggles, rotaries with pointers, push buttons, lamps, breakers and placards.
* A bucket seat: frames, rails and rollers on the rear bulkhead, survival-kit pan, cushions, headrest, height actuator, side handles, five-point harness and an oxygen hose.
* An original avionics box and a fastened service panel.

Retrofit:
* Two 0.18 m multifunction displays on adapter plates bolted over former gauge cut-outs, with 20 bezel keys and two rockers each.
* An AR head-up unit clamped to the coaming: projector, lens, posts, frame and a glazed combiner.
* A flight computer, and lighter looms with connectors run on the surface beside the original wiring.

**Moving controls are SDK inceptors.** Six recipes are authored about their pivots and bound to joints:

| Control | Joint | Input | Travel |
|---|---|---|---|
| Stick | `stick_pitch`, carrying `stick_roll` | pitch, roll | ±12° each |
| Pedals | `pedal_port`, `pedal_starboard` | yaw | ±11° |
| Throttle | `throttle_lever` | throttle | 20° aft at idle to 20° forward at full |
| Gear handle | `gear_selector` | gear selection | 38° up |
| Canopy release lever | `canopy_release` | follows `canopy_hinge`, like the latches | 50° up in the canopy's first 1° |

* Each joint shows the pilot's hand at once, not the assisted surface command.
* Hands off, the stick and pedals centre and the throttle returns to idle. With no pilot, `Controls` is empty.
* The throttle is authored at idle, its rest pose.
* The fixed tub, its gauge and combiner glass, and the six controls are drawn as the cockpit room. The dressing now allows a list of files per room.

**Clearances (Blender, every baked mesh).**
* Each control was swept through the corners and middles of its range against the fixed cockpit: 25 stick poses (both axes together) and 5 for each other control.
* Sixteen moving exterior pieces (canopy, latches, gear doors, control surfaces) were swept through their ranges against the fixed cockpit.
* At rest, the cockpit and its glass clear the shell, wells, canopy, latches, doors and surfaces.
* Five contacts the check found were fixed:
  * The stick hit the seat cushion at full aft and the lower gauges at full forward. It moved to z −4.515 with ±12° travel.
  * The throttle, authored upright, turned 62° to full. It is now authored at idle with a 40° throw.
  * The gear lever passed through a solid plate. It now runs in a slot between two rails.
  * The canopy's lower aft corners swing forward and down to y 0.35–0.55 behind the seat as it opens. The rear bulkhead steps under that, and its equipment moved inboard and down.
  * The latch arms swing inboard over the sill. The tub sidewall now stops at y 0.06 under the latches.
* Gear re-validated, unchanged from P2: nose 99 poses and mains 88, wheels at y −1.780 m, stowed clearance 0.504 / 0.038 m.

**Reach** (from the nearer shoulder, estimate, enforced by `msf33_cockpit_layout`):

| Controls | Measured | Limit |
|---|---|---|
| Throttle | 0.50 m | 0.60 |
| Breakers | 0.51–0.55 | 0.70 |
| Stick grip | 0.70, at the limit | 0.70 |
| Console switches | 0.44–0.81 | 0.82 |
| Gear handle | 0.78 | 0.80 |
| Panel master buttons and display keys | up to 0.84 | 0.87 |

The front console panels and the main panel need the arm extended. That is plausible for a harnessed pilot with the inertia reel free, but it is not measured against a body.

**Assets.**
* The fixed cockpit is 40,432 / 20,216 / 13,148 triangles on a 2048 trim sheet at 420 px/m (2.4 mm a texel), 19.5 MiB. Its one warning is MANIFOLD 3e-5.
* Cockpit glass: 1,468 triangles, glazing.
* The six controls: 104–552 triangles each, 512 px/m, all pass.
* The package now has 27 assets and 25 joints. The definition reports 0 errors and 0 warnings.

**Tests.** CTest 48/48, including:
* new `msf33_cockpit_layout`: sightline, reach, panel instruments apart, console controls on their panels, unique ids, seat on the design eye;
* `craft_articulation` with a new inceptor section: hand not augmented command, surface command without a hand, gear selector, INPUT, INPUT_GAIN, INPUT_DRIVEN, INPUT_SURFACE;
* `msf33_definition`: all six MSF-33 inceptors show the hand and the gear selection.

**Engine evidence.** `./build/yd --validate --size 1600x900 --craft-inspect build/inspect_p3 --craft-only msf33_study`, RADV, 0 validation messages. Pictures are in `Documentation/evidence/msf33/p3/`:
* `p3_engine_sheet.png` (12 views);
* `p3_helm_shut.png` (pilot's view over the nose);
* `p3_cockpit_panel.png`, `p3_cockpit_port.png`;
* `p3_cockpit_inputs_pair.png` (stick back and left, throttle full; then hands off);
* `p3_cockpit_gear_up.png` (gear handle up in flight);
* `p3_parked_cockpit_cpu.png`;
* `p3_cockpit_controls.json`, `p3_craft_inspect.jsonl`.

Measured in that run, single samples:
* Cockpit views take 2.2–4.6 ms on the card at about 150k triangles, against 5.3–6.5 ms outside at 44k. Outside time is dominated by the terrain and grass in view.
* Asset residency rises from 17.2 to 41 MiB once the cockpit is streamed.
* The joint log shows the engine posing the inceptors truthfully:
  * inputs: stick 12° / −12°, pedals ±11°, throttle −20° (full);
  * hands off: 0, 0, 20 (idle);
  * gear selector −38° with the gear up;
  * release lever 15.8° while the canopy unlatches, 0 once shut.

Still to do or seen in the captures:
* **Displays and HUD (P4).** The MFD faces, gauges, lamps and HUD are unpowered geometry. Needles stand at their authored angles, and lamps are coloured but unlit.
* **Switches (P4 and P5).** Console switches are not yet interactive. Their ids, places and touch radii are in the metadata for P4.
* **Coaming shape.** Its front reads as a flat slab from the seat. A curved glare shield is a P7 refinement.
* **Third-person pilot.** No seated body is drawn, so posture against the stick, pedals and harness is not checked against a figure (Clothing.md pose diagnostics apply once one is).

Next, P4 (interactive controls and truthful instruments). Nothing of it is started.
* Drive the needles, lamps and gear lamps from `Vessel::Readings`, posed as joints or shader parameters, not ImGui.
* Draw the two MFDs and the head-up symbology on their physical surfaces (`mfd_*_face`, the combiner).
* Make the console switches in `msf33_cockpit.controls.json` usable with E, by touch radius and ray.
* Then P5: the systems and the startup and shutdown sequence behind those switches.

Reproduce the package, its checks and the engine evidence with:

```sh
cmake --build build -j12 && python3 -B tools/build_msf33.py --views --close-ups --check-fit
./build/yd --validate --craft-inspect build/inspect --craft-only msf33_study
```

## P4/P5 · instruments, panel and onboard systems · 2026-12-17

Commits:
* 577b1d7: SDK cockpit panels.
* ca442ad: cockpit displays, panel content, onboard systems.
* The next commit after ca442ad: shared switch pieces, glazed-room lighting, night and orbit captures, evidence.

The SDK contract is in SpacecraftSDK.md, "Cockpit panels". Every value below is provisional (Decisions.md).

**Done.**
* **Systems** (`tools/msf33/systems.py`):
  * Power: battery, APU with its own tank, and two shaft generators driven by the engines.
  * Buses: main, essential and avionics, with 16 breakers.
  * Fuel: boost pumps, cut-off valves and a crossfeed.
  * Hydraulics: one pump for every flight surface and gear leg.
  * Coolant loop to a radiator; air handler and O2 recycler; two reaction wheels; computers, displays and lamps.
  * Validated with 0 errors and 0 warnings, including component overlap and joint sweeps.
* **Panel** (`tools/msf33/panel.py`):
  * About 40 controls on their consoles: toggles, guarded switches, rotaries, buttons, levers and breakers. Each has a touch sphere and a power owner.
  * 24 lamps and annunciators with a lamp test; 16 gauge needles reading truthful state, slewed and dead when unpowered.
  * Two MFDs with four pages each (port: flight, nav, checklist, alerts; starboard: engine, systems, checklist, alerts) and a conformal head-up page.
  * A 23-step start-up (about 73 s assisted) and a 21-step shut-down, runnable by hand or assisted (ASSIST START, guarded MASTER OFF).
* **Moving pieces.** 102 of them are drawn from 9 shared meshes (lever, guard, knob, small knob, three caps, breaker, needles by dial size), each posed by its own joint. They are no longer baked into the console mesh.
* **In the engine, not ImGui:**
  * pages are painted on the CPU into a screen atlas and drawn as emissive surfaces on the MFD faces;
  * the combiner adds light only;
  * lit lamps glow on their lenses;
  * the screens dim automatically with daylight.
  * The cockpit is a glazed room: lit by the sun and sky, with its panel and flood lamps added on top (before this, the whole cabin was lit by lamps alone and looked dark under a sunlit canopy).
* **Interaction.** E / Shift+E on foot, click / right-click seated. An orbit spawn and the benches start the ship through `Vessel::ready`; a ground spawn is cold and dark.

**Validation** (measured). CTest passes 50/50.
* `msf33_systems`:
  * cold and dark; the gear refused on the ground; surfaces dead without hydraulics;
  * the assisted start reaches flight ready, with three displays lit, needles moving and surfaces following the stick;
  * a main bus failure starves the engines (boost pumps unpowered); after repair, start-up is no longer done and it relights;
  * master off and restart;
  * an APU without fuel fails at "APU start" and resumes after refuel;
  * a flat battery fails at "Essential bus on";
  * a manual start on the battery alone is shed (POWER_SHED) and lights with the APU;
  * tanks off flame out; a breaker owns its computer.
* `cockpit_displays`: pages, rotary paging, checklist progress, sky above ground, blank when off.
* `craft_panel`: the SDK contract, 56 checks.
* `msf33_definition`: articulation with the start-up first.

**Engine evidence.** `./build/yd --validate --craft-inspect build/inspect_p4 --craft-only msf33_study`, RADV, **0 validation messages**. Pictures are in `Documentation/evidence/msf33/p4/`:
* `p4_cockpit_unpowered.png`: cold and dark under daylight;
* `p4_cockpit_startup.png`: 14 s in, waiting for the APU;
* `p4_cockpit_powered*.png`: flight ready, both consoles;
* `p4_cockpit_hud.png`;
* `p4_cockpit_mfd_starboard.png`: engine page close up, legible;
* `p4_cockpit_night*.png`: flood lamps, dimmed screens, HUD over the dark;
* `p4_orbit_cockpit.png`: in orbit, VAC mode;
* `p4_craft_inspect.jsonl`.

Card times from this run, single samples on RADV:
* cockpit 2.4–5.1 ms, at 145–149k triangles and 10–27 draws;
* outside 2.5–3.9 ms at 42k triangles;
* residency 43.3 MiB with the cockpit streamed.

These are measurements, not budgets. The screen atlas adds one draw of up to 8 quads and at most 8 tile copies (512² RGBA) a frame, made only when a page changes (20 Hz in play).

**Limitations seen or known.**
* **No sound system.** Procedures and panels produce events (`Vessel::events`), but nothing plays them.
* **Not modelled:** the channel, coolant mode, cabin temperature and meter-select selectors move and pose, but drive nothing.
* The SDK does not pressurise a cabin from a source. Boost pumps have no suction feed (unpowered pumps pass nothing).
* At night the exterior is unlit (no landing or nav light cast). STALL shows on the HUD when the ship is put in the air at zero airspeed, which is truthful.
* The offline `render_views` sheets do not draw dressing `instances`, so switch pieces are missing from the offline views (the engine draws them).
* No seated body in third person.
* The HUD symbology is thin at this capture size. The boresight and flight-path marker are small, and a velocity marker is only drawn above 5 m/s.

**Continuation (P6, P7).**
1. P6 route (not yet verified: the first run on 2026-12-17 was stopped by the host for low memory after more than 10 minutes, with no scenes written; close other programs or run it alone). `./build/yd --validate --craft-bench build/bench_msf33 --craft-only msf33_study` runs the catalog ship as an aircraft: placed, started via `ready()`, boarded, flown, both camera views. Then extend `craft_bench` with: a cold ground start by hand from the panel; canopy, board and seat; climb out to vacuum; return, land, shut down and exit. Record FPS/TPS pictures at each stage.
2. P7: production PBR materials (panel paint, worn metal, rubber, glass); daylight, hangar, night and orbit lighting captures; LOD and texture budgets, draw calls, VRAM, CPU/GPU frame times, load and incremental compile times. Keep measurements apart from estimates.
3. Draw dressing instances in `tools/msf33/render_views` (or the shared renderer) so the offline sheets show the switch pieces.

Reproduce:

```sh
cmake --build build -j12 && python3 -B tools/build_msf33.py && (cd build && ctest)
./build/yd --validate --craft-inspect build/inspect_p4 --craft-only msf33_study
```
