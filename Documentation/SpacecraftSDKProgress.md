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
| S9 compiler and runtime | library done | bd249e2, 287066e | compile_test 45, craft_jolt_test 11; CTest 38/38; game wiring awaits decision |
| S10 agent tools and acceptance | part 1 done | 7df5cbc, see git log | create/search/render/benchmark, Blender hook, 40 m and 400 m fixtures; CTest 44/44 fresh clone; GPU parity and validated legacy shots pass |
| S6b/S9/S10 in the game | done, awaiting review | d6f49a4 and the next commit | vessel_test, CTest 45/45; `yd --validate --craft-bench`: 4 ships + capital at 64 sets, 0 validation messages, all required pieces drawn within 433 ms; evidence in Documentation/evidence/spacecraft-sdk-bench |

Next task: review of the game integration (SpacecraftSDK.md, last section). Not merged.
* Open: docking; own hull through cockpit windows; production art (the dressing is benchmark geometry);
  more than one SDK ship at once; capital step cost if many capital ships run near the player.
* Regenerate the benchmark geometry with `cmake --build build --target craft_assets` (in ALL), and the
  evidence with `./build/yd --validate --craft-bench build/craft-bench [--craft-only SHIP]`.
Keep fixtures compact: `python3 -B tools/craft_format.py FILE` (CTest craft_format checks).
Hull rings after hull edits:
`python3 -B asset/yd-asset hull asset/recipes/ships/test_tug_hull.json --rings craft/ships/test_tug.hull.json --every 0.25`.
GPU: RX 9070 XT works (world_gpu_test, `yd --validate --shots`); only `vulkaninfo` is missing.
