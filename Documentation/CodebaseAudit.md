# Working tree audit · 2026-12-14

Scope includes pre-existing unstaged and untracked work. The initial inventory counted 14,025 lines across src, shaders, model scripts and tests. I scanned declarations or text across these directories and examined selected implementations, tests, CMake, Git attributes, ignore rules, credits and sections of README and CHARACTER_PLAN. No TODO or FIXME markers surfaced in the source search. The remaining work is largely in those two documents. See [the system register](DesignCompliance.md) for individual dependencies, changes and risks.

This is a system review with selective code inspection. It does not certify every line, art combination, ignored build script, dependency, historical branch or binary payload. I inspected mesh and motion headers, motion parents, skeleton data, authoring code and the existing build/wardrobe/67.png front view. I read the extracted text across all 12 pages of Full_Character_Design.pdf, including its distinction between direction and examples. I did not review all embedded illustrations or unpack the reference ZIP. The supplied Pinterest link was inaccessible. Existing screenshots predate this work.

## Technical baseline

The existing build and all six tests passed before edits in 10.44 s of CTest time. The project already spans orbital flight, walkable ship space, surface physics, procedural terrain, a modular clothed body, residents and a saved delivery. Compiling and exercising CPU paths cannot certify visual quality. Four exterior prototypes and one delivery provide the best integration path. There is no evidence for replacing the engine, precision model or character rig.

- Duplicated terrain functions in world.cpp and relief.comp require parity checks. Travel and residents still rely on body and site ordering despite the README's simple planet extension example. Godot cache files have no role in this target. The obsolete suit.mesh reference in moves.h was corrected.
- Asset build requires LFS content. Blender, MPFB with its system assets and NumPy are authoring dependencies. The large ignored person.bin intermediate is separate from the embedded body. Keep CREDITS.md with releases. No dependency added.
- The baseline orbit arm forced at least 0.435 m even on nearer hits. Both outside cameras now respect the hit fraction with clearance. Vertical and empty look targets have deterministic handling. CRLF names now load on Unix. Shared visibility and palette changes are detailed in CharacterCustomization.md and Federation_IPFF.md.

## Verification and performance

Offline CMake configuration using cached sources, build including shader compilation, and final CTest passed 6/6 in 10.26 s. world covers sampling, streaming and camera, sim locomotion and dynamics, ship flight, grip manipulation, figure motion and appearance, site geometry and dispatch. The first post-change run logged 1.54 and 2.65 ms per CPU patch, 1,560 patches drawn and 2,152 retained in the streaming test. Forward and running Figure::follow samples including pose copies averaged 0.03 ms each in the first surface case. These are isolated test observations on this host. No inferred frame rate or speedup.

Terrain has 4,096 slots with an approximately 660 MB estimate in terrain.h. A full embedded body is 92,939,608 bytes including all options. Suit shares geometry and grows pose storage, but traverses parts per actor per pass. Active residents animate every update within 65 m of home. No crowd animation tiers or general entity pool were identified. Test fast descent for worker backlog, patch stalls and physics contact. Measure CPU/GPU timings, allocation high water, texture and shadow memory, draw counts and distant actor cost before choosing pooling, LOD or batching changes.

The wardrobe finish ran on build/base-body.mesh into a temporary file. Comparison against models/body.mesh found identical header, part table, rig, indices and all vertex bytes except RGB offsets 28–30. Only official swatches appeared in changed RGB values. Full Blender regeneration was not run. The headless wardrobe command reported no Vulkan 1.3 graphics card. Live control, clipping, exposure, grade, GPU timings and descent remain unverified. Run README capture commands on supported hardware.

## Spacecraft follow-up

See [Spacecraft.md](Spacecraft.md) for the ship audit, reference index, instrument changes and evidence by regression case. The creator confirms additional gameplay beyond the systems located on the engine branch.

## Spacecraft SDK in the game, 2026-12-17 (feature/spacecraft-sdk)

What was added:
* `src/vessel.*`: one SDK ship on the game's fixed step, its Jolt interior, ground contact, interactions, saves.
* `src/craft_play.*`: the selector, helm, instruments, keys and drawing.
* `Sim::put_craft` and friends: the person in the ship's rooms. The exterior is a kinematic Jolt body.
* `Prop::glow`: cabin lamps in `asset.frag`. `Assets::limit_sets` tests descriptor pressure.
* `tools/craft_assets.py`: benchmark `.yda` geometry, target `craft_assets`, in ALL.
* The `reaction_wheel` family. Damage regions in the 40 m and 400 m fixtures.
* `yd --craft-bench`.

Verified:
* CPU: CTest 45/45, including the new vessel test.
* GPU: `yd --validate --craft-bench` with 0 validation messages on RX 9070 XT/RADV.
* Visual: captures were inspected. They found and fixed plating drawn at the ship's origin, sky-like mottling from yd-asset tint layers, windowless cockpits, a camera one orbital step out of the ship, and capital shells over the runtime's 200 m extent.

Risks:
* `sim` now links `craft_jolt`, a cyclic static dependency that the linker resolves.
* With no SDK ship aboard, the person and legacy-craft paths are as before: the changes are `!in_craft()` guards and the room-space selection.
* Ship pieces are added to `Assets` and never removed while the game runs (bounded by the four dressings).

Evidence and numbers: SpacecraftSDK.md, last section. Stabilization pass (2026-12-17): vegetation collision (src/vegetation.*), AO NaN fix in asset/yda/bake.py, Prop::hold, aircraft damage regions; risk: Flora::readable makes the plant buffers host-visible (bench only), and held pieces keep a ship's assets resident.

## Character verification, 2026-12-15

The fitted build passed all six CTest cases. With GPU access outside the sandbox, `build/yd --shots build/character-verification --size 800x800 --validate` completed 118 captures including 40 wardrobe views without reported validation errors. The RADV driver warned about conformance. This covers scripted rendering. Interactive editing and every combination of custom builds and clothes remain unverified. See [fit measurements](Clothing.md).

## Scanned benchmark head, 2026-12-15

Added src/portrait.*, shaders face/eye/hair with head.glsl, lit.glsl and probe.glsl (split out of studio.glsl), Gpu::make_picture,
bindings 16–24, PortraitData in the push constants (240 bytes), `Look::scanned`, `Pose::scanned/mood/gaze`, the `--rig` option and
new studio views. Device features newly required: textureCompressionBC, samplerAnisotropy, fillModeNonSolid, shaderDemoteToHelperInvocation.
CTest 6/6; `--studio --validate` and `--shots --size 800x800 --validate` without complaints. Risks: 81 MB more in the executable and
~100 MB VRAM always; a device without BC compression no longer starts. Details, costs and limits in [Portrait.md](Portrait.md).

## World ecology feature branch

Flora source/shader registration, renderer dispatch/draw, temporary wind and ground-contact bending, bounded indirect counters and F1 timings are wired in this branch. No build, CTest or Vulkan execution performed here; visual quality, GPU synchronization and performance remain unverified. Planetary scale and dynamic ecology remain proposals in WorldEngine.md.

## P0 · Flora validation and ecology shots

src/{gpu,travel,main}.cpp, shaders/flora.*, tests/world_test.cpp. CTest 6/6, ocean 58.77 percent. Radeon RX 9070 XT RADV 1280×720, six inspected ecology views, synchronization validation zero errors. Settled samples ground 1.30–2.98 ms, compute 0.15–0.48 ms, draw 0.02–1.92 ms, 217–248 Flora patches, 1402/15253–15262 MiB. Counter contention removed and timestamp scopes corrected together. Sparse blades and visible leaf cards remain. Site clearance applies to active sites. Full numerical GPU relief parity and moving LOD checks remain open.

## P1 · Opt-in radius profile and CPU astronomical clock

src/world.*, travel.cpp, renderer.cpp, flora.comp and sim_test. CTest 6/6 including 32,500 km trial contact and gravity. Six legacy Radeon views, zero validation errors, 1402 MiB. Legacy static lighting retained pending coordinated shadow, sky and orbital frames. Trial geometry changes noise geography and drainage resolution. No save migration.

## P2 · Sparse regional soil archive

src/ecology.*, tests/ecology_test.cpp. Cube edge interpolation, hourly water balance, independent nutrients and toxins, bounded work and transactional versioned stream load. CTest 7/7. Sample 12291 steps 0.68 ms, 4097 nodes saved in 2.45 ms. CPU only. No terrain stride change.

## P3 · Shared biome tables, soil response and local vegetation edits

src/ecology.*, flora.*, renderer.*, main.cpp, shaders/community.h. CTest 7/7. Eight RX 9070 XT 720p views inspected with no validation errors. Cleared and half-grown canopy visible at identical coordinates, compute 0.305 and 0.304 ms. Trial recovery duration and nutrient response are provisional. Ecology trials edit exact cells on foot, archive separately in ecology.txt. Large edit uploads, species competition and live UI still need evaluation.

## P1 validation · Opt-in solar lighting and Vulkan parity

Scene star feeds sky, relief cache, terrain, suit and hull shadows. CTest 7/7. world_gpu_test checks 20480 samples with shared height.glsl, hashes and biome materials. Worst legacy planet 0.118 m, moon 0.014 m and trial 0.337 m, below provisional 0.2/1 m limits. Nine Radeon views, zero validation errors, midnight foreground nearly black. Earlier 720p descent GPU median 5.96 ms p99 8.13 ms, 107/1320 frames pending refinement.

## Ecology validation checkpoint · P0–P3

CMake RelWithDebInfo, CTest 7/7. Trial orbit drifted 0.307 m radially in 8 seconds, returned to the landing site and resolved terrain level 18. Offshore map selection checks dry land. Local ship calls retain their search radius. The standalone GPU test passed 20,480 samples including woody suitability and four overloaded draw partitions with 5,120 requests for 1,024 available slots each. No duplicate grants or indirect overruns.

Radeon RX 9070 XT, RADV, 1280×720, synchronization validation, zero validation errors. The driver reports a non-conformant implementation. Nine views, 217–248 Flora patches, 1402 MiB used of 15265–15274 MiB. Across scenes, final 16-frame means were 1.279–3.005 ms ground, 0.165–0.454 ms vegetation compute and 0.019–1.947 ms vegetation draw. A separate forest sample hit 2.736 ms compute. The descent run measured median/p99 GPU 5.95/8.11 ms and CPU 1.22/3.89 ms. 107/1320 frames awaited finer terrain, at most 16 patches.

Grass clumps are fuller, near conifer shoots less regular and clearing and half-grown states visibly distinct. Midnight terrain is nearly black. Remaining risks include visible foliage cards, patch-scale soil sampling, uploads proportional to all edits, and untested interactive save/reload. No conclusion on production density, calendar or migration.

## P4 · weather and water · 2026-12-15

- **Simulation.** e14091b and b780b37 add Weather, integrated by Ecology. The 866 cube nodes share edges and corners. A 20-hour spin-up initializes the field. Each call catches up at most four hours within the existing work budget. Archive v4 stores the profile, completed hour and compartment state. Versions 1–3 keep their original clock and edits and start with initialized weather. The trial panel can advance one hour and inject a mobile tonne. The existing per-area soil controls remain local supplements.
- **Accounting.** Climate, fronts, solar input, ocean exchange and attenuation of shortwave heating by pollution drive weather. Atmospheric and marine transfers scale by source and destination area. Snowmelt, infiltration, base flow and surface runoff feed channel storage. Discharge in m³/s drains to successively shorter reaches or a coastal outlet traced on Rivers::down. Where a marine cell is unresolved the nearest marine node receives the load. Wind and current redistribute mobile pollutants. No automatic external water or pollution source. The sea reservoir is a water budget, with separate prescribed sea level, waves and tides.
- **CPU.** CMake checkout build, CTest 8/8 in 14.45 s. A separate weather_test run measured 56.15 µs per simulated hour including probes over 3,200 hours. Relative total water drift −4.44e−16. The 1,000 kg release retained 1e9 mg total, 344.899 kg marine. One archive measured 201,592 bytes. At the sampled site 1,147 hours exceeded 70% cloud and 303 fell below 25%. Bank depth ranged from zero to 4.104 m. Tests cover clock partitioning, independent sampling, seasonal contrast, seam interpolation, archive continuation and rejection, backlog and legacy load.
- **Maritime fixture.** Run build/weather_test. The skiff steers east at 8 m/s plus current for 2,400 steps at 120 Hz with 0.5 m draft. It checks clearance over the procedural bed and successive surface heights. Weather::water takes a body-local direction and planetary seconds. Preserve normalized double directions for stable future locations. Habitat is a relative input from depth, oxygen and pollution. No shipping, fishing, swimming controller or rigid-body buoyancy is claimed.
- **Rendering.** 75b88aa uses a cloud snapshot, shared Flora wind, wet and snowy ground, precipitation, fog, storm flashes and a depth-writing spherical ocean. Bank distance occupies four low bits of each octahedral normal component at 0.25 m intervals. The 40-byte vertex, 14 biome IDs and terrain heights remain unchanged. A separate draw lifts only channel patches. The river follows the existing bed with a regional stage, without channel carving or a hydraulic free-surface solver. Patch sampling and wave intersection approximate the continuous query.
- **Vulkan.** RX 9070 XT RADV GFX1201, 1280×720. Final synchronization validation exited 0 with no application complaints. The layer warned about the deprecated enables setting and RADV reported its testing disclaimer. The initial leaked module was fixed. world_gpu_test passed 20,480 terrain samples with maximum error 0.336585 m. This checks relief, not water intersections.
- **Performance.** Eight settled captures reported 4.78–6.41 ms GPU frames, 127–720 ms to settle including streaming, and 1,402 MiB used of 15,328 MiB. Mean water timestamps over 16 frames ranged from 0.069 ms offshore to 0.323 ms on the flooded bank. Skipping ground materials in the river pass reduced the latter from 1.155 ms in an earlier run. These figures exclude weather work inside cloud, ground and post shaders from the water timestamp. Memory is total reported usage.
- **Art.** Inspected build/p4/131.png through 138.png in order. Storm and calm overcast differ in precipitation and illumination. Clear sun, snowy ground, inundated trees, wet coast, offshore horizon and shallow underwater bed were visible. No obvious open seams in these fixed views. The bank fixture sampled 2.79 m of water 0.515 m beyond the nominal bank. Screen-space precipitation, repetitive wave detail and vegetation intersecting flood water remain visible limitations. Still images cannot certify moving shoreline transitions, lightning timing or wind animation. The weather presets hold the lighting direction fixed for comparison. The solar lighting trial remains opt-in.

## P5 · Regional fauna and resource sustainability · efe66f1

- **CPU and persistence.** RelWithDebInfo CMake build and CTest 9/9 in 13.18 s. Weather probes took 52.52 µs/hour against 56.15 at P4 after caching shared edge directions and area ratios. Water drift remained −4.44e−16 relative. Weather fixture archive grew from 201,592 to 350,117 bytes. The populated fauna fixture used 444,918 bytes, 7.34 ms to serialize and 3.82 ms to load in memory. YDREG 4 seeds populations from saved weather. Tested legacy import, truncated archive rejection, backlog partitioning and byte-identical continuation.
- **Simulation.** 9,600 hours at 51.38 µs/hour after a 40-hour withdrawal and recovery fixture. Grazer, predator and fish biomass ended at 0.388, 0.476 and 1.436 times initial biomass. This checks bounded persistence over three trial years, without establishing long-term equilibrium. Every regional stock balanced opening amount plus production and arrivals against closing amount plus consumption, departures and extraction within 1e−8 relative tolerance with a unit floor. Tests also cover pollution, aquifer drawdown, permanent ore depletion, reduced habitat after cutting, migration, prey collapse, local recolonization, global extinction, failed releases and gradual spread from a recovered refuge.
- **Vulkan.** RX 9070 XT, zero errors across 20,480 terrain samples, maximum 0.336585 m. Eight 1280×720 weather shots with validation, no application diagnostics. RADV printed its testing disclaimer.
- **Performance.** Final captures settled in 127–691 ms, 4.78–6.53 ms GPU, 1,402 MiB reported used. Mean16 ground 1.991–4.655 ms, Flora compute 0–0.468 ms, Flora draw 0–2.068 ms, water 0.068–0.326 ms. Peaks exceeded the P4 observations by 0.12 ms GPU and 0.003 ms water. No shader or rendering changes. Single-run ranges do not establish exact parity.
- **Art.** Compared all eight P4 and P5 weather thumbnails side by side. No obvious new visual defects at that scale. No animal models, local agents or new art. Moving transitions remain unverified.

## P6 · Regional civilisation · 7cf8c75

- **CPU.** Existing CMake build, CTest 10/10 in 19.08 s. Weather 52.17 µs/hour and fauna 50.97 against same-machine pre-change 51.50 and 50.74. P5 recorded weather 52.52. Civilisation including Weather and fauna 52.97 µs/hour over 32,000 hours. Single runs, no claim of statistical equivalence.
- **Accounting and sustainability.** tests/civilisation_test.cpp checks actual extractions, consumption, stocks, waste, exports against imports, emitted less removed against mobile inventory, births/deaths and displaced cohorts. Includes scarce ore, dry wells, lost housing, managed versus untreated land, successful and failed pump events, safety, interruption and unfunded repairs. After 96,000 hours, 60 of 341 land regions had net growth, 281 net loss. Housed population fell from 3.13M to 2.74M at year one, 1.18M at ten and 895,066 at thirty. Cumulative food trade 515,499 t and net mobile release 2.41M kg. This is a stressed trial economy. Long-run attrition needs tuning before adopting population or reserve defaults.
- **Persistence.** Initial YDREG 5 to 6 grew from 345,916 to 376,592 bytes. Years 1, 10 and 30 measured 575,789, 576,858 and 577,183 bytes. The same year-ten Weather state alone used 466,794 bytes. In-memory v6 save/load took 8.87/4.61 ms against the separate P5 fauna fixture at 444,918 bytes and 7.44/3.75 ms. Land rows are fixed in count. Numeric text length varies. Tests cover v5 import, truncated v6 rejection without replacement, pending dispatch during backlog, partition-independent replay and byte-identical continuation.
- **Vulkan.** RX 9070 XT terrain parity 20,480/20,480. Eight 1280×720 weather captures with synchronization validation, no reported validation errors. RADV printed its nonconformance warning and the layer flagged deprecated settings. GPU 4.76–6.54 ms, water 0.071–0.324 ms, reported memory 1,402 MiB against P5 GPU 4.78–6.53 and water 0.068–0.326 ms. These are existing rendering fixtures without a populated economy.
- **Art.** Contact sheet reviewed for storm, overcast, sunlight, snowline, flooded bank, coast, open ocean and underwater. No obvious new visual defects at thumbnail scale. No new art or shaders. Interactive trial panel and end-to-end dispatch across process restart remain unverified.

## P7 · Conflict and reconstruction · b0927d9

- **CPU and physics.** CMake and CTest passed 11/11 in 25.28 s. The new suite landed the same craft hard with one and eight fixed steps per rendered frame. Each landing emitted one crash. A 120 Hz character settled on the damaged ground. A Jolt ray measured the 1.75 m depression to within 12 cm, and hit the solid wreck after its fixtures loaded. The test compared rebuilt streamed vertices and packed masks after impact, a camera jump and restoration. The existing site suite exercised resident routes and interactions.
- **Recovery and accounting.** A crash released 350 kg into Weather and removed up to 2 tonnes of available vegetation. Housing loss transferred people to the displaced cohort. Ore withdrawals matched industry plus works, including the 10 tonnes per unit of repaired damage. A supplied trial reached zero damage at hour 1,600 and retained a 0.49 m depression. Depleted ore held the same damage for 1,600 hours. A second hit stopped work through 1,800 unsafe hours. Reloading at hour 800 and finishing with another work budget produced byte-identical state. Both pump outcomes and reload during pending dispatch were exercised. Two live Vulkan game processes then opened the same isolated SDL preferences, seeded with a stage-2 dispatch receipt and a legacy regional archive. At planetary hours 4 and 9 both saves recorded hub 244, successful delivery, zero pending work and the same event sequence of 1. Both processes exited cleanly.
- **CPU costs.** In the final CTest run, the same close patch averaged 3.113 ms intact and 3.211 ms with an impact over 32 builds each. Planetary stepping with a restored scar averaged 52.37 µs/hour over 32,000 hours. The P6 economy fixture in the same run took 52.41 µs/hour. P6's recorded milestone was 52.97 µs/hour. These short single runs include machine variation.
- **Archives.** With one restored crash, the full snapshot occupied 571,832 bytes at 33,600 hours and 572,461 at 97,600. In-memory save/load took 8.88/4.67 ms. The P6 economy fixture used 576,858 bytes at ten years and 577,183 at thirty, with 9.19/4.59 ms for year ten in this run. Different economic histories change text lengths. Filling the transient path budget added 22,661 bytes to the same restored world. A separate 1,024-site impact fixture occupied 461,278 bytes at hour zero. An unrepresentable new site left the archive byte-identical. An existing site and the reserved mission outcome still accepted events at capacity. Repeating 1,000 hits at one site increased the full snapshot by less than 128 bytes.
- **Vulkan and VRAM.** The RX 9070 XT passed 20,480 terrain samples including the packed damage mask decoded by the actual terrain and flora shader helper. Eight 1280×720 conflict captures took 4.68–6.04 ms on the card. Eight weather regressions took 4.72–6.65 ms, against the recorded P6 range of 4.76–6.54 ms. The pre-render-change repeat on this machine was 4.68–6.43 ms. Water took 0.072–0.326 ms. Reported device usage was 1,402 MiB in all three sets. The extra fixture buffer capacity is 40 KiB across two frames. Terrain vertices remain 40 bytes. Synchronization validation reported zero complaints. RADV printed its nonconformance warning.
- **Visual review.** Fixed forest and rail cameras show the impact, hour 800 and hour 1,600 beside intact views. The forest opens around the wreck, the compacted approach fades, trees return around the graded core and a buried frame remains. The rail towers lose their upper sections, rebuild in stages and retain a different finish. Weather and lighting were held fixed for these comparisons. The wreck consists of box fixtures. The existing weather captures cover rain, overcast, daylight, snow, a flooded bank, coast, open water and underwater.
- **Scope.** Repairs and succession are regional and staged. The first playable uses local displaced cohorts, a trial wreck and one destructible infrastructure group. Large-area impact art, cross-region refugee travel and manual playthrough of the full dialogue route remain outside the verified cases. The original separate dispatch/region file write risk still applies.

## Asset authoring framework, 2026-12-16
Added asset/ on its own branch (feature/asset-authoring): the yda Python package (NumPy only), the asset/blender/run.py
adapter (reuses models/kit.py), the C++ reader asset/runtime/yda.h, four benchmark recipes and Documentation/AssetAuthoring.md.
CMake gains `YD_ASSET_TOOLS` (on), the `yda` library and the `assets` target. No file in src/, shaders/ or models/ changed;
models/portrait/pack.py's encoders are read, not modified. CTest 10/10: the six suites, plus asset_fixture, asset (C++ reader),
asset_py (29 Python tests) and asset_blender. All four benchmarks pass validation with no warnings at 2048 px. Not checked:
Vulkan (nothing draws .yda yet) and in-engine art or performance. The previews are CPU renders of the compressed data. Risks:
build time (about 5 min per asset at 2048 px), BC7 mode 6 only, and no renderer path. See the PROPOSED rows in Decisions.md.

## `.yda` in the game, 2026-12-16
feature/asset-authoring: hardened reader (bounds, overlaps, overflow, groups, duplicates, indices, ranges, textures,
collision; a fuzz and truncation test under ASan and UBSan), streaming rules and a reader pool (asset/runtime/yda_stream),
src/assets with shaders/asset.*, src/proxy, src/yard, `--asset-bench`, F7/F8. Shared code touched: gpu (four timer passes,
descriptor indexing and multi-draw features, `make_levels`), renderer (asset pass, Thing kind 7), sim (asset bodies,
`fixed`). No change to terrain, destruction, persistence, ship, figure or saves. Authoring: collision hulls are
tighter, and the preview's depth test is fixed. CTest 13/13. Vulkan validation clean. Art and performance results are in
AssetAuthoring.md. Not checked: devices without descriptor indexing, other vendors, the debug views under validation
in a window.


## Asset streaming at scale (A6.1), 2026-12-16
feature/asset-authoring: content digests in `.yda` metadata (tool 1.1; asset/yda/export.py, validate.py `CONTENT`), C++ BLAKE2b
(asset/runtime/yda_hash), per-group verification on the reader thread, texture keys over all levels, shared-cost planning,
descriptor sets taken and given back, dormant assets, arena relocation (src/assets), `--asset-stream` (src/main.cpp),
`yd-asset family` and `yda.identity`. Shared code touched: none outside src/assets and src/main.cpp. CTest 13/13 in the
working build. In a fresh checkout with no benchmark assets built, `proxy` fails its fixture bounds check (0.072 m); HEAD
16a9189 fails the same way, so this predates A6.1. Vulkan: `--validate --asset-stream` gives 0 messages in both runs, after
`TRANSFER_SRC` was added to the arenas. Performance and identity results are in AssetAuthoring.md. Not checked: a cold page
cache, devices other than RADV on the RX 9070, and budgets below the group-0 floor beyond reporting it.

## Asset imports, caching and assemblies (A6.2), 2026-12-16
feature/asset-authoring: yda/importers.py (OBJ/MTL, glTF/GLB, and FBX, .blend and others through Blender's convert job),
png.py, nearest.py, transfer.py (material and normal transfer, CPU high-poly bake), cache.py with build.py staged, assembly.py
and `assemble`, asset/runtime `read_assembly`, src/yard `place_assembly`, `--asset-assembly`. Existing defects fixed along the
way: uv.pack looped forever when padding alone filled a small texture (it now fails with a message); convex_hull recursed
without end when over 400 points were extreme (a 642-vertex sphere); the A6.1 commit let `--asset-bench` fall through into
play (the mode chain is restored). CTest 14/14 (asset_assembly added; asset_py has 12 more tests: PNG filters and types,
nearest against brute force, OBJ with two MTL materials, GLB with textures, a CPU bake of an imported high-poly source,
cache stages and equivalence, import changes, assemblies, files from before 1.1; asset_blender adds an FBX and a .blend
import). This Blender package's Python FBX exporter does not run (`ExportFBX` has no `use_space_transform`), so the test
writes ASCII FBX itself. Vulkan: `--validate --asset-assembly` gives 0 messages for spine and depot_pair. All four
benchmarks rebuilt at 2048 px with tool 1.1 pass with no warnings. Not checked: real third-party files (only files made
here), Collada and USD (not in this Blender), and assemblies with collision under play.

## Asset shadows, inspection and diverse benchmarks (A6.3), 2026-12-16
feature/asset-authoring: an asset sun shadow map (src/assets shade(), depth pipeline from asset.vert SHADE 1, renderer sets
the map each frame), sampled through past_props in ship.glsl and lit.glsl; kind 7 boxes skip the sun test inside the map
(light.glsl). Shared code touched: shaders/common.glsl Frame (fields at the end), sets.glsl binding 14, sky FrameData,
renderer, light.glsl, ship.glsl, lit.glsl. These affect every lit pass, though only where asset props exist (props_on 0
otherwise). yd-asset compare gains SSIM and edge F1; `yd-asset inspect`; `--asset-diverse`. CTest 14/14 (asset_py adds
picture-check and measure tests). Vulkan: `--validate` gives 0 messages for --asset-bench, --asset-diverse (12 cases) and
--asset-assembly. Art: the wall benchmark is at SSIM 0.900 (2 px) against the preview, just under the new 0.90 gate,
from sub-pixel corrugation; the other three pass. Performance and quality are in AssetAuthoring.md. Scenes without assets: `--validate --shots`
(121 pictures) gives 0 messages; the orbit shots are pixel-identical to HEAD 16a9189 and the 40 km shot is at SSIM 0.999.
The wardrobe shots differ from HEAD by SSIM 0.989, less than two runs of the same build differ (0.92), so those
shots are not deterministic. `yd-asset inspect` fails the same 17 dark pictures (space, night, inside) at HEAD as now.
Not checked: night, low sun and the ship standing among assets, the person's own shadow on assets beside shadow-map props, and frames in a window.

## Asset and planetary integration (A7), 2026-12-16
feature/asset-authoring 1c32b98 merges engine 9ef5896 (P0–P7), keeping both sides. The conflicts were in CMake, common.glsl
Frame, sky FrameData, gpu.h pass timers, renderer, sim fixtures, main and the three registers. One clash was real: both sides
timed pass 3. Water keeps 3, assets now use 4, and PASSES is 5. Frame keeps the props_* fields before weather, ocean, waves
and coverage. Scalar offsets are asserted at 1244 and 1292, and the size at 10080. No descriptor binding collided.
529755b fixes the fresh-checkout `proxy` failure. The check had compared a length with an area share. It now measures the
drawn surface beyond the proxy, and `proxy` requires `yda_fixture`. The same commit adds a crate resting on a 1.75 m crash
crater floor (6.8 mm) and a wall that still stops a walker after the origin moved 5 km away and back. b5d176f adds
`--only combined` (the benchmark assets in the eight weather scenes) and 240-frame tails.
CPU: CTest 19/19 in the working build and in a fresh clone without benchmark assets (12.2 s).
Vulkan: RX 9070 XT terrain parity 20,480/20,480, worst 0.118/0.014/0.337 m as at P7. `--validate` gives 0 messages for
weather, conflict and combined (8 each), `--shots` (130), descent and all four asset benchmarks.
Art: assets with mesh shadows among plants, on snow, coast and seabed, and under storm, overcast and underwater fog. Assets
take no snow or wetness. The flooded-bank grid lies under the river surface.
Performance: weather card p50 within 0.04 ms of engine. 16 assets add 0.01–0.13 ms (asset pass up to 0.06 ms).
Memory rose from 1,402 to 1,418 MiB. Descent shows no change beyond run spread (three runs each). The asset pass,
residency and streaming latency are unchanged. Benchmark frame times now include P0–P7 rendering (stream card p50 2.4 → 3.1 ms).
Tables are in AssetAuthoring.md.
Pre-existing on engine: a hard dark square in "from behind, as T shows it".
Not checked: play in a window, a restart with placed assets (the yard is not saved), plants growing through props, and
other devices. Not merged into engine; that waits for review.

## Planetary geometry review

The geometry branch starts at engine 925783b. [Progress and numbers](PlanetaryGeometryProgress.md) and [technical audit](PlanetaryGeometry.md) distinguish opt-in survey edits from changes in normal rendering. The shared Jolt template matched 768 sampled triangle centres within 0.006 mm. The shadow pass reuses immutable grids. It omits sub-texel stamps and live P7 changes. Base height still has float error. The added displacement differed by at most 0.108 mm in the rotated overlap test. Terrain vertex stride, shared Flora cell hashes, P7 ledger and authored inputs remain intact. Inspect the close and low-flight benchmarks before approving any default quality setting. Several 90 m views missed the frame budget. The passage trial exercises a rock shell over a local cut. Neither an arbitrary volumetric world nor a route through multiple subterranean rooms was tested.

The post-G10 foliage run compared 15 native views with adf59c8. GPU p95 at 90 m fell below 12.2 ms in the three previously over-budget scenes. Per-vertex atmospheric sampling is an approximation on cards. Inspect lighting in motion and at low sun. The geometry count is unchanged. See PlanetaryGeometryProgress.md.

The yd-relief/2 sample uses a local anchor, three terrain offsets and two streamed mesh instances. tests/region_test.cpp loads the same recipe into Jolt. Placement and routes need independent checks on steep or flooded ground. The first plain fixture cut below sea level. The replacement is higher and the test checks water depth at 100 points in time along the route using the initial weather state. No global sea or river adjustment.

G6 woodland pass based on 971a4a1. shaders/crown.glsl, flora.comp, flora.vert, flora.frag and leaves.glsl share branch motion, add projected distant crowns and use moist ground cells for fronds. Four draws, plant capacities, P3 identity, trunk collision and saves are unchanged. [Evidence and timings](PlanetaryGeometryProgress.md#g6-follow-up--woodland-structure-and-understory) cover 52 passing test IDs including two host reruns, Vulkan terrain and branch checks and native image pairs. GPU p95 at 90 m stayed below 12 ms in the three measured sites. Eye-height p95 rose by 0.53–1.03 ms. Next, inspect a moving pass across 130–170 m and near frond edges under gusts. Check aliasing and profile overdraw before further geometry increases.

Grass asset follow-up: `models/grass/pack.py` builds a fixed, checksummed Poly Haven CC0 mesh/atlas payload; `src/flora.cpp` embeds it; `shaders/grass.glsl` and the flora shaders render close detail conditioned on existing biome moisture/dryness, wetness and snow. The extra draw is capped at 512 indices. Source assets and authors are credited in CREDITS.md. `grass_test` and `world_gpu_test` cover payload shape, habitat selection and capacity. The current native capture and limits are recorded in PlanetaryGeometryProgress.md. Production fidelity and broad flight behavior remain unverified.

## Geometry follow-up on engine 925783b

The geometry worktree already contained G0–G10 and two local woodland and grass commits. The second survey starts at 009511d. It preserves those inputs and the legacy catalogue. The [route and replay guide](PlanetaryGeometry.md#reproducing-the-geometry-follow-up) lists source recipes and the [verification record](PlanetaryGeometryProgress.md#second-survey-on-the-geometry-branch) gives measurements.

* Terrain and contact now share an edge-normal convention. The checks cover two levels and packed parent and fine normals. A finest contact sample at two soil sites and a return visit matched Jolt within 0.006 mm. Continuous terrain on those triangles differed by up to 6.26 mm. The independent float macro shadow pass still differs by up to 0.337 m. Test cliffs, camera transitions and live P7 shadows separately.
* A7 rock mesh proxies carried two independent walking routes in the crossing test. The mesh remains coarse and can clip the underlying heightfield outside the intended cut. Probe an authored path with yd-relief before running the live test. Climate and water see the terrain floor alone.
* Renderer counters include directly recorded engine draws and dispatches. Stone batching and frustum rejection reduce submission time. Scope the replay results to the tested views. Initial camera jumps still take multiple frames to refine. The fixed-slot GPU cache reached capacity. The latency logs distinguish queueing, CPU staging and GPU copy with barriers.
* Final suite covers core, world, P3 removal and return, region, bank, flight, spacecraft and asset regressions. Independent Radeon tests run outside the sandbox. Next, inspect a continuous mixed-LOD forest flight and an oblique entry through the rock crossing during a flood. Preserve a clear landing zone for the legacy ship. No new save keys, procedural planet parameters, biome indices, spacecraft behaviours or artist mesh inputs.
