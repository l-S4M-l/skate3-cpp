# skate3_anim_data: stock ABIN banks, hierarchy, named poses, lazily decoded VBR
# clip frames and clip/tree metadata. research/ANIMATION_GRAPH.md module 1.
add_library(skate3_anim_data STATIC
  src/abin.cpp
  src/animation_banks.cpp
  src/animation_frames.cpp
  src/animation_metadata.cpp
  src/sha256.cpp
  src/vbr.cpp)
target_include_directories(skate3_anim_data PUBLIC include)
target_link_libraries(skate3_anim_data PUBLIC skate3_anim_common)
target_compile_features(skate3_anim_data PUBLIC cxx_std_20)

if(BUILD_TESTING)
  add_executable(skate3_anim_data_tests tests/anim_data_tests.cpp)
  target_link_libraries(skate3_anim_data_tests PRIVATE skate3_anim_data)
  add_test(NAME anim_data_synthetic COMMAND skate3_anim_data_tests)

  # Owned stock install (never committed).
  if(SKATE3_HAS_STOCK)
    add_test(NAME anim_data_stock COMMAND skate3_anim_data_tests --stock "${SKATE3_STOCK_ASSET_ROOT}")
    add_test(NAME anim_data_hands COMMAND skate3_anim_data_tests --hands "${SKATE3_STOCK_ASSET_ROOT}")
  else()
    message(STATUS "anim_data_stock skipped: no stock banks under SKATE3_STOCK_ASSET_ROOT=${SKATE3_STOCK_ASSET_ROOT}")
  endif()

  # Rust reference export from tools/rust_reference (stage.py; private, ignored).
  get_filename_component(SKATE3_ANIM_DATA_DEFAULT_REFERENCE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-data-reference" ABSOLUTE)
  set(SKATE3_ANIM_DATA_RUST_REFERENCE "${SKATE3_ANIM_DATA_DEFAULT_REFERENCE}" CACHE PATH
    "Directory holding frames.bin and metadata.txt from animation/data/tools/rust_reference")
  if(SKATE3_HAS_STOCK
     AND EXISTS "${SKATE3_ANIM_DATA_RUST_REFERENCE}/frames.bin"
     AND EXISTS "${SKATE3_ANIM_DATA_RUST_REFERENCE}/metadata.txt")
    add_test(NAME anim_data_rust_parity COMMAND skate3_anim_data_tests --rust-parity "${SKATE3_STOCK_ASSET_ROOT}"
      "${SKATE3_ANIM_DATA_RUST_REFERENCE}/frames.bin" "${SKATE3_ANIM_DATA_RUST_REFERENCE}/metadata.txt")
    set_tests_properties(anim_data_rust_parity PROPERTIES TIMEOUT 1800)
  else()
    message(STATUS "anim_data_rust_parity skipped: run animation/data/tools/rust_reference/stage.py to export "
      "${SKATE3_ANIM_DATA_RUST_REFERENCE}/{frames.bin,metadata.txt}")
  endif()
endif()
