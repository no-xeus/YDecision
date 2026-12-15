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

## Current checkpoint · feature branch

f398e81 validated Flora, 0ba3f5c added the trial profile and clock, fbc9755 added regional fields, 9dc3da6 connected edits, and d821dbc added solar lighting and Vulkan parity. The subsequent community and validation commit adds moisture-driven competition, trial soil controls, archive v3, dry map picks, orbit and saturation tests. See CodebaseAudit.md for timings and visual limits. CTest 7/7, GPU 20,480 samples passed and nine captures checked.

    cmake --build build -j8
    ctest --test-dir build --output-on-failure
    cmake --build build --target world_gpu_test
    build/world_gpu_test
    VK_LAYER_VALIDATE_SYNC=1 build/yd --shots build/review --only ecology --size 1280x720 --validate
    VK_LAYER_VALIDATE_SYNC=1 build/yd --descent build/flight --size 1280x720 --validate

Next use an isolated SDL preference directory and exercise the on-foot Ecology trials panel. Cut and trample, leave the region, restart, verify the same cells and reclaim. Stress large edit counts before extending automatic disturbance. Keep the trial radius opt-in and measure enlarged drainage and site placement before migration.

## Original validation checklist (historical)

Focus checks:
- CMake embeds flora.comp/vert/frag and compiles flora.cpp; GLSL and C++ scalar layouts match (FrameData, FloraPatch, FloraBlock, Plant, packed terrain surface).
- Validate nonzero indirect firstInstance feature support, capacity saturation, transfer/compute/vertex/indirect synchronization, frame-slot lifetime, descriptor and push-constant use.
- Fixed candidate levels 18 (trees), 21 (grass) are tuned for the existing 1000 km radius. Check terrain max_level and patch dispatch eligibility; never assume density or stable identities survive a radius change.
- Check grass pusher vertical distance (avoid bending foliage far above/below player), wind stability, plant/terrain morph alignment, debug overlays, moon/space/studio exclusion, site/road/crop/building exclusion where applicable, visible seams and LOD popping.
- Existing 4 m/s tangential wind is a placeholder; no weather simulation yet. No tree collision or persistent destruction yet.
- Use existing screenshot/benchmark options from main.cpp/README. Add review locations for forest edge, plain, dunes, snowline, coast and river after existing spots; restrict level() to land above sea level. Do not invent CLI flags.
- Extend world_test with deterministic ocean fraction, all 14 biome presence/weights, river terminal validity and shared flora hash checks, land review locations; distinguish CPU checks from actual GPU parity. Preserve existing grip/origin regression coverage.
- Record ground/flora compute/flora draw times, patch count, memory usage/budget, resolution, GPU, validation errors and observed forest/grassland quality. Capture screenshots on Radeon. Tune density only against evidence.

## After P0: execute P1–P3 in dependency order

P1: introduce explicit planet profile and testable CPU world clock (20-hour rotation, configurable acceleration). Exact circumference remains 30–35k km; 32,500 km is a provisional test profile. Preserve legacy profile/saves until migration is validated. Audit radius-sensitive terrain/noise/drainage, vegetation lattice, site/travel coordinates, atmosphere, shadow caching, floating origin, Jolt gravity and camera. Rotation/lighting must be consistent with reference frames; don't rotate mesh alone. Keep orbital period, tilt, star, calendar, gravity and atmosphere configurable; do not silently lock unknowns.

P2: regional environmental fields using stable body-local spherical keys, explicit units, bounded deterministic scheduling, versioned persistence, sparse local edits. Keep terrain vertex at 40 bytes unless measured need justifies change. No Vulkan dependency in simulation. Establish CPU tests before renderer integration.

P3: implement all existing biome behaviors (Ocean, Shore, Ice, Tundra, Boreal, Forest, Grassland, Savanna, Sand, Stony, Alpine, Snow, Riverbank, River); preserve enum/packing; continuous suitability, ecological communities, soil fertility/toxicity, vegetation recruitment, reclamation and persistent removals. Work from existing flora rather than a replacement renderer. Later P4–P7 in WorldEngine.md are dependent work, not part of P0.

## Acceptance and reporting

For each milestone report only: implemented behavior, commit/paths, actual tests with pass/fail counts, measured visual/performance results, unresolved risks, next task. Update Decisions.md, CodebaseAudit.md and DesignCompliance.md when behavior changes. Do not mark systems implemented merely because source exists or compiles. Preserve original world-design intent and performance targets; distinguish measured numbers from creator-reported baseline.
