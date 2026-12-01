# Skater animation: stock bank data, TU3 state-graph runtime and pose playback.
# Plan, module boundaries and provenance: research/ANIMATION_GRAPH.md.
#
# Standalone (one module while it is being ported):
#   cmake -S animation -B build-anim-graph -DSKATE3_ANIM_MODULES=graph
# Independent of skate3_core (physics); the viewer consumes these targets.
cmake_minimum_required(VERSION 3.24)
project(skate3_animation LANGUAGES CXX)
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/../platform/include") # skate3::io long paths (research/LONG_PATHS.md)
if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
endif()
set(SKATE3_ANIM_MODULES "data;graph;playback" CACHE STRING "Animation modules to build")
# The stock animation tree (private/stock/data/... under this root) for the data-gated tests: inside the main project the
# build's retail cache, made from the player's own miscload.big (cmake/Skate3GameFiles.cmake, research/DEV_SETUP.md).
set(SKATE3_STOCK_ASSET_ROOT "" CACHE PATH "Asset root containing private/stock/data")
# Standalone builds: the stock-gated tests run when -DSKATE3_STOCK_ASSET_ROOT names an existing tree (the main project sets
# SKATE3_HAS_STOCK itself, because its retail cache is made by the build).
if(NOT DEFINED SKATE3_HAS_STOCK)
  set(SKATE3_HAS_STOCK OFF)
  if(EXISTS "${SKATE3_STOCK_ASSET_ROOT}/private/stock/data/anim/OnBoard.abin")
    set(SKATE3_HAS_STOCK ON)
  endif()
endif()

add_library(skate3_anim_common INTERFACE)
target_include_directories(skate3_anim_common INTERFACE common/include)
if(MSVC)
  target_compile_options(skate3_anim_common INTERFACE /W4 /WX /fp:strict /permissive-)
else()
  target_compile_options(skate3_anim_common INTERFACE -Wall -Wextra -Wpedantic -Werror -fno-fast-math -ffp-contract=off)
endif()

# The user's own extracted disc data (big/db.big holds the Attribulator vault the graph hosts read their stock settings from);
# data-gated tests only. Inside the main project: skate 3 files/prepared/game/data (cmake/Skate3GameFiles.cmake).
set(SKATE3_GAME_DATA_DIR "" CACHE PATH "Extracted game data folder containing big/db.big")

# Attribulator vault reader (assets/attrib_vlt + BIG archive). Reuses skate3_assets
# when the animation tree is built inside the main project.
if(TARGET skate3_assets)
  add_library(skate3_anim_vault INTERFACE)
  target_link_libraries(skate3_anim_vault INTERFACE skate3_assets)
else()
  add_library(skate3_anim_vault STATIC
    ../assets/src/attrib_vlt.cpp ../assets/src/big_archive.cpp ../assets/src/zlib_inflate.cpp ../assets/src/game_data.cpp)
  target_include_directories(skate3_anim_vault PUBLIC ../assets/include)
  if(MSVC)
    target_compile_options(skate3_anim_vault PRIVATE /W4 /WX /permissive-)
  endif()
endif()

include(CTest)
foreach(module IN LISTS SKATE3_ANIM_MODULES)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/CMakeLists.txt")
    add_subdirectory(${module})
  endif()
endforeach()
