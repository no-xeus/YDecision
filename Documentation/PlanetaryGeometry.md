# Planetary geometry trials

Base 925783b, legacy catalogue, no migration. Read the proposal at 221dad9 separately. The review fixtures are development content. Run from the source directory in a Release build with the pinned dependencies.

## G0 audit

* Body::height sums the procedural planet and negative P7 depth. planet.cpp combines 1500 km warped continents, 800 km belts, a shelf, a deep plain, 75 km ridges, hills, 300 m dunes and seven octaves from 140 m down to roughly 2 m. Underwater relief lacks surveyed bathymetry. Rivers provide bank distance and Weather provides stage against the local bed. A river line alone cuts no channel. Terrain carries quarter-metre bank offsets in two nibbles of the octahedral normal, leaving 12 bits per axis. The slow climate grid is 17×17. Edge normals sample a two-vertex halo extended on the same cube face. Across faces coincident positions can have different derivatives.
* Six tangent quadtrees per body. Each patch has 4,225 surface vertices and 260 skirt vertices at 40 bytes, 8,192 surface and 512 skirt triangles. One shared index template, 4,096 GPU slots (734,822,400 vertex bytes), 64 uploads/frame (11,481,600 bytes), one indexed draw per visible patch plus channel passes. No hardware tessellation. Nominal pitch is πR/(128 × 2^level), variable across a face. Legacy L16 gives 0.375 m, L12 gives 5.99 m, L8 gives 95.87 m, L0 gives 24.54 km. At 30–35 Mm circumference L18 gives 0.447–0.522 m. These are sample intervals, not guaranteed resolving power.
* The baseline switches near 2.6 patch widths, morphs to the parent diagonal over the last 15%, retains parents until four children arrive and masks gaps with skirts. Horizon and frustum checks are CPU-side. Movement lookahead covers three frames capped at 96 m and drops at 200 m/frame. Wishes are replaced per frame but completed work has no explicit byte cap. Waiting frames and peak missing children measure refinement demand, not holes. No measured maximum sustainable speed.
* Sim::feel asks for the same finest terrain independent of GPU residency. Six predicted builds may be pending before speculative requests stop. Immediate contacts can synchronously wait. Jolt excludes skirts. The probe checks 6,144 surface vertices and diagonal midpoints across all faces against the double height function. It excludes Jolt quantization, GPU transforms, coarse LOD and actual contact solver errors. The separate world_gpu_test checks the float shadow height family, not geometric vertex displacement. Its worst baseline residual was 0.337 m.
* Flora expands deterministic cells from visible terrain using compute and four indirect draws. Up to 2,048 patches, 1,300 m range, 216,000 transient slots split 48k/64k grass and 8k/96k woody. Trunks with foliage planes switch to three crossed planes. P3 owns edits. CPU Vegetation uses finest patches for SDK trunk contacts. Coarser cover, site clearings, changing terrain LOD and capacity affect visual placement. No planet-wide resident tree list. A7 adds separately streamed meshes with static collision and 64 m local shadows.
* RX 9070 XT, RADV GFX1201, 16 GiB physical. See before.log for advertised extensions. KHR acceleration structures, ray tracing pipeline and EXT mesh shader present. NV cluster and partitioned acceleration structures and opacity micromaps absent. No changes to required device features. Driver emits a nonconformance warning.

## Reproduction

    cmake --build build -j6
    cmake --build build --target world_gpu_test formations
    ctest --test-dir build --output-on-failure
    build/world_gpu_test
    build/geometry_test
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/survey --only geometry --size 2560x1440 --validate
    VK_LAYER_VALIDATE_SYNC=1 build/yd --descent build/survey --size 2560x1440 --validate
    python tools/geometry_report.py build/survey

The nine survey headings use fixed legacy coordinates and five heights (550 km, 8 km, 90 m, 1.65 m, 55 cm). View numbers run 0–4. Native, vertical 60°, no upscaling. Same seed and clock on paired runs. The damage and recovery views start with a crash, the latter secured and advanced 800 hours. The descent is a camera replay, not piloted physics. Logs give p50/p95/p99 of render-thread CPU, elapsed draw and delayed GPU timers in ms for 64 settled frames or all 1,320 replay frames. They include validation overhead, exclude PNG readback, and do not estimate interactive simulation cost. Device usage is driver heap usage. Submitted triangle counts include skirts and exclude water redraws. Waiting time sums draw durations before the sample window. Raw frames go beside captures. Use a fresh output directory per run.

## Forest research and compatibility

[NVIDIA forest paper](https://github.com/NVIDIA-RTX/Whitepapers/tree/main/blogs_demos/forest_blog) and [reference implementation](https://github.com/nvpro-samples/vk_forest_ray_tracing) describe a ray traversal problem. Animated raster instances can deform a shared template at draw time. A ray renderer needs traversable representations of those deformations.

* Reuse the concept of bounded visible instance generation today. YD already computes indirect plant lists from patch cells. The trial shares a procedural vertex template across individuals, decays branch extent with distance and retains movement farther in gusts. This is a wind heuristic. It does not merge animation bones or reduce submitted vertices within one draw.
* CLAS terrain templates and shared per-bone clusters across adjacent LODs require the NV cluster extension for the reference path. Keep the existing shared terrain index grid and cached offsets on RADV. Incremental PTLAS rebuilds also require a missing NV extension. Quadtree residency and dirty tracking work independently of a ray scene.
* [OMMLOD integration notes](https://github.com/nvpro-samples/vk_forest_ray_tracing/blob/main/libs/ommlod/INTEGRATION_NOTES.md) separate mesh collapse and bone schedules from opacity proxy creation, GPU baking, BLAS attachment and hit shader decoding. A possible future SDK pass would import branch hierarchy and motion samples, cache per-error mesh groups by input digest, preserve UVs and benchmark alpha coverage against raster. Current procedural cards have no source skeleton. Defer the ray-specific cache and hit shaders until there is an optional RT backend and compatible hardware. No vendor library, content pack or new required Vulkan feature is bundled.

## Local preview interface

Build the current fixtures before running the survey.

    cmake --build build --target formations
    build/yd --shots build/snow --only geometry-snow-3 --relief Documentation/geometry-survey.json --size 2560x1440 --validate
    build/recipe_test Documentation/geometry-survey.json
    build/contact_test
    build/passage_test build/assets/geometry/tunnel.yda

The [versioned example](geometry-survey.json) is also the default for geometry shots. Normal gameplay never loads this file. Copy it for experiments. Unknown fields, invalid ranges, missing inputs and parse errors fail before publication. Schema failures throw compact JSON errors. Use the same binary and inputs for regeneration. No cross-platform bitwise guarantee.

* Root format is yd-relief/1. uploads is an integer 8–64 patches/frame. pixels is 0.5–2 for the projected parent-error threshold. density is a global 0–2 multiplier on productivity, applied after P3 sampling on CPU and GPU. Terrain pool size stays fixed. Up to 64 additive stamps, processed in array order. Combined absolute amplitude limited to 750 m. Steep cuts can be unwalkable.
* Each record selects an integer spot from 8 to 13 (forest, plain, dunes, snowline, shore, river) in travel.cpp and turn in degrees from its camera heading, −360 to 360. radius is 1–10,000 m, signed height at most min(radius, 500) m, seed is uint32, erosion is 0–128 offline transport iterations. Use sculpt for a smooth-edged plateau or depression, glacial for a U valley, shelf for a coastal bluff, gorge for a drainage-linked bank, dune for a warped sand wave, drift for static accumulation soil for microrelief and cut for a ramped excavation. Each tile holds 257² float offsets, sampled bilinearly in a double tangent frame. The actual mesh resolution still limits representation. Large scales inherit planet.cpp. No hydrology rerouting, geography replacement or persistent terrain editor.
* Inspect rendered LOD with --overlay 3. Masking via P7 scars follows all authored offsets. Order is independent of mesh residency. The recipe is an initial condition, with no live reload. Existing .yds loading is unchanged.
* Generate rock shells with python tools/formation.py build/assets/geometry --length 22 --clearance 2.65 --seed 4. Length range 1–80 m. Clearance is a nominal inner radius (2.4–10 m). Varying it does not prove a collision-free route. Shift+F7 on foot replaces the temporary yard with a tunnel 14 m ahead. Use level open ground. No persistent placement. Origin is the centre of the passage at grade, forward is local −Z. Passages are authored .yda collision meshes. Existing assemblies can place them at unit scale. Nesting a mesh shell under an intact heightfield cannot create an entrance.
* Mesh choice was driven by the existing static proxy and streaming support. At 10 cm a dense 12×12×24 m signed-distance volume alone needs 3,456,000 samples or 6.59 MiB at 16 bits before extraction. The tunnel file measures 1.39 MiB with collision and compressed material. Only the mesh path was implemented and timed. Sparse fields, meshing joins and multilevel excavation still require separate testing.

## Comparison and underground fixture

For the G10 comparison use [before](evidence/planetary-geometry/before/) with [matched.json](evidence/planetary-geometry/matched.json) and [after](evidence/planetary-geometry/after/) with [after.json](evidence/planetary-geometry/after.json). The older before.json records the first unfrozen G0 run. Keep both log sets distinct. The paired reference is G0 commit 852d45f with [the replay harness patch](evidence/planetary-geometry/replay-clock.patch) applied in an isolated source tree. No terrain or vegetation changes in that patch. Stills use 17 seconds of animation time. Descent starts at 17 seconds and advances in 1/60 s steps, ending in 240 extra yaw frames. Each run produces 45 stills, 11 flight images and 47 sets of samples. Asset and terrain arrival order can differ between runs.

Run python -B tools/geometry_compare.py build/matched build/after on the two raw directories to compare bitwise double camera poses, verify image headers and check capacities. Open [review.html](evidence/planetary-geometry/review.html) locally with LFS files materialized. Choose an environment and height, then move the divider. The two links under each image open the native captures. No web service is needed.

After metrics include the previous use of each coherent Flora buffer (two-frame lag). Generated visible instances occupy transient GPU slots. No other resident Flora population exists. The CPU queue high-water mark counts waiting plus busy, including completed meshes. Worker latency is measured from the latest request refresh until build completion. Staging measures CPU copy and command recording only. Split counts are visible children that replaced a previously drawn parent, merges are visible parents replacing one or more previously drawn children. Counters exclude non-terrain draw calls except the four indirect vegetation draws and one dispatch when active. Full renderer command counts, GPU transfer time and per-request end-to-end latency still need instrumentation.

Run build/yd --shots build/buried --only buried --validate --size 2560x1440 for the [additional passage](evidence/planetary-geometry/buried/). Here PassageTrial lowers the grade 5.7 m using the cut profile and places the rock shell in that trench. The middle of its roof is below the original ground level. Walking goes down one ramp and up the other. The test probes both sides of the roof. Its cameras are fixed samples of the path. Density is disabled throughout this isolated fixture. It does not provide a general vegetation exclusion volume or continuous underground geology. The paired cave views use the original above-grade passage to keep camera poses identical.

## Canopy cost check

Capture each of forest, recovery and canyon in a separate process with the same destination, for example build/yd --shots build/review --only geometry-forest --size 2560x1440 --validate with VK_LAYER_VALIDATE_SYNC=1. Repeat with the original build in another directory. Run python -B tools/geometry_foliage.py build/original build/review using NumPy and ffmpeg. Counters are checked for every measured frame. The image comparison is of the final RGB8 captures. Air, skylight and cloud transmission on leaf and distant crown cards interpolate from the vertices. Nearer than 24 m and on grass and woody solids the shader evaluates them per pixel. Mountain shadow lookup, normals and mask coverage remain per pixel. The four nearest candidate leaf cells suffice because the largest possible radius plus centre jitter is 0.85 cell. A comparator in parity.comp exercises this bound.

## Authored relief in mountain shadows

Each 257² grid costs 264,196 bytes in a single allocation per stamped body, at most 16,908,544 bytes per body. An unstamped body gets no grid allocation. Each frame buffer adds 3,080 bytes for up to 64 transforms. Sky projects axes into the map basis using double precision in src/relief_stamps.h. The GPU uses float dot products in that basis and bilinear sampling in shaders/stamps.glsl. The CPU rejects distant tiles and radii below the layer's nominal texel width. The finest map has 3.90625 m spacing at its centre. Sub-texel occluders, moving scars, buildings and shell interiors need other shadow paths.

To reproduce the comparison, render geometry-alpine, geometry-snow and geometry-canyon in separate processes using the canopy procedure above for 473f744 and the current build. Run `python -B tools/geometry_foliage.py build/shadow-ref build/shadow-test alpine snow canyon`. Run world_gpu_test for a separate numerical comparison of three overlapping grids near a cube corner. It measures the displacement term before addition to the float base height. Texel placement, filtering and final shadow boundaries have additional error.

## Local placement and inspection

Use [geometry-local.json](geometry-local.json) to place terrain and rock meshes around a double-precision anchor on the legacy planet. The v1 survey still uses the original nine views at each of five heights. The v2 example creates one region with five cameras.

    cmake --build build --target yd formations region_test -j6
    build/region_test Documentation/geometry-local.json build/assets/geometry
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/local --only geometry-local --relief Documentation/geometry-local.json --size 2560x1440 --validate
    python -B tools/geometry_report.py build/local
    python -B tools/geometry_compare.py build/local-empty build/local

For build/local-empty repeat the capture using [the empty recipe](evidence/planetary-geometry/region/empty.json). Keep lighting, camera location and heading fixed. The camera height follows the resulting ground. When comparing another pair of recipes, choose a camera outside both edits or leave its grade unchanged. The comparator rejects pose drift. Use geometry-local-3 for a single walking capture, or --overlay 3 for a separate LOD inspection. The 90 m view looks down 1.18 radians to show nearby work.

The yd-relief/2 object requires format, uploads, pixels, density, anchor, camera, stamps and formations. Budget and stamp parameter limits are the same as v1. The anchor takes two nonparallel three-vectors. The engine normalizes up as a direction from the planet centre, projects forward onto the tangent plane and computes right as forward cross up. Vector components have absolute limit 10,000. Camera and offset arrays contain metres [right, forward] in that plane, each between −10,000 and 10,000. A position is the normalized sum of radius times up and the two tangent displacements. The local heading is reprojected there. Turn uses right-handed degrees about the local outward normal.

Each stamp replaces spot with offset. Each formation takes offset, turn and mesh. Up to 32 arch or tunnel instances reuse the corresponding .yda at unit scale with their pivots on the modified grade. Apply a cut stamp separately to open an entrance. The example uses a 44 m radius and a −5.7 m centre cut. Both the render preview and the region regression resolve identical placement transforms. The test walks the supplied route with static proxies in Jolt. It is specific to the example. There is no general clearance guarantee, live world import or automatic clipping of overlapping assemblies.

The geometry-local.json output has format yd-inspection/1. Ground elevations are metres above the reference radius. The camera offset is the displacement term. Each grid reports its body-relative origin, pitch and displacement extrema. Mesh positions are absolute world metres. Water depths at the camera and formation pivots sample initial Weather at zero seconds. These sample points cannot rule out flooding elsewhere or later. Density is uniform across this preview. The example sets it to zero to isolate the excavation.

## Woodland rendering

Use the canopy cost check above with 971a4a1 as the reference. The comparator still requires matching poses and plant and terrain counts. Visible coverage and RGB are expected to change. The 90 m recovery view exposes the crown transition against snow. Forest views 3 and 4 show bark and the ground layer.

* The same four indirect draws and 36-byte Plant carry all variants. The low nibble selects the woody kind for tree draws and the blade or frond for ground draws. The latter is a cosmetic choice after the usual eligibility, trample and scar tests. It uses interpolated woody potential, moisture and a five-cell noise field. A frond plant spends the 288 near vertices on eight arched strips of six segments, or 36 distant vertices on three strips of two. Both sample the same leaflet profile. Player feet and weather bend them.
* Each close tree spends 144 vertices on the trunk, 336 on six roots and eight limbs, 144 on triangular forks and 216 on 36 foliage sprays. In shaders/crown.glsl a branch starts on a linear segment between two bent trunk rings. The fork follows the limb, with attached leaf clusters and a separate flutter term. Species determine height, reach, lift and spread. Trunk physics uses the existing upright model. Fine branches, roots and the understory have no added colliders.
* A stable random switch distance replaces the single 170 m boundary. The 18 distant vertices draw a narrow trunk and two masked crown lobes. Each lobe projects its horizontal and vertical radii using the eye direction. Rounded normals, varying tint and irregular gaps approximate foliage. The depth is still planar. Fade at the outer 1,250 m limit is unchanged.
* The Vulkan test bends the leader, checks branch sockets against the piecewise linear centreline, bounds limb lengths, measures the two new mask coverages and compares the optimized leaf evaluator against exhaustive lookup. The test samples the shader helpers. It cannot certify the final image or temporal stability.

## Grass assets

[Credits](../CREDITS.md) identify the free CC0 sources. [Input manifest](../models/grass/sources.json) pins each glTF, geometry buffer, diffuse and opacity map by URL and SHA-256. The importer accepts those specific layouts. It works in each mesh's local coordinates, ignoring presentation offsets. A reduced model retains complete, grounded blade components. Only complete seedlings retain detached seed heads. It normalizes height, preserves normals and UVs, groups five seedlings for Bermuda and pads unused triangles with degenerate vertices.

The YDG2 file is 6,312,656 bytes. After the 16-byte header are nine reduced and nine detailed meshes (198 and 2,304 vertex slots each, 32 bytes per vertex) followed by a 2,048² BC7 sRGB atlas with seven levels. Filter colour times alpha in linear light and divide by surviving coverage in the shader. The upper quadrants contain green and dry Grass Medium 01. The lower quadrants contain Grass Medium 02 and Grass Bermuda 01. The art is packaged for the existing indirect Flora path. No .yda, terrain mesh or save format changes.

* After the P3, surface, slope and scar checks, keep the existing woodland frond roll. The remaining grass uses a stable mix of meadow, straw and short forms. Dry savanna favours straw. Riverbank and high moisture favour the taller Medium 02 blades. Cool high ground uses the low Bermuda form as a visual proxy. The original density test still controls which cells can support any grass. Wetness darkens the colour. Snow lowers and partly buries the tufts.
* The ordinary draw uses three curved masked strips out to 62 m and a reduced mesh out to 24 m. Near the eye the strips contract as a cluster of three detailed meshes grows in between 6 and 2.5 m. The existing seed determines orientation. Wind and contact displacement act on height above the root. When the capped list fills, unclaimed cells keep the strips. This does not affect the save or the number of distinct plants.
* The extra draw submits at most 512 × 6,912 vertices. It uses up to 2,048 bytes of cell references per frame. The mesh and atlas payloads are 720,576 and 5,592,064 bytes respectively. Survey logs count detail separately from distinct plants. Older captures without grass_detail still report four draws. The per-patch record grew by four bytes.

To stage a fresh pack and compare it with the embedded version, use the commands below. The reproduction needs NumPy and ffmpeg, with network access only for missing sources when explicitly fetched.

    python3 -B models/grass/pack.py build/grass-sources build/grass-preview.bin --fetch
    cmp models/grass/grass.bin build/grass-preview.bin
    cmake --build build --target yd grass_test world_gpu_test -j6
    ctest --test-dir build -R '^grass$' --output-on-failure
    build/world_gpu_test
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/grass-meadow --only geometry-local --relief Documentation/evidence/planetary-geometry/grass/meadow.json --size 2560x1440 --validate
    python3 -B tools/geometry_report.py build/grass-meadow

Repeat with savanna.json and bank.json in different output directories. The cameras sample unmodified terrain at density 1. The test checks the actual biome at each anchor, root extents, normals and UVs for both mesh sets and the atlas layout. It cannot verify every contact on a slope or prevent grass crossing scattered rocks.

## Reproducing the geometry follow-up

Use the existing Release configuration from this worktree. Keep fresh output directories for each comparison. The first pair below uses the unchanged v1 recipe. The two local views use v2.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j4
    cmake --build build --target formations world_gpu_test
    ctest --test-dir build --output-on-failure
    build/world_gpu_test
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/new --only geometry --size 2560x1440 --validate
    VK_LAYER_VALIDATE_SYNC=1 build/yd --descent build/new --size 2560x1440 --validate
    python3 -B tools/geometry_report.py build/new
    python3 -B tools/geometry_compare.py build/reference build/new
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/bank --only geometry-local --relief Documentation/geometry-bank.json --size 2560x1440 --validate
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/rock --only geometry-local --relief Documentation/geometry-outcrop.json --size 2560x1440 --validate

For the second comparison in [review.html](evidence/planetary-geometry/review.html#renewal), capture the reference with 009511d and the trial with a0a5a67 in isolated builds. Compare the native PNGs before exporting JPEGs. The checked-in follow-up JPEGs preserve native dimensions and use lossy 4:4:4 compression. Raw JSONL archives use the same stem as their summary JSON. Capture command lines, seed, clock, resolution and weather initialization are the same in both runs. The comparator verifies positions, rotations, FOV, frame order, PNG dimensions and counters. It cannot infer cloud identity from the image. Compare the supplementary bank test with and without bank_buffer_m at the same local anchor.

### Stamp order and physical limits

* **strata** builds a warped valley with a talus apron. Seven resistant contacts cross both walls. Dip, crest shape, grooves and roughness vary continuously. See [the dry fixture](geometry-outcrop.json) and [the snow trial](geometry-beds.json). These are new local recipes. The default v1 survey still uses glacial.
* **watershed** operates on the baseline and all preceding stamps. Use a positive height as the maximum absolute change in metres and erosion from 1 to 128. Its seed is reserved. The solver sends rainfall and entrained material down the steepest four-connected path. Excess grade above 0.72 drives additional mass transfer. Deposition is local, with a closed perimeter and a common scale for all deltas when the depth cap binds. Conservation applies to the planar sample grid. A second watershed sees the first pass. Offset-only transport for older profiles is unchanged. The solver does not move P4's drainage graph or include future P7 scars.
* The finest mesh samples are still about 37 cm apart on the legacy planet. A displacement can be centimetres high without representing separate centimetre-wide shapes. Stones on authored terrain sample the supporting triangle, skip faces with an up component below 0.76 and shrink under regional snow. Tiny gravel still uses material normals. Snow does not add a collision surface.
* **crossing** selects the rock chamber designed for the 44 m cut in [geometry-crossing.json](geometry-crossing.json). The generated mesh has a fixed 22 m length, seed 4 and 2.65 m nominal radius. The other tool arguments apply to tunnel and arch as before. Preserve the relative placement of cut and crossing. Use the region test for traversal. The top route can be walked across the cut. Arbitrary pivots, scaling and flooding require new checks.

### Authoring and inspection

    build/yd-relief Documentation/geometry-landing.json build/assets/geometry 128 129
    build/region_test Documentation/geometry-crossing.json build/assets/geometry
    build/landing_test Documentation/geometry-landing.json build/assets/geometry
    VK_LAYER_VALIDATE_SYNC=1 build/yd --landing build/flight --relief Documentation/geometry-landing.json --size 2560x1440 --validate
    python3 -B tools/landing_report.py build/flight

The CPU executable reads a v2 recipe, the directory of compiled .yda files, an integer distance of 1–10,000 m, and 2–1,025 evenly spaced samples including the endpoints. It follows the camera tangent along forward. Success returns yd-transect/1 on stdout. Bad inputs return a nonzero exit with geometry_error on stderr. Sample coordinates are face and finest patch x,y. height_m is the continuous ground. offset_m is the authored term. water_m is initial depth. first_rock_m and top_rock_m use opposing vertical rays over 64 m from the ground, with null for no intersection. A ray is not a capsule fit test. cleared reports root exclusion by the rock and rectangle footprints. The river threshold is separate.

Optional v2 clearings take offset and turn in the formation frame, plus half as two positive half-extents in metres, each at most 40. They share 32 slots with automatic vault footprints. They select roots within 64 m of the pivot, leaving distant regions clear of the test. The automatic dimensions assume the supplied fixture shapes. Recomposing larger arches requires author review. The optional bank_buffer_m in [geometry-bank.json](geometry-bank.json) sets a uniform minimum bank offset for woody roots in that preview. The range is 0–15 m rounded up to 25 cm. Omission disables the rule. P3 edits are preserved. Flood stage can move beyond a fixed buffer. The trial does not remove existing grassland colour under rock.

### Capture and memory accounting

The normal descent is a camera replay. Its readbacks now stay in memory until after the moving sequence. The fixed 11 images need 154.7 MiB of CPU memory at 1440p RGBA8. Use python3 -B tools/geometry_report.py build/replay --flight on a descent-only directory. The separate landing run retains 12 images, 168.75 MiB. It uses 900 scripted vertical approach frames ending at hover and 720 terminal frames, two physics steps per frame, with an external chase camera. The seated legacy flight computer handles the last 24 m. The scripted approach has no computed velocity, thrust or orbital dynamics. Discard its speed field. The collision timer covers installed terrain, including cooking. Some CPU tests waited synchronously for terrain. Landing CSV tracks cumulative waits and rescues. These are offscreen samples without real-time pacing or full game logic.

For captures after G7, latency_ms starts at first continuous queue admission. A dropped and later readmitted request restarts its clock. admitted_ms extends that interval through staging and command recording. Both are maxima across uploads in that frame. gpu_copy_ms uses timestamps around the terrain transfer and its barriers, delayed by the reused frame slot. Zero means no measured transfer. PNG readback can still delay collection. draw_calls and dispatches count engine Vulkan recording calls, including indirect calls and shadow passes, excluding third-party overlays. Terrain triangle counts exclude the separate water draws. asset_geometry_bytes counts used vertex and index arenas. asset_pending is groups being read or waiting. asset_refused is cumulative. Driver heap use includes non-geometry allocations.

The fixed terrain pool uses 734,822,400 vertex bytes, 52,224 index bytes and two 11,481,600-byte staging buffers. Transient plants use 15,552,000 bytes for two slots, plus indirect data and edits. The compact stone records use 1,310,720 bytes including both shadow grids. No per-stone physics objects. The CPU trunk cache has 8,192 candidates. An eviction rebuilds the same cell from terrain and P3. See [the evidence](evidence/planetary-geometry/renewal/) for peak counts.

### Renderer research

The [NVIDIA forest article](https://raw.githubusercontent.com/NVIDIA-RTX/Whitepapers/main/blogs_demos/forest_blog/README.md), [Vulkan sample](https://github.com/nvpro-samples/vk_forest_ray_tracing) and [OMMLOD notes](https://raw.githubusercontent.com/nvpro-samples/vk_forest_ray_tracing/main/libs/ommlod/INTEGRATION_NOTES.md) distinguish animated geometry reuse from ray acceleration. Raster Flora retains shared templates, a GPU-built instance list and five indirect draws. Its near-tree distance now scales with focal length, plant height and wind speed, clamped to 0.68–1.10 times the seeded threshold. This is a motion heuristic. It does not implement skeletal collapse. For a future A-series importer, evaluate cached mesh simplification and motion schedules on skinned source plants before adding any micromap data. CPU proxy baking is possible independently. Consuming opacity micromaps, cluster templates and partitioned acceleration in ray traversal needs a separate renderer and supported extensions. No NVIDIA code or asset bundle was imported.
