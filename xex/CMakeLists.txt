# The XEX2 reader (research/XEX_READER.md): maps your own default.xex + TU3 default.xexp the way the console loader does.
# The game reads the TU3 tables from it at run time (tools/deck_viewer/retail_tu3.cpp) and the build's code generation
# dumps the image with skate3_xex_dump (cmake/Skate3GameFiles.cmake). No third-party code.
add_library(skate3_xex STATIC src/xex_image.cpp src/lzx.cpp)
target_include_directories(skate3_xex PUBLIC include)
target_compile_features(skate3_xex PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(skate3_xex PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(skate3_xex PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# GAME_DIRECTORY (default.xex + optional default.xexp) -> the mapped image, for the TU3 code generation.
add_executable(skate3_xex_dump ${CMAKE_SOURCE_DIR}/tools/xex_dump.cpp)
target_link_libraries(skate3_xex_dump PRIVATE skate3_xex)

add_executable(skate3_xex_tests tests/xex_image_tests.cpp)
target_link_libraries(skate3_xex_tests PRIVATE skate3_xex)
if(SKATE3_HAVE_GAME_FILES)
  file(READ "${CMAKE_SOURCE_DIR}/tools/setup/known_files.json" _skate3_known_files)
  string(JSON _skate3_tu3_image_sha256 GET "${_skate3_known_files}" tu3_image sha256)
  string(JSON _skate3_tu3_body_sha256 GET "${_skate3_known_files}" tu3_image body_sha256)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tools/setup/known_files.json")
  add_test(NAME xex_reader_tu3_image COMMAND skate3_xex_tests "${SKATE3_RETAIL_XEX}" "${SKATE3_RETAIL_XEXP}"
           ${_skate3_tu3_image_sha256} ${_skate3_tu3_body_sha256})
else()
  add_test(NAME xex_reader_tu3_image COMMAND skate3_xex_tests)
endif()
