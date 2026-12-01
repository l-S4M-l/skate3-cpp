# Guest-memory interpreter for private TU3 listings (research differential only).
add_executable(skate3_vbr_differential interpreter.cpp vbr_differential.cpp)
target_link_libraries(skate3_vbr_differential PRIVATE skate3_core)
# Stock differential (private inputs only): TU3 code under the Rust host
# arithmetic must reproduce the unchanged Rust VBR decoder word for word.
set(SKATE3_VBR_TU3 "${PROJECT_SOURCE_DIR}/research/private/tu3")
set(SKATE3_VBR_BANK "${SKATE3_STOCK_ASSET_ROOT}/private/stock/data/anim/OnBoard.abin")
if(EXISTS "${SKATE3_VBR_TU3}/evidence/anim-vbr-closure.asm" AND EXISTS "${SKATE3_VBR_BANK}" AND EXISTS "${PROJECT_SOURCE_DIR}/private/vbr-rust-viewer.txt")
  add_test(NAME vbr_decode_tu3_vs_rust COMMAND skate3_vbr_differential "${SKATE3_VBR_TU3}" "${SKATE3_VBR_TU3}/evidence/anim-vbr-closure.asm"
           "${SKATE3_VBR_BANK}" "${PROJECT_SOURCE_DIR}/private/vbr-rust-viewer.txt" --rust-policy)
endif()

# TU3 pose path (fetch, ACS ops, hierarchy, recorded ticks) under the
# interpreter vs the C++ animation evaluator (research/ANIMATION_GRAPH.md,
# "TU3 interpreter check of the pose path"). Needs the animation modules
# (SKATE3_BUILD_ANIMATION). Data-gated at run time: it skips (exit 0) without
# the private TU3 image, the closure listing, the stock banks or the
# recordings. Full run: the same command without --quick.
if(TARGET skate3_anim_host)
  add_executable(skate3_anim_pose_tu3 interpreter.cpp anim_pose_tu3.cpp)
  target_link_libraries(skate3_anim_pose_tu3 PRIVATE skate3_core skate3_anim_host)
  if(BUILD_TESTING)
    set(SKATE3_ANIM_POSE_TU3_DIR "${PROJECT_SOURCE_DIR}/research/private/anim-pose-tu3")
    add_test(NAME anim_pose_tu3_interpreter COMMAND skate3_anim_pose_tu3 "${SKATE3_VBR_TU3}" "${SKATE3_ANIM_POSE_TU3_DIR}/pose-closure.asm"
             "${SKATE3_STOCK_ASSET_ROOT}" "${PROJECT_SOURCE_DIR}/research/private/anim-graph-parity" "${SKATE3_ANIM_POSE_TU3_DIR}" --quick
             --policy rust --tasks fetch,ops,ticks,deferred)
  endif()
endif()
