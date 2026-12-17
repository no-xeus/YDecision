# MSF-33 reference study (draft)
A bespoke native SDK mesh study reconstructed from the supplied three-view concept, not a production or canon design. Reference image intentionally not committed. Confirm concept rights before distribution. All dimensions and runtime parameters are provisional; no real aerospace performance claims.

## Geometry
18 m nose-to-tail, 14.1 m span (measured on the reference top view: 474 px span on 607 px length, 0.78), single seat. Ship axes x right, y up, -z forward. The supplied aircraft's clipped outer wing leading edges generally sweep aft, despite the earlier forward-sweep direction for another aircraft. A deep blended body between faceted trapezoid nacelles with blunt, swept intakes, a dorsal fairing behind the canopy, inward-canted fins and three gear legs are separate editable constructions. No downloaded model or textures. The dark canopy is deliberately open-framed; the native asset material path does not provide verified transparent glazing. The cockpit has actual mesh switches, pedals, seat, HUD frame and three static display housings. These are geometry studies, not operational switches or state displays.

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

Continue with:

```sh
cmake --build build -j12 && python3 -B tools/build_msf33.py --views --check-fit
./build/yd --validate --craft-bench DIR --craft-only msf33_study
```
