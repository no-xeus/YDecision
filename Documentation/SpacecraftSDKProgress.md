# Spacecraft SDK — handoff for context resets

Read first after a reset; keep under a page. Contract and reference: [SpacecraftSDK.md](SpacecraftSDK.md).

* Worktree `/home/noxeus/.config/.YD-sdk`, branch `feature/spacecraft-sdk` (pushed to origin). Do not merge into engine.
* Build: `cmake -S . -B build -DFETCHCONTENT_FULLY_DISCONNECTED=ON -DFETCHCONTENT_SOURCE_DIR_<GLM|IMGUI|JOLT|SDL|VKHEADERS|VMA|VOLK>=/home/noxeus/.config/.YD/build/_deps/<name>-src`
  (sources are read only), then `cmake --build build -j12 && (cd build && ctest -j8)`.
* Never touch the main tree `/home/noxeus/.config/.YD` (dirty, user's), `.YD-asset` or `/tmp/yd-ecology`.

| Stage | State | Commit | Evidence |
|---|---|---|---|
| S0 baseline and contract | done | 6536d26 | 19/19 CTest, 11.8 s. Map and contract in SpacecraftSDK.md |
| S1 schema and registry | done | cd59ed4 | craft_test all good; CTest 22/22 |
| S2 layered hulls | done | see git log | test_hull 12 OK; craft hull fit; CTest 24/24; hull asset PASS 22/22 |

Next task: S3 — deck/compartment graph: openings as edges, stairs/ladders/lifts, reachability of every walkable room,
non-overlap, egress, service clearances, `yd-craft inspect deck`. Regenerate rings after hull edits:
`python3 -B asset/yd-asset hull asset/recipes/ships/test_tug_hull.json --rings craft/ships/test_tug.hull.json --every 0.25`.
Blockers: Vulkan captures unverified on this machine (no `vulkaninfo`; render node present).
