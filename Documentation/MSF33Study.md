# MSF-33 reference study (draft)
A bespoke native SDK mesh study reconstructed from the supplied three-view concept, not a production or canon design. Reference image intentionally not committed. Confirm concept rights before distribution. All dimensions and runtime parameters are provisional; no real aerospace performance claims.

## Geometry
18 m nose-to-tail, 14.1 m span (the reference plan-view ratio is approximately 0.78), single seat. Ship axes x right, y up, -z forward. The supplied aircraft's clipped outer wing leading edges generally sweep aft, despite the earlier forward-sweep direction for another aircraft. Twin outboard aft nacelles, narrow dorsal spine, broad blended chines, inward-canted fins and three gear legs are separate editable constructions. No downloaded model or textures. The dark canopy is deliberately open-framed; the native asset material path does not provide verified transparent glazing. The cockpit has actual mesh switches, pedals, seat, HUD frame and three static display housings. These are geometry studies, not operational switches or state displays.

## Build and inspect

```sh
cmake -S . -B build
cmake --build build --target yd-craft
python3 -B tools/build_msf33.py --views --check-fit
```

The wrapper uses the tracked ship JSON as a template. It generates native recipes, a packaged ship definition, compiler collision, and dressing in `build/assets/craft/msf33_study/`. Use the generated definition with `yd-craft inspect` or `yd-craft validate`. The original exterior recipe is the baseline. The new shell comes from `tools/msf33/airframe.py` and `recipes.py`. Use `--texture-max 1024` for a higher-resolution bake and `--reference top=PATH.png --reference-span METRES` to overlay a local crop.

## Checkpoint · 2026-12-17

The 512 px package validates all 12 assets and the generated ship definition without warnings. The CPU sheets show the parked and retracted craft from eight angles, with a separate side view of the compiler collision. Exported bounds with gear down are 14.10 m wide × 4.31 m high × 17.85 m long.

The nose gear folds aft through 98° and the two mains fold forward through 87°. The wheel bottoms align at y = −1.780 m. Blender checked 275 sampled poses against the exported fixed mesh. At full stow the minimum measured vertical clearance was 48 mm for the nose and 41 mm for the mains. The cockpit mesh clears the exterior pieces at rest. The compiler uses approximate collision boxes and the game still uses structural ground contacts.

CMake built successfully. CTest passed 43 tests in the initial run. The two LeakSanitizer tests passed when rerun outside the sandbox with their fixtures. Vulkan and runtime performance were unmeasured. The original three-view sheet was unavailable for comparison.

Next SDK gates are posed wheel contact, gear doors, control-surface and canopy binding, glazing, live cockpit instrumentation and startup, then selector and flight checks. Hinge-local exterior meshes have authored pivots in `hinges.json` and are displayed at rest by the dressing index.
