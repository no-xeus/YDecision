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
