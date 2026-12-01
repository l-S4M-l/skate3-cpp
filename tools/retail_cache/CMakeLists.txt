# ==== dev setup ==== The files the game builds itself from the player's retail db.big / miscload.big (skate3/retail_cache.hpp,
# research/DEV_SETUP.md): the stock animation tree, the skater / board / camera profiles. The game builds them at startup
# into local/cache/retail; the build makes the same set into the build folder for the tests.
add_library(skate3_retail_cache STATIC retail_cache.cpp)
target_include_directories(skate3_retail_cache PUBLIC include)
target_link_libraries(skate3_retail_cache PUBLIC skate3_assets skate3_core skate3_anim_data skate3_anim_playback)
target_compile_features(skate3_retail_cache PUBLIC cxx_std_20)
add_executable(skate3_retail_cache_build build_main.cpp)
target_link_libraries(skate3_retail_cache_build PRIVATE skate3_retail_cache)

# The tests' copy, made by the build from the prepared game files (and the build's own TU3 image, for the water tables).
set(SKATE3_RETAIL_CACHE_DIR "" PARENT_SCOPE)
if(SKATE3_HAVE_GAME_FILES)
  set(_cache "${CMAKE_BINARY_DIR}/retail-cache")
  set(_image)
  set(_image_dep)
  set(_outputs "${_cache}/manifest.txt" "${_cache}/board-v4.s3deck" "${_cache}/skater-drives.s3skel" "${_cache}/camera.s3cam")
  if(SKATE3_TU3_CODE_FROM_GAME)
    set(_image "${SKATE3_TU3_CODE_DIR}/tu3-mapped.bin")
    set(_image_dep skate3_tu3_code)
    list(APPEND _outputs "${_cache}/retail-water.s3water")
  endif()
  add_custom_command(
    OUTPUT ${_outputs}
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${_cache}/manifest.txt"
    COMMAND skate3_retail_cache_build "${SKATE3_RETAIL_DATA_DIR}/big" "${_cache}" ${_image}
    DEPENDS skate3_retail_cache_build "${SKATE3_RETAIL_DATA_DIR}/big/db.big" "${SKATE3_RETAIL_DATA_DIR}/big/miscload.big" ${_image_dep}
    COMMENT "Building the retail cache (stock animation tree, skater / board / camera profiles) for the tests"
    VERBATIM)
  # Test-only inputs the game itself never reads: the ollie clips and pose (the C++ exporters tools/prepare_animation_assets.py
  # ran, the same clip lists).
  if(NOT TARGET skate3_ollie_clip_export)
    add_executable(skate3_ollie_clip_export "${CMAKE_SOURCE_DIR}/tools/anim_export/ollie_clip_export.cpp")
    target_link_libraries(skate3_ollie_clip_export PRIVATE skate3_anim_data)
  endif()
  if(NOT TARGET skate3_ollie_pose_export)
    add_executable(skate3_ollie_pose_export "${CMAKE_SOURCE_DIR}/tools/anim_export/ollie_pose_export.cpp")
    target_link_libraries(skate3_ollie_pose_export PRIVATE skate3_anim_data skate3_anim_playback skate3_assets)
  endif()
  add_custom_command(
    OUTPUT "${_cache}/ollie.s3clips" "${_cache}/ollie.s3pose"
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${_cache}/ollie.s3clips" "${_cache}/ollie.s3pose"
    COMMAND skate3_ollie_clip_export "${_cache}/stock" "${_cache}/ollie.s3clips"
            B_OLLIE_G B_OLLIE_A R_ANTIC_OLLIE_N_0_INTO R_ANTIC_OLLIE_N_0_CYC
    COMMAND skate3_ollie_pose_export "${_cache}/stock" "${SKATE3_RETAIL_DATA_DIR}/big/db.big" "${_cache}/phys_tpose.txt"
            "${_cache}/ollie.s3pose" OLLIE_LOW_G OLLIE_HIGH_G OLLIE_LOW_A OLLIE_HIGH_A R_ANTIC_OLLIE_N_0_CYC R_IDLE_RIDE_N_0_CYC
            R_ANTIC_CROUCH_HIGHOLLIE_N_0_INTO L_LAND_HIGH_LOOSE_1_N
    DEPENDS skate3_ollie_clip_export skate3_ollie_pose_export "${_cache}/manifest.txt"
    COMMENT "Exporting the ollie clips and pose for the tests"
    VERBATIM)
  list(APPEND _outputs "${_cache}/ollie.s3clips" "${_cache}/ollie.s3pose")
  add_custom_target(skate3_retail_cache_tests ALL DEPENDS ${_outputs})
  set(SKATE3_RETAIL_CACHE_DIR "${_cache}" PARENT_SCOPE)
endif()
