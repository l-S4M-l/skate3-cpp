# Physics-owned diagnostic viewer for the native triangle-feature candidates.
# Consumes renderer targets and the viewer's Win32 window wrapper unmodified.
#
#   cmake -S tools/feature_viewer -B build-feature-viewer -G "Visual Studio 17 2022" -A x64
#   cmake --build build-feature-viewer --config Release
#
# Or from the root project with -DSKATE3_BUILD_FEATURE_VIEWER=ON (needs Vulkan SDK).
cmake_minimum_required(VERSION 3.24)
project(skate3_feature_viewer LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(SKATE3_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
include_directories("${SKATE3_REPO_ROOT}/platform/include") # skate3::io long paths (research/LONG_PATHS.md)
if(NOT TARGET skate3_core)
  add_subdirectory("${SKATE3_REPO_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/skate3_core")
endif()
# The renderer viewer may already have added these (both options ON).
if(NOT TARGET skate3_assets)
  add_subdirectory("${SKATE3_REPO_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
endif()
if(NOT TARGET skate3_renderer)
  add_subdirectory("${SKATE3_REPO_ROOT}/renderer" "${CMAKE_CURRENT_BINARY_DIR}/renderer")
endif()

# Headless line generation (no Vulkan device or window).
add_library(skate3_feature_debug STATIC src/feature_debug.cpp)
target_include_directories(skate3_feature_debug PUBLIC src)
target_link_libraries(skate3_feature_debug PUBLIC skate3_render_scene)

add_executable(skate3_feature_viewer src/main.cpp "${SKATE3_REPO_ROOT}/viewer/src/win32_window.cpp")
target_include_directories(skate3_feature_viewer PRIVATE "${SKATE3_REPO_ROOT}/viewer/src")
target_link_libraries(skate3_feature_viewer PRIVATE skate3_feature_debug skate3_renderer)
target_compile_definitions(skate3_feature_viewer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

# Headless CPU preview to PNG (no GPU/window); links only render_scene.
add_executable(skate3_feature_preview src/preview_main.cpp)
target_link_libraries(skate3_feature_preview PRIVATE skate3_feature_debug)

include(CTest)
if(BUILD_TESTING)
  add_executable(skate3_feature_debug_tests tests/feature_debug_tests.cpp)
  target_link_libraries(skate3_feature_debug_tests PRIVATE skate3_feature_debug)
  add_test(NAME feature_viewer_lines COMMAND skate3_feature_debug_tests "${SKATE3_REPO_ROOT}/private/University.s3collision")
endif()
