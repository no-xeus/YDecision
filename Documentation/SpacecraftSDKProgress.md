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
| S7 articulation | done | 5d35881 | joints_test 33 checks; CTest 34/34 |
| S8 damage and repairs | done | 3b5749f | damage_test 38 checks; CTest 35/35 |
| S9 compiler and runtime | part 1 done | see git log | compile_test 45 checks; CTest 37/37; game binding next |

Next task: S9 part 2: bind compile.h/runtime.h into the game (Jolt compound per SDK ship, asset stream residency).
* S9 includes the deferred S6b game wiring: src/sim.* room gravity from craft::felt, routes instead
  of Spot teleport for SDK ships, sleep = advance(), instruments from route_view; legacy craft and saves untouched. Then S10.
Keep fixtures compact: `python3 -B tools/craft_format.py FILE` (CTest craft_format checks).
Hull rings after hull edits:
`python3 -B asset/yd-asset hull asset/recipes/ships/test_tug_hull.json --rings craft/ships/test_tug.hull.json --every 0.25`.
Blockers: Vulkan captures unverified on this machine (no `vulkaninfo`; render node present).
