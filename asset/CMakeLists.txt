# Asset authoring (Documentation/AssetAuthoring.md). The reader library stands alone: nothing in yd or sim links it yet.
add_library(yda STATIC runtime/yda.cpp)
target_include_directories(yda PUBLIC runtime)
target_compile_options(yda PRIVATE -Wall -Wextra)

add_executable(asset_test tests/asset_test.cpp)
target_link_libraries(asset_test PRIVATE yda)
# The same checks with the reader built under the address and undefined-behaviour sanitizers, for the damaged files.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address,undefined")
check_cxx_source_compiles("int main() { return 0; }" YDA_SANITIZERS)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)
if(YDA_SANITIZERS)
  add_executable(asset_test_san tests/asset_test.cpp runtime/yda.cpp)
  target_include_directories(asset_test_san PRIVATE runtime)
  target_compile_options(asset_test_san PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  target_link_options(asset_test_san PRIVATE -fsanitize=address,undefined)
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy" RESULT_VARIABLE yda_numpy ERROR_QUIET)
endif()
if(NOT Python3_Interpreter_FOUND OR NOT yda_numpy EQUAL 0)
  message(STATUS "Asset tools: Python 3 with NumPy not found, asset tests skipped")
  return()
endif()
set(YDA_TOOL "${CMAKE_CURRENT_SOURCE_DIR}/yd-asset")
set(YDA_OUT "${CMAKE_BINARY_DIR}/assets")

# The C++ reader is tested on what the Python writer makes, so the two cannot drift apart.
add_test(NAME asset_fixture COMMAND "${Python3_EXECUTABLE}" -B "${YDA_TOOL}" build "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixture.json"
         -o "${YDA_OUT}/test" --texture-max 128 --no-preview --no-blender -q)
set_tests_properties(asset_fixture PROPERTIES FIXTURES_SETUP yda_fixture)
add_test(NAME asset COMMAND asset_test "${YDA_OUT}/test/test_fixture.yda")
set_tests_properties(asset PROPERTIES FIXTURES_REQUIRED yda_fixture)
if(YDA_SANITIZERS)
  add_test(NAME asset_damage COMMAND asset_test_san "${YDA_OUT}/test/test_fixture.yda")
  set_tests_properties(asset_damage PROPERTIES FIXTURES_REQUIRED yda_fixture)
endif()
add_test(NAME asset_py COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/tests")

find_program(YD_BLENDER blender)
if(YD_BLENDER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/blender_check.py")
  add_test(NAME asset_blender COMMAND "${Python3_EXECUTABLE}" -B -m unittest "blender_check"
           WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  set_tests_properties(asset_blender PROPERTIES ENVIRONMENT "YD_BLENDER=${YD_BLENDER}")
endif()

# The benchmark assets: `cmake --build build --target assets`. Outputs stay in the build tree.
file(GLOB YDA_RECIPES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/recipes/*.json")
file(GLOB YDA_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/yda/*.py" "${CMAKE_CURRENT_SOURCE_DIR}/blender/*.py")
set(yda_outputs)
foreach(r ${YDA_RECIPES})
  get_filename_component(name ${r} NAME_WE)
  add_custom_command(OUTPUT "${YDA_OUT}/${name}.yda"
    COMMAND "${Python3_EXECUTABLE}" -B "${YDA_TOOL}" build "${r}" -o "${YDA_OUT}" --png
    DEPENDS "${r}" ${YDA_SOURCES} VERBATIM)
  list(APPEND yda_outputs "${YDA_OUT}/${name}.yda")
endforeach()
add_custom_target(assets DEPENDS ${yda_outputs})
