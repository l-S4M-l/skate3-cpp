# skate3_anim_graph: TU3 stategraph decoder, binding, graph runtime (activation,
# selection, controller, expressions, intents) and the compile bridge, plus the
# name-keyed host registration interface. research/ANIMATION_GRAPH.md.
add_library(skate3_anim_graph STATIC
  src/state_graph.cpp
  src/graph_binding.cpp
  src/graph_runtime.cpp
  src/graph_intents.cpp
  src/graph_compile.cpp
  src/graph_host.cpp)
target_include_directories(skate3_anim_graph PUBLIC include)
target_compile_features(skate3_anim_graph PUBLIC cxx_std_20)
target_link_libraries(skate3_anim_graph PUBLIC skate3_anim_common)

if(BUILD_TESTING)
  # Synthetic ports of the reference unit tests (no game data).
  add_executable(skate3_anim_graph_tests tests/graph_unit_tests.cpp)
  target_link_libraries(skate3_anim_graph_tests PRIVATE skate3_anim_graph)
  add_test(NAME anim_graph_unit COMMAND skate3_anim_graph_tests)

  # ControllerSemantics::Tu3Generated (TemplateHC) differences D1/D2/D4/D5/D6
  # on synthetic graphs, plus the stock D2/D5/k-rule checks when the stock
  # graphs are present (research/private/tu3/symbols/audit/REPORT.md).
  add_executable(skate3_anim_graph_tu3_tests tests/graph_tu3_tests.cpp)
  target_link_libraries(skate3_anim_graph_tu3_tests PRIVATE skate3_anim_graph)
  add_test(NAME anim_graph_tu3 COMMAND skate3_anim_graph_tu3_tests --stock "${SKATE3_STOCK_ASSET_ROOT}")

  # Exhaustive Tu3Generated expression evaluation vs the symbolic execution of
  # the TU3 generated EvaluateExpression<1>/<2> (private listing, data-gated).
  add_executable(skate3_anim_graph_tu3_expressions tests/graph_tu3_expressions.cpp)
  target_link_libraries(skate3_anim_graph_tu3_expressions PRIVATE skate3_anim_graph)
  get_filename_component(_graph_tu3_listing_default
    "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/tu3/symbols/audit/tu3-expression-listing.txt" ABSOLUTE)
  set(SKATE3_ANIM_TU3_EXPRESSION_LISTING "${_graph_tu3_listing_default}" CACHE FILEPATH
    "TU3 generated-expression listing (audit/tools/export_tu3_listing.py, private)")
  if(EXISTS "${SKATE3_ANIM_TU3_EXPRESSION_LISTING}"
     AND SKATE3_HAS_STOCK)
    add_test(NAME anim_graph_tu3_expressions COMMAND skate3_anim_graph_tu3_expressions
      --stock "${SKATE3_STOCK_ASSET_ROOT}" --listing "${SKATE3_ANIM_TU3_EXPRESSION_LISTING}")
  else()
    message(STATUS "anim_graph_tu3_expressions skipped: needs ${SKATE3_ANIM_TU3_EXPRESSION_LISTING} and the stock graphs")
  endif()

  # Owned stock graphs (private, never committed): decode/re-encode, bind,
  # compile, register every authored name as a recording stub and run the
  # controller. The Rust-side summary comes from tools/rust_bridge_export
  # (staged and run under research/private; see that directory).
  add_executable(skate3_anim_graph_stock_tests tests/graph_stock_tests.cpp)
  target_link_libraries(skate3_anim_graph_stock_tests PRIVATE skate3_anim_graph)
  set(_graph_state_dir "${SKATE3_STOCK_ASSET_ROOT}/private/stock/data/state")
  if(SKATE3_HAS_STOCK OR (EXISTS "${_graph_state_dir}/MotionGraph_OnBoard.stategraph" AND EXISTS "${_graph_state_dir}/ActionGraph_OnBoard.stategraph"))
    add_test(NAME anim_graph_stock COMMAND skate3_anim_graph_stock_tests --stock "${SKATE3_STOCK_ASSET_ROOT}")
    get_filename_component(_graph_rust_default
      "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-graph-bridge/rust-summary.txt" ABSOLUTE)
    set(SKATE3_ANIM_GRAPH_RUST_SUMMARY "${_graph_rust_default}" CACHE FILEPATH
      "Rust bridge summary from tools/rust_bridge_export (private)")
    if(EXISTS "${SKATE3_ANIM_GRAPH_RUST_SUMMARY}")
      add_test(NAME anim_graph_stock_rust_parity COMMAND skate3_anim_graph_stock_tests
        --stock "${SKATE3_STOCK_ASSET_ROOT}" --expect "${SKATE3_ANIM_GRAPH_RUST_SUMMARY}")
    else()
      message(STATUS "anim graph: no Rust bridge summary at ${SKATE3_ANIM_GRAPH_RUST_SUMMARY}; parity test skipped")
    endif()
  else()
    message(STATUS "anim graph: stock graphs not found under ${_graph_state_dir}; stock tests skipped")
  endif()
endif()
