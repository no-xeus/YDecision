# Baked terrain engineering benchmark

See the [P0–P8 engine roadmap](EngineRoadmap.md) for dependencies, acceptance tests and remaining integration work.

20 December 2026 • YDecision • T1–T6 and C1

## Runtime boundary

The default planet and all gameplay remain on the existing path. For an isolated CPU world, load a YDT v3 and its YDR v1 from a single run with yd::terrain::Bake::load_region. Supply the immutable object to Body::with_benchmark_ground on a planet of the same radius. It copies the body, drops old scars, installs a drainage index and updates bounds. This does not update an already constructed physics world, renderer or ecology object. The original world remains usable. Keep benchmark saves separate. The previous untagged tile format remains readable for comparison. Only newly tagged tiles can prove the parent height match.

## What changed

- Read and validate global height, temperature, aridity, receivers, discharge and water kind. Reject cycles, invalid destinations, missing fields, inconsistent radii, invalid region frames, malformed descriptors and nonfinite consumed inputs. Optional parent_height in YDR stores a non-security fingerprint of the seed and ordered global heights. It is an accidental mix-up check, not full generator provenance.
- Bilinear sampling uses a one-cell halo rotated to each neighbouring chart and a three-face corner average. Sampling is continuous in value. First derivatives can still change at grid lines. Invert the regional tangent projection with the perspective divide. Smoothly fade ground over the outer 32 cells or one quarter of tile width, whichever is smaller. That is 1.6 km on the reference tile. The GPU upload packs a header, six padded faces and one regional height array. There is no on-demand page cache yet.
- The benchmark climate uses T3 temperature with its lapse rate reversed before local height correction. Moisture uses the clamped precipitation to potential evaporation ratio. Dryness is its complement. The coastal and mountain factors are provisional height-based approximations. Production calibration is outstanding.
- Drainage uses the global receiver graph and T5 discharge. Bank distance within the tile uses a 2D hierarchy of local segments. All river cells above the regional generator threshold with a valid downstream link participate. The city draws a subset above its own discharge threshold. Weather still uses its original coarse outlets and dynamic stages. Lake levels, regional current directions and closed-basin budgets require follow-up. The full visual water system is unchanged.
- Benchmark ecology saves begin with a terrain identity followed by the normal YDREG data. Mismatched and untagged archives are rejected on the benchmark without replacing existing state. Legacy worlds keep the original format. The identity covers the loaded environmental arrays and region transform. It is not a general file integrity check.
- Both surface mesh consumers use terrain::surface_triangles. Skirts are excluded from collision. The offline streamer detects changes to the first body's bake pointer at collect(), invalidates old work, delays reuse of old slots and limits in-flight plus completed work to 128 patches or the slot count. It can briefly draw no terrain during replacement. It is not a seamless live swap.
- The new shader is an isolated compute comparison. The active scene relief pass still samples the procedural planet. Weather, fauna and civilisation were exercised on the new CPU data. No production rendering, Jolt hits, flora placement or gameplay validation is implied.

## Reproduction on a configured engine checkout

Use the existing configured CMake build directory. Run generators in a fresh output directory.

```sh
cmake --build build --target yd-terrain yd-city terrain_bake_test tectonics_test city_test city_region_test terrain_bake_stream terrain_bake_systems
ctest --test-dir build -R '^(terrain_bake|tectonics|city|city_region)$' --output-on-failure
out=$(mktemp -d)
build/yd-terrain capital --seed 2 --res 128 --tile 1280 --cell 50 --out "$out"
build/yd-city build --region "$out/capital_region.ydr" --seed 1 --out "$out/city" --pictures 1024
build/terrain_bake_stream "$out/terrain.ydt" "$out/capital_region.ydr"
build/terrain_bake_systems "$out/terrain.ydt" "$out/capital_region.ydr"
cmake --build build --target terrain_bake_gpu_test
build/terrain_bake_gpu_test "$out/terrain.ydt" "$out/capital_region.ydr"
```

The final two commands need Vulkan and validation support. On Linux the optional software test uses libshaderc.so.1, EGL, Mesa and NumPy. Compile tests/terrain_bake_parity.cpp with YD_EXPORT_PROBES defined against the world library, run it with both paths in a fresh working directory and pass the resulting probes.bin to tests/terrain_bake_software.py. The software path compares against float-rounded references. The Vulkan harness compares against doubles. Both use an absolute 0.2 m benchmark threshold.

## Local evidence and open work

Direct C++20 builds used GCC 14 and the pinned GLM 1.0.3 headers. The full CMake build, actual Vulkan runtime, Jolt and conflict suite are unverified. No hardware frame time, VRAM or visual-quality claim is made. The full 1280-square region passed the offline checks. The 96-square coarse development fixture at global resolution 64 fails the two site constraints for old land and distance from a young range and the minimum estuary length. It is suitable only for data-path checks.

Before publishing to live worlds, compare the Vulkan test against software, exercise Jolt ray hits on the same triangles, integrate the relief descriptor and regional water surfaces, and add streamed page residency. Preserve legacy saves. No gameplay changes are required for these checks.

## P1 regional detail

Pass the matching city.ydcity as the third argument to terrain_bake_stream, terrain_bake_systems and terrain_bake_gpu_test to opt into regional displacement. The same files work with terrain_detail_test, which scans the full region. An optional fourth output path writes a raw double array of cell-centre height differences followed by 1,025 triples of base, detailed and delta heights at 25 cm spacing. Run it in a fresh output folder.

Bake::load_detailed requires a tagged YDR. The YDC v1 header gives only its square extent in the regional frame. Verify city provenance separately. The fingerprint includes the resulting mask and algorithm revision. Its benchmark saves are separate from those for the base tile. Global heights and the default renderer are unchanged. Rebuild all objects using the updated Bake header.

The optional extra float per regional cell carries a bounded displacement amplitude. A three-by-three water neighbourhood, local river widths, the city rectangle with a margin, low elevations and the tile edge suppress detail. Noise is continuous in local metres. The GPU data header records spacing at float 20 and the low 24 bits of seed at float 21. The amplitude array follows regional heights only when spacing is nonzero. The reference GPU comparison is separate from the production relief shader.
