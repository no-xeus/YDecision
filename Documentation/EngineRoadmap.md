# YDecision engine roadmap | P0–P8

20 December 2026 · Engineering plan · Baseline [9183aec](https://github.com/no-xeus/YDecision/commit/9183aecbbf41a189d10d784e400e55fc359da373)

The goal is a continuous planetary environment with detailed geometry, lighting and simulation at street level. Use the first planet and Federation capital as engineering benchmarks. Defer missions, combat, player progression, playable districts and production art. Automated cameras, collision probes and diagnostic architecture provide the test cases.

P0–P8 here refer to engine work. [DevelopmentRoadmap.md](DevelopmentRoadmap.md) tracks gameplay delivery separately. The T and G numbers refer to [terrain formation and its validation gates](TerrainFormation.md). C numbers refer to the [capital benchmark](CityBenchmark.md). Keep confirmed world decisions in [Decisions.md](Decisions.md).

## Current position and execution order

| Phase | Evidence at the baseline | Next result |
|---|---|---|
| P0 · Shared terrain | CPU benchmark and software shader comparison passed | Verify Vulkan and Jolt against the same bake |
| P1 · Geometry | Regional T7 displacement tested on two rock classes | Filter detail by distance and build T8 geometry |
| P2 · Streaming | Patch staging bounded and terrain replacement tested | Stream height pages within measured budgets |
| P3 · City | C1 plans generated for eight seeds | Produce connected 3D diagnostic geometry |
| P4 · Weather rendering | Rain shader compiled | Validate shelter, depth and motion on hardware |
| P5 · Lighting | Planned for the capital | Establish a measured lighting baseline |
| P6 · Interiors | Planned | Prove visibility and residency across rooms |
| P7 · Persistence | Terrain identities and simulation replay tested | Persist local terrain and building changes across streaming |
| P8 · Regression | Individual checks available | Automate comparable runs throughout P0–P7 |

**First hardware session.** Freeze the procedural baseline and run the current CMake build, CTest, existing world GPU test and baked terrain GPU test. Record validation messages and worst mismatches. Add Jolt comparisons before switching any live terrain consumer. The default planet stays procedural during this work.

**In parallel with hardware preparation.** Develop P1 filtering and P2 residency on the CPU fixture. Start P3 with the current plan and explicit terrain revision. Use the P3 quarter for P4–P6. Define stable identifiers before expanding P7. Run P8 from the first change onward.

## Reference inputs and results

Use planet seed 2, 32,500 km circumference, 128 cells per face side, a 1,280 × 1,280 capital region at 50 m per cell and a 4,096 m city plan at 2 m per cell. Use city seed 1 for comparisons and 1–8 for variation. Preserve generator options, build revision and artifact identities alongside captures.

| Baseline check | Recorded result | Interpretation |
|---|---|---|
| Native CPU tests | Nine directly built suites passed | Full CTest and conflict regression remain open |
| Shader comparison | 47,104 Mesa software probes, maximum about 9.92 cm | Existing 20 cm tolerance applies to this comparison only |
| Detailed mesh | 21,125 vertices and 40,960 surface triangles, maximum centroid deviation 2.32 cm | Jolt ray hits still need measurement |
| Regional detail | 1,638,400 grid centres, maximum displacement 54.2 cm | All 6,724 city and 517,619 water centres retained baseline heights |
| Simulation | 866 regions, 3,200 hours, relative water drift about 2.8 × 10⁻¹⁵ | Weather and civilisation replays matched after reload |
| City generator | 4,087 plots at seed 1, eight seeds passed | Indoor connectivity and building volumes need separate tests |

Reproduce the generator and CPU checks using [BakedTerrain.md](BakedTerrain.md). Retain the coarse 64-side globe and 96-side tile as a data-path fixture only. It missed site and estuary criteria. Use fresh output directories and preserve legacy saves.

## P0 — One terrain source

1. **P0a · Input identity.** Validate versions, field types and sizes, projections, units, seed and radius. Add a manifest joining YDT, YDR, YDC, generator revision and input parameters. The current YDR parent fingerprint covers global heights and seed. The YDC header supplies the footprint without establishing its parent. Reject mismatches before replacing a working world.
2. **P0b · Sampling.** Keep world coordinates in double precision. Check every cell centre, all 12 face edges, eight corners and both sides of the regional blend. Compare bounded bicubic against the bilinear reference for overshoot, slope continuity, river placement and cost. Apply city grading and persistent damage once in the same order on each path.
3. **P0c · Rendering and physics.** Share transforms, revision and page data across `Body::height`, the relief pass and the collision mesh. Extend comparisons to underwater shelves, steep slopes, grazing views and LOD transitions. Cast Jolt rays against the exact active mesh, excluding skirts. Log the body, patch, triangle, revision, position and hit normal for each failure. Track interpolation, shader and collision error independently.
4. **P0d · Consumers.** Trace direct procedural height and climate calls. Rebuild drainage, weather, ecology, flora, civilisation and population fixtures. Test lake surfaces, closed basins, tides, river currents, regional boundaries, stale workers and save compatibility. Calibrate the provisional aridity-to-moisture conversion.

**Exit evidence.** Publish a clean build and test report, hardware shader comparisons, Jolt hit comparisons, conservation and replay checks, and a rollback test. Resolve unexplained mismatches before changing the default world.

## P1 — Geological detail and solid geometry

- **T7.** Filter the 64, 22, 8 and 3 m bands using sample spacing and view footprint. Preserve fine collision geometry when visual LOD changes. Compare filtered and unfiltered flyovers for shimmer, popping, edge drift and loss of silhouette. Keep channel, shoreline, settlement and tile-edge protection.
- Extend fixtures beyond sedimentary rock and loose sediment. Test granite, metamorphic rock, volcanic rock, basalt and limestone. Derive strata spacing, erosion resistance and fracture direction from geology. Measure displacement and slope per material.
- **T8.** Use deterministic asset placement for cliff faces, ledges, talus, boulders, arches, caves and overhangs. Anchor kit seams to the sampled ground and match material boundaries. Include collision proxies, bounds and stable identifiers. Keep geometry that can have multiple heights out of the single-height query.

**Exit evidence.** Compare fixed-scale sections and orbit, flight and near-ground captures. Report maximum seam gaps, intersections, protected-area displacement, surface-normal discontinuities, triangle counts and collision misses. Validate cave ceilings and arch undersides with multi-hit probes.

## P2 — Adaptive geometry and streaming

- Split the current full upload into versioned pages with border samples. Separate storage, decoding, CPU residency, transfer and GPU residency. Account for bytes and latency at every stage.
- Select detail using projected error, curvature and distance. Add hysteresis. Prioritize visible patches, then the predicted flight path. Keep a valid parent until all visible children and their dependencies are ready. Cancel obsolete requests and retire old GPU slots safely.
- Exercise orbit-to-ground descent, high-speed low flight, rapid turns, a sudden camera jump, a bake replacement during active jobs and constrained memory. The baseline replacement can briefly show no terrain.

**Exit evidence.** Record cold and warm p50, p95 and p99 frame times, CPU patch costs, upload bytes per frame, peak RAM and VRAM, queue depth, evictions, missed deadlines and blank frames. Require continuous coverage, bounded residency, no stale publication and no cracks on the recorded routes.

## P3 — Procedural architecture and capital geometry

- Preserve the natural estuary. Keep quays, canals, flood works and reclaimed land in versioned city edits. Convert C1 raster plots to shared polygon boundaries and building volumes. Retain era heights, buried doors, ruined plots and exposed party walls.
- Keep the upper city on its own structural grid. Check spans, pylon footprints, foundations, clearance and light wells. Preserve sky access in uncovered Old Town. The commercial port and naval base remain separate districts.
- Build a 150 × 200 m diagnostic quarter with a market street, open square, roofed courtyard, indoor passage, bridge, sunken lane, pylon and quay. Include both exposed and sheltered routes. Use untextured geometry, camera sweeps and proxy collision.
- Measure sheltered route length, connected entrances, isolated rooms and detours. Route tests should expose disconnected networks even when all plot counts pass.

**Exit evidence.** Rebuild city seeds 1–8. Check polygon validity, overlap, drainage, stair connections, overhead clearances and access to sunken levels. Publish plan-to-volume comparisons and geometry costs. Defer the playable and art portions of C2–C9.

## P4 — Atmosphere, clouds and rain

- Validate the existing rain pass first. Compare stationary and moving cameras, windows, roofs, under-deck shelter and open light wells. Check depth rejection, apparent speed, streak length, exposure and indoor leakage.
- Connect surface wetness, puddles, runoff and drying to precipitation and shelter. Add cloud shadows, industrial haze, fog and light shafts in separately measurable steps. Preserve regional climate differences and the 20-hour cycle.
- Keep the capital usually overcast and wet. Use overcast daylight, heavy rain, practical-lit night, storm and rare direct sunlight as repeatable states.

**Exit evidence.** Capture matched cameras and exposure across all five states. Record shelter failures, temporal artifacts, pass timings, memory and validation messages. Distinguish weather simulation from visible precipitation.

## P5 — Lighting, materials and reflections

- Establish direct-light and shadow references under open sky, beneath the deck and inside the courtyard. Test static lightmaps, dynamic probes and weather-dependent indirect lighting independently.
- Add clustered lamps and a bounded shadow budget. Compare local reflection probes and screen-space reflections across wet cobbles, glass, painted metal and standing water. Include occluded and off-screen reflectors.
- Calibrate stone, brick, plaster, slate, timber, concrete and metal in wet and dry states. Test decals, layered grime, moss and temporal filtering on thin geometry.

**Exit evidence.** Compare fixed-exposure captures with each technique toggled. Measure light leakage, ghosting, specular instability, shadow transitions, GPU time and VRAM. Approve the lighting greybox before authoring production kits.

## P6 — Interior visibility and residency

- Generate a room graph with portals for doors, windows, glazed roofs, galleries, lifts, shafts and deck openings. Connect underground, street and elevated layers. Track visibility, collision and simulation residency independently.
- Stream visible rooms and likely neighbours. Keep an exterior fallback while loading. Test closed and opening doors, glass, moving occluders, rapid camera turns and broken walls that change connectivity.
- Use the same openings for visibility, lighting and rain-exposure comparisons where their physical properties agree.

**Exit evidence.** Compare culled frames with an unculled reference at identical camera positions. Track missing visible objects, excess draws, room transitions, loading latency, light leaks and residency peaks. Require no missing visible geometry on the reference route.

## P7 — Environmental change and persistence

- Extend existing scars, conflict history, ecology and repair systems. Address edits by world identity, stable site and plot IDs, and local coordinates. Store deltas separately from immutable bakes.
- Exercise storm damage, flooding, vegetation disturbance, structural collapse and gradual repair as injected test events. Update collision, drainage, portals, material state and affected terrain pages together. Preserve visible repair history.
- Replay events across unload, reload, save, restart and a different worker schedule. Test interrupted writes, truncated archives, mismatched world identities, duplicate events and failed migrations. Keep the last valid state on failure.

**Exit evidence.** Compare revision histories, inventories, restored edits, replay outputs and save sizes. Verify conservation with resource extraction and repair enabled. Test legacy procedural saves separately from benchmark saves.

## P8 — Performance and regression throughout development

1. Pin commit, build flags, dependencies, hardware, driver, resolution, weather, clock, seed, camera paths, warm-up and sample duration. Establish hardware budgets from repeat runs before evaluating changes.
2. Run fast CPU tests on each change. Schedule longer multi-seed generation, streaming stress, replay and conservation runs separately. Keep hardware Vulkan validation, Jolt regression and visual capture jobs distinct.
3. Compare against the same reference build. Preserve scene inputs, raw timings, worst coordinates, captures and failure logs. Use per-pass CPU and GPU times, geometry counts, memory, streaming latency and percentile frame times.
4. Mark each check passed, failed, blocked or untested. Record any changed threshold and its rationale before reviewing the result. Keep an explicit fallback and validate rollback.

**Exit evidence.** A clean checkout can reproduce the benchmark, identify regressions and explain the cost of each enabled feature. Record hardware limitations explicitly. Compilation alone cannot establish runtime performance or visual quality.

## Handoff for each increment

Record the revision, affected systems, reproducible commands, fixture identities, before-and-after measurements, failures, evidence paths, remaining work and rollback method. Update [the technical audit](CodebaseAudit.md) and [decision register](Decisions.md) when implementation behaviour changes. Use [Architecture.md](Architecture.md), [WorldEngine.md](WorldEngine.md) and [AssetAuthoring.md](AssetAuthoring.md) for integration constraints.
