# Working on YD

Read Documentation/Decisions.md, Architecture.md and DevelopmentRoadmap.md in Documentation/ before changing systems. Use Documentation/DesignCompliance.md for source paths and risks. README.md covers controls and asset commands.

- Preserve the working tree, LFS originals, artist inputs, motion credits and existing saves. Stage experimental bakes separately.
- Keep world positions in double precision and simulation independent of Vulkan. Test CPU and shader terrain together.
- Share Look and Figure across residents and both player views. Keep appearance independent of capabilities and history. Preserve slot order, names, coverage bits and bone indices.
- Develop the first playable world before adding maps. Leave names, institutional lore and body identity open. Record proposals separately from decisions.
- Build with CMake and run CTest. Report Vulkan, art and performance checks separately. Update the audit and decision register when behavior changes.
- For spacecraft read Spacecraft/CODEX.md and Documentation/Spacecraft.md. Preserve travel away from the helm, deck movement, sleep, repairs and passenger interactions. Distinguish creator-confirmed behavior from checkout evidence. Keep instruments truthful, both camera views consistent and reference artwork local.

Keep character refinements in models/fit.py separate from the authored body.mesh. Recheck shared player and resident looks, both cameras, shadows and [pose diagnostics](Documentation/Clothing.md) after fit changes.

## World ecology / Codex handoff

For first-world terrain, biome, flora, climate or ecosystem tasks, read [Documentation/CodexWorldHandoff.md](Documentation/CodexWorldHandoff.md) before editing. It contains the immediate work queue, accepted design constraints, validation gates and token-efficient workflow. Do not restart the architecture discussion or repeat completed audits.

## Spacecraft SDK / Opus handoff

For spacecraft authoring, flight, onboard systems or ship runtime work, read [Documentation/SpacecraftDesign.md](Documentation/SpacecraftDesign.md) and [Documentation/SpacecraftSDKHandoff.md](Documentation/SpacecraftSDKHandoff.md). The design contract records the newer creator decisions; the historical Spacecraft.md audit is evidence of an earlier checkout, not a replacement specification. Follow the S0–S10 acceptance gates, preserve existing gameplay, and report verified results separately from proposals. Work on feature/spacecraft-sdk until reviewed.

## Planetary environment authoring / Astra handoff

For geographic editing, world population, architecture, infrastructure or environment rendering tasks on feature/planet-authoring, read [Documentation/PlanetAuthoringDesign.md](Documentation/PlanetAuthoringDesign.md) and [Documentation/PlanetAuthoringHandoff.md](Documentation/PlanetAuthoringHandoff.md). Reuse integrated P0–P7/A0–A7; do not redo them. Keep authored content separate from persistent simulation edits, use local origins and double world transforms, follow E0–E10 acceptance gates. Do not merge or alter other agents' worktrees.
