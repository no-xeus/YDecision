cmake_minimum_required(VERSION 3.25)
project(yd LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Libraries, all pinned. SDL comes from the system when its headers are installed.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
find_package(SDL3 QUIET CONFIG)
if(NOT SDL3_FOUND)
  # No SDL3-devel: take the headers of the same release and link the library the system already has.
  find_library(SDL3_RUNTIME NAMES libSDL3.so.0 REQUIRED)
  FetchContent_Declare(sdl GIT_REPOSITORY https://github.com/libsdl-org/SDL GIT_TAG release-3.4.22 GIT_SHALLOW ON SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(sdl)
  add_library(SDL3::SDL3 UNKNOWN IMPORTED)
  set_target_properties(SDL3::SDL3 PROPERTIES IMPORTED_LOCATION ${SDL3_RUNTIME}
    INTERFACE_INCLUDE_DIRECTORIES ${sdl_SOURCE_DIR}/include)
endif()
set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(vkheaders GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers GIT_TAG vulkan-sdk-1.4.363.0 GIT_SHALLOW ON SYSTEM)
FetchContent_Declare(volk GIT_REPOSITORY https://github.com/zeux/volk GIT_TAG vulkan-sdk-1.4.363.0 GIT_SHALLOW ON SYSTEM SOURCE_SUBDIR none)
FetchContent_Declare(vma GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator GIT_TAG v3.5.0 GIT_SHALLOW ON SYSTEM SOURCE_SUBDIR none)
FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm GIT_TAG 1.0.3 GIT_SHALLOW ON SYSTEM)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui GIT_TAG v1.93.1 GIT_SHALLOW ON SYSTEM SOURCE_SUBDIR none)
FetchContent_Declare(jolt GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics GIT_TAG v5.7.0 GIT_SHALLOW ON SYSTEM SOURCE_SUBDIR Build)
set(DOUBLE_PRECISION ON CACHE BOOL "" FORCE)   # places in doubles
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
foreach(o ENABLE_ALL_WARNINGS ENABLE_INSTALL ENABLE_OBJECT_STREAM DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE
    JPH_USE_VK JPH_USE_DX12 JPH_USE_MTL JPH_USE_CPU_COMPUTE)
  set(${o} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_MakeAvailable(vkheaders volk vma glm imgui jolt)

add_library(thirdparty STATIC
  ${volk_SOURCE_DIR}/volk.c src/vma.cpp
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(thirdparty SYSTEM PUBLIC
  ${volk_SOURCE_DIR} ${vma_SOURCE_DIR}/include ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(thirdparty PUBLIC VK_NO_PROTOTYPES IMGUI_IMPL_VULKAN_USE_VOLK GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_CTOR_INIT)
target_link_libraries(thirdparty PUBLIC Vulkan::Headers SDL3::SDL3 glm::glm ${CMAKE_DL_LIBS})

# Shaders become C arrays inside the program.
find_program(GLSLC glslc REQUIRED)
set(SPV)
foreach(s terrain.vert terrain.frag thing.vert thing.frag asset.vert asset.frag fullscreen.vert water.frag sky.frag post.frag tables.comp meter.comp relief.comp puffs.comp clouds.comp clouds.frag stone.vert stone.frag ship.vert ship.frag suit.vert suit.frag face.vert face.frag eye.vert eye.frag hair.vert hair.frag flora.comp flora.vert flora.frag)
  set(out ${CMAKE_BINARY_DIR}/spv/${s}.inc)
  set(extra_shader_deps)
  if(s STREQUAL "flora.comp")
    list(APPEND extra_shader_deps shaders/reserve.glsl shaders/scars.glsl)
  elseif(s STREQUAL "flora.vert")
    list(APPEND extra_shader_deps shaders/crown.glsl shaders/grass.glsl)
  elseif(s STREQUAL "flora.frag")
    list(APPEND extra_shader_deps shaders/leaves.glsl)
  elseif(s STREQUAL "terrain.vert")
    list(APPEND extra_shader_deps shaders/scars.glsl)
  elseif(s STREQUAL "relief.comp")
    list(APPEND extra_shader_deps shaders/height.glsl)
  elseif(s STREQUAL "suit.frag")
    list(APPEND extra_shader_deps shaders/portrait.glsl shaders/studio.glsl shaders/probe.glsl)
  elseif(s MATCHES "^(face|eye|hair)")
    list(APPEND extra_shader_deps shaders/head.glsl shaders/lit.glsl shaders/probe.glsl)
  elseif(s MATCHES "^asset")
    list(APPEND extra_shader_deps shaders/asset.glsl)
  endif()
  add_custom_command(OUTPUT ${out}
    COMMAND ${GLSLC} --target-env=vulkan1.3 -O -mfmt=c -o ${out} ${CMAKE_SOURCE_DIR}/shaders/${s}
    DEPENDS shaders/${s} ${extra_shader_deps} models/federation.inc shaders/common.glsl shaders/stamps.glsl shaders/biome.glsl shaders/community.h shaders/light.glsl shaders/sets.glsl shaders/air.glsl shaders/relief.glsl shaders/clouds.glsl shaders/stones.glsl shaders/ship.glsl shaders/flora_hash.h VERBATIM)
  list(APPEND SPV ${out})
endforeach()
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/spv)

# So does the ship. `blender -b --factory-startup -P models/ship.py` makes it anew.
set_source_files_properties(src/hull.cpp PROPERTIES COMPILE_DEFINITIONS SHIP_MESH="${CMAKE_SOURCE_DIR}/models/ship.mesh" OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/models/ship.mesh)

find_package(Threads REQUIRED)
# The world knows nothing about the graphics card, so it can be tested alone.
add_library(world STATIC src/geology.cpp src/conflict.cpp src/civilisation.cpp src/fauna.cpp src/weather.cpp src/ecology.cpp src/world.cpp src/planet.cpp src/rivers.cpp src/terrain.cpp src/camera.cpp src/ship.cpp)
target_compile_options(world PRIVATE -Wall -Wextra -O3 PUBLIC -march=x86-64-v3)
target_compile_definitions(world PUBLIC GLM_FORCE_CTOR_INIT)   # a vector nobody set is zero, not leftovers
target_link_libraries(world PUBLIC glm::glm Threads::Threads)

# So do the recorded people, and the person's body (`blender -b -P models/person.py`, then `blender -b --factory-startup -P models/body.py`).
set_source_files_properties(src/moves.cpp PROPERTIES COMPILE_DEFINITIONS MOVES_BIN="${CMAKE_SOURCE_DIR}/models/moves.bin" OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/models/moves.bin)
set(body_mesh "${CMAKE_SOURCE_DIR}/models/body.mesh")
option(YD_FIT_WARDROBE "Refine the authored body in the build tree with Python and NumPy" ON)
if(YD_FIT_WARDROBE)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy" RESULT_VARIABLE numpy_status ERROR_QUIET)
  endif()
  if(Python3_Interpreter_FOUND AND numpy_status EQUAL 0)
    set(body_mesh "${CMAKE_BINARY_DIR}/fitted.mesh")
    # The rebuilt work coverall (models/garment/), optional: without it fit.py keeps the old one.
    set(garment_bake "")
    if(EXISTS "${CMAKE_SOURCE_DIR}/models/garment/work.bin")
      set(garment_bake models/garment/work.bin)
    endif()
    add_custom_command(OUTPUT "${body_mesh}"
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/models/fit.py" "${CMAKE_SOURCE_DIR}/models/body.mesh" "${body_mesh}"
      DEPENDS models/body.mesh models/skeleton.json models/fit.py models/wardrobe.py models/federation.py models/federation.inc
              ${garment_bake} VERBATIM)
  else()
    message(WARNING "Python/NumPy unavailable, using the original body without the fitting pass")
  endif()
endif()
set_source_files_properties(src/figure.cpp PROPERTIES COMPILE_DEFINITIONS BODY_MESH="${body_mesh}" OBJECT_DEPENDS "${body_mesh}")
add_library(sim STATIC src/sim.cpp src/vessel.cpp src/vegetation.cpp src/proxy.cpp src/travel.cpp src/moves.cpp src/figure.cpp src/look.cpp src/residents.cpp src/sites.cpp src/farm.cpp)
target_compile_options(sim PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(sim PUBLIC world yda craft_jolt PRIVATE Jolt)
# An SDK ship's interior and exterior in Jolt (S9), beside the legacy craft.
add_library(craft_jolt STATIC src/craft_jolt.cpp)
target_compile_options(craft_jolt PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(craft_jolt PUBLIC craft Jolt PRIVATE sim)

add_executable(yd src/main.cpp src/craft_play.cpp src/menu.cpp src/gpu.cpp src/sky.cpp src/flora.cpp src/stones.cpp src/hull.cpp src/suit.cpp src/portrait.cpp src/assets.cpp src/yard.cpp src/renderer.cpp ${SPV})
set_source_files_properties(src/flora.cpp PROPERTIES COMPILE_DEFINITIONS GRASS_BIN="${CMAKE_SOURCE_DIR}/models/grass/grass.bin" OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/models/grass/grass.bin")
set_source_files_properties(src/suit.cpp PROPERTIES COMPILE_DEFINITIONS YD_PROBE="${CMAKE_SOURCE_DIR}/models/studio.bin" OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/models/studio.bin")
set_source_files_properties(src/portrait.cpp PROPERTIES COMPILE_DEFINITIONS PORTRAIT_BIN="${CMAKE_SOURCE_DIR}/models/portrait.bin" OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/models/portrait.bin")
target_include_directories(yd PRIVATE ${CMAKE_BINARY_DIR}/spv)
target_compile_definitions(yd PRIVATE YD_ASSETS="${CMAKE_BINARY_DIR}/assets" YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")   # where `--target assets` builds the benchmarks
target_compile_options(yd PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(yd PRIVATE sim thirdparty yda)

# The spacecraft SDK (Documentation/SpacecraftSDK.md): definitions, state and ship simulation, no graphics, no Jolt.
add_library(craft STATIC src/craft/json.cpp src/craft/schema.cpp src/craft/def.cpp src/craft/state.cpp src/craft/layout.cpp src/craft/network.cpp src/craft/systems.cpp src/craft/flight.cpp src/craft/joints.cpp src/craft/damage.cpp src/craft/compile.cpp src/craft/runtime.cpp src/craft/plan.cpp)
target_include_directories(craft PUBLIC src)
target_compile_options(craft PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_link_libraries(craft PUBLIC glm::glm)
add_executable(yd-craft tools/yd_craft.cpp)
target_link_libraries(yd-craft PRIVATE craft)
target_compile_definitions(yd-craft PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")

enable_testing()
foreach(t contact geometry world sim ship grip figure site ecology weather fauna civilisation conflict)
  add_executable(${t}_test tests/${t}_test.cpp)
  target_include_directories(${t}_test PRIVATE src)
  target_link_libraries(${t}_test PRIVATE sim)
  add_test(NAME ${t} COMMAND ${t}_test)
endforeach()
add_executable(craft_test tests/craft_test.cpp)
target_link_libraries(craft_test PRIVATE craft world)
target_include_directories(craft_test PRIVATE src)
target_compile_options(craft_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_compile_definitions(craft_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")
add_test(NAME craft COMMAND craft_test)
add_executable(systems_test tests/systems_test.cpp)
target_link_libraries(systems_test PRIVATE craft)
target_compile_options(systems_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_compile_definitions(systems_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")
add_test(NAME craft_systems COMMAND systems_test)
add_executable(flight_test tests/flight_test.cpp)
target_link_libraries(flight_test PRIVATE craft)
target_compile_options(flight_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_compile_definitions(flight_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")
add_test(NAME craft_flight COMMAND flight_test)
add_executable(joints_test tests/joints_test.cpp)
target_link_libraries(joints_test PRIVATE craft)
target_compile_options(joints_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_compile_definitions(joints_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")
add_test(NAME craft_joints COMMAND joints_test)

add_executable(damage_test tests/damage_test.cpp)
target_link_libraries(damage_test PRIVATE craft)
target_compile_options(damage_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_compile_definitions(damage_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")
add_test(NAME craft_damage COMMAND damage_test)
add_executable(compile_test tests/compile_test.cpp)
target_link_libraries(compile_test PRIVATE craft)
target_compile_options(compile_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_compile_definitions(compile_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft" YD_BUILD="${CMAKE_BINARY_DIR}")
add_test(NAME craft_compile COMMAND compile_test)
add_executable(craft_jolt_test tests/craft_jolt_test.cpp)
target_link_libraries(craft_jolt_test PRIVATE craft_jolt sim)
target_compile_options(craft_jolt_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers -O2)
target_compile_definitions(craft_jolt_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft")
add_test(NAME craft_jolt COMMAND craft_jolt_test)
add_test(NAME craft_cli_compile COMMAND yd-craft compile "${CMAKE_SOURCE_DIR}/craft/ships/test_two_deck.ship.json" "${CMAKE_BINARY_DIR}/craft_compiled")
set_tests_properties(craft_cli_compile PROPERTIES FIXTURES_SETUP craft_compiled)
find_program(YD_CRAFT_BLENDER blender)
if(YD_CRAFT_BLENDER)
  add_test(NAME craft_blender COMMAND "${YD_CRAFT_BLENDER}" -b --factory-startup --python-exit-code 1 -P "${CMAKE_SOURCE_DIR}/tools/craft_blender.py"
           -- "${CMAKE_BINARY_DIR}/craft_compiled/test_two_deck.manifest.json" --self-test)
  set_tests_properties(craft_blender PROPERTIES FIXTURES_REQUIRED craft_compiled)
endif()
# The benchmark fixtures are generated: the committed copies must match the generator.
add_test(NAME craft_bench_fixtures COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1 "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/craft_bench.py" "${CMAKE_BINARY_DIR}/craft_bench")
foreach(f bench_hybrid_40 bench_capital_400)
  add_test(NAME craft_bench_${f}_current COMMAND ${CMAKE_COMMAND} -E compare_files "${CMAKE_BINARY_DIR}/craft_bench/${f}.ship.json" "${CMAKE_SOURCE_DIR}/craft/ships/${f}.ship.json")
  set_tests_properties(craft_bench_${f}_current PROPERTIES DEPENDS craft_bench_fixtures)
  add_test(NAME craft_bench_${f}_valid COMMAND yd-craft validate "${CMAKE_SOURCE_DIR}/craft/ships/${f}.ship.json")
endforeach()
add_test(NAME craft_cli_simulate COMMAND yd-craft simulate "${CMAKE_SOURCE_DIR}/craft/ships/test_tug.ship.json" --seconds 5 --occupants cabin:2 --breach engine_room:0.01)
# The tug's hull rings are generated from its recipe: they must be current.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME craft_hull_rings COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1
    "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/asset/yd-asset" hull "${CMAKE_SOURCE_DIR}/asset/recipes/ships/test_tug_hull.json"
    --rings "${CMAKE_BINARY_DIR}/test_tug.hull.json" --every 0.25)
  add_test(NAME craft_hull_rings_current COMMAND ${CMAKE_COMMAND} -E compare_files
    "${CMAKE_BINARY_DIR}/test_tug.hull.json" "${CMAKE_SOURCE_DIR}/craft/ships/test_tug.hull.json")
  set_tests_properties(craft_hull_rings_current PROPERTIES DEPENDS craft_hull_rings)
  # Routed connections become real geometry through the asset pipeline (S4).
  add_test(NAME craft_routes COMMAND yd-craft routes "${CMAKE_SOURCE_DIR}/craft/ships/test_tug.ship.json" "${CMAKE_BINARY_DIR}/test_tug_routes.json")
  add_test(NAME craft_routes_asset COMMAND ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1
    "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/asset/yd-asset" build "${CMAKE_BINARY_DIR}/test_tug_routes.json"
    -o "${CMAKE_BINARY_DIR}/craft_routes" --texture-max 256 --no-preview --no-blender)
  set_tests_properties(craft_routes_asset PROPERTIES DEPENDS craft_routes)
  # Fixtures stay in the compact layout (tools/craft_format.py) so agents read them cheaply.
  file(GLOB CRAFT_JSON "${CMAKE_SOURCE_DIR}/craft/ships/*.ship.json" "${CMAKE_SOURCE_DIR}/craft/catalog/*.json")
  add_test(NAME craft_format COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/craft_format.py" --check ${CRAFT_JSON})
endif()
foreach(f legacy_utility test_tug test_two_deck test_aircraft test_lander)
  add_test(NAME craft_cli_${f} COMMAND yd-craft validate "${CMAKE_SOURCE_DIR}/craft/ships/${f}.ship.json")
endforeach()
# Asset collision against what is drawn and in the simulation; the benchmark assets if built, else the fixture.
add_executable(proxy_test tests/proxy_test.cpp)
target_include_directories(proxy_test PRIVATE src)
target_link_libraries(proxy_test PRIVATE sim)
target_compile_definitions(proxy_test PRIVATE YD_ASSETS="${CMAKE_BINARY_DIR}/assets")

# The .yda reader and streamer, which the game links, and the asset authoring tools' tests (asset/, Documentation/AssetAuthoring.md).
option(YD_ASSET_TOOLS "Test the asset authoring tools" ON)
add_subdirectory(asset)

# Benchmark geometry for the four SDK test vessels in the game (tools/craft_assets.py): compiled, turned into yd-asset
# recipes and built into build/assets/craft/<ship>/ with a dressing.json index. Benchmark boxes, not production art.
set(YD_CRAFT_BENCH test_aircraft test_tug bench_hybrid_40 bench_capital_400)
set(craft_dressings)
foreach(f ${YD_CRAFT_BENCH})
  list(APPEND craft_dressings "${CMAKE_BINARY_DIR}/assets/craft/${f}/dressing.json")
endforeach()
list(TRANSFORM YD_CRAFT_BENCH PREPEND "${CMAKE_SOURCE_DIR}/craft/ships/" OUTPUT_VARIABLE craft_bench_ships)
list(TRANSFORM craft_bench_ships APPEND ".ship.json")
add_custom_command(OUTPUT ${craft_dressings}
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/craft_assets.py" $<TARGET_FILE:yd-craft> "${CMAKE_SOURCE_DIR}/asset/yd-asset"
          "${CMAKE_BINARY_DIR}/assets/craft" ${craft_bench_ships}
  DEPENDS yd-craft ${craft_bench_ships} "${CMAKE_SOURCE_DIR}/craft/catalog/test_parts.json" "${CMAKE_SOURCE_DIR}/tools/craft_assets.py"
          "${CMAKE_SOURCE_DIR}/asset/recipes/ships/test_tug_hull.json" ${YDA_SOURCES} VERBATIM)
add_custom_target(craft_assets ALL DEPENDS ${craft_dressings})

# The SDK ship in the game's simulation (src/vessel.cpp through Sim), CPU only.
add_executable(vessel_test tests/vessel_test.cpp)
target_link_libraries(vessel_test PRIVATE sim)
target_compile_options(vessel_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_compile_definitions(vessel_test PRIVATE YD_CRAFT="${CMAKE_SOURCE_DIR}/craft" YD_BUILD="${CMAKE_BINARY_DIR}")
add_test(NAME vessel COMMAND vessel_test)
add_test(NAME proxy COMMAND proxy_test)
set_tests_properties(proxy PROPERTIES FIXTURES_REQUIRED yda_fixture)

# Optional offline garment diagnostics. Blender is not required for gameplay.
find_program(YD_BLENDER blender)
if(YD_BLENDER AND Python3_Interpreter_FOUND AND numpy_status EQUAL 0 AND YD_FIT_WARDROBE)
  add_executable(fit_poses EXCLUDE_FROM_ALL tools/fit_poses.cpp)
  target_include_directories(fit_poses PRIVATE src)
  target_link_libraries(fit_poses PRIVATE sim)
  add_custom_target(check_fit
    COMMAND fit_poses "${CMAKE_BINARY_DIR}/fit-poses.txt"
    COMMAND "${YD_BLENDER}" -b --factory-startup --python-exit-code 1 -P "${CMAKE_SOURCE_DIR}/tools/check_fit.py"
            -- "${body_mesh}" "${CMAKE_BINARY_DIR}/fit-poses.txt"
    DEPENDS fit_poses VERBATIM)
endif()

# Explicit hardware test. Keep CTest usable on CPU-only builders.
set(parity ${CMAKE_BINARY_DIR}/spv/parity.comp.inc)
add_custom_command(OUTPUT ${parity}
  COMMAND ${GLSLC} --target-env=vulkan1.3 -O -mfmt=c -o ${parity} ${CMAKE_SOURCE_DIR}/shaders/parity.comp
  DEPENDS shaders/parity.comp shaders/crown.glsl shaders/stamps.glsl shaders/leaves.glsl shaders/scars.glsl shaders/reserve.glsl shaders/height.glsl shaders/biome.glsl shaders/community.h shaders/flora_hash.h VERBATIM)
add_executable(world_gpu_test EXCLUDE_FROM_ALL tests/world_gpu_test.cpp src/gpu.cpp ${parity})
target_include_directories(world_gpu_test PRIVATE src ${CMAKE_BINARY_DIR}/spv)
target_link_libraries(world_gpu_test PRIVATE world thirdparty)

add_custom_target(formations
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/formation.py" "${CMAKE_BINARY_DIR}/assets/geometry"
  VERBATIM)
add_executable(passage_test tests/passage_test.cpp)
target_include_directories(passage_test PRIVATE src)
target_link_libraries(passage_test PRIVATE sim)
add_test(NAME passage_build COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/formation.py" "${CMAKE_BINARY_DIR}/assets/geometry")
set_tests_properties(passage_build PROPERTIES FIXTURES_SETUP formations)
add_test(NAME passage COMMAND passage_test "${CMAKE_BINARY_DIR}/assets/geometry/tunnel.yda")
set_tests_properties(passage PROPERTIES FIXTURES_REQUIRED formations)

target_compile_definitions(yd PRIVATE YD_RELIEF="${CMAKE_SOURCE_DIR}/Documentation/geometry-survey.json")
add_executable(recipe_test tests/recipe_test.cpp)
target_include_directories(recipe_test PRIVATE src)
target_link_libraries(recipe_test PRIVATE sim craft)
add_test(NAME recipe COMMAND recipe_test "${CMAKE_SOURCE_DIR}/Documentation/geometry-survey.json")
add_test(NAME geometry_report COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tests/geometry_report_test.py")

add_executable(region_test tests/region_test.cpp)
target_include_directories(region_test PRIVATE src)
target_link_libraries(region_test PRIVATE sim craft)
add_test(NAME region COMMAND region_test "${CMAKE_SOURCE_DIR}/Documentation/geometry-local.json" "${CMAKE_BINARY_DIR}/assets/geometry")
add_test(NAME crossing COMMAND region_test "${CMAKE_SOURCE_DIR}/Documentation/geometry-crossing.json" "${CMAKE_BINARY_DIR}/assets/geometry")
set_tests_properties(region crossing PROPERTIES FIXTURES_REQUIRED formations)

add_executable(grass_test tests/grass_test.cpp)
target_include_directories(grass_test PRIVATE src)
target_link_libraries(grass_test PRIVATE sim craft)
set(grass_views "${CMAKE_SOURCE_DIR}/Documentation/evidence/planetary-geometry/grass")
add_test(NAME grass COMMAND grass_test "${CMAKE_SOURCE_DIR}/models/grass/grass.bin"
  "${grass_views}/meadow.json" "${grass_views}/savanna.json" "${grass_views}/bank.json")

add_executable(landing_test tests/landing_test.cpp)
target_include_directories(landing_test PRIVATE src)
target_link_libraries(landing_test PRIVATE sim craft)
add_test(NAME landing COMMAND landing_test "${CMAKE_SOURCE_DIR}/Documentation/geometry-landing.json" "${CMAKE_BINARY_DIR}/assets/geometry")
set_tests_properties(landing PROPERTIES FIXTURES_REQUIRED formations)

add_executable(yd-relief tools/yd_relief.cpp)
target_include_directories(yd-relief PRIVATE src)
target_link_libraries(yd-relief PRIVATE sim craft)
add_test(NAME transect COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tests/transect_test.py"
  $<TARGET_FILE:yd-relief> "${CMAKE_SOURCE_DIR}/Documentation/geometry-landing.json" "${CMAKE_BINARY_DIR}/assets/geometry")
set_tests_properties(transect PROPERTIES FIXTURES_REQUIRED formations)

add_executable(bank_test tests/bank_test.cpp)
target_include_directories(bank_test PRIVATE src)
target_link_libraries(bank_test PRIVATE sim craft)
add_test(NAME bank COMMAND bank_test "${CMAKE_SOURCE_DIR}/Documentation/geometry-bank.json")
