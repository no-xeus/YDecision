# Asset authoring

`asset/` turns a short JSON recipe into a validated, streamable `.yda` asset with LODs, PBR textures, collision,
metadata and a preview sheet. It needs Python 3 and NumPy. Blender 5 is optional and adds booleans, true bevels and
high-to-low bakes. The game streams, draws and collides with `.yda` files: see [In the game](#in-the-game).
`asset/runtime/yda.h` is the reader, and CTest exercises it on files the Python side writes and on damaged copies.

```
asset/yd-asset ops                                     # every shape, op, layer, preset and class, with parameters
asset/yd-asset build asset/recipes/drum_fuel.json -o build/assets [--png] [--texture-max 512] [--no-blender] [--json]
asset/yd-asset validate build/assets/drum_fuel.yda     # the same checks, on any built file
asset/yd-asset info build/assets/drum_fuel.yda         # groups, LODs and switch distances
cmake --build build --target assets                    # the four benchmarks, into build/assets/
```

The outputs (`.yda`, `.preview.png`, `.report.json` and, with `--png`, the texture sheets) go to the build tree. They
are generated, PNG is an LFS type, and AGENTS.md asks for bakes to be staged separately, so they are not committed.

## Pipeline

`yda/build.py` runs these steps in order. Each module's docstring is its reference.

| Step | Module | What happens |
|---|---|---|
| Shapes | `geom` | Parts from parametric shapes and operations, with metric UVs where the shape has natural ones (lathe, sweep, surface) |
| Booleans, bevels | `blender` → `models/kit.py` | Optional, per part: `"blender": {"cut": [...], "bevel": 0.004}` |
| Pivot | `build` | `bottom_center` for props, `origin` for kit pieces |
| UVs | `uv` | Charts from UV continuity, smallest-rectangle turned, shelf-packed at the class density, or mapped into trim strips. A second, non-overlapping set (uv1) for lightmaps |
| LODs | `lod` | Quadric half-edge collapse that keeps UV seams, material borders, open borders and creases. Switch distances come from measured error |
| Bake | `bake` | Per texel: position, normal, tangent frame, convexity and voxel ambient occlusion. Blender Cycles bakes high-poly normals and AO when available |
| Materials | `material` | Calibrated presets plus layers (wear, rust, grime, moss, scratches, stripes, relief), synthesised in world space |
| Textures | `texture` | Mip chains. BC7 sRGB albedo, BC5 normal and BC7 ORM, using the portrait pipeline's own encoders |
| Collision | `collision` | Per-part boxes and hulls, one hull, a voxel-split decomposition, or a static mesh |
| Container | `export` | `.yda`, ordered coarse to fine for streaming |
| Checks | `validate` | 24 checks, see below. Exit status 1 on any failure |
| Preview | `preview` | CPU render of the compressed data: three views, the LOD strip, texture sheets with UVs, and collision |

## Recipes

`yda/spec.py` holds the schema and defaults. The benchmarks in `asset/recipes/` are worked examples.

* **Parts**: `shape` plus its parameters, then the reserved keys `material`, `at`, `rot` (degrees, x then y then z),
  `scale`, `mirror` (adds the mirrored copy), `array`, `radial`, `ops`, `uv`, `smooth` (degrees), `collide` and `blender`.
  Lengths are in metres, +y is up and -z is the front.
* **Detail**: `"detail": "high"` parts exist only in the high-poly source (rivets, bolts, embossed plates) and reach
  the game through the baked normal and AO. `"high": {...}` overrides a part's parameters for that source.
  Without Blender these parts are skipped and the `HIGHPOLY` check warns.
* **Materials**: `{"preset": ..., "layers": [...]}`, or a preset name alone. Layers blend toward `to` with masks
  driven by convexity, occlusion, facing and noise. Every layer takes `amount`, `seed`, `scale` and `region`.
  Rust `coverage` is the fraction of open surface that rusts.
* **Textures**: `atlas` (unique UVs, baked occlusion and wear) or `trim` (horizontal strips per material, u repeats,
  one sheet shared by a whole kit). Trim noise tiles along u, and occlusion goes into vertex colour.

## Quality targets

The aim is close-up AAA environment detail of the kind in The Last of Us Part II. These are this project's own
budgets in that spirit, not figures from that game. The validator holds every asset to its class.

| Class | Texels per metre | Texture max | LOD 0 triangles | Use |
|---|---|---|---|---|
| hero | 1024 | 4096 | 60 000 | Inspected up close: interactables, cockpit props |
| prop | 512 | 2048 | 20 000 | Crates, drums, rocks within reach |
| kit | 512 (trim) | 2048 | 15 000 | Modular architecture on shared trim sheets |
| scatter | 256 | 1024 | 6 000 | Debris, small rocks, instanced clutter |

What the tools enforce:

* Real geometric silhouettes, with smaller detail in the normal map.
* Albedo within physical ranges: dielectrics 0.012–0.85 linear, metals at least 0.4.
* Wear that follows geometry: convex edges chip, cavities collect dirt and rust, upward faces gather dust and moss.
* Scratch lines too thin for a texel are drawn wider and fainter, never as speckle.
* LOD switches below one pixel of error at 1080p and 60°.

What they cannot do is replace art direction, sculpting or scanned materials. Treat the benchmarks as a pipeline
test and a baseline, not as final art.

## Streaming

A `.yda` is read in groups, and each group is one contiguous range.

* **Group 0** holds the header, the chunk table, the metadata, collision, the coarsest LOD and the smallest mips of
  every texture. It is a complete, drawable asset: 284–317 KiB for the 2048 px benchmarks, against 16–17 MiB for the whole file.
* **Group k** adds LOD *n-1-k* and the next larger mip of each texture. A streamer reads group 0 for everything in
  range, then refines by distance.
* `Asset::select_lod` chooses among what is loaded: the coarsest LOD whose recorded error projects to at most a pixel.
* Positions are 32-bit floats in asset space, within ±200 m (the `SCALE` check). World placement stays in doubles in
  the engine, as AGENTS.md requires.
* `cull_distance_m` in the metadata is where the asset drops under 4 pixels.

## The .yda format

Little-endian. `asset/yda/export.py` and `asset/runtime/yda.h` describe the same layout; the C++ test reads what the
Python writer makes, so the two cannot drift apart.

* **Header** (64 bytes): magic `YDA1`, version, chunk count, flags, bounds, radius, LOD count, texture count,
  group count.
* **Chunk table** (32 bytes each): type, group, index, level, two parameters, size, offset. The types are:
  * `META`: JSON metadata. Id, class, provenance, recipe hash, tool version, units, pivot, bounds, sockets, grid,
    materials, texture density statistics, the LOD table, collision summary and the groups.
  * `COLL`: collision shapes.
  * `MESH`: one per LOD.
  * `TEXM`: one per texture mip.
* **Alignment**: chunks are 16-byte aligned; groups after the first start on 4 KiB boundaries.
* **Vertex** (32 bytes): position f32×3; normal, octahedral snorm16×2 (the existing `shaders/common.glsl`
  packing); tangent, A2B10G10R10 snorm with the bitangent sign in w; uv0 and uv1 as f16×2; colour rgba8
  (r occlusion, g convexity).
* **Indices**: 16-bit when the mesh allows. Triangles are sorted by material, and the ranges say where each starts.
* **Tangent space**: bitangent = sign · cross(N, T), running along +v. Texture row = v · size. Blender bakes are taken
  in object space and converted with this same frame, so baked normal maps match the vertex tangents exactly.
* **Reader checks** (`asset/runtime/yda.h`): `open` refuses a header or chunk table that is out of bounds, overflows,
  overlaps, is out of file or streaming order, repeats an entry, lacks a LOD, or has a broken texture ladder (levels
  0..n-1, halving, one format per slot, smallest level in group 0). Each payload is checked in full the first time it is
  read: mesh indices and positions, material ranges against the metadata's material list, texture sizes, and collision
  shapes and indices. A damaged payload is never handed out. `asset_damage` runs the malformed and truncated file tests
  under the address and undefined-behaviour sanitizers.

## Validation codes

Each check passes, warns or fails, and the report gives the value and limit. To fix one:

| Code | Fix |
|---|---|
| ID | Lowercase snake_case id |
| FORMAT, STREAM_GROUPS | Writer bug: rebuild with the current tools |
| NAN, DEGENERATE | An operation pushed points to infinity or collapsed faces (`dent` depth, `flatten` level) |
| MANIFOLD | Weld or boolean problem. Check overlapping parts that were meant as one |
| OPEN_EDGES | Close shapes (`caps`). Sheets are fine for kit pieces |
| NORMALS, TANGENTS | Mirrored or inside-out geometry. Check `mirror` and `scale` with negative values |
| UV_RANGE, UV_OVERLAP | Projection folds on rough shapes: use `cluster` UVs, or split the part |
| TEXEL_DENSITY | Raise `texture.max_size` (within the class), shrink the part, or change class. Capped builds only warn |
| LOD0_BUDGET | Fewer segments, or a first LOD ratio under 1 |
| LOD_CHAIN | Ratios must fall. Seam-heavy UVs limit reduction: fewer charts |
| TEXTURES | Writer bug |
| ALBEDO_RANGE, METAL_ALBEDO | Use presets, or keep custom albedo within physical ranges |
| ROUGHNESS | Nothing real is a mirror. Raise `rough` |
| NORMAL_MAP | Height amplitudes too large for their scale |
| COLLISION, COLLISION_FIT | More hulls (`decompose`), per-part proxies, or `collide` on the parts that matter |
| SCALE, PIVOT | Units are metres. Props stand on y = 0 at their middle |
| HIGHPOLY | Build with Blender, or raise the cage (detail further than 1.5× the measured gap) |

## Working with a language model

The tools are built to iterate without reading large files.

* Recipes are small and declarative.
* `yd-asset ops --json` lists every name and default.
* `build --json` returns one report with stable check codes, and errors name the bad key and the allowed values.
* Change one thing, rebuild with `--texture-max 512` for speed (density then only warns), read the report, and look
  at the preview PNG.
* Build at full size before committing a recipe.

## Benchmarks

Full builds with `cmake --build build --target assets`, CPU only, four building at once, and Blender 5.0 for the
crate's bevel, boolean and bake. All four pass every check with no warnings. Textures are 2048 px; each file is
16–17 MiB.

| Asset | What it tests | LOD triangles | Switch distances (m) | Texel density (px/m) |
|---|---|---|---|---|
| `crate_industrial` | Kitbash hard surface, Blender boolean pocket and bevelled latch, rivets and bolts baked from high-poly, hazard stripes, per-part boxes | 5284 / 2642 / 1320 / 756 | 2.2 / 5.0 / 8.8 | 512 |
| `drum_fuel` | Lathe, dents, cylindrical unwrap, rust drips, chipped hoops, one hull | 7988 / 3994 / 1996 / 798 | 1.0 / 2.6 / 7.8 | 463 |
| `boulder` | Dense source reduced for LOD 0, relaxed cluster UVs, ridged relief, moss, decomposition | 18432 / 6144 / 2048 / 614 | 5.3 / 14.1 / 32.2 | 442 |
| `wall_module` | Trim sheet shared by three materials, corrugated sheet, kit sockets and grid, per-part boxes | 3636 / 1818 / 909 / 363 | 1.7 / 3.4 / 5.4 | 512 (trim) |

Build time is 4.5–5.6 minutes each, almost all of it in texture-space material synthesis at 2048 px. The LOD chain
takes 2–41 s, BC compression 3–6 s, and validation and preview a few seconds.

## In the game

* **Reading** (`asset/runtime/yda_stream.h`): a thread pool reads file ranges in priority order. `groups_needed` turns
  distance, screen height and field of view into groups, from geometric error and texel density. `plan` gives every
  asset group 0 before anyone gets refinement, then refines round-robin by priority within the budget.
* **Drawing** (`src/assets`, `shaders/asset.*`): a 96 MiB vertex and a 48 MiB index arena, allocated once; textures
  in a 768-slot bindless array, descriptor set 2 beside the shared push block. Uploads go through a 32 MiB staging ring
  per frame, at most 24 MiB a frame, recorded into the frame's commands with no waits. A refined texture is a new image;
  the old levels are copied across on the card, and the old image is freed `FRAMES` frames later. Over budget (512 MiB by
  default), the finest groups of the lowest-priority assets go first; wants linger 2 s, so turning round does not evict.
  See *Identity, residency and lifecycle* below for sharing, descriptor recycling and relocation.
  Per frame: frustum and distance culling, the LOD with 12 % hysteresis and a 0.3 s dithered crossfade, then
  instances sorted by asset and LOD into one `vkCmdDrawIndexedIndirect` per pipeline (one-sided, or two-sided for kit
  pieces). Positions are camera-relative floats made from doubles. Lighting is thing.frag's: sun with mountain and
  thing shadows, ship shadow, sky and ground ambient with AO, cabin lamps, air. Each asset throws an analytic box shadow
  (Thing kind 7), but not on itself.
* **Collision** (`src/proxy`): boxes, hulls (radius 2 mm) and static meshes become one Jolt shape about the pivot. A body
  weighs density times proxy volume. Hull and mesh proxies can only stay put; `Sim::fixed` places static ones.
* **Play**: F7 lays out the yard (three walls, a boulder, four crates with one stacked, three drums) in front of you.
  F8 cycles lit, albedo, normals, LOD, material and texture-level views. `./build/yd --asset-bench DIR` takes the
  pictures and numbers below; `asset/yd-asset compare DIR` checks them against the CPU preview.

Checks, 2026-12-16, RX 9070 (RADV), 1920x1080, 4x MSAA:

* **Vulkan**: `--validate --asset-bench` gives no complaints, through the tight-budget eviction too (texture shrinking was not seen to run).
* **Against the preview** (preview light, camera and texture level; silhouettes, then PSNR over 4 px blocks): crate 0.993 /
  42.3 dB, drum 0.994 / 43.4, boulder 0.987 / 56.1, wall 0.995 / 34.4. Per pixel, the wall is 27 dB: its corrugation
  is under 2 px here and the game antialiases it. The comparison found the preview's own depth test was wrong (depth
  interpolated linearly in screen space); `yda/raster.py` is fixed.
* **Physics** (`proxy` test): the proxy surface lies a median 0.1 / 7 / 21 / 3 mm off the drawn surface (crate, drum,
  boulder, wall), within the validator's tolerance. Dropped crates and drums settle within 0.2 mm of their drawn bottom.
  A person stops 15 mm short of a wall's drawn face, passes a 0.9 m gap between walls and not a 0.45 m one.
  Building hulls that close meant changing `collision.py`: hulls now keep the points that leave least outside, and grow
  each face by half of what is still outside it. Before, they were grown about their middle, which put the drum 9 cm
  into the ground. Decomposed parts are built from surface points, not voxel centres, which stood 5 cm proud.
  The boulder's single hull still bridges its relief: up to 5 cm over hollows.
* **Streaming**: with a cold page cache, each asset can be drawn 30–32 ms after it is asked for, and has everything it
  wants at 3 m after 36–54 ms. A 12 MiB budget holds 11.3 MiB and keeps every asset drawn, evicting the furthest's finest group.
* **Instances** (crates, drums and boulders 3 m apart; CPU is the whole frame, card the asset pass):

| Props | Drawn | Triangles | Indirect calls | CPU frame ms (assets) | Asset pass ms on the card | Resident MiB |
|---|---|---|---|---|---|---|
| 1 | 1 | 2.6 k | 1 | 0.19 (0.00) | 0.04 | 27 |
| 256 | 214 | 0.25 M | 1 | 0.25 (0.01) | 0.34 | 38 |
| 4096 | 3168 | 2.4 M | 1 | 0.42 (0.16) | 0.81 | 38 |
| 16384 | 8741 | 6.2 M | 1 | 0.69 (0.46) | 1.74 | 26 |
| 65536 | 12330 | 8.4 M | 1 | 0.91 (0.73) | 1.57 | 26 |

  Device memory stays at 1472 MiB of 15371 throughout: the arenas are allocated once and nothing grows with the count.
  The rest of the scene costs about 3 ms on the card.

## Identity, residency and lifecycle

Since tool 1.1 (A6.1), the metadata carries `content`: a BLAKE2b-128 digest of every mesh, every texture level and the
collision payload, and one over all of them (`asset`). `asset/runtime/yda_hash` computes the same digests in C++.

* **Identity**: two assets share one texture set only if their texture keys match. A texture key is a digest over
  every slot's format, size, level count and the digest of each level, so it covers the full-resolution data, not just
  the coarse mips. Files from before 1.1 have no digests: they load as before and never share. `yd-asset validate`
  warns on them (`CONTENT`) and fails a file whose payloads do not match its digests.
* **Verification**: the reader thread checks each group against its digests before handing it over. A group that does
  not match is refused, and the asset is not drawn. A damaged level 0 under a matching key therefore cannot reach a
  shared set.
* **Residency**: the plan charges a shared set's levels once, to whichever user wants them most, and other users pay
  only for finer levels. `stats.wanted`, `resident` and the budget count shared textures once.
* **Descriptors**: the 256 sets are taken when an asset first uploads textures, and returned when its last texture
  level is shrunk or evicted, after `FRAMES`. The plan never wants more distinct sets than there are. An asset that
  finds none waits (`deferred`) without blocking the others.
* **Lifecycle**: an asset that has been out of sight for `idle_s` (20 s) with nothing resident goes dormant. Its head
  (group 0 bytes) is let go, within `head_budget` (256 MiB), and is read again when it is needed. A rewritten file is
  noticed by its size and digests.
* **Arenas**: when an upload fails because the vertex or index arena is fragmented but has room in total, up to
  `relocate_per_frame` (8 MiB) of meshes are moved into lower holes. The copy is a same-buffer `vkCmdCopyBuffer`, and
  the old ranges are retired after `FRAMES`.

`./build/yd --asset-stream DIR [--validate]` streams 388 distinct assets: 352 drum and wall variants and 32 boulder
variants (`yd-asset family`, 256 px), plus the four benchmarks. It lays them out in two rows along a ground track and
runs twice, roomy and then tight. It writes DIR/stream.jsonl (every 0.5 s and a summary) and two pictures per run. In
the roomy run it also draws three identity files (`yda.identity`: the same drum, a finer level 0 with updated digests,
and a damaged level 0 under unchanged digests), and the A5 benchmarks from before 1.1, each beside its source.

Results, 2026-12-16, RX 9070 (RADV), 1600x900. Validation run, then timings without validation:

| Run | Budget | Peak resident | Sets taken / given back (most at once) | Shrinks | Groups evicted | Restored | Moves | Peak fragmentation | Drawable p50 / p95 / max | Near assets not yet drawn | Frame p50 / p99 ms | CPU p50 / p99 | Card p50 / p99 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| roomy, 80 s, 30 m/s | 512 MiB | 34.8 MiB | 388 / 224 (211) | 608 | 1310 | 0 | 0 | 0.13 | 0 / 3 / 6 ms | 0.01 % | 2.5 / 4.5 | 0.29 / 0.93 | 2.41 / 3.12 |
| tight, 160 s, there and back | 20 MiB | 29.2 MiB | 618 / 578 (211) | 1472 | 2801 | 1367 | 585 (42.7 MiB) | 0.96 | 3 / 3 / 5 ms | 0.01 % | 2.4 / 4.5 | 0.30 / 0.96 | 2.37 / 3.13 |

* **Vulkan**: 0 validation messages in both runs. The first validation run found that the arenas lacked
  `TRANSFER_SRC` usage for relocation copies; the arenas now have it.
* **Identity**: the same drum shares its source's set, and the finer one gets its own. The damaged one is refused
  (`texture level 0/0 does not match its content digest`) and is not drawn. The A5 files are drawn with sets of
  their own.
* **Tight budget**: 20 MiB is less than group 0 of everything near the track, so the floor is held and reported
  (`over budget: 23.5 MiB resident, 5.7 retiring`). Everything near stays drawable, and arena fragmentation is
  repaired by relocation instead of failed uploads.
* **Disk**: 331.5 MiB for the 388 files. Latency is measured from when a prop needs an asset that has nothing on the
  card: from `add()`, or from waking after eviction or dormancy. Files are in the page cache after the first run.
* **CPU tests** (`stream_test`, also under ASan and UBSan): BLAKE2b vectors, digests of the fixture, a changed texel
  block or mesh byte refused, files without digests opened and unshared, shared-cost planning, the set cap, and arena
  churn at 75 % full with relocation (fragmentation 0.72 → 0.41, largest free piece 4.5 → 9.5 MiB).

## Limits and next steps (proposed, not decided)

* **Engine**: culling and sorting run on the CPU, linear in props (0.73 ms at 65536). A compute pass would remove that.
  Arenas are compacted only when an upload fails, never in the background. Shadows are boxes, so a drum's is
  square at the corners. There are no shadow maps or lightmaps (uv1) for assets yet.
* **Speed**: synthesis evaluates every noise octave per texel in NumPy, so a full 2048 px build takes minutes. Use
  `--texture-max 512` while iterating, which takes 7–35 s. Cache unchanged materials, or move noise to C++
  (`tools/`), if final builds become the bottleneck.
* **Normal bakes**: only Blender can bake high-to-low normals. Without it, relief comes from material height layers.
* **Encoders**: BC7 uses mode 6 only (one endpoint line per block). That is good for gradients and weak on
  multi-colour blocks such as stripes. A better encoder would raise PSNR on painted detail.
* **Packing**: shelf packing on many small charts leaves gaps. The boulder reaches 86 % of its density target at
  2048 px, just over the warning line.
* **Migration**: `models/ship.mesh` and the clothing could move to `.yda`, which would give them UVs and textures.
  That is a separate decision, because it touches shared runtime systems.
