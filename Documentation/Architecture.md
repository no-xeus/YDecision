# Runtime and authoring

The active CMake project is a custom engine without an engine release number. README places Godot on another branch. No migration is needed. The C++20 build uses CMake 3.25+, x86-64-v3, GNU-style binary inclusion and glslc targeting Vulkan 1.3. Vulkan-Headers and volk use SDK 1.4.363.0, VMA 3.5.0, GLM 1.0.3, Jolt 5.7.0 in double precision and Dear ImGui 1.93.1. SDL3 comes from the system or system runtime with 3.4.22 headers. These are build declarations. Cached dependencies were used here.

## Frame ownership

1. The world library owns Body/Air, noise, patch streaming, free camera and ship control math. World coordinates use metres and doubles. Terrain workers produce meshes for reuse in fixed slots. Keep simulation heights consistent with shader relief.
2. The sim library links world and Jolt. Sim owns physics, character motion, carried objects and ship space. Travel resolves Spot targets. Sites supply boxes to collision and drawing. Residents supplies nearby poses and pedestrian bodies. Avoid holding update results beyond the next update.
3. SDL events, menus, time stepping, interactions, view selection and debug captures meet in src/main.cpp. Figure follows Person after physics. Moves samples motion and Figure fits contacts, seated poses and reaches. Pose supplies selected parts and transforms to Suit. No gameplay state should depend on which pass draws a part.
4. Renderer gathers Scene, camera-relative data and terrain. Gpu owns Vulkan resources, Sky prepares atmosphere, exposure and lighting data. Hull, Stones and Suit specialize drawing. Shared layouts in shaders/common.glsl and sets.glsl must agree with C++ packing. CMake embeds compiled shaders and meshes. Rebuild after asset edits.

## Compatibility boundaries

Look stores named choices on disk and transient indices in memory. Look::now resolves seating and atmosphere before coverage and camera filtering. See CharacterCustomization.md. Resident wardrobe filenames derive from actor IDs. Dispatch uses a separate integer file. Spots serialize body names. Preserve these keys across display changes. There is no single world snapshot.

Proposed extension sequence: keep World as the physics catalogue, resolve stable destination IDs to Spot or future map entrances at the travel boundary, and keep actor and objective IDs independent of vector order. Preserve existing Way commands as development tools. Introduce a map loader only with a real second map and a tested return journey. See Transportation.md.

## Local terrain trials

Body may own an immutable Geology field. The initial geography comes from planet::height, then additive authored offsets, then the P7 scar projection. Build all offsets before constructing Weather, Streamer or Sim. The stable address is a double direction in the body frame. No edit records live in a GPU slot. Terrain vertex layout, body catalogue, ecology versions, Look and ship schemas stay unchanged.

The streamer estimates projected split error from the largest parent morph and sampled slope. Existing parent retention, skirts, horizon and frustum checks remain. Wishes are rebuilt each selection with bounded queued and active work. Jolt uses the surface prefix of the same index template. Sky copies the immutable grids at construction. For each new relief layer it projects relevant tile axes in double precision and sends the coefficients in the frame buffer. The compute shader adds their offsets to the independent macro height function before shadow tracing. Flora reads an optional density multiplier in both placement paths. The review tunnel and arch reuse A7 mesh proxies and streaming, with local transforms in doubles. See [measurements and limitations](PlanetaryGeometry.md).

The opt-in yd-relief/2 preview resolves a body-centred anchor into local terrain grids and ordered .yda instances. Formation::position and rotation supply the preview props and the region regression's static Jolt proxies. The camera follows the resulting grade. The recipe is built once, before Sky, Streamer and Weather. The example runs separately from the original nine-site comparison. No region data is written to the gameplay save.

## Ground vegetation

Flora uploads one embedded GrassMesh buffer and one mipmapped BC7 atlas (set 0, binding 15). The four original indirect draws still count distinct Plant records. A fifth draw references up to 512 near-grass indices from the same frame buffer. Its first instance is FLORA_PLANTS. FloraBlock has five draw commands, plant and edit addresses, counts, a blade address and the index list before the 56-byte patch array. Patch weather packs six bits of soil wetness and five of snow derived from terrain hydro. Simulation, P3 removal keys, the 36-byte Plant and the 40-byte terrain vertex stay unchanged. See [grass assets](PlanetaryGeometry.md#grass-assets).

## Terrain sampling, local rock and residency

The terrain lattice owns the contact diagonal. Equal-level cube edges now use a common tangent stencil for both normal scales. CPU vegetation uses that stencil too. Authored loose debris reconstructs the supporting finest triangle without waiting for a GPU slot. A local watershed pass samples procedural ground and the preceding stamps before adding its own signed grid. The P7 ledger remains separate.

A static rock mesh can support a second walking surface above the same ground point. Only mesh-aware queries see that surface. Use Sim or proxy rays for clearance. Body::height continues to supply the lower grade for climate, water and terrain placement. The preview places one unit-scale .yda per formation. Its fixed collision shape survives changes in visual residency.

CPU trunk candidates use a FIFO cache of 8,192 cells. P3 changes and temporary felling records stay outside it. FloraBlock adds two words and 32 three-vector clearing records after the detail array. The resulting 3,704-byte prefix precedes the 56-byte patches. The high half of patch weather carries an optional bank threshold. Live Plant weather only consumes the low 11 bits. Loose stone buffers retain the shadow grid and append a compact near/far instance grid.

The capture path measures terrain copy and barriers in GPU pass 5. Existing passes 0–4 retain their meanings. The renderer resets thread-local API counters per frame. See [the new survey](PlanetaryGeometryProgress.md#second-survey-on-the-geometry-branch).
