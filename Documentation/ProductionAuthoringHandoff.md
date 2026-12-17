# Production Authoring SDK: handoff

Branch `feature/production-authoring`, worktree `~/.config/.YD-author`. Based on `origin/asset/msf33-reference-study`
(f6fb93f) with `origin/feature/planet-authoring` merged (documents only; AGENTS.md keeps both handoff sections). Not
merged into `engine`. The main checkout, the `.YD-msf33` worktree (with its uncommitted `src/main.cpp` bench changes) and
every other worktree were left untouched.

## PA0 audit (2026-12-17)

* `origin/engine` (925783b) already contains asset-authoring and spacecraft-sdk; msf33 is engine + 13 commits;
  planet-authoring is 3 documentation commits on an older base. The local main checkout is 68 commits behind
  `origin/engine` and carries uncommitted character work.
* The asset pipeline (`asset/yda`) already had imports, a content-addressed stage cache, assemblies, class budgets,
  glazing, validation and Blender booleans/bakes. The SDK extends it; no second compiler or format.
* Blender 5.0.0 with the upstream MCP add-on 2.9 and server 2.6.7 (user-level config unpinned; see BlenderIntegration.md).

## Validation (2026-12-18)

| Check | Result |
|---|---|
| CMake Release build | OK |
| CTest | 50/50 passed (20 s) |
| Python asset tests | 84 + 3 new modules: library 13, workspace 4 (2 need Blender, ran), reference 3, catalog 2: all pass |
| MSF-33 package build (`tools/build_msf33.py`) | 44 assets, 0 errors, 0 warnings (before any SDK change; unchanged by it) |
| Fixture workspace, live and headless | pod 0 non-manifold, 0 inconsistent edges; hatch closed, consistent, 6 mm thick, 4 mm gap all round, no intersections |
| Seated figure | eye exactly at the design eye (0, 0.93, −3.98); arm 0.262 + 0.267 m, wrist reach limit 0.526 m (≈0.60 m to a grip) |
| Vulkan, Benchmark B board | 18 assets drawable after 2 frames, 0 validation messages, 20.5 MiB resident (radv) |

Vulkan, art and performance are reported separately: the Vulkan run is functional evidence only; no art result is accepted.

## Benchmarks

**B · materials: ran; not visually accepted.** `python3 -B tools/production_authoring/material_board.py [--engine]`
builds 18 swatches (coating, exposed metal, rubber, woven fabric, insulation, glazing × procedural, imported, imported +
layers) into `build/benchmarks/materials/` with CPU boards, close-ups, 12 cm macros and the Vulkan assembly capture.
Findings:
1. Imported scans clearly beat the procedural presets on brushed metal, rubber and linen (visible structure in the
   macros); the procedural fabric and insulation have no weave at all.
2. Layers over imported scans barely show on metal and coating at these scales; the coating's edge wear draws as a bright
   rim line, not wear.
3. Quilting from two crossed `height` groove layers renders in Vulkan as bold diagonal stripes, not quilted cells: wrong
   tool for quilting (needs a cell or pillow height pattern).
4. The CPU sheet uses vertex normals only (no normal maps) and caps textures at 512 px, so relief cannot be judged there;
   the Vulkan assembly camera is fixed and too far for gate E.
5. Metal009's colour map (0.29 linear) fails `METAL_ALBEDO`; scaled 1.85 in the recipe, recorded. Metal027 is metallic in
   the scan and was used as paint with `metal: 0`.
6. `yd-asset assemble` rebuilt the hero swatches at 2048 px (289 MiB of files): benchmark-only cost, pass a texture cap.

**A · MSF-33 nose and canopy, C · cockpit section with the seated figure, D · cross-domain asset: not started.**
Known input for C: the measured body reaches about 0.60 m to a grip from the shoulder; MSF33Study.md P3 estimated
0.70–0.87 m. Expect controls the study placed as reachable to be out of reach; measure before moving anything, and do
not replace working cockpit systems to fix geometry.

## Fixed along the way (existing code)

* `yda/views.py`: a scene whose first drawn mesh is glazing crashed (`at` undefined). Fixed.
* Texture projection: odd-sized source maps crashed the pyramid. Fixed.

## Continue here

1. **Close Vulkan camera for materials** (gate E): add `--asset-assembly-focus X,Y,Z@DIST` (or a camera list in the
   assembly) in `src/main.cpp asset_assembly`; capture each benchmark column at 0.6 m.
2. **Quilting**: add a `height` kind `pillows` (cells with rounded tops, seams between) to `yda/material._layer`; rebuild
   Benchmark B; fix the coating edge wear (narrower, broken by noise); judge from Vulkan pictures, then `workspace review`.
3. **Benchmark A**: `yd-asset workspace create msf33_nose --kind spacecraft`; `reference add` the local three-view
   (`.YD-msf33/Spacecraft/References/msf33_threeview.png`, local only) per view with crops from `tools/msf33/reference.py`;
   annotate nose tip, radome joint, canopy arc start/end, chine line; calibrate from the study's ship coordinates; loft the
   nose, chines, radome, canopy frame and glazing (separate glazing piece) with `ydb.surface.loft`; compare landmarks and
   IoU; capture clay, zebra, silhouettes; build to `.yda` beside, never over, `build/assets/craft/msf33_study/`; compare in
   `./build/yd --craft-inspect`.
4. **Benchmark C**: cockpit section workspace; seat at the design eye; `workspace figure --seated 0,0.93,-3.98 --reach`
   with the stick, throttle, gear handle and switch positions from the MSF-33 definition; place catalogue components
   (`component search`); bind `yd_control` names to the existing control ids. Replace the 10-triangle toggle lever piece
   with modelled geometry under the same id and joint.
5. **Benchmark D**: an industrial doorway (`kind machinery`) using `hatch`, `panel_gap`, `seal` and catalogue fasteners.
6. Point `--by creator` reviews at the creator only; production approval is theirs.

Push: `git push -u origin feature/production-authoring` (the branch was created tracking the msf33 branch; `-u` fixes it).
