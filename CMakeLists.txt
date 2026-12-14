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
foreach(s terrain.vert terrain.frag thing.vert thing.frag fullscreen.vert sky.frag post.frag tables.comp meter.comp relief.comp puffs.comp clouds.comp clouds.frag stone.vert stone.frag ship.vert ship.frag suit.vert suit.frag)
  set(out ${CMAKE_BINARY_DIR}/spv/${s}.inc)
  add_custom_command(OUTPUT ${out}
    COMMAND ${GLSLC} --target-env=vulkan1.3 -O -mfmt=c -o ${out} ${CMAKE_SOURCE_DIR}/shaders/${s}
    DEPENDS shaders/${s} shaders/common.glsl shaders/light.glsl shaders/sets.glsl shaders/air.glsl shaders/relief.glsl shaders/clouds.glsl shaders/stones.glsl shaders/ship.glsl VERBATIM)
  list(APPEND SPV ${out})
endforeach()
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/spv)

# So does the ship. `blender -b --factory-startup -P models/ship.py` makes it anew.
set_source_files_properties(src/hull.cpp PROPERTIES COMPILE_DEFINITIONS SHIP_MESH="${CMAKE_SOURCE_DIR}/models/ship.mesh" OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/models/ship.mesh)

find_package(Threads REQUIRED)
# The world knows nothing about the graphics card, so it can be tested alone.
add_library(world STATIC src/world.cpp src/terrain.cpp src/camera.cpp src/ship.cpp)
target_compile_options(world PRIVATE -Wall -Wextra -O3 PUBLIC -march=x86-64-v3)
target_compile_definitions(world PUBLIC GLM_FORCE_CTOR_INIT)   # a vector nobody set is zero, not leftovers
target_link_libraries(world PUBLIC glm::glm Threads::Threads)

# So do the recorded people, and the person's body (`blender -b --factory-startup -P models/body.py`).
set_source_files_properties(src/moves.cpp PROPERTIES COMPILE_DEFINITIONS MOVES_BIN="${CMAKE_SOURCE_DIR}/models/moves.bin" OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/models/moves.bin)
set_source_files_properties(src/figure.cpp PROPERTIES COMPILE_DEFINITIONS BODY_MESH="${CMAKE_SOURCE_DIR}/models/body.mesh" OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/models/body.mesh)
add_library(sim STATIC src/sim.cpp src/travel.cpp src/moves.cpp src/figure.cpp)
target_compile_options(sim PRIVATE -Wall -Wextra)
target_link_libraries(sim PUBLIC world PRIVATE Jolt)

add_executable(yd src/main.cpp src/menu.cpp src/gpu.cpp src/sky.cpp src/stones.cpp src/hull.cpp src/suit.cpp src/renderer.cpp ${SPV})
target_include_directories(yd PRIVATE ${CMAKE_BINARY_DIR}/spv)
target_compile_options(yd PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(yd PRIVATE sim thirdparty)

enable_testing()
foreach(t world sim ship grip figure)
  add_executable(${t}_test tests/${t}_test.cpp)
  target_include_directories(${t}_test PRIVATE src)
  target_link_libraries(${t}_test PRIVATE sim)
  add_test(NAME ${t} COMMAND ${t}_test)
endforeach()
