# Codex handoff — first-world ecology

Start on `feature/world-ecology-design`, PR #1. Baseline engine commit `01e3540`; design commit `7d3abe3`; Flora integration `e371706`. These are checkpoints, not instructions to reset the branch. The current working tree and newer user changes take precedence.

## Efficient working protocol

- Read this file and WorldEngine.md once. AGENTS.md remains binding. Read Decisions.md, Architecture.md, DevelopmentRoadmap.md and relevant DesignCompliance.md rows as required; do not re-audit the entire repository or summarize those documents back to the user.
- Start with git status --short, git log -5 --oneline, git diff --stat and existing build/cache paths. Inspect only affected files and direct callers; use rg and targeted line ranges. Avoid rereading unchanged files, listing assets, regenerating LFS content, or repeatedly fetching dependencies.
- Do the work, not another generic roadmap. Batch independent inspections and related edits. Prefer small patches and targeted tests while iterating, then full CTest once per coherent milestone. Keep output concise; capture logs and show errors/relevant metrics, not entire successful build logs.
- Reuse the user's existing build directory and pinned dependencies. Never configure a scratch build into the main build's dependency directories. Verify CMake source/build paths before configuring. Do not reset, clean, stash, overwrite or discard unrelated local changes. No destructive asset edits.
- Treat confirmed requirements as fixed and unresolved parameters as configurable/provisional. Do not ask the user to repeat decisions recorded in WorldEngine.md. Do not spend tokens choosing new lore, renaming biomes or designing unrelated systems.
- Do not claim a build, test, screenshot or performance measurement that was not actually executed. If a hardware or dependency blocker exists, record exact command/error and continue only independent safe work. Stop before changes that require an unvalidated dependency or incompatible save migration.
- Keep a brief checkpoint in this file or the audit when ending a milestone: commit, changed files, tests/results, remaining blockers, exact next action. Commit coherent changes separately; leave engine and PR merge untouched unless authorized.

## Current checkpoint · A7 integration on feature/asset-authoring

P0–P7 (engine 9ef5896) merged into feature/asset-authoring at 1c32b98, with fixes in 529755b and b5d176f. Not merged into engine; that waits for review. Frame keeps the assets' props_* fields before weather, ocean, waves and coverage, with offsets asserted in src/sky.cpp. GPU pass 3 is water and pass 4 is assets. Results: CTest 19/19 (also in a fresh clone without benchmark assets), Vulkan parity 20,480/20,480, and 0 validation messages across weather, conflict, `--only combined`, the 130 shots, descent and the four asset benchmarks. Weather card times match engine within 0.04 ms; 16 assets add 0.01–0.13 ms; memory rose from 1,402 to 1,418 MiB. Tables and open items are in AssetAuthoring.md "Integration with the living planet (A7)". Next: review, then the engine merge. Open: play in a window, a restart with placed assets, plants through props.

## Historical checkpoint · P7 feature branch

Implementation `b0927d9` on `feature/world-ecology-design`. See [CodebaseAudit.md](CodebaseAudit.md) for costs, comparison runs and visual findings.

- Use `Ecology::apply({sequence, hour, kind, bodyLocalDirection})`. Persist an ordered sequence with the mission outcome and reuse that ID on retries. Conflict, crash, traffic and security resolve at `weather->hour`. Pump outcomes use the world clock hour and P6's pending dispatch. A false return leaves the ledger and economy intact. Repeated delivery receipts reconcile with the existing mission stage on startup. The authored quest uses the success path.
- Walking wears a path. Hard planetary landings emit crashes from the fixed physics step. The on-foot Ecology trials panel also submits nearby impacts and security events. Reconstruction uses the saved year, ore and housed workforce. Unsecured regions suspend progress. Overlapping repeat hits share a permanent record with first/last hours and counts. The trial caps permanent sites at 1,024 plus the reserved pump outcome. Further distinct impacts are declined at capacity. The 256 most recently touched path stamps can age out.
- `src/conflict.cpp` projects immutable local damage from the ledger. Terrain, Jolt, water queries, stones, flora and crops use this projection. Nearby wrecks and damaged grain towers share their solid geometry with rendering. Navigation protection covers the authored pedestrian lanes, entrances and rail pad. Archives through YDREG 6 still load. Accepted events select YDREG 7.
- Reproduce with `cmake --build build -j8`, `ctest --test-dir build --output-on-failure`, `cmake --build build --target world_gpu_test`, `build/world_gpu_test` and `VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/p7-final --only conflict --size 1280x720 --validate`. Use `--only weather` for the P6 camera route. Final results were 11/11 CPU suites, 20,480/20,480 Vulkan samples and 16 validated captures. Local conflict frames 131–138 run from intact through six months, forest first and rail second.
- The stage-2 pump receipt reconciled once across two live game processes using isolated SDL preferences. The next playtest is prolonged walking and landing with frame-time tail measurements. Keep archive limits and site artwork provisional until gameplay review.

## Historical checkpoint · P6 feature branch

7cf8c75 adds src/civilisation.*, Weather grid access, Ecology v6, dispatch integration in main.cpp and residents.h, CMake and civilisation/site tests. Existing CMake build and CTest 10/10. Run build/civilisation_test for the 30-year ledger, replay and archive benchmarks. See CodebaseAudit.md for CPU, Vulkan and art results. Year-ten v6 adds 110,064 bytes over identical v5 weather. Keep archives off the frame path.

- Play initializes one aggregate per land node after archive import. The rail site uses Weather::region with nearest-land fallback. First-world Weather-only fixtures still write v5. Never infer population from visible residents. A faction's industrial share and the complementary civil share diffuse across shared edges and respond to local shortages. Both bid proportionally for finite ore. Civil works fund repairs first, then fertility, habitat and mobile toxin treatment. Crops are primary production. Pumped m³ go to reserves or household and irrigation sinks. Neighbor trade transfers actual food surplus. Population balance includes displaced people.
- The grower's receipt queues the pump outcome once, including existing stage 2/3 saves. Successful delivery returns displaced households when safe and increases demand, withdrawals and emissions. Civilisation::dispatch(false, clockHour) is the adverse fixture. The authored quest has no failure branch. Dispatch and Ecology are separate files. Reconciliation handles an already saved receipt, but a failed dispatch write can leave the files out of step. Exercise with an isolated SDL preference directory before changing the retry policy.
- **Original P7 brief.** At the affected simulated hour, resolve a land region and call destroy(region, damageFraction, displacementFraction) once per event. It suspends works, adds damage and moves housed people into the local displaced cohort. Call secure(region, weather) when safe. Read at(region) for damage, peakDamage, repaired, safe, secureSince and displaced. One trial month equals one twelfth of the saved year. Six months take 1,600 h at 160 rotations/year, rounded up to a rotation boundary. Workforce or ore shortage delays recovery. Full displacement requires outside help. A new hit interrupts work. Add deduplicated event IDs and sparse scars separately, test save/reload mid-repair and retain visual history after capacity recovers. No event log, cross-region refugee routes or wreck rendering yet.

## Historical checkpoint · P5 feature branch

efe66f1 adds src/fauna.cpp, Weather interfaces and shared edge cache, Ecology v5, tests/fauna_test.cpp and CMake registration. CTest 9/9, Radeon terrain parity 20,480/20,480 and eight validated weather views. Weather 52.52 µs/hour, GPU 4.78–6.53 ms, water 0.068–0.326 ms. See CodebaseAudit.md for archive growth, GPU peak differences and limits. Reuse the P4 build commands below plus build/fauna_test.

**Original P6 brief.** Start with a deterministic settlement demand fixture on the first world. Resolve a body-local direction with Weather::region. Read stock before allocating conflicting demands in stable faction order. Credit only the amount returned by extract. Test shortages, demographic response and replay before connecting missions. Schedule transactions at fixed planetary hours after catching up the existing Ecology backlog.

- Weather owns 866 regions. Animal and plant amounts are trial tonnes of biomass, ore is tonnes and freshwater is actual aquifer m³. Capacity means the latest carrying capacity for living stocks and initial reserve for ore. Groundwater has no modeled ceiling. Gross production and consumption include recharge and baseflow for water, growth and biological losses for living stocks. Migration uses arrivals and departures. External founders also count as arrivals.
- Use quality and manage for explicit habitat work in [0,1]. Severe regional cutting lowers quality. Keep economic costs and permissions in P6. Check history for total biomass, event counts, latest planetary hours and refuge. Call restore only after global loss and habitat recovery. A successful event releases 2% of local capacity. Natural spread uses neighboring suitable regions each rotation.
- Trial trophic populations and mean marine depth are regional approximations. Individual Flora edits remain separate. No economic prices, species lore or settlement behavior established. Preserve legacy imports and avoid treating the larger archive as a per-frame snapshot.

## Historical checkpoint · P4 feature branch

e14091b and b780b37 implement clock-driven weather, catchment routing, v4 persistence and skiff tests in src/weather.*, src/ecology.* and tests/weather_test.cpp. 75b88aa connects src/main.cpp, terrain, sky, renderer, GPU timing and shaders. No engine merge. CTest 8/8 and 20,480 Radeon terrain samples passed. Inspected eight weather captures with zero final Vulkan complaints. Water cost 0.069–0.323 ms at 1280×720. See CodebaseAudit.md for measurements, trial parameters and visual limits.

    cmake --build build -j8
    ctest --test-dir build --output-on-failure
    cmake --build build --target world_gpu_test
    build/world_gpu_test
    build/weather_test
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/p4 --only weather --size 1280x720 --validate

The on-foot Ecology trials panel advances an hour or injects a mobile pollutant load. Use isolated preferences for experiments. The maritime slice is a CPU fixture. River stage follows the bed and ocean intersection is approximate. No blocker for P5 habitat inputs. Next use Weather::water at stable body-local directions to test habitat capacity before introducing resource withdrawals. Retain moving river and shore LOD comparisons as a rendering follow-up.

## Previous checkpoint · P0–P3

f398e81 validated Flora, 0ba3f5c added the trial profile and clock, fbc9755 added regional fields, 9dc3da6 connected edits, and d821dbc added solar lighting and Vulkan parity. 3ce2a85 adds moisture-driven competition, trial soil controls, archive v3, dry map picks, orbit and saturation tests. See CodebaseAudit.md for timings and visual limits. CTest 7/7, GPU 20,480 samples passed and nine captures checked.

    cmake --build build -j8
    ctest --test-dir build --output-on-failure
    cmake --build build --target world_gpu_test
    build/world_gpu_test
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/review --only ecology --size 1280x720 --validate
    VK_LAYER_VALIDATE_SYNC=1 build/yd --descent build/flight --size 1280x720 --validate

For follow-up validation, use an isolated SDL preference directory and exercise the on-foot Ecology trials panel. Cut and trample, leave the region, restart, verify the same cells and reclaim. Stress large edit counts before extending automatic disturbance. Keep the trial radius opt-in and measure enlarged drainage and site placement before migration.

## P4 scope — weather, hydrology and oceans

Implement in dependency order, using existing P1–P3 interfaces and scheduler. Inspect only relevant code and its direct callers.

1. **Regional weather:** evolve temperature anomaly, humidity, pressure proxy, cloud coverage, wind vector, precipitation rate and storm intensity from baseline climate, seasonal/solar forcing, regional transport and pollution. Use a bounded fixed simulation step independent of frame rate; use spherical neighbor topology and conservative transport for tracked mass. Maintain prolonged overcast, rare direct sun, strong seasonal extremes, but permit regional diversity and calm intervals. Do not equate pollution directly with storm probability without a defined mechanism.
2. **Weather rendering:** feed actual weather to existing sky/cloud and Flora systems; replace placeholder wind. Add rain/snow, surface wetness, puddles/mud where appropriate, fog, lightning/storm lighting and snow accumulation/melt. Rendering consumes snapshots; no gameplay state is owned by Vulkan. Avoid terrain vertex growth and expensive global per-frame updates.
3. **Hydrology:** use existing drainage topology and regional water state. Track rainfall/snowmelt, infiltration, evapotranspiration, groundwater, runoff, river discharge, downstream transport and dry channels with explicit units and time steps. Conserve water and pollutant mass except declared sinks/sources. Provide river surface elevation/flow and a shared collision/query interface; avoid visual-only rivers or inconsistent CPU/GPU carved terrain. Floodplains and banks respond to discharge, soil and season. Do not regenerate global drainage every frame.
4. **Ocean:** implement sea surface, coastal transitions, waves driven by weather, currents and configurable tides, water depth, underwater lighting/visibility and salinity/temperature/oxygen fields where justified. Ocean and rivers must support consistent surface/depth queries for swimming, vessels and later physics; include a minimal navigable maritime vertical slice using existing controls or a clearly documented test fixture. Do not pretend full shipping or fishing gameplay exists. Expose marine habitat, fishing capacity inputs and pollution transport for P5; stable locations for future wrecks and ports.
5. **Integration:** weather updates soil/vegetation and water; rivers move pollution into seas; coastal/ocean state feeds weather through evaporation and thermal forcing. Use explicit ownership, deterministic seed/time, regional aggregation, interpolation, sparse local detail, versioned persistence and existing world clock. Preserve all 14 biome IDs, 40-byte terrain vertex contract unless measured justification, body-local coordinates, origin rebasing and existing saves.

### P4 acceptance

- CPU tests: repeatable weather for same seed/time, frame-rate and streaming independence, hemisphere/season behavior, spherical seams, rainfall/runoff mass balance, dry/flowing river transitions, pollutant conservation, sea/river surface continuity, save/load, and bounded long-running simulation.
- Rendering/physics: inspect storm, calm overcast, rare sunlight, snowline, flooded riverbank, coast, open ocean and underwater views; verify no clipping/seams, vegetation wind agreement, and safe traversal/float/depth queries. Test Radeon Vulkan validation and measure CPU/GPU timing, VRAM, streaming and water draw costs. Use existing screenshot commands or document any new options.
- Run all existing CTest suites plus new focused tests. Record actual results, not assumptions. If GPU access is unavailable, label visual/physics checks outstanding. Do not mark P4 complete on compile alone.
- Commit coherent slices; update audit, decisions and compliance only with verified outcomes. Do not merge engine. P5 (fauna/resources) follows P4; avoid implementing P5–P7 prematurely.

## Acceptance and reporting

For each milestone report only: implemented behavior, commit/paths, actual tests with pass/fail counts, measured visual/performance results, unresolved risks, next task. Update Decisions.md, CodebaseAudit.md and DesignCompliance.md when behavior changes. Do not mark systems implemented merely because source exists or compiles. Preserve original world-design intent and performance targets; distinguish measured numbers from creator-reported baseline.
