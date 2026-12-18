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
    cmake --build build --target world_gpu_test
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
* Each record selects an integer spot from 8 to 13 (forest, plain, dunes, snowline, shore, river) in travel.cpp and turn in degrees from its camera heading, −360 to 360. radius is 1–10,000 m, signed height at most min(radius, 500) m, seed is uint32, erosion is 0–128 offline transport iterations. Use sculpt for a smooth-edged plateau or depression, glacial for a U valley, shelf for a coastal bluff, gorge for a drainage-linked bank, dune for a warped sand wave, drift for static accumulation and soil for microrelief. Each tile holds 257² float offsets, sampled bilinearly in a double tangent frame. The actual mesh resolution still limits representation. Large scales inherit planet.cpp. No hydrology rerouting, geography replacement, optional-preset GPU shadow map, or persistent terrain editor.
* Inspect rendered LOD with --overlay 3. Masking via P7 scars follows all authored offsets. Order is independent of mesh residency. The recipe is an initial condition, with no live reload. Existing .yds loading is unchanged.
* Generate rock shells with python tools/formation.py build/assets/geometry --length 22 --clearance 2.65 --seed 4. Length range 1–80 m. Clearance is a nominal inner radius (2.4–10 m). Varying it does not prove a collision-free route. Shift+F7 on foot replaces the temporary yard with a tunnel 14 m ahead. Use level open ground. No persistent placement. Origin is the centre of the passage at grade, forward is local −Z. Passages are authored .yda collision meshes. Existing assemblies can place them at unit scale. Nesting a mesh shell under an intact heightfield cannot create an entrance.
* Mesh choice was driven by the existing static proxy and streaming support. At 10 cm a dense 12×12×24 m signed-distance volume alone needs 3,456,000 samples or 6.59 MiB at 16 bits before extraction. The tunnel file measures 1.39 MiB with collision and compressed material. These are storage comparisons, not a measured SDF implementation. Sparse fields, meshing joins and multilevel excavation still require separate testing.
