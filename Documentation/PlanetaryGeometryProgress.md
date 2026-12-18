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
