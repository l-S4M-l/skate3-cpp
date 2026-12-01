# Graph host: stock-bank bridge, MotionGraph/ActionGraph operations and the
# per-tick skater animation driver (research/ANIMATION_GRAPH.md).
add_library(skate3_anim_host STATIC src/stock_animation.cpp)
target_include_directories(skate3_anim_host PUBLIC include)
target_link_libraries(skate3_anim_host PUBLIC skate3_anim_data skate3_anim_playback)

# MotionGraph host (graph_host/motion*.rs port): family execution in src/motion/.
if(NOT "graph" IN_LIST SKATE3_ANIM_MODULES)
  message(FATAL_ERROR "animation/host requires the graph module (SKATE3_ANIM_MODULES=data;graph;playback;host)")
endif()
# Family sources and skate-core helpers are globbed so parallel family ports
# only add files (src/motion/*.cpp, src/core/*.cpp).
file(GLOB SKATE3_ANIM_MOTION_SOURCES CONFIGURE_DEPENDS src/motion/*.cpp src/core/*.cpp)
target_sources(skate3_anim_host PRIVATE src/motion_play.cpp src/stock_collections.cpp ${SKATE3_ANIM_MOTION_SOURCES})
# skater_animation.rs actor (needs the ActionGraph host below).
target_sources(skate3_anim_host PRIVATE src/skater_animation.cpp src/hand_animation.cpp)
target_link_libraries(skate3_anim_host PUBLIC skate3_anim_graph skate3_anim_vault)

# Per-family unit tests (tests/motion_family_<name>.cpp), each run with the
# stock asset root and the game data folder as arguments (they may skip data).
if(BUILD_TESTING)
  file(GLOB SKATE3_ANIM_FAMILY_TESTS CONFIGURE_DEPENDS tests/motion_family_*.cpp)
  foreach(test_source IN LISTS SKATE3_ANIM_FAMILY_TESTS)
    get_filename_component(test_name "${test_source}" NAME_WE)
    add_executable(skate3_anim_${test_name} "${test_source}")
    target_link_libraries(skate3_anim_${test_name} PRIVATE skate3_anim_host)
    add_test(NAME anim_${test_name} COMMAND skate3_anim_${test_name} "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}")
  endforeach()

  # Retail hand animation on the stock banks (data-gated; skips cleanly).
  add_executable(skate3_anim_hand_animation_stock tests/hand_animation_stock.cpp)
  target_link_libraries(skate3_anim_hand_animation_stock PRIVATE skate3_anim_host)
  add_test(NAME anim_hand_animation_stock COMMAND skate3_anim_hand_animation_stock "${SKATE3_STOCK_ASSET_ROOT}")

  # SkaterAnimation actor wiring on the stock data (data-gated; skips cleanly).
  add_executable(skate3_anim_skater_animation_smoke tests/skater_animation_smoke.cpp)
  target_link_libraries(skate3_anim_skater_animation_smoke PRIVATE skate3_anim_host)
  add_test(NAME anim_skater_animation_smoke COMMAND skate3_anim_skater_animation_smoke "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}")
  add_test(NAME anim_skater_animation_smoke_tu3 COMMAND skate3_anim_skater_animation_smoke "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}" 600 tu3)

  # Graph-level parity: replay the reference SkaterAnimation recordings (private,
  # research/private/anim-graph-parity, FORMAT.md) through the C++ actor in
  # reference mode and compare every output word. Data-gated: the runner skips
  # cleanly (exit 0) without the recordings, the stock data or db.big. One
  # scenario: skate3_anim_graph_parity_replay ROOT DATA DIR --only NAME --exact.
  add_executable(skate3_anim_graph_parity_replay tests/graph_parity_replay.cpp)
  target_link_libraries(skate3_anim_graph_parity_replay PRIVATE skate3_anim_host)
  get_filename_component(_graph_parity_default "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-graph-parity" ABSOLUTE)
  set(SKATE3_ANIM_GRAPH_PARITY_DIR "${_graph_parity_default}" CACHE PATH
    "Reference graph-level parity recordings (recordings/ and actor/ subfolders)")
  add_test(NAME anim_graph_parity_replay COMMAND skate3_anim_graph_parity_replay "${SKATE3_STOCK_ASSET_ROOT}"
           "${SKATE3_GAME_DATA_DIR}" "${SKATE3_ANIM_GRAPH_PARITY_DIR}/recordings")
  # Actor-level scripted recordings (grind / drop-in publications, long air):
  # same format, the reference actor driven with edited production inputs.
  add_test(NAME anim_graph_parity_replay_actor COMMAND skate3_anim_graph_parity_replay "${SKATE3_STOCK_ASSET_ROOT}"
           "${SKATE3_GAME_DATA_DIR}" "${SKATE3_ANIM_GRAPH_PARITY_DIR}/actor")
  # The game configuration (TU3 VBR sampling + Tu3Generated semantics) over the
  # same recorded inputs: every tick must run without diagnostics.
  foreach(corpus recordings actor)
    add_test(NAME anim_graph_tu3_replay_${corpus} COMMAND skate3_anim_graph_parity_replay "${SKATE3_STOCK_ASSET_ROOT}"
             "${SKATE3_GAME_DATA_DIR}" "${SKATE3_ANIM_GRAPH_PARITY_DIR}/${corpus}" --tu3)
  endforeach()

  # Game vault vs the reference's converted JSON (listing from
  # tools/export_collections_listing.py; private, data-gated).
  add_executable(skate3_anim_stock_collections_check tests/stock_collections_check.cpp)
  target_link_libraries(skate3_anim_stock_collections_check PRIVATE skate3_anim_host)
  set(SKATE3_ANIM_COLLECTIONS_LISTING "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-collections/collections.tsv"
      CACHE FILEPATH "Flattened reference collections listing")
  if(EXISTS "${SKATE3_GAME_DATA_DIR}/big/db.big" AND EXISTS "${SKATE3_ANIM_COLLECTIONS_LISTING}")
    add_test(NAME anim_stock_collections COMMAND skate3_anim_stock_collections_check "${SKATE3_GAME_DATA_DIR}"
             "${SKATE3_ANIM_COLLECTIONS_LISTING}")
  else()
    message(STATUS "anim_stock_collections skipped: needs ${SKATE3_GAME_DATA_DIR}/big/db.big and ${SKATE3_ANIM_COLLECTIONS_LISTING}")
  endif()
endif()

if(BUILD_TESTING)
  add_executable(skate3_anim_playback_scenario tests/playback_scenario.cpp)
  target_link_libraries(skate3_anim_playback_scenario PRIVATE skate3_anim_host)

  # Stock MotionGraph through the MotionHost scaffold (owned data, never committed).
  add_executable(skate3_anim_motion_host_scaffold tests/motion_host_scaffold.cpp)
  target_link_libraries(skate3_anim_motion_host_scaffold PRIVATE skate3_anim_host)
  if(SKATE3_HAS_STOCK
     AND SKATE3_HAS_STOCK)
    add_test(NAME anim_motion_host_scaffold COMMAND skate3_anim_motion_host_scaffold "${SKATE3_STOCK_ASSET_ROOT}")
  else()
    message(STATUS "anim_motion_host_scaffold skipped: needs the stock graphs and banks under ${SKATE3_STOCK_ASSET_ROOT}")
  endif()
endif()

# Word-exact parity with the Rust reference playback (tools/rust_playback_reference);
# the expected outputs are private (decoded game data) and the test is data-gated.
set(SKATE3_ANIM_PLAYBACK_REFERENCE "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-playback-reference" CACHE PATH "Rust playback reference outputs")
if(BUILD_TESTING AND SKATE3_HAS_STOCK AND EXISTS "${SKATE3_ANIM_PLAYBACK_REFERENCE}/trick_transitions.vbr.txt")
  foreach(mode decoded vbr)
    add_test(NAME anim_playback_rust_parity_${mode}
      COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:skate3_anim_playback_scenario> -DROOT=${SKATE3_STOCK_ASSET_ROOT}
              -DSCENARIO=${CMAKE_CURRENT_SOURCE_DIR}/tests/scenarios/trick_transitions.txt -DMODE=${mode}
              -DEXPECTED=${SKATE3_ANIM_PLAYBACK_REFERENCE}/trick_transitions.${mode}.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_scenario.cmake)
  endforeach()
elseif(BUILD_TESTING)
  message(STATUS "anim_playback_rust_parity skipped: needs the stock banks and ${SKATE3_ANIM_PLAYBACK_REFERENCE}")
endif()

# ---- ActionGraph host (graph_host/action*.rs port): src/action/, tests/action_*.cpp ----
if(NOT "input" IN_LIST SKATE3_ANIM_MODULES)
  message(FATAL_ERROR "animation/host requires the input module (SKATE3_ANIM_MODULES=data;graph;playback;input;host)")
endif()
target_sources(skate3_anim_host PRIVATE
  src/action/conditions.cpp src/action/nodes.cpp src/action/board_adjust.cpp src/action/host.cpp)
target_link_libraries(skate3_anim_host PUBLIC skate3_anim_input)
if(BUILD_TESTING)
  add_executable(skate3_anim_action_tests tests/action_unit_tests.cpp)
  target_link_libraries(skate3_anim_action_tests PRIVATE skate3_anim_host)
  add_test(NAME anim_action_unit COMMAND skate3_anim_action_tests)
  add_executable(skate3_anim_action_reference_tests tests/action_reference_tests.cpp)
  target_link_libraries(skate3_anim_action_reference_tests PRIVATE skate3_anim_host)
  if(SKATE3_HAS_STOCK)
    add_test(NAME anim_action_stock COMMAND skate3_anim_action_reference_tests --stock "${SKATE3_STOCK_ASSET_ROOT}")
    # Rust differential (private trace from the staged reference ActionHost driver).
    get_filename_component(_action_rust_default "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-action-reference" ABSOLUTE)
    set(SKATE3_ANIM_ACTION_RUST_REFERENCE "${_action_rust_default}" CACHE PATH
      "Directory with scenarios.txt and rust-trace.txt from the staged Rust ActionHost driver")
    if(EXISTS "${SKATE3_ANIM_ACTION_RUST_REFERENCE}/rust-trace.txt" AND EXISTS "${SKATE3_GAME_DATA_DIR}/big/db.big")
      add_test(NAME anim_action_rust_parity COMMAND skate3_anim_action_reference_tests --rust-parity
        "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_ANIM_ACTION_RUST_REFERENCE}" "${SKATE3_GAME_DATA_DIR}/big/db.big")
    else()
      message(STATUS "anim_action_rust_parity skipped: needs ${SKATE3_ANIM_ACTION_RUST_REFERENCE}/rust-trace.txt and ${SKATE3_GAME_DATA_DIR}/big/db.big")
    endif()
  else()
    message(STATUS "anim action: stock ActionGraph not found; data-gated tests skipped")
  endif()
endif()
