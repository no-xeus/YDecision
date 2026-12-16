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
| S2 layered hulls | done | a172c66 | test_hull 12 OK; craft hull fit; CTest 24/24; hull asset PASS 22/22 |
| S3 spatial architecture | done | 07bfef8 | 14 S3 cases; CTest 25/25 |
| S4 equipment and routing | done | 977a637 | 24 S4 cases; tug routes build as .yda; CTest 28/28 |
| S5 ship systems | done | 08fc65d | systems_test 49 checks; ledgers balance; save/reload byte-identical; CTest 30/30 |
| S6 flight and travel (craft library) | done | 2ddbceb | flight_test 37 checks; CTest 32/32; game wiring is S6b |
| S7 articulation | done | see git log | joints_test 33 checks; CTest 34/34 |

Next task: S8 — damage and repairs in src/craft (damage.*): impacts on `damage_regions` (layers armour→finish, State::damage
integrity per layer), penetration creating breaches (Systems::breach) and failing covered components/connections (burst
pipes, electrical hazards as alerts), bounded representations; manual replacement exists (remove/install/replace);
nanotech gradual repair of critical parts with configurable rate/resources and visual cue values; persistence and repeat
events. S6b (game wiring) is deferred to land with S9's runtime: src/sim.* room gravity from craft::felt, routes instead of
Spot teleport for SDK ships, sleep = advance(), instruments from route_view.
Keep fixtures compact: `python3 -B tools/craft_format.py FILE` (CTest craft_format checks).
Hull rings after hull edits:
`python3 -B asset/yd-asset hull asset/recipes/ships/test_tug_hull.json --rings craft/ships/test_tug.hull.json --every 0.25`.
Blockers: Vulkan captures unverified on this machine (no `vulkaninfo`; render node present).
