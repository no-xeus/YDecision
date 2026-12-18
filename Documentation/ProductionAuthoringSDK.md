# Production Authoring SDK

The authoring layer that lets a person or a language model make production assets for YDecision: references and scale,
precision surfaces in Blender, external PBR materials with provenance, reusable components, inspection, review and
native export. It extends `yd-asset` and the `.yda` format; it adds no second compiler and no runtime format. Every asset
still comes out of `yda.build`, and the engine never needs Blender, the network or this layer at run time.

Branch `feature/production-authoring` (from `asset/msf33-reference-study` plus the planetary authoring documents). Not
merged into `engine` until reviewed. Status, validation and continuation: [ProductionAuthoringHandoff.md](ProductionAuthoringHandoff.md).
Related: [BlenderIntegration.md](BlenderIntegration.md), [MaterialLibrary.md](MaterialLibrary.md),
[VisualAcceptance.md](VisualAcceptance.md), [AssetAuthoring.md](AssetAuthoring.md).

## Shape of the system

```
 references (local only) ─┐
 scale constraints ───────┤        asset/workspaces/<id>/         build/workspaces/<id>/
 materials (library) ─────┼──>  workspace.json  scripts/*.py  ──> export/*.glb, export.json ──> recipes/*.json ──> .yda
 components (catalogue) ──┘     references/*.json  journal.jsonl   captures/, build.json          (yda.build, cache)
                                       ^        |
                    live Blender (MCP) ─┘        └─ headless Blender (asset/blender/author.py)
```

* **Sources are files.** A workspace is `workspace.json` and ordered Python scripts using `ydb`. The same scripts run headless
  (`blender -b --factory-startup`) and in a live Blender through MCP. The live scene is never the only copy: a live edit is
  saved as a script (`ydb.workspace.op`) and journalled with the objects it changed.
* **Pieces.** A collection `piece.<name>` becomes one GLB and one `.yda`. An unchanged piece is not rebuilt: export compares an
  order-free geometry digest, and `yda.build` reuses its stage cache.
* **Materials are mapped.** Each Blender material name maps to a recipe material (preset, spec or library source). An
  unmapped material is an error (`MATERIAL_UNMAPPED`); a placeholder must say so, and blocks visual acceptance.
* **Bindings.** Object properties `yd_joint`, `yd_component`, `yd_control` and `yd_damage_region`, and empties `lm.*` (landmarks)
  and `sk.*` (sockets), go to `export.json`, so spacecraft, cockpit and damage systems can bind to the geometry.

## Modules

| Path | What |
|---|---|
| `asset/blender/ydb/surface.py` | Section lofts (sections, stations, guides, per-point sharpness, tip closure, mirror), sweeps, Coons patches; outward winding, creases, sharp edges, key vertex groups |
| `asset/blender/ydb/topo.py` | Face selection by polygon, box, group; inset, extrude, bevel, bridge, subdivide, crease; panel gaps, recessed panels, hatches (a closed door with a real gap), shells, ribs, seals, hinges, fastener sockets. Each operation is recorded on the object (`yd_ops`) |
| `asset/blender/ydb/analysis.py` | Sections, curvature, shading breaks, intersections, thickness, boundaries (open, non-manifold, inconsistent winding, signed volume), dimensions; zebra, normal and curvature materials |
| `asset/blender/ydb/studio.py` | The standard inspection studio: neutral world, three area lights, metric grid; orthographic and perspective views with recorded cameras; clay, wireframe, silhouette, albedo, roughness, metallic, normal, AO, zebra, curvature and material modes; contact sheets, exploded views, material boards |
| `asset/blender/ydb/figure.py` | The shared player body (`models/body.mesh`, read only) posed seated or standing as `src/figure.cpp` does; eye, joints, hand reach, foot reach (`reach_foot`), resting on a seat (`onto_seat`, translation only), head room (`clearance`); numpy only |
| `ydb.topo.union` | Touching or overlapping solids as one closed solid (exact boolean, deterministic triangulation, canonical order): boxes that share a face otherwise export non-manifold |
| `ydb.topo.canonical` | Snap a bmesh to 1 µm and order its vertices, faces (from their lowest vertex) and edges by geometry, so that equal solids export identical files. UVs and colours stay with their corners |
| `asset/blender/ydb/native.py` | Compiled `.yda` assets (or a built ship's assets at their placements) loaded read only into the scene as context |
| `asset/blender/ydb/workspace.py` | Workspace open and rebuild, script runner, live ops and journal, export |
| `asset/blender/author.py` | Headless job runner (export, figure, capture, analyse, save) with a JSON report |
| `asset/yda/workspace.py` | Workspace create, build, review, inspect (no Blender needed except to build) |
| `asset/yda/reference.py` | Reference registration by hash, annotation, calibration, comparison |
| `asset/yda/library/` | Material providers, store, manifests, texture projection; component catalogue |
| `asset/yda/author_cli.py` | The `yd-asset` authoring commands |

## Commands

Every command takes `--json` and then prints one object, schema `ydauthor/1`, with `ok`, `result` and `diagnostics`
(`{code, level, message}`). Exit status 0 ok, 1 checks failed, 2 bad input, 3 an external service or Blender failed.
`yd-asset capabilities --json` lists every operation and schema version.

```
yd-asset workspace create ID --kind KIND [--title T]
yd-asset workspace inspect ID
yd-asset workspace build ID [--piece P] [--texture-max N]
yd-asset workspace capture ID [--views front,left,top,three_quarter] [--modes clay,silhouette,...] [--focus X,Y,Z@SPAN] [--figure seated:X,Y,Z]
yd-asset workspace analyse ID OBJ... [--sections y:S1,S2] [--thickness] [--curvature] [--shading] [--intersections]
yd-asset workspace figure ID --seated X,Y,Z [--reach '{"stick": [x, y, z]}'] [--reach-foot '{"pedal": [x, y, z]}']
yd-asset workspace engine ID --shot NAME:EX,EY,EZ:AX,AY,AZ [--lift M]     (Vulkan pictures of the built pieces)
yd-asset workspace review ID PIECE [--gate A-G] [--state STATE] [--by agent|creator] [--notes ...] [--evidence FILE]
yd-asset material search QUERY [--provider polyhaven|ambientcg]      (nothing is downloaded)
yd-asset material preview PROVIDER:ID ... -o SHEET.png                 (thumbnails only)
yd-asset material acquire PROVIDER ID [--resolution 1k] [--coverage W[,H]] [--purpose ...]
yd-asset material inspect|verify|fetch ID ... | list | cache
yd-asset reference add WS ID FILE --kind orthographic --view left [--confidence ...]
yd-asset reference annotate WS ID --landmark nose@812,340 [--region nose@x0,y0,x1,y1] [--discrepancy TEXT]
yd-asset reference calibrate WS ID --anchor nose=0,0.8,-6.1 --anchor tail=0,1.1,5.9
yd-asset reference compare WS ID [--capture capture.json] [--out DIR]
yd-asset component search [QUERY] [--category] [--max-size M] [--interface press] | inspect ID | list | register MANIFEST
yd-asset uv FILE.yda [-o LAYOUT.png] [--json]     (built-asset command, like validate: its own JSON, not ydauthor/1)
yd-asset bakecheck FILE.yda --high HIGH.obj [--samples N] [--json]   (built-asset command; exit 1 if over 5% inverted)
yd-asset mcp                                       (authoring MCP server on stdio, optional: AuthoringMCP.md)
```

`yd-asset bakecheck` (`yda.bakecheck`) reads what a compiled file's normal map draws, after UV regeneration, BC5
compression and the stored tangent frames: points spread over LOD 0 by area take the map at their UV and are turned to
world space, then compared with the nearest high-poly face (the file's `pivot_offset` applied, as the build applied it
to its sources). It reports the angle error, and where the high-poly has detail (leaning over 5°) the share drawn
leaning the same way, the opposite way (inverted channel, mirrored frame) or under a third as far (detail lost), and
flat surface drawn leaning (bleeding), split into points within 2 texels of a chart border and the rest, and the
share of left-handed (mirrored) frames; `select` limits it to part of the surface. Regression cases (`asset/tests/test_bakecheck.py`): a CPU high-poly bump bake is
drawn raised (100% agree, 0% inverted) and reading it with green inverted is caught (57% inverted); an imported glTF
base colour of sRGB 186 comes out 186 in the BC7 sRGB albedo with roughness 64 untouched; an imported glTF normal map
leaning along red leans the surface towards +u, along green towards the image's top; chart borders painted leaning
are caught at the border (over 30%) and not inside (under 2%); a part with `mirror: x` and its mirrored high-poly
draws the ridge raised on both sides, by the CPU bake and by Cycles (p95 under 3 degrees, under 2% flat drawn
leaning). `uv.pack` and `uv.trim` turn reflected charts the right way round, so mirrored parts get their own texels
and right-handed frames.

`yd-asset uv` reports a built file's UVs as the game will sample them: texel density (median, p5, p95 px/m) and
stretch overall and per material (LOD 0 triangle ranges), surface area per material, chart count, the smallest gap
between atlas charts with the mip levels it keeps clean, and the share of surface whose stored tangent frame disagrees
with its UVs. The picture shades UV space by stretch (green square texels, yellow 2:1, red 4:1). Per-material density
is what production targets name (MSF-33 brief: exterior 512–1,024 px/m, panels 2,048–4,096, controls 4,096). The
validator runs the same functions (`TANGENT_FRAME`, `UV_PADDING`, `UV_STRETCH`; AssetAuthoring.md). Over the 346
built files in `build/assets` (2026-12-18): tangent frames 0 errors, atlas gaps 8–9 texels, stretch p95 at most 2.7:1
(the MSF-33 control surfaces, 71–82% of their surface over 2:1 on the trim strip, now warn).

Units are metres and degrees. Ship axes are x right, y up, z back (−z forward); Blender is (x, −z, y) with the nose along
+Y. `ydb.axes` converts, and glTF export with +Y up gives ship axes directly.

## Milestones

| | Milestone | State |
|---|---|---|
| PA0 | Audit of branches, pipeline and Blender integration | Done (handoff) |
| PA1 | Workspaces, Blender MCP, edit-inspect-export cycle | Done: headless and live; incremental builds tested |
| PA2 | References and scale | Done: hash, annotate, calibrate, landmark error, silhouette IoU; used on the MSF-33 sheet (Benchmark A) and with the shared body seated (Benchmark C) |
| PA3 | Precision geometry | Lofts, topology, analysis done; used on the fixture only |
| PA4 | Material providers, cache, manifests | Done: Poly Haven, ambientCG, fixtures, offline mode |
| PA5 | Layered materials, UV, baking | Source materials project at physical scale under existing layers; baking is the existing `yda` bake. UV inspection: `yd-asset uv`, stretch, padding and tangent-frame checks with regression cases (mirrored UVs on shared vertices, inverted handedness). Bake check of compiled files (`yd-asset bakecheck`) with regression cases for normal orientation, detail transfer and colour space; fixed a build that skipped the high-poly bake with the cache off. Mirrored-part bakes and chart-border bleeding checked; Cycles bakes keep the high-poly's hard edges. Imported emission and opacity, which the file cannot carry, are reported (IMPORT_DROPPED). UDIM sources (MTL `<UDIM>`) project into the native atlas. Chipped edge wear (`edge_wear` `chips`) and a plain weave (height `weave`), both confirmed by the creator. Detail texture slot (recipe `detail`, fourth `.yda` slot, triplanar in asset.frag) for densities past one texture per asset; MSF-33 exterior painted factory-fresh with it. Open: trim bands (no cutter), paint look review, compiler order dependence |
| PA6 | Component catalogue | Done: 13 entries, search, stale detection |
| PA7 | Inspection and gates A–G | States, gates and authority done; studio captures done; gate evidence not automated |
| PA8 | Spacecraft, planetary, character integration | Bindings exported; figure in Blender; not yet used by a ship |
| PA9 | Benchmarks A–D | A built and compared; B ran in Vulkan; C measured (creator decision on seat and eye), lever staged; D built and measured in two hosts |
| PA10 | Documentation and regression | This document set; tests in CTest `asset_py` |
