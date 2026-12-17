# MSF-33 reference study (draft)
A bespoke native SDK mesh study reconstructed from the supplied three-view concept, not a production or canon design. Reference image intentionally not committed. Confirm concept rights before distribution. All dimensions and runtime parameters are provisional; no real aerospace performance claims.

## Geometry
18 m nose-to-tail, 14.1 m span (the reference plan-view ratio is approximately 0.78), single seat. Ship axes x right, y up, -z forward. The supplied aircraft's clipped outer wing leading edges generally sweep aft, despite the earlier forward-sweep direction for another aircraft. Twin outboard aft nacelles, narrow dorsal spine, broad blended chines, inward-canted fins and three gear legs are separate editable constructions. No downloaded model or textures. The dark canopy is deliberately open-framed; the native asset material path does not provide verified transparent glazing. The cockpit has actual mesh switches, pedals, seat, HUD frame and three static display housings. These are geometry studies, not operational switches or state displays.

## Build
From the repository root on this branch:
```sh
cmake -S . -B build
cmake --build build --target yd-craft
python3 tools/build_msf33.py --texture-max 512
```
For a higher-resolution visual check, rerun with --texture-max 1024 (trim density is a draft).
For the SDK's CPU preview sheet (separate output, no shipping bake):
```sh
asset/yd-asset build asset/recipes/ships/msf33_exterior.json -o build/msf33-preview --texture-max 512 --no-blender
asset/yd-asset build asset/recipes/ships/msf33_cockpit.json -o build/msf33-preview --texture-max 512 --no-blender
build/yd-craft inspect craft/ships/msf33_study.ship.json summary
```
The wrapper uses the SDK compiler and asset builder, produces a ship-local dressing index, replaces the room's generic mesh with the bespoke cockpit and the whole-ship box stand-in with the authored exterior's LOD chain. The existing benchmark fixtures and default engine branch are not changed. Gear is attached to three slider joint definitions; mesh and compiler collision need comparison. The existing playable craft selector is hard-coded to its benchmark list: this draft is not yet a selectable player craft. The flight definition is preliminary; no flight-envelope, cockpit clearance, hydraulic or thermal system validation is claimed. Next acceptance is native build/validate, three-view render, collision inspection, true glazing and live physical instrument binding, then selector/flight test. No build, Vulkan render or CTest was executed in the connector-only authoring environment.

## Checkpoint 2026-12-17 (in progress, not accepted)
Done: merged feature/spacecraft-sdk 925783b; fixed COMPONENT_OVERLAP (wing/roll boxes); the definition now validates (3 JOINT_SWEEP warnings: gear retract into tanks/actuator). New SDK tool `asset/yd-asset views FILE.yda[@x,y,z[@rx,ry,rz]]... -o OUT.png` (ortho front/rear/top/bottom/left/right + two 3/4 views, 1 m grid, silhouettes, `--reference VIEW=PNG` overlay). Hull spec key `theta` adds exact sample angles (sharp chines).
Blocker: the build fails at msf33_exterior MANIFOLD (0.0029 > 0.002); the draft is disconnected primitives (cone nose, slab chines, tube canopy rails). The three-view reference is not on this machine: place it locally and pass it with `--reference`.
In progress: `tools/msf33/geom.py`, `tools/msf33/airframe.py` — parametric source (body/radome hull with chines, spine, canopy and nose-gear cutouts; nacelle hulls with main-gear bays; wing with flap/aileron cut-outs and hinge lines; canted fins with rudders; ventral fins; beaver tail with pitch flaps; segmented nozzles; canopy surface, frame bands, glass sheets). Not yet written: the recipe writer (materials, parts, per-piece recipes about hinges), the generated ship definition.
Next, in order: recipe writer → build → `views` iteration; packaging (nose gear aft into bay at z -7.1..-5.5, mains forward into nacelle bays z 1.0..3.0, ground y ≈ -1.78); SDK: gear-leg ground contact from posed landing_gear (vessel.cpp uses structure corners now), follower joints for gear doors, control-surface joints driven by flight controls, per-component dressing assets, glass asset pipeline, cockpit controls schema and Lamp-thing displays (no ImGui), data-driven startup procedure; add msf33 to CraftPlay selector; bench captures.
