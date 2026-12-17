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

Continue with (P3, the production cockpit):

```sh
cmake --build build -j12 && python3 -B tools/build_msf33.py --views --close-ups --check-fit
./build/yd --validate --craft-inspect build/inspect --craft-only msf33_study
```
