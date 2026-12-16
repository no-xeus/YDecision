# World Engine — Living Planet Specification

Status: **CREATOR-CONFIRMED requirements / IMPLEMENTATION PROPOSED**  
Baseline: `engine` at `01e35403332e05c4cfcb9a3701c23fecc9e86b35` (2026-12-15).  
Scope: first inhabited planet. This document does not assert that the proposed systems are implemented.

## 1. Existing foundation (verified)

- `src/planet.h/.cpp`: deterministic height, annual-mean temperature, moisture, rain shadow, 14 biome classifiers; `shaders/relief.comp` mirrors the height calculation.
- The 14 enum entries, in stable order, are **Ocean, Shore, Ice, Tundra, Boreal, Forest, Grassland, Savanna, Sand, Stony, Alpine, Snow, Riverbank, River**. Do not renumber this enum or reinterpret saved/packed bits without migration.
- `src/rivers.cpp` places a drainage network; rivers are not yet physically carved or rendered as water.
- `src/terrain.h`: six cube-face quadtrees, 40-byte terrain vertices, 4096 terrain patch slots, packed two-biome blend plus moisture. Keep shader and C++ packing synchronized.
- `src/flora.h/.cpp` and `shaders/flora.*` exist but are **not built or drawn**: `CMakeLists.txt` currently omits them. Flora regenerates deterministic vegetation each frame; there is no persistent plant state.
- `src/world.h`: positions are metres/doubles, Body/Air contain static parameters, and planet/moon positions are static. No global environmental snapshot exists.
- `tests/world_test.cpp` checks height bounds, sub-millimetre smoothness, camera coordinate precision, quadtree parent morphing, cube-face seams, streamer bounds, and camera descent.

## 2. Creator-confirmed planetary design

- Equatorial circumference **30,000–35,000 km**, exact value not yet decided. Radius = circumference/(2π), approximately **4,775–5,570 km**. **32,500 km is only an example midpoint, not a confirmed choice.**
- One rotation takes **20 planetary hours**; darkness is prolonged. Detailed local daylight depends on axial tilt, season and latitude. Cloudiness must not be confused with astronomical night duration.
- Planet is closer to its star, but stellar luminosity, orbital radius, eccentricity, tilt, year length, atmosphere and surface gravity remain **undecided**. Do not hardcode a climate without those choices.
- Original geographical generator: about **59% ocean**, two major continents plus islands, mountains up to about 7 km, plains and arid interiors.
- Dense human population and many faction-controlled territories, with high pollution, cloudy/rainy conditions, storms, limited direct sunlight and extreme seasons.
- Terraforming reclaims damaged/degraded land, improves fertility, helps process pollution and raises settlement carrying capacity; high fertility is common in engineered regions, not necessarily in every untouched region.
- Vegetation is dense and rapidly reclaims abandoned land/infrastructure, conditional on species, soil, water and management.
- Missions, conflicts, vehicle movement, crashes and explosions modify the physical world and regional ecology, including trails, forests, ground, wreckage and recovery.
- Resource reserves are bounded. Renewable resources may replenish; overconsumption alters populations, habitats, terrain, economy and relevant climatic mechanisms. Non-renewables do not spontaneously refill.
- Species can go regionally or globally extinct; global restoration/reintroduction is an event with prerequisite habitat recovery and gradual repopulation.
- Following a conflict, ordinary repair/reclamation progresses over **six planetary months** with visible restoration evidence. Do not erase structural/historical scars at a timer deadline; recovery depends on safety, resources and workforce.
- Mission actions that protect/improve settlements can raise population, demand, resource use and pollution; damage and failed missions can lower population, displace residents and degrade regional capacity.
- Oceans are playable and consequential: shipping, fishing, wrecks, marine ecosystems, currents, pollution and coastal industry.

## 3. Proposed simulation model

Separate **immutable procedural baseline**, **time-evolving regional state** and **sparse persistent local modifications**.

1. **Baseline**: planet height, land/sea, annual-mean climate, existing biome pair and river placement. Remain deterministic across CPU/GPU and LOD.
2. **Regional state**: temperature anomaly, precipitation, soil moisture/fertility, groundwater, pollutant concentrations, biomass, species inventories, renewable/nonrenewable reserves, population, infrastructure, faction influence, terraforming facilities and recovery capacity. Use dimensional physical units where possible, not ambiguous universal 0–100 values.
3. **Local modifications**: stable coordinates/IDs for trees removed, trails and soil compaction, ground deformation, debris, crashes and repairs. Persist independently of terrain patch residency.
4. **Rendering**: derive mesh/material/plant state from baseline plus regional/local layers; never make render-frame visibility authoritative for simulation.

Biome labels are *ecological potentials*, not complete world state. Keep current 14 values and packed GPU representation at first; add continuous suitability/ecotone data through separate fields rather than increasing the existing vertex stride prematurely. Local microhabitats (forest edges, wetlands, ridge, canopy gaps, contaminated land) can cross biome labels. Terraforming, faction control, fire and conflict are overlays, not new baseline biome IDs.

### Dependency graph

Astronomy/rotation → stellar exposure and climate → hydrology/soil → habitat and biomass → food/fishing/wood availability → population/economy/factions → pollution/land use/conflict → atmospheric, water and terrain effects → ecological recovery. Each arrow must have a definable, testable cause; **resource overuse does not automatically trigger storms** without an emissions, land-cover, ocean or climate mechanism.

### Time

Use **20-hour planetary rotation** for astronomical time; choose a configurable, save-versioned gameplay acceleration factor (e.g. 10× only as a test preset). Separately schedule weather, soil, plants, fauna, demographics and repair updates; ensure aggregation over unloaded areas does not require per-frame simulation. Define a month in the planetary calendar before using a six-month expiry. Save timestamps in planetary simulation units; do not tie persistence to real-world wall-clock time.

### Ecosystem mechanics

- Candidate plant placement stays deterministic via `shaders/flora_hash.h`; survival, visual state and removals depend on species suitability, local substrate, competition, disturbance and persistent state.
- Favor regional population/biomass/age cohorts for offscreen flora/fauna. Instantiate individual plants and animals only near active areas. Keep migrations and extinction histories distinct.
- Model pollutant movement by air, runoff, groundwater and sea currents. Track contamination independently from fertility.
- Model material-specific recovery: soil compaction, ash, deadwood, road repairs, regrowth, wreck corrosion, salvage and structural reconstruction have separate speeds and stopping conditions.
- Explicitly classify resources: renewable (freshwater, fisheries, biomass) versus effectively nonrenewable (mineral deposits). Track extraction, inflow, consumption and conservation per region.

## 4. Implementation order and acceptance gates

**P0 — Existing Flora and baseline tests.** Integrate flora source/shaders in CMake, renderer compute/draw and per-pass instrumentation; validate C++/GLSL placement and vegetation density on Vulkan hardware. Preserve all six existing tests. No claim of completion until compiled and visually checked.

**P1 — Astronomy and dimensions.** Centralize radius configuration without silently changing migration/saves; check camera, travel, world bounds, terrain LOD, far-origin rebasing and Jolt objects. Implement a testable planetary clock separate from graphics; do not introduce naive rotating world-space physics while the current orbital model is static.

**P2 — Regional environmental fields.** Add sparse/cubed-sphere or equivalent region addresses, explicit units, interpolation, deterministic update scheduling, persistence and versioned serialization. Do not bloat `terrain::Vertex`.

**P3 — Biome ecotones, soil, flora lifecycle.** Configure species and community rules, local fertility, edge conditions, reclamation and persistent cutting/trampling; ensure CPU and shader material/biome parity.

**P4 — Weather/hydrology/oceans.** Coherent storms, rainfall, rivers with actual flow/water, sea currents, pollution transport and coastal/underwater resources.

**P5 — Fauna and resources.** Regional populations, carrying capacity, trophic dependencies, extinction/restoration events, extraction and mass-balance tests.

**P6 — Civilisation, terraforming and missions.** Regional demography, settlements, faction influence, resource use and mission consequences with explicit constraints and save/load testing.

**P7 — Conflict scars and six-month recovery.** Event-sourced disturbances, sparse terrain/vegetation edits, persistent wrecks, repaired surface materials, interrupted recovery, archaeological scars and streaming-safe state.

At every gate: maintain double-precision simulation coordinates, keep Vulkan as a display layer, run CMake/CTest, validate shader/CPU parity, record frame/VRAM costs and visually inspect forest, grassland, shore, dunes, river and snowline.

## 5. Required tests

- Climate/biome distribution and all 14 enum values; ocean fraction sampled with reproducible seeds.
- Biome continuity over cube-face edges; terrain morphing and full CPU/GPU relief parity.
- Stable deterministic plant keys under LOD changes, streaming and world reload.
- Regional update invariance under different render FPS and unloaded/loaded simulation cadence.
- Resource conservation, depletion, replenishment limits and extinction/reintroduction.
- Pollutant transport bookkeeping and physically meaningful regional outcomes.
- Population/food/water/capacity relationships for missions and faction actions.
- Environmental disturbance replay after save/load, repairs visible before cleanup, and recovery after six *defined planetary calendar* months.
- Orbit, origin shifts, landing/ground contacts and 120 Hz physics stability on enlarged/rotating worlds.
- Measurements: terrain-patch build time, flora compute/render time, GPU VRAM, regional CPU cost and serialization cost.

## 6. Unresolved implementation parameters

Exact circumference, rotation axis/tilt, orbit and star luminosity, planetary year/month definition, speed multiplier, atmosphere, gravity, total population, initial faction geography, authoritative resource units, land reclamation rates and persistent-world storage limits. **These are not defaults to invent silently.**

## 7. Repository conventions and related docs

Follow `AGENTS.md`, `Documentation/Architecture.md`, `Documentation/Decisions.md`, `Documentation/DevelopmentRoadmap.md` and `Documentation/DesignCompliance.md`. Preserve current first-world playable-loop priorities; add planet ecology as staged work, not as a claim that all systems currently exist. When development begins, record each implemented change and testing evidence separately from proposals.
