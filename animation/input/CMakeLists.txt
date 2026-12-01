# skate3_anim_input: TU3 skater input layer (pad -> gameplay actions -> Derived
# controller -> ActionGraph intents, flick gestures and gesture -> trick
# mapping). Ported from the Rust reference skate-core input/, skate-game
# input/gesture_*, skate-data gesture_patterns.rs. research/ANIMATION_GRAPH.md
# module 4 (input half). Independent of skate3_core and of the other modules.
add_library(skate3_anim_input STATIC
  src/native_math.cpp
  src/controller.cpp
  src/intent_map.cpp
  src/intentions.cpp
  src/gesture.cpp
  src/gesture_mapping.cpp
  src/graph_intents.cpp
  src/turning.cpp
  src/animation_packet.cpp
  src/listener.cpp)
target_include_directories(skate3_anim_input PUBLIC include)
target_compile_features(skate3_anim_input PUBLIC cxx_std_20)
target_link_libraries(skate3_anim_input PUBLIC skate3_anim_common)

if(BUILD_TESTING)
  # Ports of the Rust reference unit tests (no game data).
  add_executable(skate3_anim_input_tests tests/input_unit_tests.cpp)
  target_link_libraries(skate3_anim_input_tests PRIVATE skate3_anim_input)
  add_test(NAME anim_input_unit COMMAND skate3_anim_input_tests)
endif()

if(BUILD_TESTING)
  # Data-backed modes (owned stock data, never committed): stock PAT checks,
  # the Rust differential and the corpus cross-check with skate3::research.
  add_executable(skate3_anim_input_reference_tests tests/input_reference_tests.cpp)
  target_link_libraries(skate3_anim_input_reference_tests PRIVATE skate3_anim_input)
  set(_input_joystick "${SKATE3_STOCK_ASSET_ROOT}/private/stock/data/joystick")
  if(SKATE3_HAS_STOCK OR EXISTS "${_input_joystick}/skater.pat")
    add_test(NAME anim_input_stock COMMAND skate3_anim_input_reference_tests --stock "${SKATE3_STOCK_ASSET_ROOT}")

    # Rust reference trace from tools/input_reference (stage.py, make_scenarios.py).
    get_filename_component(_input_rust_default
      "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-input-reference" ABSOLUTE)
    set(SKATE3_ANIM_INPUT_RUST_REFERENCE "${_input_rust_default}" CACHE PATH
      "Directory with scenarios.txt and rust-trace.txt from animation/input/tools/input_reference")
    if(EXISTS "${SKATE3_ANIM_INPUT_RUST_REFERENCE}/scenarios.txt" AND EXISTS "${SKATE3_ANIM_INPUT_RUST_REFERENCE}/rust-trace.txt")
      add_test(NAME anim_input_rust_parity COMMAND skate3_anim_input_reference_tests --rust-parity
        "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_ANIM_INPUT_RUST_REFERENCE}")
    else()
      message(STATUS "anim_input_rust_parity skipped: no ${SKATE3_ANIM_INPUT_RUST_REFERENCE}/{scenarios,rust-trace}.txt")
    endif()
  else()
    message(STATUS "anim input: no stock joystick PATs under ${SKATE3_STOCK_ASSET_ROOT}; stock tests skipped")
  endif()

  # Existing skate3::research recogniser binary (built by the root project).
  # Inside the main project: the root build's own skate3_gesture_tests; standalone: -DSKATE3_RESEARCH_GESTURE_TESTS=<exe>.
  set(SKATE3_RESEARCH_GESTURE_TESTS "" CACHE FILEPATH
    "skate3_gesture_tests executable used for the out-of-process recogniser cross-check")
  if(NOT SKATE3_RESEARCH_GESTURE_TESTS AND TARGET skate3_gesture_tests)
    set(SKATE3_RESEARCH_GESTURE_TESTS "$<TARGET_FILE:skate3_gesture_tests>")
  endif()
  if(TARGET skate3_gesture_tests OR EXISTS "${SKATE3_RESEARCH_GESTURE_TESTS}")
    set(_crosscheck_pats "synthetic=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/synthetic.pat")
    if(SKATE3_HAS_STOCK OR EXISTS "${_input_joystick}/skater.pat")
      foreach(_pat skater skater90 skaterN90 skater_air skater_fingerflip skaterls skaterstep)
        list(APPEND _crosscheck_pats "${_pat}=${_input_joystick}/${_pat}.pat")
      endforeach()
    endif()
    foreach(_entry IN LISTS _crosscheck_pats)
      string(REPLACE "=" ";" _pair "${_entry}")
      list(GET _pair 0 _name)
      list(GET _pair 1 _file)
      add_test(NAME anim_input_research_gesture_${_name}
        COMMAND ${CMAKE_COMMAND} -DRESEARCH_EXE=${SKATE3_RESEARCH_GESTURE_TESTS}
          -DINPUT_EXE=$<TARGET_FILE:skate3_anim_input_reference_tests> -DPAT=${_file}
          -DWORK=${CMAKE_CURRENT_BINARY_DIR}/gesture-crosscheck/${_name}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/research_gesture_crosscheck.cmake)
    endforeach()
  else()
    message(STATUS "anim input: ${SKATE3_RESEARCH_GESTURE_TESTS} not found; research recogniser cross-check skipped")
  endif()
endif()
