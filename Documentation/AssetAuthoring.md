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
asset/yd-asset assemble asset/recipes/assemblies/spine.json -o build/assets/assemblies   # components built, .yds written
asset/yd-asset family asset/recipes/drum_fuel.json -n 64 -o build/assets/family          # distinct variants, for benchmarks
cmake --build build --target assets                    # the four benchmarks, into build/assets/
cmake --build build --target assemblies                # the example assemblies, into build/assets/assemblies/
```

Builds are incremental (see [Imports, caching and assemblies](#imports-caching-and-assemblies)): `--force` rebuilds a
file that is up to date, and `--no-cache` computes every stage and stores nothing.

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
| Textures | `texture` | Mip chains. BC7 sRGB albedo (alpha: detail weight), BC5 normal, BC7 ORM and, where the recipe asks, BC7 detail, using the portrait pipeline's own encoders |
| Detail | `detail` | The detail slot: a tiling map (scan or procedural) high-passed at the unique texel, its META `texture.detail` |
| Collision | `collision` | Per-part boxes and hulls, one hull, a voxel-split decomposition, or a static mesh |
| Container | `export` | `.yda`, ordered coarse to fine for streaming |
| Checks | `validate` | 25 checks, see below. Exit status 1 on any failure |
| Preview | `preview` | CPU render of the compressed data: three views, the LOD strip, texture sheets with UVs, and collision |
| Views | `views FILE@at@rot... --focus X,Y,Z@SPAN` | Ortho and three-quarter sheets of placed files; `--focus` frames a close-up (`under34` and `under_rear34` look from below) |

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
* **Detail** (PA5, MSF-33 densities): `"detail": {"source": "acg_metal027", "tile_m": 0.25, "size": 512}` (or
  `"procedural": {material spec}`) adds a fourth texture slot, a tiling map the engine repeats over the asset in asset
  space, projected along three axes (no UVs, no seams), at size / tile_m px/m whatever the asset's own density. It
  carries normal tilt, roughness and albedo ratios, high-passed at the unique map's texel so the two do not double up.
  `materials` names those that take it (default all but glazing; the albedo alpha holds the weight), `strength` 0..1.
  Files without it are unchanged and cost the shader nothing.
* **Surface** (MSF-33 P2): `"surface": {"kind": "glazing", "opacity": 0.08}` makes the whole asset see-through glass.
  The metadata carries it (opaque files are unchanged, byte for byte), and the game draws such assets after the opaque
  scene in their own blended pass (`Assets::draw_glazed`, asset.frag `OPEN 2`). That pass writes no depth and casts no
  shadow. It reflects sun, sky and cabin lamps by Schlick Fresnel (f0 0.04), lets a little albedo tint scatter, and
  stops `opacity` of the light behind it face on, more at grazing angles. There is no refraction and no coloured
  transmission. Put glazing in an asset of its own: a recipe is opaque or glass, never part of each. `yd-asset views`
  composites the front-most glazing the same way.

**Spacecraft hulls.** `"shape": "hull"` builds layered hulls from editable cross-sections, with exact cutouts, reveals,
frames and seams; recipes name a hull once under `"hulls"` and parts emit views of it. See `yda/hull.py` and
[SpacecraftSDK.md](SpacecraftSDK.md) S2.

## Imports, caching and assemblies

Added in A6.2. Recipes without imports or assemblies build as before, and files from before tool 1.1 still read.

**Imports.** A part with `"shape": "import"` takes its triangles from a file:
`{"shape": "import", "file": "hull.glb", "select": "regex on object names", "materials": {"source name": "recipe name"},
"units": 0.01, "up": "z", "smooth": 60}` plus the usual `at`, `rot`, `scale`, `ops` and `collide`. Paths are relative to
the recipe.

* **OBJ/MTL** (`yda/importers.py`): `Kd` (sRGB, converted to linear), `Pr`/`Pm` (PBR extension), `Ns` as roughness
  when there is no `Pr`, and `map_Kd`, `map_Pr`, `map_Pm`, `map_Ka`/`map_ao`, `bump` and `norm` maps with `-bm`.
* **glTF 2.0 / GLB**: the node hierarchy with TRS or matrices, triangle strips and fans, metallic-roughness factors and
  textures, normal and occlusion maps, and embedded, data-URI or external images. PNG is read without a library
  (`yda/png.py`: every colour type, bit depth and row filter, no interlacing); other image formats go through Blender.
  Sparse accessors, `texCoord` other than 0 and `KHR_texture_transform` are refused with a message.
* **Through Blender**: `.fbx` `.blend` `.dae` `.ply` `.stl` `.abc` `.usd*` `.x3d` are converted to GLB with modifiers applied
  (`asset/blender/run.py convert`), then read as glTF. Blender 5.0 reads FBX with its native importer (`wm.fbx_import`).
  The Blender used here has no Collada or USD importer; those files fail with a message that names the Blender version.

Imported parts are unwrapped again with the pipeline's UVs (charts and packing at the class density), so LODs,
lightmap UVs and streaming work as for generated parts.

**Imported PBR materials.** A recipe material `{"import": "source material", "reach": 0.02, "layers": [...]}` takes its
base from the source. For each texel the nearest point on the source surface is found (`yda/nearest.py`, a uniform grid,
exact against brute force; at edges a face that faces away is not taken). The source's albedo, roughness, metal and AO
are sampled there through the source UVs. Normal maps are converted from the source's tangent frames to the pipeline's,
and bump maps are added to height. Recipe layers then wear the result like a preset. The build log gives the share of
texels found within `reach`.

**High-poly sources.** `"bake": {"source": {"file": "high.obj", "at": ..., "units": ...}}` bakes an imported high-poly
mesh onto LOD 0. Blender bakes it when present. `"highpoly": "cpu"`, or no Blender, uses the CPU bake in
`yda/transfer.py`: nearest point within `bake.reach`, normal in the low mesh's tangent frame, coverage in the metadata.

**Caching.** `yda/cache.py` stores stage results by content: `geometry` (assembly, pivot, UVs), `lod` (chain, vertex
streams, vertex AO), `high`, `material:<name>` (with its ao and curvature maps), `textures` (encoded) and `collision`.
Each key is a digest of the recipe parts the stage reads, the keys of the stages before it, the content of every
imported file and of what it names (MTL, images, buffers), the Blender version where Blender works, and the source of
the modules that compute the stage. A changed module therefore invalidates only its stages. A build whose
whole key equals the `build_key` of the file already there (with digests that still verify) is not redone. The cache
is in `build/assets/.cache` (`$YDA_CACHE`), written atomically, and can be deleted at any time. Measured at 2048 px:
drum from nothing 132 s, the same drum with one material layer changed 24.7 s (geometry, LODs, collision and the other
material from the cache), unchanged 0.1 s. A build from the cache is identical to one without it (same content digests;
`test_import.py`). With the four benchmarks at 2048 px and the examples, the cache is 626 MiB.

**Assemblies.** `yda/assembly.py` places reusable components: recipes (built through the cache), built `.yda` files, or
other assemblies (flattened, with name paths such as `north/wall_a`).

```json
{"id": "spine", "kind": "assembly",
 "components": {"section": "../components/hull_section.json", "tank": "../drum_fuel.json"},
 "instances": [{"name": "s1", "component": "section", "at": [0, 1.8, 0]},
               {"name": "s2", "component": "section", "attach": {"socket": "fore", "to": "s1.aft"}},
               {"name": "tanks", "component": "tank", "at": [3, 0, 0], "array": {"count": 4, "step": [0, 0, 0.7]}}],
 "sockets": [{"name": "tail", "from": "s2.aft"}]}
```

* `attach` turns the instance so that its socket points against the target socket, and puts the two together. `turn`
  rotates it about that line, and `gap` leaves space along it. Attachments may come in any order. Cycles, missing
  sockets and duplicate names are refused with the names involved.
* The manifest `<id>.yds` (JSON, `yds1`) lists the components with their content digests, and the instances with
  double-precision positions, quaternions, scale and a key. A key is a digest of the assembly id and the instance's
  name path, so it stays the same when other instances are added, removed or reordered. Assembly sockets are passed
  on, so assemblies attach to each other (`depot_pair`).
* The manifest is rewritten only when what it lays out changes. `yd-asset validate x.yds` checks that every component
  is present and unchanged since it was written, that keys are unique, and that the transforms are sound.
* In the game, `yda::read_assembly` reads manifests and `place_assembly` (src/yard) adds each component once, places
  the instances on the ground and fixes those at scale 1 for collision.
  `./build/yd --asset-assembly build/assets/assemblies/spine.yds DIR` takes an overview and an eye-height picture;
  `--assembly-shot NAME:EX,EY,EZ:AX,AY,AZ` (repeatable) adds a picture from an eye to a target in manifest space (+y up, −z front).

Examples: `asset/recipes/components/hull_section.json` (a trim-textured pressure-hull ring with fore, aft and hardpoint
sockets) and `asset/recipes/assemblies/`: `spine` (four sections flange to flange, one turned a quarter, drums on the
side hardpoints and a crate on top), `depot` (kit walls socket to socket, drum arrays, a scaled boulder) and
`depot_pair` (two depots joined through their own sockets).

Checks, 2026-12-16 (texture-max 512 for the components): `spine` 9 instances of 3 files, 43.4 k LOD 0 triangles;
`depot_pair` 18 instances of 3 files, 138.6 k. Under `--validate`, both draw every instance with 0 messages. Spine
instances land where their sockets say: drums at x = ±2.482 m (hardpoint 1.6 m plus the drum's 0.882 m top socket),
tail socket at z = 10.5 m.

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
| CONTENT | Warn: written before tool 1.1, rebuild to get digests. Fail: a payload changed after writing, so rebuild it |
| NAN, DEGENERATE | An operation pushed points to infinity or collapsed faces (`dent` depth, `flatten` level) |
| MANIFOLD | Weld or boolean problem. Check overlapping parts that were meant as one |
| OPEN_EDGES | Close shapes (`caps`). Sheets are fine for kit pieces |
| NORMALS, TANGENTS | Mirrored or inside-out geometry. Check `mirror` and `scale` with negative values |
| UV_RANGE, UV_OVERLAP | Projection folds on rough shapes: use `cluster` UVs, or split the part |
| TANGENT_FRAME | Stored tangents disagree with the UVs (mirrored UVs sharing vertices with unmirrored ones, or a flipped tangent sign): normal maps draw mirrored or inverted. Split the vertices at the mirror line. Fails above 1% of the surface |
| UV_PADDING | Atlas charts closer than 4 texels (fails when touching): smaller mips bleed between charts. Raise `padding` or the texture size. `yd-asset uv` gives the gap and the clean mip levels |
| UV_STRETCH | Warning only: more than a quarter of the surface has texels over 2:1 long (thin parts on a trim strip, projections at grazing angles). An art judgement, never a failure; see the `yd-asset uv` picture |
| TEXEL_DENSITY | Raise `texture.max_size` (within the class), shrink the part, or change class. Capped builds only warn |
| LOD0_BUDGET | Fewer segments, or a first LOD ratio under 1 |
| LOD_CHAIN | Ratios must fall. Seam-heavy UVs limit reduction: fewer charts |
| TEXTURES | Writer bug |
| DETAIL | The detail slot and META `texture.detail` disagree (writer bug); as a warning, the detail is not at least twice the unique density: raise its `size`, shrink `tile_m` or drop it |
| ALBEDO_RANGE, METAL_ALBEDO | Use presets, or keep custom albedo within physical ranges |
| ROUGHNESS | Nothing real is a mirror. Raise `rough`. Glazing is the exception: there it fails above 0.3 (frosted) |
| NORMAL_MAP | Height amplitudes too large for their scale |
| COLLISION, COLLISION_FIT | More hulls (`decompose`), per-part proxies, or `collide` on the parts that matter. An opening a person walks through (a door, a hatch): author `"collision": {"mode": "proxies", "proxies": [{"min": [x,y,z], "max": [x,y,z]}, {"points": [[x,y,z], ...]}]}` (boxes and convex hulls, recipe frame, pivot `origin`), since a decomposition fills it and COLLISION_FIT (surface coverage) does not notice |
| SCALE, PIVOT | Units are metres. Props stand on y = 0 at their middle |
| HIGHPOLY | Build with Blender, or raise the cage (detail further than 1.5× the measured gap) |
| IMPORT_DROPPED | An imported material that keeps its source look (`{"import": ...}`) asks for emission, opacity (glTF `MASK`/`BLEND`, MTL `d`/`Tr`/`map_d`) or another material extension, which the file has no slot for: it is drawn opaque and unlit. Map it to a preset, use recipe `surface` for glazing, or accept the warning |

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
  thing shadows, ship shadow, sky and ground ambient with AO, cabin lamps, air. Near the camera, assets throw shadows
  from their meshes, onto themselves and everything else (see *Shadows* below). Further out, each throws an analytic
  box shadow (Thing kind 7), but not on itself; boxes also darken the sky everywhere.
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

## Shadows, inspection and diverse benchmarks

Added in A6.3.

**Shadows.** `Assets::shadow` is a 2048 px depth map, 64 m square (3 cm texels), seen from the sun. The renderer sets
it each frame 11 m ahead of the camera, snapped to whole texels so that shadow edges do not crawl as the camera moves.
Every prop within it is drawn into it at the LOD its distance asks for, including props out of view, whose shadows can
still fall into view. The depth pipeline is `asset.vert` with `SHADE` 1, and the map's axes are in the frame data
(`Frame.props_*`), so the push block is unchanged. `past_props` in `shaders/ship.glsl` samples it with the ship's soft
filter (penumbra widening with blocker distance, as the sun is a disc). Every lit surface reads it: terrain, stones,
things, assets, the ship, the person and the scanned head. Inside the map a box shadow (kind 7) no longer blocks the
sun, but it still darkens the sky. `Assets::mesh_shadows = false` returns to boxes, for comparison.

**Inspection.** `yd-asset compare` adds SSIM and edge agreement to silhouette and PSNR. A benchmark passes on IoU 0.97,
PSNR in 4 px blocks 30 dB, SSIM on 2 × 2 means 0.90 and edge F1 0.6. `yd-asset inspect DIR [--reference DIR]` checks
any folder of game pictures for blank frames, exposure, clipping, debug magenta and flat blocks unlike their
surroundings (holes). With a reference it reports SSIM, edge F1 and the share of pixels changed.

**Diverse benchmark.** `./build/yd --asset-diverse DIR` lays out k props in one view (k = 64, 256, 384), either k
instances of one asset or k distinct family assets, each with mesh shadows and with box shadows only. Files are dropped
from the page cache first. It writes DIR/diverse.jsonl and a picture of each.

Results, 2026-12-16, RX 9070 (RADV), 1600x900, 4x MSAA, family assets at 256 px (drums, walls and boulders mixed;
384 of them take 265.6 MiB on disk). Without validation; a run under `--validate` gave 0 messages in all 12 cases.

| Scene | Assets | Drawable after | Draws | Triangles | Shadow casters / triangles | On the card | Frame p50 / p99 ms | CPU p50 | Card p50 | Asset pass |
|---|---|---|---|---|---|---|---|---|---|---|
| 64 same, mesh shadows | 1 | 14 ms | 1 | 52 k | 64 / 52 k | 0.2 MiB | 4.12 / 4.47 | 0.21 | 4.01 | 0.08 |
| 64 same, boxes | 1 | 20 ms | 1 | 52 k | 0 | 0.2 MiB | 4.06 / 4.39 | 0.21 | 3.96 | 0.07 |
| 64 distinct, mesh | 64 | 23 ms | 64 | 43 k | 64 / 43 k | 26.3 MiB | 4.01 / 4.37 | 0.24 | 3.95 | 0.22 |
| 64 distinct, boxes | 64 | 24 ms | 64 | 43 k | 0 | 26.3 MiB | 4.07 / 4.26 | 0.22 | 3.84 | 0.19 |
| 256 same, mesh | 1 | 20 ms | 1 | 207 k | 141 / 114 k | 0.1 MiB | 4.80 / 5.10 | 0.26 | 4.65 | 0.14 |
| 256 same, boxes | 1 | 2 ms | 1 | 207 k | 0 | 0.1 MiB | 4.68 / 4.99 | 0.24 | 4.58 | 0.13 |
| 256 distinct, mesh | 256 | 69 ms | 256 | 152 k | 145 / 86 k | 49.2 MiB | 4.65 / 5.00 | 0.44 | 4.53 | 0.43 |
| 256 distinct, boxes | 256 | 72 ms | 256 | 152 k | 0 | 49.2 MiB | 4.51 / 4.89 | 0.44 | 4.39 | 0.37 |
| 384 same, mesh | 1 | 2 ms | 1 | 310 k | 118 / 96 k | 0.1 MiB | 4.97 / 5.29 | 0.28 | 4.86 | 0.16 |
| 384 same, boxes | 1 | 2 ms | 1 | 310 k | 0 | 0.1 MiB | 4.87 / 5.18 | 0.25 | 4.79 | 0.15 |
| 384 distinct, mesh | 384 | not all (256 at most) | 256 | 122 k | 120 / 65 k | 50.0 MiB | 4.92 / 5.24 | 0.42 | 4.72 | 0.46 |
| 384 distinct, boxes | 384 | not all (256 at most) | 256 | 122 k | 0 | 50.0 MiB | 4.77 / 5.10 | 0.46 | 4.61 | 0.41 |

* **Distinct against instanced**: one draw per distinct asset instead of one per asset and LOD. The asset pass costs
  3–5 times as much (0.43 against 0.14 ms at 256), and CPU per frame 0.44 against 0.26 ms. Device memory stays at
  1452–1454 MiB, because the arenas are allocated once; what is on the card grows with distinct textures (49 MiB at
  256). Time to drawable from a dropped page cache grows from 20 to 69 ms. A "same" case at 2 ms found the file still
  cached from the case before.
* **Shadows**: mesh shadows cost 0.06–0.14 ms on the card (p50), most with many distinct casters. In the stream run
  (388 assets, camera moving) the card p50 went from 2.41 to 2.43 ms and CPU from 0.29 to 0.32 ms. Up to 7 casters a
  frame were out of view, and 468 of 475 samples had some.
* **Visual quality**: against box shadows, mesh shadows change the pictures to SSIM 0.95 / 0.93 / 0.90 (64 same, 64
  and 256 distinct). Shadows are round under drums and follow wall outlines and other walls; box shadows were
  rectangles. Against the CPU preview, rebuilt with tool 1.1: crate SSIM 0.992 at 2 px, edges 0.970; drum 0.990 /
  0.947; boulder 0.999 / 0.892; all with PSNR as in A5 (42.3 / 43.4 / 56.1 dB). The wall is 34.4 dB and edges 0.945,
  but its SSIM at 2 px is 0.900, just under the gate (0.783 per pixel). That is its sub-pixel corrugation, which the
  game antialiases (see *Checks* above). The new measure flags it, and the gate is left as it is. `inspect` passes
  every picture from the stream, assembly, diverse and benchmark runs.
* **Disk**: 2048 px benchmarks 16.3–16.7 MiB each, the 384 family assets at 256 px 265.6 MiB, the build cache
  626 MiB.

## Integration with the living planet (A7)

Added in A7, 2026-12-16: engine 9ef5896 (P0–P7: plants, weather, water, fauna, settlements, conflict) merged into
feature/asset-authoring at 1c32b98. Not merged into engine; that waits for review.

**What changed where both sides met.** The `Frame` block in shaders/common.glsl keeps the assets' shadow-map fields
(`props_*`) after `has_flora` and then P4's weather, ocean, waves and cloud coverage. src/sky.cpp asserts every offset
of that order (scalar layout: weather 1244, coverage 1292, size 10080). Both sides had timed a pass as 3, so water keeps
3, assets move to 4, and `Gpu::PASSES` is 5. Descriptor bindings did not collide: engine added none to set 0, and assets
keep binding 14. Flora and Assets are both built from the sky's pipeline layout. In play, the scene takes P7's
aftermath parts (the site with its damage) and the yard's props. `Sim` keeps asset fixtures beside P7's rebuilt
structures, and `follow` moves both with the origin.

**The proxy failure in a fresh checkout.** Without benchmark assets, `proxy` used to fail on the fixture (0.072 m). The check
compared a length with `ignored_area` times the diagonal, but `ignored_area` is a share of the drawn surface. The
fixture's handle (`collide: none`) stands 71.7 mm beyond the proxy. The check now says that the proxy is never larger
than the drawn bounds. Where it falls short, the drawn surface beyond it may be no more than the share that does not
collide (1.21 % against 1.60 %). `proxy` now requires the `yda_fixture` fixture, so `ctest -R proxy` builds the fixture first.

**New checks.** `proxy_test` drops a crate into a P7 crash crater, 1.75 m deep, and it rests 6.8 mm above the floor. A fixed
wall still stops a walker at its drawn face after the origin moves 5 km away and back. `yd --shots DIR --only combined` lays
four of each benchmark asset into the eight P4 weather scenes. A shot waits until no asset group is still reading,
waiting or fading. `--only weather` and `--only combined` print 240-frame tails.

**Results**, RX 9070 XT (RADV), 1280×720 for the planet scenes and each benchmark's own size for the asset ones.
The validation runs came first and the timings after, without validation:

* CTest 19/19 in the working build and in a fresh clone of b5d176f without benchmark assets. Vulkan terrain parity
  passes 20,480/20,480 samples, with worst errors of 0.118 m (legacy planet), 0.014 m (moon) and 0.337 m (trial),
  the same as P7.
* `--validate` gives 0 messages for weather (8), conflict (8), combined (8), the full `--shots` set (130), descent,
  `--asset-bench`, `--asset-assembly`, `--asset-diverse` (12) and `--asset-stream` (both runs).
* Pictures: in sunlight, storm, snowline, coast and underwater, the assets stand among plants and on snow, sand and
  seabed. Their mesh shadows are sharp in sun and soft under overcast, and underwater fog covers them. At the flooded
  bank the grid lands in the river, under the water surface. In open ocean the grid is below the frame. Assets take
  no snow, wetness or wind.

Weather scenes, card p50 / p99 ms. The engine column is 9ef5896 alone. The merged column has no assets. The last column has 16 assets:

| Scene | Engine | Merged | Merged + assets | Asset pass | Shadow triangles |
|---|---|---|---|---|---|
| storm | 2.80 / 4.08 | 2.80 / 4.10 | 2.89 / 4.10 | 0.030 | 10 k |
| calm overcast | 2.77 / 2.83 | 2.79 / 3.03 | 2.86 / 2.92 | 0.029 | 10 k |
| sunlight | 2.64 / 2.69 | 2.65 / 2.70 | 2.74 / 2.81 | 0.027 | 10 k |
| snowline | 2.80 / 2.84 | 2.80 / 2.84 | 2.83 / 2.88 | 0.057 | 16 k |
| flooded bank | 3.02 / 3.20 | 3.06 / 3.20 | 3.08 / 3.23 | 0.027 | 10 k |
| coast | 3.42 / 3.48 | 3.44 / 3.50 | 3.56 / 3.64 | 0.027 | 10 k |
| open ocean | 2.53 / 2.56 | 2.54 / 2.63 | 2.55 / 2.64 | 0 | 0 |
| underwater | 2.46 / 2.51 | 2.46 / 2.71 | 2.59 / 2.63 | 0.036 | 13 k |

Processor time per frame, p50 / p99, was 0.06–0.42 / 0.19–0.52 ms for engine and 0.06–0.43 / 0.20–0.57 ms merged.
With the assets it was 0.08–0.45 / 0.21–0.55 ms. Device memory rose from 1,402 MiB (engine) to 1,418 MiB (merged),
which is the asset system's fixed allocations, among them the 2048 px shadow map. The asset scenes report about
1,452 MiB both before and after the merge.

Descent, with three runs each for engine and merged: the processor median moves between 0.27 and 0.40 ms from run to
run on both builds, and the card was 6.55–6.66 / 8.36–8.54 ms (p50 / p99) on engine against 6.59–6.69 / 8.41–8.53 ms
merged. No regression shows beyond run-to-run spread. The A6 branch alone was 5.50 / 7.89 ms; the difference is P0–P7's plants and water.

Asset benchmarks, A6.3 build against the merged build: the asset pass is unchanged (diverse p50 0.05–0.44 ms against
0.07–0.45). Residency, stream latency (p95 3.3 → 3.5–3.7 ms), unready share (0.0001), digest mismatches (0) and refusals
(0) are unchanged too. Frame times now include P0–P7. In the stream run the card p50 went from 2.4 to 3.1 ms. The
diverse cases range from 1.1 ms faster (64 props) to 0.6 ms slower (384 distinct), because the plants and ground around
the views changed. The 8 conflict scenes took 3.43–5.21 ms on the card against 3.64–6.02 ms on engine, both single runs.

**Pre-existing, not caused by the merge:** in "from behind, as T shows it" a hard dark square lies on the ground at the
lower right. Engine 9ef5896 alone draws it the same way.

**Not checked:** interactive play in a window (F7 yard beside the ecology trials panel), saving and restarting with
assets placed (the yard is not saved; ecology and destruction saves are covered by CTest ecology, weather, civilisation and
conflict), assets on ground that changes while they lie on it, plants growing through assets (plants keep clear only of
sites), devices other than RADV on the RX 9070 XT.

**Handoff.** Branch feature/asset-authoring: 1c32b98 (merge), 529755b (proxy), b5d176f (combined capture), then
this record. Reproduce:

    cmake --build build -j12 && ctest --test-dir build --output-on-failure
    cmake --build build --target world_gpu_test && build/world_gpu_test
    build/yd --validate --shots DIR --only combined --size 1280x720    # also --only weather, --only conflict
    build/yd --validate --asset-stream DIR    # and --asset-bench, --asset-diverse, --asset-assembly

The next step is review, then the merge into engine. The open questions are in "Not checked" above. Proposed, not decided:
plant clearance around props, and weather on asset materials (wetness, snow).

## Limits and next steps (proposed, not decided)

* **Engine**: culling and sorting run on the CPU, linear in props (0.73 ms at 65536). A compute pass would remove that.
  Arenas are compacted only when an upload fails, never in the background. Mesh shadows cover one 64 m map. Beyond
  it, shadows are still boxes, and there are no cascades or lightmaps (uv1) yet.
* **Distinct assets in view**: at most 256 textured at once (the descriptor sets). With 384 distinct assets in one
  view, the 128 of lowest priority wait. Raising `SETS` would change the layout every asset pipeline is built with,
  so it is a proposal, not a change.
* **Speed**: synthesis evaluates every noise octave per texel in NumPy, so a full 2048 px build takes minutes. Use
  `--texture-max 512` while iterating, which takes 7–35 s. Unchanged stages and materials now come from the cache.
  Moving noise to C++ (`tools/`) would speed up the first build.
* **Normal bakes**: Blender bakes generated high-poly parts. Imported high-poly sources also bake on the CPU, by nearest
  point rather than by cage rays, so deep concavities closer than `reach` can pick up the wrong surface.
* **Imports**: no skinning, animation, morph targets or instancing extensions. Imported parts keep no source UVs in the
  game; their texels are transferred instead. Interlaced PNGs and KHR_texture_transform are refused.
* **Assemblies**: collision is fixed for instances at scale 1 only, because Fixed has no scale. Instances are separate
  props, with no merged LOD for a whole assembly at a distance.
* **Encoders**: BC7 uses mode 6 only (one endpoint line per block). That is good for gradients and weak on
  multi-colour blocks such as stripes. A better encoder would raise PSNR on painted detail.
* **Packing**: shelf packing on many small charts leaves gaps. The boulder reaches 86 % of its density target at
  2048 px, just over the warning line.
* **Migration**: `models/ship.mesh` and the clothing could move to `.yda`, which would give them UVs and textures.
  That is a separate decision, because it touches shared runtime systems.
