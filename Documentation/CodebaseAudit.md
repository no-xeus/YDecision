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

## Character verification, 2026-12-15

The fitted build passed all six CTest cases. With GPU access outside the sandbox, `build/yd --shots build/character-verification --size 800x800 --validate` completed 118 captures including 40 wardrobe views without reported validation errors. The RADV driver warned about conformance. This covers scripted rendering. Interactive editing and every combination of custom builds and clothes remain unverified. See [fit measurements](Clothing.md).

## Scanned benchmark head, 2026-12-15

Added src/portrait.*, shaders face/eye/hair with head.glsl, lit.glsl and probe.glsl (split out of studio.glsl), Gpu::make_picture,
bindings 16–24, PortraitData in the push constants (240 bytes), `Look::scanned`, `Pose::scanned/mood/gaze`, the `--rig` option and
new studio views. Device features newly required: textureCompressionBC, samplerAnisotropy, fillModeNonSolid, shaderDemoteToHelperInvocation.
CTest 6/6; `--studio --validate` and `--shots --size 800x800 --validate` without complaints. Risks: 81 MB more in the executable and
~100 MB VRAM always; a device without BC compression no longer starts. Details, costs and limits in [Portrait.md](Portrait.md).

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
