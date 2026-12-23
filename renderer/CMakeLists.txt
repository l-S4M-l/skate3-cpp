# Renderer-owned targets. Dependencies and flags stay scoped to these targets;
# skate3_core's strict floating-point/warning options are inherited unchanged.
find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)

# CPU-side scene preparation: camera, collision vertex packing, gizmos, PNG.
# No GPU/Vulkan dependency so it can be unit tested headless.
add_library(skate3_render_scene STATIC
  src/camera.cpp
  src/collision_mesh.cpp
  src/gizmos.cpp
  src/png_writer.cpp
  src/render_resolution.cpp
  src/visual_map.cpp
  src/debug_draw.cpp
  src/snapshot.cpp
  src/shadows.cpp
  src/visibility.cpp)
target_include_directories(skate3_render_scene PUBLIC include)
target_link_libraries(skate3_render_scene PUBLIC skate3_core skate3_assets)

set(SKATE3_SHADER_SOURCES
  shaders/collision.vert shaders/collision.frag
  shaders/lines.vert shaders/lines.frag
  shaders/map.vert
  shaders/shadow_caster.vert shaders/shadow_quad.vert shaders/shadow_alias.frag shaders/shadow_post.frag
  shaders/ui.vert shaders/ui.frag
  shaders/ribbon.vert shaders/ribbon.frag shaders/ribbon_spline.frag shaders/ribbon_mark.frag shaders/ribbon_spline.vert shaders/particle.frag
  shaders/font_label.vert shaders/font_label.frag
  shaders/blur.vert shaders/blur.frag shaders/bloom.frag shaders/present.frag
  shaders/park_mask.frag shaders/park_edge.frag shaders/blur_masked.frag shaders/fisheye.frag
  shaders/park_postfx.frag shaders/park_char_mark.frag
  shaders/shadow_caster_alpha.vert shaders/shadow_caster_alpha.frag
  shaders/hom_bones.vert shaders/hom_bones.frag)
set(SKATE3_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(SKATE3_SHADER_HEADERS)
# Native shader equations (game-derived GLSL that map.frag / shadow_post.frag include; never committed).
# World, shadow and character: the build makes them from your own shaders_final.big (tools/setup/generate_native_shaders.py,
# research/DEV_SETUP.md), so they follow every change to the generators. Without game files an old hand-made copy in the
# ignored src/generated is used when present.
set(_skate3_legacy_generated "${CMAKE_CURRENT_SOURCE_DIR}/../src/generated")
set(SKATE3_NATIVE_CHARACTER_INC "${_skate3_legacy_generated}/character_native.glsl")
if(SKATE3_HAVE_GAME_FILES AND SKATE3_PYTHON)
  set(SKATE3_NATIVE_SHADER_DIR "${SKATE3_GENERATED_DIR}")
  set(SKATE3_NATIVE_WORLD_INC "${SKATE3_NATIVE_SHADER_DIR}/world_native.glsl")
  set(SKATE3_NATIVE_SHADOW_INC "${SKATE3_NATIVE_SHADER_DIR}/shadow_native.glsl")
  set(SKATE3_NATIVE_CHARACTER_INC "${SKATE3_NATIVE_SHADER_DIR}/character_native.glsl")
  set(_skate3_native_tools "${CMAKE_CURRENT_SOURCE_DIR}/../tools")
  add_custom_command(
    OUTPUT "${SKATE3_NATIVE_WORLD_INC}" "${SKATE3_NATIVE_SHADER_DIR}/world_native.json"
           "${SKATE3_NATIVE_SHADOW_INC}" "${SKATE3_NATIVE_SHADER_DIR}/shadow_native.json" "${SKATE3_NATIVE_CHARACTER_INC}"
    COMMAND "${SKATE3_PYTHON}" -B "${_skate3_native_tools}/setup/generate_native_shaders.py"
            "${SKATE3_RETAIL_DATA_DIR}" $<TARGET_FILE:skate3_xenos_translate> "${SKATE3_NATIVE_SHADER_DIR}"
    DEPENDS skate3_xenos_translate "${SKATE3_RETAIL_DATA_DIR}/big/shaders_final.big"
            "${_skate3_native_tools}/setup/generate_native_shaders.py" "${_skate3_native_tools}/shader_math.py"
            "${_skate3_native_tools}/generate_world_shader.py" "${_skate3_native_tools}/generate_shadow_shader.py"
            "${_skate3_native_tools}/generate_character_shader.py"
    COMMENT "Making the native world, shadow and character shader equations from your shaders_final.big"
    VERBATIM)
  set(_skate3_native_world ON)
  set(_skate3_native_shadow ON)
  set(_skate3_native_character_from_game ON)
else()
  set(_skate3_native_character_from_game OFF)
  set(SKATE3_NATIVE_SHADER_DIR "${_skate3_legacy_generated}")
  set(SKATE3_NATIVE_WORLD_INC "${SKATE3_NATIVE_SHADER_DIR}/world_native.glsl")
  set(SKATE3_NATIVE_SHADOW_INC "${SKATE3_NATIVE_SHADER_DIR}/shadow_native.glsl")
  set(_skate3_native_world OFF)
  set(_skate3_native_shadow OFF)
  if(EXISTS "${SKATE3_NATIVE_WORLD_INC}")
    set(_skate3_native_world ON)
  endif()
  if(EXISTS "${SKATE3_NATIVE_SHADOW_INC}")
    set(_skate3_native_shadow ON)
  endif()
  if(_skate3_native_world OR _skate3_native_shadow)
    message(WARNING "Using hand-made native world / shadow shaders from src/generated (nothing keeps them current). "
                    "Run SETUP.cmd so the build makes them from your own game files.")
  else()
    message(STATUS "Native world / shadow equations unavailable (no game files): run SETUP.cmd")
  endif()
endif()
set(_skate3_native_character ${_skate3_native_character_from_game}) # made by the build step above
if(NOT _skate3_native_character AND EXISTS "${SKATE3_NATIVE_CHARACTER_INC}")
  set(_skate3_native_character ON)
elseif(NOT _skate3_native_character)
  message(STATUS "Native character equations unavailable: no game files and no src/generated/character_native.glsl (run SETUP.cmd)")
endif()
set(SKATE3_NATIVE_CHARACTER_FLAGS)
set(SKATE3_NATIVE_CHARACTER_DEPENDENCY)
if(_skate3_native_character)
  list(APPEND SKATE3_NATIVE_CHARACTER_FLAGS -DSKATE3_NATIVE_CHARACTER=1)
  list(APPEND SKATE3_NATIVE_CHARACTER_DEPENDENCY "${SKATE3_NATIVE_CHARACTER_INC}")
endif()
if(_skate3_native_shadow)
  list(APPEND SKATE3_NATIVE_CHARACTER_FLAGS -DSKATE3_NATIVE_SHADOW=1)
  list(APPEND SKATE3_NATIVE_CHARACTER_DEPENDENCY "${SKATE3_NATIVE_SHADOW_INC}")
endif()
if(_skate3_native_world)
  list(APPEND SKATE3_NATIVE_CHARACTER_FLAGS -DSKATE3_NATIVE_WORLD=1)
  list(APPEND SKATE3_NATIVE_CHARACTER_DEPENDENCY "${SKATE3_NATIVE_WORLD_INC}")
endif()
# The build's own generated folder first, so a stale src/generated copy of a generated file is never picked up.
set(SKATE3_NATIVE_INCLUDE_FLAGS -I "${SKATE3_NATIVE_SHADER_DIR}" -I "${_skate3_legacy_generated}")
list(APPEND SKATE3_NATIVE_CHARACTER_FLAGS ${SKATE3_NATIVE_INCLUDE_FLAGS})
foreach(shader IN LISTS SKATE3_SHADER_SOURCES)
  get_filename_component(name "${shader}" NAME)
  set(out "${SKATE3_SHADER_OUT}/${name}.spv.inc")
  add_custom_command(
    OUTPUT "${out}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${SKATE3_SHADER_OUT}"
    COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -Werror -mfmt=c ${SKATE3_NATIVE_CHARACTER_FLAGS}
            "${CMAKE_CURRENT_SOURCE_DIR}/${shader}" -o "${out}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${shader}" ${SKATE3_NATIVE_CHARACTER_DEPENDENCY}
    COMMENT "glslc ${name}"
    VERBATIM)
  list(APPEND SKATE3_SHADER_HEADERS "${out}")
endforeach()
# Map shader variants (docs/rendering/WORLD_MATERIALS.md "Map shader variants"): map.frag is built twice, `world` with only the
# translated world programs (the district, merged skate.Park objects, dropper props) and `character` with only the character programs
# (skater, board, living-world actors, hair); map_world.vert is map.vert without the character fog output for the world pipelines.
# Each map pipeline compiles the variant its draws need: one shader with both program sets made a cold driver compile take minutes.
set(SKATE3_MAP_world_FLAGS -DSKATE3_MAP_SPLIT=1)
set(SKATE3_MAP_world_DEPENDENCY)
if(_skate3_native_world)
  list(APPEND SKATE3_MAP_world_FLAGS -DSKATE3_NATIVE_WORLD=1 ${SKATE3_NATIVE_INCLUDE_FLAGS})
  list(APPEND SKATE3_MAP_world_DEPENDENCY "${SKATE3_NATIVE_WORLD_INC}")
endif()
set(SKATE3_MAP_character_FLAGS -DSKATE3_MAP_SPLIT=1)
set(SKATE3_MAP_character_DEPENDENCY)
if(_skate3_native_character)
  list(APPEND SKATE3_MAP_character_FLAGS -DSKATE3_NATIVE_CHARACTER=1 ${SKATE3_NATIVE_INCLUDE_FLAGS})
  list(APPEND SKATE3_MAP_character_DEPENDENCY "${SKATE3_NATIVE_CHARACTER_INC}")
endif()
# The *plain variants: the same map.frag without the subgroup-vote skip of unused stand-in inputs (research/PERFORMANCE.md), for a
# device whose fragment stage has no subgroup vote.
set(SKATE3_MAP_worldplain_FLAGS ${SKATE3_MAP_world_FLAGS} -DSKATE3_NO_SUBGROUP_VOTE=1)
set(SKATE3_MAP_worldplain_DEPENDENCY ${SKATE3_MAP_world_DEPENDENCY})
set(SKATE3_MAP_characterplain_FLAGS ${SKATE3_MAP_character_FLAGS} -DSKATE3_NO_SUBGROUP_VOTE=1)
set(SKATE3_MAP_characterplain_DEPENDENCY ${SKATE3_MAP_character_DEPENDENCY})
foreach(variant_shader IN ITEMS world:map.frag character:map.frag world:map.vert worldplain:map.frag characterplain:map.frag)
  string(REPLACE ":" ";" variant_shader "${variant_shader}")
  list(GET variant_shader 0 variant)
  list(GET variant_shader 1 shader)
  string(REPLACE "map." "map_${variant}." name "${shader}")
  set(out "${SKATE3_SHADER_OUT}/${name}.spv.inc")
  add_custom_command(
    OUTPUT "${out}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${SKATE3_SHADER_OUT}"
    COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -Werror -mfmt=c ${SKATE3_MAP_${variant}_FLAGS}
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}" -o "${out}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}" ${SKATE3_MAP_${variant}_DEPENDENCY}
    COMMENT "glslc ${shader} (${variant} variant)"
    VERBATIM)
  list(APPEND SKATE3_SHADER_HEADERS "${out}")
endforeach()
add_custom_target(skate3_renderer_shaders DEPENDS ${SKATE3_SHADER_HEADERS})

add_library(skate3_renderer STATIC src/vk_renderer.cpp)
if(_skate3_native_character)
  target_compile_definitions(skate3_renderer PUBLIC SKATE3_HAS_NATIVE_CHARACTER=1)
else()
  target_compile_definitions(skate3_renderer PUBLIC SKATE3_HAS_NATIVE_CHARACTER=0)
endif()
if(_skate3_native_shadow)
  target_compile_definitions(skate3_renderer PUBLIC SKATE3_HAS_NATIVE_SHADOW=1)
else()
  target_compile_definitions(skate3_renderer PUBLIC SKATE3_HAS_NATIVE_SHADOW=0)
endif()
if(_skate3_native_world)
  target_compile_definitions(skate3_renderer PUBLIC SKATE3_HAS_NATIVE_WORLD=1)
else()
  target_compile_definitions(skate3_renderer PUBLIC SKATE3_HAS_NATIVE_WORLD=0)
endif()
add_dependencies(skate3_renderer skate3_renderer_shaders)
target_include_directories(skate3_renderer PRIVATE "${SKATE3_SHADER_OUT}")
target_link_libraries(skate3_renderer PUBLIC skate3_render_scene Vulkan::Vulkan)
target_compile_definitions(skate3_renderer PRIVATE VK_USE_PLATFORM_WIN32_KHR WIN32_LEAN_AND_MEAN NOMINMAX)

# Vendored ReXGlue/Xenia Xenos -> SPIR-V shader translator (BSD-3) and the offline
# translation tool for the user's own shaders_final.big. Output never goes in the repo.
add_subdirectory(third_party/rexglue_shader)
add_executable(skate3_xenos_translate tools/xenos_translate.cpp)
target_link_libraries(skate3_xenos_translate PRIVATE skate3_assets skate3_xenos_translator)
get_filename_component(SKATE3_TRANSLATE_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
target_compile_definitions(skate3_xenos_translate PRIVATE
  SKATE3_REPO_ROOT="${SKATE3_TRANSLATE_REPO_ROOT}")
if(MSVC)
  target_compile_options(skate3_xenos_translate PRIVATE /W4 /permissive- /utf-8)
endif()
