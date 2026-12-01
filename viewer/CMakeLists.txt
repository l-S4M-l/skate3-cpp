# Standalone build for the diagnostic map/collision viewer.
#
#   cmake -S viewer -B build-viewer -G "Visual Studio 18 2026" -A x64
#   cmake --build build-viewer --config Release --parallel
#
# skate3_core is consumed as a target. When this directory is built on its own,
# the parent project is added once to provide it; when the root project later
# adds this directory, skate3_core already exists and is not added again.
cmake_minimum_required(VERSION 3.24)
project(skate3_viewer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(SKATE3_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
include_directories("${SKATE3_REPO_ROOT}/platform/include") # skate3::io long paths (research/LONG_PATHS.md)
if(NOT TARGET skate3_core)
  add_subdirectory("${SKATE3_REPO_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/skate3_core")
endif()

add_subdirectory("${SKATE3_REPO_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
add_subdirectory("${SKATE3_REPO_ROOT}/renderer" "${CMAKE_CURRENT_BINARY_DIR}/renderer")

# Embeddable diagnostic viewer for physics/gameplay testing (window, debug camera,
# map + collision, debug draw, body snapshots). Hosts link this and own the loop.
add_library(skate3_debug_viewer STATIC src/debug_viewer.cpp src/retail_shadows.cpp src/retail_world.cpp src/character_scene_lighting.cpp src/win32_window.cpp)
add_executable(skate3_character_scene_lighting_tests tests/character_scene_lighting_tests.cpp)
target_link_libraries(skate3_character_scene_lighting_tests PRIVATE skate3_debug_viewer)
if(SKATE3_GAME_DATA_DIR AND EXISTS "${SKATE3_GAME_DATA_DIR}/big/db.big")
  add_test(NAME cas_scene_lighting_owned COMMAND skate3_character_scene_lighting_tests "${SKATE3_GAME_DATA_DIR}/big")
endif()
target_include_directories(skate3_debug_viewer PUBLIC include PRIVATE src)
target_link_libraries(skate3_debug_viewer PUBLIC skate3_renderer)
target_compile_definitions(skate3_debug_viewer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
# ==== xex reader ==== pause_menu_host.hpp maps your own default.xex + TU3 itself when its host hands it no image (xex/,
# research/XEX_READER.md). A standalone viewer build without the root project has no reader and needs --exe-image.
if(TARGET skate3_xex)
  target_link_libraries(skate3_debug_viewer PUBLIC skate3_xex)
  target_compile_definitions(skate3_debug_viewer PUBLIC SKATE3_HAS_XEX_READER=1)
endif()

# Console subsystem on purpose: load/pick diagnostics are printed to stdout.
add_executable(skate3_viewer src/main.cpp)
target_link_libraries(skate3_viewer PRIVATE skate3_debug_viewer)
target_compile_definitions(skate3_viewer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

# XInput-controlled kinematic playtest host. Uses ray support, not the retail solver.
add_executable(skate3_physics_debug_demo examples/physics_debug_demo.cpp)
target_link_libraries(skate3_physics_debug_demo PRIVATE skate3_debug_viewer)
target_compile_definitions(skate3_physics_debug_demo PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory("${SKATE3_REPO_ROOT}/tests/rendering" "${CMAKE_CURRENT_BINARY_DIR}/tests_rendering")
endif()

# Original startup and new-career presentation host; stop at the friend-owned editor/gameplay handoff.
add_executable(skate3_startup_viewer src/startup_preview.cpp)
target_include_directories(skate3_startup_viewer PRIVATE src)
target_link_libraries(skate3_startup_viewer PRIVATE skate3_debug_viewer Xinput winmm)
target_compile_definitions(skate3_startup_viewer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  target_compile_options(skate3_startup_viewer PRIVATE /W4 /WX /permissive-)
endif()
