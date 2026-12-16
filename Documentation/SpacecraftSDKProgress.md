# Spacecraft SDK — handoff for context resets

Read first after a reset; keep under a page. Contract and reference: [SpacecraftSDK.md](SpacecraftSDK.md).

* Worktree `/home/noxeus/.config/.YD-sdk`, branch `feature/spacecraft-sdk` (pushed to origin). Do not merge into engine.
* Build: `cmake -S . -B build -DFETCHCONTENT_FULLY_DISCONNECTED=ON -DFETCHCONTENT_SOURCE_DIR_<GLM|IMGUI|JOLT|SDL|VKHEADERS|VMA|VOLK>=/home/noxeus/.config/.YD/build/_deps/<name>-src`
  (sources are read only), then `cmake --build build -j12 && (cd build && ctest -j8)`.
* Never touch the main tree `/home/noxeus/.config/.YD` (dirty, user's), `.YD-asset` or `/tmp/yd-ecology`.

| Stage | State | Commit | Evidence |
|---|---|---|---|
| S0 baseline and contract | done | see git log | 19/19 CTest, 11.8 s. Map and contract in SpacecraftSDK.md |

Next task: S1 — `src/craft/` schema and component registry, `yd-craft schema|validate`, legacy craft fixture.
Blockers: Vulkan captures unverified on this machine (no `vulkaninfo`; render node present).
