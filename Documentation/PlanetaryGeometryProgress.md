# Geometry branch verification

G0 measured on 925783b with a separate capture harness. Uninstrumented base.png and base.log are native forest evidence. CTest 42/45 in parallel then all failures passed in isolation on the host (LeakSanitizer cannot trace under sandbox, vessel timing exceeded 8.33 ms under load). Probe L16 vertex max 0.605 µm, diagonal midpoint 4.309 mm. Radeon parity 20,480 samples passed. See [method and limits](PlanetaryGeometry.md) and [evidence](evidence/planetary-geometry/).

G1 · Experimental 257×257 local sculpt, shelf, glacial walls, incision, dune and drift offsets on Body. Geometry and world tests plus parity passed. G1 alpine oblique sees a close blue snow wall with little readable relief. Shadow relief still sees the procedural base only.

G2 · Geometry and weather tests and parity passed. 16 steps moved 16842.4 m summed absolute sample change on a 1 m grid with 0.0000061 m residual. Replaced an unrelated canyon axis after inspection. G2 shows a wooded terraced bank. Transport acts on offsets only. Glacial, drift and shelf shapes are presets, no simulated ice or wave transport.

G3 · Adaptive pruning retains 100 m contact range and original morph distances. G3 dry plain has small visible ripples and 253 terrain draws at 540p. Geometry, world, conflict and parity passed. Parent residual is an estimate. Skirts remain necessary and visual crack freedom is unproven.

G4 · G4 shows the exit and grass under a faceted vault. 22 m passage, 5760 triangles, 1453440 bytes. Sim walked from -14 to +17.794 m. Wall and roof rays hit, corridor ray clear. Single LOD keeps COLL on render mesh. Low texel density and arch UV warning. This covers a rock shell above ground only. Subsurface cuts, stacked levels and SDF comparisons remain open.

G5 · Geometry, ecology, parity passed. G5 shows angular stones and a thin twig. Two survey soil patches sample signed centimetre-scale relief, while near blades contribute small tapered debris with zero additional vertices. No physics for litter. Existing mud and weather shading retained. Snow drift is static.

G6 · Four focused tests and parity passed. G6 reveals angular roots and regular branches. Near woody vertex invocations rise 312 to 840 per instance. Foliage and needles remain masked planes. Fallen trees, actual bone reduction and physical branch contacts remain open. See research notes for hardware exclusions.

G7 · 256 queued plus 128 running or ready, priority replaced per selection, motion lead capped at 640 m. Three tests and parity passed. G7 shows the arch silhouette on a snowy shore. Frustum, horizon and existing GPU vegetation culling only. No depth-pyramid occlusion.

G8 · 768 rays at finest triangle centroids across two authored soil sites and a return visit, maximum Jolt difference 5.96 µm. Three installed tiles averaged 4.74 ms including mesh build. Eight focused tests and parity passed. G8 shows dark scar and stones. No controller for ground vehicles, no live landing or all-LOD contact guarantee.

G9 · Recipe, geometry, vessel tests and parity passed. G9 shows a U-shaped valley in snow. JSON preview accepts height, erosion, seed, heading, density and two budgets. Named fixture anchors only. C++ accepts arbitrary directions. No general editor or live recipe mutation.

## G10 native comparison

[Review locally](evidence/planetary-geometry/review.html) with the Git LFS images present. [Raw frame samples](evidence/planetary-geometry/samples.zip), [matched reference](evidence/planetary-geometry/matched.json), [trial](evidence/planetary-geometry/after.json), [pair checks](evidence/planetary-geometry/comparison.json). See [method](PlanetaryGeometry.md) for timer scope. The 45 still cameras and all 1,560 moving poses matched exactly. Paired runs include Vulkan synchronization validation. No upscaled measurements.

|RX 9070 XT, 2560×1440|Baseline GPU ms p50 / 95 / 99|Trial GPU ms p50 / 95 / 99|Trial render CPU ms p50 / 95 / 99|Terrain draws at end, before → after|
|---|---|---|---|---|
|Descent|13.38 / 14.21 / 14.66|11.39 / 12.16 / 12.55|0.90 / 3.11 / 3.50|428 → 240|
|Rapid turns|8.00 / 14.64 / 14.87|7.04 / 12.89 / 13.06|2.45 / 2.76 / 3.09|433 → 242|
|Forest at eye height|8.72 / 10.19 / 10.35|8.57 / 9.80 / 9.87|3.79 / 4.02 / 4.05|483 → 277|
|Forest at 90 m|11.29 / 18.05 / 19.32|10.75 / 18.53 / 18.98|0.79 / 1.06 / 1.16|455 → 254|

* Descent refinement pending on 47/1,320 frames, previously 107. Both peaked at 16 requested patches. Upload volume fell from 459,264,000 to 248,289,600 bytes. Mean worker build 3.06 ms per uploaded patch, peak request-refresh to completion 7.78 ms, peak CPU staging 0.28 ms. No pending refinement in the turn sequence. The camera stabilizes around 28 m altitude in an area without drawn plants. These results do not prove a 60 FPS landing.
* Across the entire review, peak observed device heap usage 1,670,234,112 bytes, 4,096 resident patches, 39,620 transient plants, 273 waiting plus busy jobs. Visible unmet demand can exceed submitted work. Peak worker latency reached 27.11 ms and peak staging 2.82 ms. The fixed pools include 734,822,400 terrain vertex bytes and 15,552,000 transient plant bytes across two frames. Three trial views exceeded GPU p95 of 16.67 ms, all at 90 m (canyon 17.12, forest 18.53, recovery 19.47). Reduced triangle count alone does not control fill or vegetation costs.
* The camera comparisons revealed a dune covering the close camera. The corrected trial restores the centre height after transport. G10 also adds a cut-and-cover tunnel separate from the paired rock passage. Jolt travelled from −36 m through the 22 m vault and up the other ramp to +49.12 m. At centre, ceiling 1.229 m above eyes, outside roof 5.452 m above floor. Rendered five more views along the route. No movement rescue in the test.
* Visual review found cloud-obscured 8 km frames and a hard line in the recovery sky already in the baseline. Snow fills much of the alpine image. The shoreline is snowy, the dry location still has scattered trees, and the river is flooded at eye height. The tunnel has angular walls and abrupt joins. The forest retains visible cards, thin branches and coarse debris. Neither image quality nor frame-time acceptance is complete.

## Disposition for review

Implemented and exercised locally are the immutable displacement interface, bounded transport, screen-space pruning, work limits, extra plant geometry, shared contact indices, optional assembly generation, survey recipes and replay tools. The landforms, cut-and-cover layout, branch response, camera choices and erosion rates are experimental. G1–G10 are partial against the complete mission. Open work includes better local tessellation, transitions under motion, weather accumulation, fallen vegetation and physical interaction, live P7 edits in shadows, geologic masks and drainage, connected multilevel caves, occlusion, broader SDK controls, interactive piloting and landing, and visual acceptance. Ground driving has no existing controller here. NV cluster, partitioned AS and opacity micromap paths were unavailable. No default planetary profile, asset ABI, spacecraft design, ecological archive or save migration changed.

Final validation passed [51/51 CTests](evidence/planetary-geometry/final-tests.log) and [20,480/20,480 Radeon parity samples](evidence/planetary-geometry/after-parity.log). No sync validation complaints in the paired runs. The driver reports a nonconformance warning. An interrupted repeat descent was discarded and rerun to completion. The local comparison page was opened in headless Firefox. Earlier phase captures at 960×540 are for inspection only.

Phase commits in order are G0 852d45f, G1 0d7ebca, G2 f96dd3e, G3 06429f1, G4 aa4d46f, G5 e457c0d, G6 8a1017b, G7 2f940f8, G8 098f166 and G9 ea911de. The G10 review commit includes this report, camera timing patch, native images and raw samples.

## Follow-up · foliage cost at 90 m

A fresh run of adf59c8 reproduced the high initial GPU times. The worst frames occurred early after switching views. Both runs keep the same 64 settled samples, including the slow ones. Under synchronization validation, native 2560×1440, RX 9070 XT, the new canopy path gave the following GPU times in milliseconds.

|Camera|Prior p50 / p95 / p99|Current p50 / p95 / p99|Plants drawn|
|---|---|---|---|
|Forest|10.71 / 18.90 / 18.99|8.23 / 11.77 / 11.91|33,726|
|Canyon|10.47 / 17.09 / 18.45|8.33 / 11.84 / 12.00|29,932|
|Recovery|11.24 / 19.78 / 19.99|8.84 / 12.18 / 12.30|34,484|

[Measurements and pixel checks](evidence/planetary-geometry/canopy/comparison.json) cover five heights per scene. All 15 runs retained camera poses and visible plant and terrain counts. At 90 m mean absolute difference was at most 0.0073 of 255 per channel, and one canyon pixel differed by more than five in any channel. Walking views have some larger individual differences. The existing card silhouettes remain conspicuous. This addresses the three earlier GPU p95 misses in the sampled views. No full-game frame budget guarantee. Seven focused CTests and Vulkan parity passed including four leaf masks on a 160×128 grid. See [evidence](evidence/planetary-geometry/canopy/).

## Follow-up · terrain shadow agreement

Against 473f744, the 15 native alpine, snow and canyon views retained all 64 settled poses and counts per view. At 90 m GPU p95 in ms went from 11.97 to 11.84, 12.85 to 13.05 and 11.92 to 11.79 respectively. The largest p95 increase was the orbital alpine shot, from 9.06 to 12.63 ms despite identical final RGB. These single runs include validation and do not isolate map refresh cost. See [measurements](evidence/planetary-geometry/shadows/comparison.json) and [raw samples](evidence/planetary-geometry/shadows/samples.zip).

The snow valley [before](evidence/planetary-geometry/shadows/before/geometry-snow-2.png) and [after](evidence/planetary-geometry/shadows/after/geometry-snow-2.png) show the ridge casting onto the floor. Edges remain coarse and the slope loses surface contrast in shade. The canyon bank darkens. All orbital frames were identical. [Vulkan parity](evidence/planetary-geometry/shadows/parity.log) measured a maximum 0.107465 mm displacement difference at 20,480 points, below the 2 mm test threshold. The separate base family still reaches 0.337 m. No validation errors, same RADV warning. [51/51 CTests passed](evidence/planetary-geometry/shadows/tests.log). Live scar depth remains absent from the mountain maps.

## Follow-up · placement beyond the fixed survey

[Local recipe](geometry-local.json) and [resolved placement](evidence/planetary-geometry/region/after/geometry-local.json) exercise a rotated ridge, shelf, cut, tunnel and arch. The initial plain flooded after excavation. A higher anchor leaves the floor 8.62 m above the reference radius. The new route checks dry ground at 100 samples under initial weather. Jolt [crossed the passage](evidence/planetary-geometry/region/route.log) with 1.2275 m clearance above the eyes and reached 49.123 m past the centre without rescue. Seven malformed imports left the prior field in place. Rebuilding the region reproduced the same inspection JSON.

[Empty](evidence/planetary-geometry/region/before/) and [placed](evidence/planetary-geometry/region/after/) sets have [matching cameras](evidence/planetary-geometry/region/comparison.json) at all five heights. The orbital and 8 km views show little change. The 90 m view shows the complete excavation and sharp ridges. At eye level the shell joins abruptly and its sides remain angular. The 55 cm view shows the sparse floor in front of the approach. This example suppresses plants and uses the existing stone scatter. The GPU p95 range of 7.31–12.52 ms applies only to these five native views on the RX 9070 XT. At walking height, render-thread CPU p50/p95/p99 was 4.24/4.66/5.04 ms and GPU was 8.34/8.52/8.52 ms. [Timing and residency](evidence/planetary-geometry/region/after.json) and [raw frames](evidence/planetary-geometry/region/samples.zip) include validation overhead. No Vulkan validation errors, same RADV warning. [Parity](evidence/planetary-geometry/region/parity.log) passed. This is a preview and traversal regression. General placement in a persistent playable world remains open.

All 52 test IDs passed on the final fixture. The [suite](evidence/planetary-geometry/region/ctest.log) stopped by signal during test 51 after 50 passes. [Tests 51 and 52](evidence/planetary-geometry/region/ctest-assets.log) both passed on rerun. As a negative control, running region_test on the [initial wet recipe](evidence/planetary-geometry/region/wet.json) returned 13 at the water check.

## G6 follow-up · woodland structure and understory

Compared with 971a4a1 on the RX 9070 XT, native 2560×1440 with synchronization validation. Same 64 settled frames per view, all 15 pairs matched in pose and plant and patch counts. [All percentiles and RGB differences](evidence/planetary-geometry/vegetation/comparison.json) and [raw frame samples](evidence/planetary-geometry/vegetation/samples.zip) use the canopy comparison method. Each scene ran in its own process. Frame timing includes other passes and is sensitive to clock changes. These are single runs.

|Scene|GPU p95 at 90 m, ms|GPU p95 at 1.65 m, ms|Flora draw at 1.65 m, final 16 mean, ms|
|---|---|---|---|
|Forest|11.86 → 11.71|8.64 → 9.64|2.916 → 3.926|
|Canyon|11.93 → 11.79|9.77 → 10.30|2.482 → 3.071|
|Recovery|12.28 → 11.89|9.14 → 10.16|2.763 → 3.816|

The more detailed ground and canopy cost time at walking height. Peak reported heap usage held at 1,670,234,112 bytes. At 90 m the three views still draw 33,726, 29,932 and 34,484 plants. Switching the crown layout changes many pixels, especially against snow. Counts do not measure canopy coverage.

* **Art.** Compare recovery [before](evidence/planetary-geometry/vegetation/before/geometry-recovery-2.png) and [after](evidence/planetary-geometry/vegetation/after/geometry-recovery-2.png). The sharp boundary between sparse foliage and solid crossed planes is less conspicuous. The distant crowns still repeat. Forest at [eye level](evidence/planetary-geometry/vegetation/after/geometry-forest-3.png) shows clustered ground plants and uneven bark. [At 55 cm](evidence/planetary-geometry/vegetation/after/geometry-forest-4.png) the leaflet pairs and thin stems are distinguishable. Fronds still look planar from some angles. The nine ecology and eight weather views at 1280×720 show clearing and recruitment, open terrain, sparse conifers, snow and inundated plants. Stills cannot verify motion or eliminate shimmer and individual LOD changes. Branch collision, fallen trees and plant cast shadows remain open.
* **Vulkan.** [20,480 samples](evidence/planetary-geometry/vegetation/parity.log) passed. Under a synthetic bend the largest socket deviation was 0.000000015 of plant height. Frond and distant crown masks retained 5,856 and 9,017 UV samples respectively. The optimized and exhaustive leaf tests agreed for all four kinds. Authored displacement stayed within 0.108 mm. No validation errors. The driver reports nonconformance and the layer warns about the deprecated VK_LAYER_ENABLES setting used for the paired runs. Use VK_LAYER_VALIDATE_SYNC=1 for new captures.
* **Regression.** All 52 IDs passed. [CTest](evidence/planetary-geometry/vegetation/ctest.log) passed 50 and reported a LeakSanitizer tracing failure under the sandbox on asset_stream and asset_damage. Both passed with their fixtures [on the host](evidence/planetary-geometry/vegetation/ctest-host.log).

## Follow-up · habitat-matched grass assets

Added authored grass meshes from Poly Haven under CC0, with source checksums and a reproducible packer. Medium green grass and its dry variant serve open/dry ground; a grouped Bermuda mesh serves wet banks. Selection keys off the existing biome moisture/dryness fields and keeps stable cell hashes. Close cells receive a bounded extra detail draw (512 index capacity); nearby surfaces retain the existing plant representation. Grass follows ground slope, wind, wetness and snow shading, and player flattening. `grass_test` checks packed geometry/atlas structure and meadow, savanna and riverbank species fixtures. `world_gpu_test` checks deterministic species and the detail limit. Review source at [models/grass](../models/grass) and [habitat fixtures](evidence/planetary-geometry/grass).

The native RX 9070 XT capture at 2560×1440 includes 12,557 visible plants and a peak 103 close grass instances; settled samples report five flora indirect draws. Authored foliage is distinguishable in the three habitat captures. This is an asset-integration check, not production art acceptance: there are only three source assets, habitat recipes are fixed, steep or rapidly changing soil joins are not validated, and shadow/occlusion behavior for the new mesh path needs broader flight coverage. No new GPU timing claim is made here. All 51 ordinary CTests passed; the two LeakSanitizer tests that cannot run under sandbox tracing passed on the host. Vulkan synchronization validation reported no errors in the native captures.

## Second survey on the geometry branch

G0 checkpoint against 009511d, descendant of the fetched engine 925783b. [Fresh native run](evidence/planetary-geometry/renewal/pre.json) and [45 views](evidence/planetary-geometry/renewal/pre-grid.jpg) include the grass and woodland commits. Vulkan parity passed on the RX 9070 XT. Validation reported the RADV conformance warning. Descent GPU p50/p95/p99 measured 11.65/12.35/12.81 ms. Finer patches were pending for 47 frames. The finest pitch is still 0.374507 m. Jolt matched 768 sampled triangle centres within 0.006 mm. The canyon eye intersects water, alpine lacks readable ledges and plants grow inside the vault. The report now checks transient counters even outside settled windows. Contact, geometry and report tests passed.

[G1](evidence/planetary-geometry/renewal/g1.png) · geometry-beds.json uses the new strata profile. Opposite slopes on the synthetic grid rose by up to 6.895 and 8.011 m per metre. Geometry, recipe and GPU parity passed. The snowy walking view shows an uneven dark ridge behind the stones. Heavy snowfall limits inspection.

[G2](evidence/planetary-geometry/renewal/g2.png) · The new watershed pass moves material according to the procedural ground plus prior layers. On a 1 m grid, 32 steps deposited 1,704.541 m³ with a −0.00000038 m³ balance and 1.5 m peak depth. Geometry, recipe, weather and Vulkan parity passed. The snowy valley shows an uneven apron and a sharp shadow edge. Local closed boundaries still constrain flow.

[G3](evidence/planetary-geometry/renewal/g3.png) · Packed fine and parent normal disagreements fell from 639/772 to 0/772 root duplicates. Level 2 passed 3,148 duplicate checks. Geometry, world, conflict and Vulkan parity passed. Orbital review shows cloud cover and a continuous limb. This checks equal-level normals, leaving mixed-level cracks and transition quality open.

[G4](evidence/planetary-geometry/renewal/g4.png) · The new crossing.yda (9,408 triangles, 1,557,040 bytes) has a chamber and lateral rock shoulders for a second route. Jolt cleared the lower route with 2.37 m above the eyes at centre and crossed 5.86 m above it with zero rescues. Four passage/region tests and parity passed. The arch and road-like roof are visible. The rim is too uniform, and the bake reports low texel density.

[G5](evidence/planetary-geometry/renewal/g5.png) · The authored scatter reconstruction matched 768 sampled triangle centres within 1.1 µm. Continuous height differed by up to 6.26 mm. Loose stones no longer stud the cut walls in the walking view. The camera-local snow cover shrinks exposed stones across the scatter grid. This represents burial visually. Contact, geometry and parity passed.

[G6](evidence/planetary-geometry/renewal/g6.png) · The entrance now opens onto plants beyond a stone-strewn clear floor. The floor material remains green. The bounded rock masks agree on projected CPU fixtures. Tree detail now accounts for projected height and wind. Six focused tests including vessel, grass and both local routes passed. Vulkan parity and validation passed. Foliage cards remain visible.

[G7](evidence/planetary-geometry/renewal/g7.png) · Two instanced batches submitted 1,269 stones in the forest walking view. The complete frame recorded 308 draw calls and four dispatches. Sparse stones, dense understory and a conspicuous smooth trunk remain visible. CPU tree potential is capped at 8,192 cells with eviction and return coverage. Four tests and parity passed. An initial build racing a source edit left cumulative counters in a stale object. The report rejected those samples. The repeat uses a pinned binary.

[G8](evidence/planetary-geometry/renewal/g8.png) · Ship, conflict, landing and fixture tests passed. The test reloaded a 1.75 m crash depression over raised soil. After a distant visit, feet returned 1.96 mm above continuous grade. Paired with [the first landing](evidence/planetary-geometry/renewal/g8.json), Jolt settled the legacy craft on four legs after the scripted approach. No hard impact or rescue. The final camera is obstructed by a crown. Legacy flight lacks trunk contacts and needs an explicitly cleared site. Radeon parity and synchronization validation passed. Keep the two separate flight phases in timing comparisons.

[G9](evidence/planetary-geometry/renewal/landing/flight-1619.jpg) · The authored clearing removed the intervening tree. The edge of the clearing is visibly rectangular. The [route inspection](evidence/planetary-geometry/renewal/transect.json) sees a ceiling at 4.077 m and the outer roof at 5.856 m above dry ground. Six fixture, recipe and traversal checks passed. Radeon parity and synchronization validation passed. The [landing run](evidence/planetary-geometry/renewal/landing/report.json) records contact on frame 1,327, with no pending terrain during terminal descent. This is a fixed approach and a 24 m live physics segment. The test does not establish a safe landing region for arbitrary ships.

G9 follow-up · A 6 m root setback on the dry riverbank reduced nearby CPU woody placements from 51 to 40. Compare [initial](evidence/planetary-geometry/renewal/bank/geometry-local-3.jpg) and [buffered](evidence/planetary-geometry/renewal/setback/geometry-local-3.jpg) images. Both use the same local dry camera, with trunks visible in the original channel and a clear channel on the repeat. [All five poses matched](evidence/planetary-geometry/renewal/bank-comparison.json). Walking GPU p95 rose 0.35 ms. The river surface still looks flat and bright. The bank check tests the packed distance and surviving root positions. No dynamic flood exclusion.

### G10 repeat and disposition

The [before](evidence/planetary-geometry/renewal/pre.json) and [after](evidence/planetary-geometry/renewal/final.json) summaries cover 009511d and a0a5a67. [Pose comparison](evidence/planetary-geometry/renewal/comparison.json) passed all 45 stills and 1,560 moving samples. Open [the local viewer](evidence/planetary-geometry/review.html#renewal) with Git LFS materialized to compare the 56 pairs. Checked in headless Firefox. Supplementary landing and local bank runs cover the later changes separately. The follow-up scene grid uses JPEG review copies at the original 2560×1440. No upscaling was measured.

|RX 9070 XT, sync validation, ms|Previous render CPU p50 / p95 / p99|Current render CPU p50 / p95 / p99|Previous GPU p50 / p95 / p99|Current GPU p50 / p95 / p99|
|---|---|---|---|---|
|Forest eye height|3.91 / 4.14 / 4.84|0.84 / 1.01 / 1.20|8.53 / 9.89 / 9.98|8.25 / 9.86 / 9.88|
|Forest at 90 m|0.83 / 1.29 / 1.44|0.80 / 1.49 / 1.58|8.43 / 11.82 / 11.87|8.39 / 12.22 / 12.24|
|Cave eye height|3.84 / 3.96 / 4.00|0.88 / 1.19 / 1.22|5.83 / 5.93 / 5.94|5.60 / 5.63 / 5.64|
|Descent|0.91 / 2.91 / 3.74|0.89 / 1.40 / 1.57|11.65 / 12.35 / 12.81|11.65 / 12.47 / 12.84|
|Rapid reversals|2.13 / 2.41 / 2.76|0.91 / 1.13 / 1.37|7.06 / 13.15 / 13.42|7.04 / 13.24 / 13.53|

The highest GPU p95 in the paired trial was 15.96 ms over dunes at 90 m. The peak reported heap was 1,669,906,432 bytes. Peak counters were 4,096 terrain slots, 39,620 transient plants, 46 detail indices, 270 waiting or busy jobs, 488 draw calls and nine dispatches. Zero refused assets. The descent ended with 240 terrain draws, 1,076,400 vertices and 2,088,960 triangles including skirts. Across 1,320 frames, 248,289,600 bytes uploaded and 47 frames requested finer detail. Required rendering remains dependent on asynchronous arrival. No proof of a stall-free game or stable 60 FPS in arbitrary scenes.

**Latency.** The paired run saw up to 246 ms from admission through worker completion at a camera jump. Frame 361 of the descent reached 757 ms through staging after a synchronous PNG write. [Repeating the flight with encoding deferred](evidence/planetary-geometry/renewal/deferred.json) matched both moving pose hashes and reduced peak queue-to-staging time to 39.13 ms. GPU copy with barriers peaked at 0.116 ms. Descent GPU p50/p95/p99 was 11.63/12.38/12.86 ms. First admission timing in the new code includes queue refreshes. Earlier worker times omit them.

**Landing.** The [cleared approach](evidence/planetary-geometry/renewal/landing/) has 84 frames awaiting finer terrain in the scripted phase. During the 720-frame physical descent no terrain or asset work was reported missing. Four installed tiles took 19.02 ms in aggregate with no synchronous waits in that run. Terminal CPU p50/p95/p99 was 0.99/1.34/1.56 ms including stepping. GPU was 5.86/6.01/6.10 ms. The raw landing.zip and flight.csv beside it cover the obstructed run. cleared.zip and landing/flight.csv cover the cleared one.

**Regression.** [57/57 passed](evidence/planetary-geometry/renewal/latest-tests.log) and [20,480 Radeon samples passed](evidence/planetary-geometry/renewal/latest-parity.log). Synchronization validation reported no errors. RADV emitted its usual conformance warning. These are incremental Release builds. No fresh clone, manual cabin playthrough, upscaled run or second GPU.

**Art.** The [dry strata](evidence/planetary-geometry/renewal/outcrop/geometry-local-3.jpg) expose steep bedded walls and fine vegetation. The bands repeat, and the low-density shell texture and hard joins need art work. Alpine snow and cloud cover still conceal detail. The paired canyon eye remains flooded. The separate bank and crossing fixtures give dry alternatives. The terminal chase camera clears the canopy after authoring. Screenshots cannot verify temporal shimmer.

|Scope|Review status|
|---|---|
|G0|Implemented audit, current captures, instrumentation and regression checks. Practical limits remain configuration-specific.|
|G1–G2|Experimental local strata, valleys, drifts, soil, dunes and conservative transport over inherited grade. Continental generation preserved. No regional drainage rewrite, glacial or marine process simulator.|
|G3|Partial. Existing projected pruning, predictive split queue and skirts plus shared face normals. No guarantee of mixed-level crack freedom, sub-decimetre mesh resolution or optimal budget distribution.|
|G4|Experimental local mesh chambers, arches and two traversable grades. Connected subterranean networks and sparse field extraction deferred.|
|G5–G6|Partial. Ground support, snow burial, root masks and wind-sensitive tree LOD exercised. Fallen trunks, individual needle geometry, dynamic snow contact, fine branch collision and plant cast shadows remain open.|
|G7|Partial. Bounded queues, derived trunk cache, GPU plant lists and instanced stone submission. No depth-pyramid occlusion or planetary database of authored placements.|
|G8|Partial. Character, rebasing, damage reload and terminal landing exercised. No ground driving controller, fully simulated orbital entry, collision for legacy craft against trees or general multilevel hydrology.|
|G9|Experimental CPU CLI and bounded JSON previews. No persistent editor, general species mesh import, regional save migration or live mutation.|
|G10|Paired native benchmarks and supplemental captures complete for the listed fixtures. Full gameplay and production visual acceptance remain open.|
|Hardware|NV cluster and partitioned acceleration extensions and opacity micromaps were absent from the tested driver. RT backend and OMMLOD integration deferred. Portable raster remains active.|

Follow-up commits by phase are G0 5ef66a9, G1 80418a4, G2 b998616, G3 e9934ad, G4 9daef50, G5 3be46ab, G6 8f75da1, G7 a0a5a67, G8 97874f4 and G9 7e904ec and 37d8abb. G10 contains the refreshed comparison and deferred capture check. No merge to engine.
