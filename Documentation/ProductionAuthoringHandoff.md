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

**B · materials: ran; partly accepted by inspection, not by the creator.**
`python3 -B tools/production_authoring/material_board.py [--engine]` builds 18 swatches (coating, exposed metal, rubber,
woven fabric, insulation, glazing × procedural, imported, imported + layers) into `build/benchmarks/materials/`: CPU
boards, close-ups, 12 cm macros, and Vulkan pictures of each row at 0.78 m and of the imported swatch at 0.24 m
(`engine/assembly_<type>[_near].png`, through the new `--assembly-shot`). Agent inspection of the Vulkan pictures (2026-12-18):

| Type | Procedural | Imported | Imported + layers |
|---|---|---|---|
| Coating | plausible flat dark paint | dark paint with faint scan relief | indistinguishable from imported: the narrowed edge wear no longer shows; first try drew a bright rim line |
| Exposed metal | smooth, reflective, no brushing | reads as brushed steel at 0.24 m | grime smudges visible; scratches not |
| Rubber | flat | granular relief clear at 0.24 m | dust visible |
| Woven fabric | no weave (2 mm grooves below what reads) | linen weave visible; tint is a saturated mid blue | grime faint |
| Insulation | quilted cells read correctly (`pillows`) | plain scan | scan + quilting reads as a quilted blanket |
| Glazing | clear | dust invisible | dust and scratches invisible: glazing shading does not show its texture layers |

Findings that stand: imported scans beat the presets wherever surface structure matters; procedural weave needs real
geometry-scale patterns; glazing weathering needs engine support (texture in the glazing pass) before it can be authored;
edge wear needs tuning per part, not one setting. Two crossed groove layers made stripes, not quilting: replaced with the
new `height` kind `pillows`. Metal009's colour map (0.29 linear) fails `METAL_ALBEDO` and is scaled 1.85 in the recipe;
Metal027 (metallic in the scan) is used as paint with `metal: 0`. The CPU sheet has no normal maps: it is not evidence for
gate E.

**A · MSF-33 forebody: built; visual review required.** Workspace `asset/workspaces/msf33_nose` (nose, chines,
radome, canopy, frame, windscreen and canopy glazing, dorsal transition), beside the study package, which is never written.
Reproduce: `python3 -B tools/production_authoring/msf33_nose.py` (crops the local sheet, registers and calibrates the
side and top references, measures profiles into `references/profiles.json`, traces outlines), then
`asset/yd-asset workspace build msf33_nose`, `... workspace capture msf33_nose --views left,top,front,three_quarter --modes clay,silhouette,zebra`,
`python3 -B tools/production_authoring/compare_forebody.py`, `asset/yd-asset workspace engine msf33_nose --lift 1.3 --shot ...`.

| Region (IoU against the traced reference) | SDK forebody | Study package |
|---|---|---|
| side, forebody to z −1.9 | 0.957 | 0.792 |
| side, nose to z −6.6 | 0.945 | 0.453 |
| side, canopy | 0.917 | 0.878 |
| top, forebody | 0.969 | 0.772 |
| top, nose | 0.908 | 0.702 |

Measured by rasterising each compiled `.yda` into the calibrated view planes (study pieces at their ship placements,
canopy closed). The SDK model is lofted through the reference, so its high score is expected; the value is in what the
comparison says about the study: (1) its nose tip sits about 0.42 m higher than the drawing's once the belly datums
agree; (2) its planform is a fuller ogive, about 0.24 m wider a side on average forward of z −1.9; (3) its canopy is a
close match. Lessons kept in the tools: silhouettes are quantised to one reference pixel (27–29 mm) and must be faired
(Gaussian, σ 0.3 m) before lofting, or zebra shows the steps; the sheet has no vertical datum (the study's belly line is
used, recorded); light glazing in a drawing splits silhouettes (gaps bridged, dips closed); the nose gear joins the belly
(median). Open: chine height is inferred; the side view may show two cockpits (creator to confirm); sections read as
near-planar panels in Vulkan (creator to judge against the faceted design); no panel gap at the radome joint; canopy
frame is plain bars without the study's seals and latches; 36.9 k + 17.4 k triangles for forebody and radome after
densifying.

**C · MSF-33 cockpit section with the seated body: measured; creator decision needed.** Workspace
`asset/workspaces/msf33_cockpit`: the study's compiled cockpit loaded read only as context (`ydb.native`), the shared body
(models/body.mesh, the engine's seated pose), reach bars per control, and the SDK toggle lever.
Reproduce: `python3 -B tools/production_authoring/msf33_cockpit_reach.py` (numpy only, writes `references/reach.json`),
`asset/yd-asset workspace build msf33_cockpit`, `... workspace capture msf33_cockpit --focus 0,0.3,-4.3@2.2`,
`python3 -B tools/production_authoring/msf33_cockpit_variant.py --engine`.

Targets are the study's own: 68 hand targets (59 `controls[].at` from the ship definition, the stick grip at rest and at
its ±12° ends, throttle idle and full, gear handle knob, canopy lever grip) and both pedal treads. Hands reach to a grip
0.07 m past the wrist on a straight arm from a fixed shoulder (harnessed; leaning with the reel free is not modelled).

| | At the design eye | Resting on the seat |
|---|---|---|
| Eye | (0, 0.93, −3.98) | (0, 0.921, −4.269) |
| Body inside the seat back | 0.275 m | 0 |
| Head room under the closed canopy | 0.253 m | 0.255 m |
| Hand targets reached | 13 of 68 | 18 of 68 |
| Stick rest / full forward / full aft | −0.169 / −0.248 / −0.112 m | +0.028 / −0.029 / +0.052 m |
| Throttle idle / full | +0.049 / +0.005 | +0.083 / +0.092 |
| Gear handle, canopy lever | −0.235, −0.089 | −0.006, −0.174 |
| Pedals (hip to ball of foot) | −0.076 | +0.197 |

Findings: the design eye cannot be reached by this body sitting in this seat; the study estimated the shoulder 0.125 m
lower (y 0.57 against the body's 0.695) and allowed 0.70–0.87 m to a grip against the body's 0.60 m, so its layout
check passed controls a person cannot reach; the main panel and forward console stay beyond a straight arm either way;
the engine's seated torso is more upright than the 16° back (touches it at one point). The body's upper arm (0.262 m
joint to joint at 1.80 m stature) looks short against typical proportions; that is the shared body's identity and was
not changed. Nothing in the study, the engine seat eye or the pose was changed: see the PROPOSED row in Decisions.md.

Toggle lever: `toggle_lever` (bat handle, 224/112/56 triangles, PASS) on the study lever's axis, length and pivot,
staged by `msf33_cockpit_variant.py` as `msf33_piece_lever` in `build/workspaces/msf33_cockpit/variant/assets` (links
to `build/assets` except two files). 25 placed levers check out on `sw_<control>` joints (toggle and guarded controls,
pivot at the joint). Vulkan `--craft-inspect` on the variant: 0 validation messages, joint states identical to the P4
evidence in all 35 shared scenes, cockpit scenes +420 to +1,008 triangles and up to one draw, GPU times within single
sample noise (2.23–4.65 ms against 2.28–4.76). At the seated inspection distance it changes 341 pixels of the frame.
The engine's near plane cuts a 5 cm close-up; use `workspace capture --piece` for parts this small.

**D · industrial door, one core in two domains: built and measured; visual review required.** Workspace
`asset/workspaces/industrial_door`: a leaf (pressed panels, lever handle, hinge straps; origin on the hinge axis, joint
`door_hinge`), seal and hinge, shared by two hosts: a `portal` that snaps between workshop wall modules (settlement on a
planet) and a `bulkhead` that closes a hull section (spacecraft). Reproduce: `asset/yd-asset workspace build
industrial_door`, then `python3 -B tools/production_authoring/door_interfaces.py [--engine]`.

| Check (from the compiled files) | Wall line | Hull |
|---|---|---|
| Interface | 1.50 m on the 0.5 m grid, height 3.03 and depth 0.32 as the wall module, sockets level | plate r 1.68 as the ring |
| `yd-asset assemble`, socket to socket | ok | ok |
| Leaf shut closes the opening (its collision hull) | yes | yes |
| Capsule (r 0.3, 1.8 m) with the leaf open 90°: clear width | 0.995 m, 0.198 a side | 0.995 m, 0.198 a side |
| Head room / step over the sill (limit 0.35) | 2.26 m / 0.010 | 2.26 m / 0.260 |

The shared body standing is 1.801 m tall and 0.56 m across without the arms (1.147 m in its arms-out rest pose).
Vulkan: both hosts drawn with 0 validation messages (`build/workspaces/industrial_door/{wall_line,hull}/pictures`).

What D found in the SDK, fixed here: separate solids touching face to face weld into non-manifold edges on export
(`ydb.topo.union`, exact boolean, then a per-face beauty triangulation, then `ydb.topo.canonical`: the multithreaded
exact solver returns the same solid in a different element order and with last-bit coordinate noise, which changed the
exported GLB and the simplified detail levels from run to run); convex decomposition fills a doorway (both hosts) and COLLISION_FIT passed the
bulkhead's single hull over its opening, so recipes gain `collision: {"mode": "proxies"}` (authored boxes and convex
hulls, the existing runtime shapes). Open: the bulkhead reads orange against the grey ring though both use the hull
spec; the panel grooves are faint at 2 m; the hull has no deck (y −1.45 inferred); the leaf is not yet wired as a
ship-definition opening (`Sim::move_doors`), so it does not move in the engine.


## Fixed along the way (existing code)

* `yda/views.py`: a scene whose first drawn mesh is glazing crashed (`at` undefined). Fixed.
* Texture projection: odd-sized source maps crashed the pyramid. Fixed.

## Continue here

1. Done: `--assembly-shot` close Vulkan pictures; `pillows` quilting. Open from B: coating edge wear between the two
   tries; procedural weave; glazing texture in the engine's glazing pass (engine work, separate decision).
3. **Benchmark A** (done as above; remaining: radome panel gap, canopy seals and latches from `tools/msf33/canopy.py`, creator review). Original plan: `yd-asset workspace create msf33_nose --kind spacecraft`; `reference add` the local three-view
   (`.YD-msf33/Spacecraft/References/msf33_threeview.png`, local only) per view with crops from `tools/msf33/reference.py`;
   annotate nose tip, radome joint, canopy arc start/end, chine line; calibrate from the study's ship coordinates; loft the
   nose, chines, radome, canopy frame and glazing (separate glazing piece) with `ydb.surface.loft`; compare landmarks and
   IoU; capture clay, zebra, silhouettes; build to `.yda` beside, never over, `build/assets/craft/msf33_study/`; compare in
   `./build/yd --craft-inspect`.
4. **Benchmark C** (measured as above). Waiting on the creator's choice of seat, eye or pose (Decisions.md PROPOSED);
   after it, rerun `msf33_cockpit_reach.py`, recheck sightline and HUD from the chosen eye in both camera views, and
   model the remaining cockpit pieces in the workspace (catalogue components via `component search`), each staged in
   the variant tree and compared with `--craft-inspect` as the lever was.
5. **Benchmark D** (done as above). Next: register `door_industrial` in the component catalogue once reviewed; wire the
   leaf as an opening in a ship definition (`door_hinge`) and in a settlement layout; check the hull paint mismatch.
6. Point `--by creator` reviews at the creator only; production approval is theirs.
7. **PA5 open cases** (noted 2026-12-18; done so far: `yd-asset uv`, `yd-asset bakecheck`, validator TANGENT_FRAME,
   UV_PADDING, UV_STRETCH, the `--no-cache` bake fix):
   * Done in part: UDIM sources into the native atlas. An MTL map named `<UDIM>` (or `.1001.`) reads its tiles
     (1001-1099, Blender's numbering) as `importers.Tiled`; `transfer.sample` takes each point from its tile
     (clamped at tile edges), so an `{"import": ...}` material projects onto the regenerated atlas like any other.
     Tiles the faces reach but the folder lacks warn IMPORT_DROPPED and draw the factor alone. Test:
     `test_udim_tiles_into_the_atlas`. Not done: UDIM through glTF (no convention) or through Blender conversions
     (FBX, .blend: its glTF export does not carry tiles); conversion to trim strips. The atlas keeps one texture
     per asset, so a UDIM set loses density in conversion: it does not reach the brief's densities (next item).
   * Done: bakes on mirrored parts and bleeding at chart borders. `bakecheck` reports border and interior bleeding
     apart and the share of mirrored frames; tests in `test_bakecheck`. Packing unmirrors reflected charts, so
     mirrored parts bake as the original does (no texel sharing between halves: open if texture space requires it).
     Found and fixed: Cycles bakes smoothed the high-poly across every edge, so hard-edged sources were drawn
     leaning near their edges (box case 18% of flat surface, p95 31.5 degrees; now 0.3%, 0.6 degrees). Changed:
     `crate_industrial`'s normal map (end panel no longer bulging, raised parts flatter); previews before and after
     in `build/benchmarks/pa5/` (local, not committed). The creator called the after preview good (2026-12-18):
     visual acceptance of the preview, not production approval. Not checked: mip levels above 0, negative `scale` on a part
     (same `mesh.transform` path as `mirror`).
   * Done; the creator confirmed the wear and weave pictures (2026-12-18, visual acceptance of the board, not production
     approval): coating edge wear and procedural weave (§15). `edge_wear` takes `chips` (metres):
     flakes from cell noise, likelier on convex edges and thinning off them, none on gentle curves (curvature under
     0.25, e.g. a 45 mm roll); without `chips` the old band is unchanged. Height kind `weave`: plain weave, round
     yarns over one crossing and under the next, pitch `scale`, faded to flat below 2 texels a thread. Board: layered
     coating with 3 mm chips, procedural fabric with a 4 mm weave (4 texels a thread at 1,024 px/m). Tests in
     `test_texture`. Pictures: `build/benchmarks/pa5/pair_coating.png` and `pair_fabric.png` (before | after, the
     engine's light differs between the runs), full sets in `board_before/` and `board_after/` (local).
     Bug fixed on the way: the texture stage's cache key left out the material code (`material.py`, `noise.py`,
     library), so a layer change alone kept every built file "up to date" with old texels (test
     `test_build.CacheKeys`). Every asset rebuilds its textures once.
   * Done: colour space of imported emission and opacity maps. The native file has no slot for either (albedo,
     normal, orm), and the importer dropped them without a word. Now each source material records what it loses
     (emission map or factor, MASK/BLEND opacity, MTL `d`/`Tr`/`Ke`/`map_Ke`/`map_d`, other material extensions) and
     the validator warns IMPORT_DROPPED, for materials that keep their source look (`{"import": ...}`) only. Albedo
     is not premultiplied by alpha or brightened by emission (tests). Bug fixed: grey and grey + alpha images kept 1
     or 2 channels, so a grey base colour with alpha crashed the build and a grey metallic-roughness map gave an
     empty channel; they are read as RGB/RGBA now. No existing recipe imports a material look, so no asset changes.
     Carrying emission or cutout opacity is engine work (a new texture slot and shader path): a separate decision.
   * MSF-33 UVs against the brief (measured 2026-12-18; creator decisions needed, nothing in the study changed):
     - Stretch: the control-surface lofts keep the loft's parameter grid as UVs, which shears on tapered, swept
       surfaces. Built beside the study with `"uv": "box"` on the loft parts: aileron 82% -> 0% of surface over 2:1,
       flap 71% -> 0%, rudder and pitch flap 0% (p95 1.12-1.30). Applied on the creator's decision (2026-12-18) in
       `tools/msf33/recipes.py`; the study package rebuilt (44 assets, 25 pass, 19 warn on untouched pieces).
     - Density: trim mode fits each chart's short side into its material's strip (`uv.trim`), so a panel a few metres
       tall lands at 25-60 px/m whatever the recipe asks. The brief's 512-1,024 px/m exterior (2,048-4,096 panels,
       4,096 controls) cannot come from one texture per asset (352 m2 of graphite at 512 px/m is about 90 Mpx).
       It needs either tiling detail textures at physical scale over low-density unique maps (a new texture layer in
       the format and `shaders/asset.frag`, which samples three slots through one UV set) or geometry cut into
       strip-height bands for trim sheets. Engine and format decision.
     - Detail slot built on the creator's request (2026-12-18): recipe `detail` (AssetAuthoring.md), fourth slot,
       triplanar in asset.frag. Next: choose per MSF-33 material a scan and tile (graphite, panel paint), add it in
       `tools/msf33/recipes.py`, rebuild and measure against 512-1,024 px/m; CPU views do not draw it yet.
     - Creator's direction (2026-12-18): paint the aircraft as on a production line. `tools/msf33/recipes.py` DETAIL:
       factory-fresh paint, no wear or grime, procedural orange peel (fbm 4 mm, 60 um, about 0.4-1 degree of slope)
       and 3% sheen variation, 512 px over 0.25 m (2,048 px/m) on graphite, panel and radome (14 assets; glazing
       none). Nothing fetched. Study rebuilt: 44 assets, 25 pass, 19 warn as before; craft-inspect 0 validation
       messages, parked GPU p50 3.36 / 3.11 ms (front34 / front) as before. Pictures in
       build/benchmarks/pa5/msf33_paint/ and paint_close/. Not visually accepted.
8. Done: **Benchmark D leaf nondeterminism** (found 2026-12-18 by the first real Claude session through the MCP server).
   Cause: the exact boolean is multithreaded. Repeat runs gave the same triangles (as a set) in a different vertex, face
   and loop order, with coordinates differing by about 1e-8 m, and the simplifier breaks ties by order (4 GLB variants
   in 6 builds). Fix: `ydb.topo.canonical` (snap to 1 µm, order by geometry, every face from its lowest vertex),
   called by `union` before and after triangulating; test `test_topo_canonical`. Then 16 builds out of 16 gave one leaf
   GLB, with detail levels 1106 / 552 / 458 / 458. Door interface checks are unchanged; the wall line and hull Vulkan
   pictures were redrawn. Side effect only: the bulkhead's new order changes its UV charts. TANGENT_FRAME (was 0.107%)
   and LOD_CHAIN no longer warn, and UV_OVERLAP is 0.78% (was 0.99%). The tangent-frame cause was not addressed.
   Not done: the compiler (`yda`) still depends on input order (item 10).
9. **§25 authoring MCP** (evaluated, Documentation/AuthoringMCP.md; adoption PROPOSED). Long calls fixed (0.2.0: concurrent, progress,
   cancel). Run through Claude Code (2.1.352) on 2026-12-18. If adopted: schemas from argparse, reference tools, a Codex session.
10. **Compiler order dependence** (open, from item 8; inferred from the code, not yet measured). `yda.lod.decimate` sums
   quadrics face by face (`np.add.at` in face order) and breaks cost ties by vertex index (heap key `(cost, u, v)`). Two
   inputs with the same triangles in another face order or loop start can therefore simplify differently; flat panels
   tie often. `mesh.weld` sorts vertices by position, which cancels vertex numbering only. Affected: imported meshes
   re-exported in another order, workspace geometry made without `ydb.topo.union`, other machines or Blender versions.
   `uv: cluster` may depend on order as well (the bulkhead's UV warnings moved with the reorder; not checked).
   Proposed: a canonical order in the compiler before LOD and UV (sorted vertices, triangles from their lowest vertex,
   sorted triangles). First test one mesh fed in two orders. Cost: one rebuild of every asset, with new cache
   entries and slightly different detail levels (the 44 MSF-33 assets included).

Push: `git push -u origin feature/production-authoring` (the branch was created tracking the msf33 branch; `-u` fixes it).
