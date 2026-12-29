# Physics-owned live viewer for the free-deck lab. Built from the root project
# with -DSKATE3_BUILD_VIEWER=ON -DSKATE3_BUILD_DECK_VIEWER=ON (needs Vulkan SDK);
# consumes the renderer's DebugViewer through its public API only. The skater is
# posed by the stock graphs through the animation tree (SKATE3_BUILD_ANIMATION,
# ON by default with the deck viewer).
if(NOT TARGET skate3_debug_viewer)
  message(FATAL_ERROR "SKATE3_BUILD_DECK_VIEWER needs SKATE3_BUILD_VIEWER=ON (skate3_debug_viewer)")
endif()
if(NOT TARGET skate3_anim_host)
  message(FATAL_ERROR "SKATE3_BUILD_DECK_VIEWER needs SKATE3_BUILD_ANIMATION=ON (skate3_anim_host, the graph-driven skater)")
endif()
# air_trajectory.cpp: the trajectory selector / PhysicsAir / KnownAir owners the
# viewer's state selection runs (state_selector.hpp, physical_player.hpp).
# grind_*.cpp: the static grind edge provider, the grind leaves, the grind
# manager / trajectory grind evaluator and the grind physical states (Grinds).
add_executable(skate3_deck_viewer main.cpp graph_skater.cpp air_trajectory.cpp grind_world.cpp grind_core.cpp grind_game.cpp
               grind_state.cpp living_world_data.cpp) # living_world_data.cpp: ==== retail direct ==== the living world's district files from the world streams
if(MSVC)
  target_sources(skate3_deck_viewer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../long_paths/long_path_aware.manifest") # research/LONG_PATHS.md
endif()
# The game's Windows icon (Explorer, the title bar, the taskbar; the playtest ships this exe as _internal\skate3.exe).
# Icon resource 1, which viewer/src/win32_window.cpp loads for the window class. The .ico is the user's artwork, kept in the
# ignored private/ folder: without it the exe builds as before, with Windows' default icon.
# The icon is the user's own art made from the game's: it stays out of git, in local/branding (or an older private/branding).
set(_skate3_icon "${CMAKE_SOURCE_DIR}/local/branding/skate3.ico")
if(NOT EXISTS "${_skate3_icon}")
  set(_skate3_icon "${CMAKE_SOURCE_DIR}/private/branding/skate3.ico")
endif()
set(SKATE3_APP_ICON "${_skate3_icon}" CACHE FILEPATH "Icon embedded in the deck viewer (skipped when missing)")
if(WIN32 AND EXISTS "${SKATE3_APP_ICON}")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/skate3_app_icon.rc" CONTENT "1 ICON \"${SKATE3_APP_ICON}\"\n")
  target_sources(skate3_deck_viewer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/skate3_app_icon.rc")
endif()
set(SKATE3_DECK_VIEWER_OUTPUT_NAME "" CACHE STRING "Optional alternate output filename for the deck viewer")
if(SKATE3_DECK_VIEWER_OUTPUT_NAME)
  set_target_properties(skate3_deck_viewer PROPERTIES OUTPUT_NAME "${SKATE3_DECK_VIEWER_OUTPUT_NAME}")
endif()
target_link_libraries(skate3_deck_viewer PRIVATE skate3_debug_viewer skate3_core skate3_anim_host skate3_pad_input Xinput9_1_0 winmm)
# ==== dev setup ==== the stock tree and profiles the game builds from the retail db.big / miscload.big (research/DEV_SETUP.md)
target_link_libraries(skate3_deck_viewer PRIVATE skate3_retail_cache)
target_compile_definitions(skate3_deck_viewer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(SKATE3_PLAYTEST_BUILD AND MSVC) # ==== iso playtest ==== no console window; Vulkan checked before it is needed (playtest_layout.hpp)
  target_link_options(skate3_deck_viewer PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /DELAYLOAD:vulkan-1.dll)
  target_link_libraries(skate3_deck_viewer PRIVATE delayimp)
  target_compile_definitions(skate3_deck_viewer PRIVATE SKATE3_PLAYTEST_BUILD=1)
endif()

# ==== xex reader ==== The game maps your own default.xex + TU3 itself with the in-repo XEX2 reader (xex/,
# research/XEX_READER.md): no SDK, no DLL, no converted image. The playtest exe too (it links the C++ runtime statically,
# which rexruntime.dll could not).
add_library(skate3_retail_tu3 STATIC retail_tu3.cpp)
target_link_libraries(skate3_retail_tu3 PRIVATE skate3_assets skate3_xex)

add_executable(skate3_retail_stats_tests retail_stats_tests.cpp)
target_link_libraries(skate3_retail_stats_tests PRIVATE skate3_assets skate3_core)
add_executable(skate3_music_system_tests music_system_tests.cpp)
target_link_libraries(skate3_music_system_tests PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_music_system_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
foreach(_stats_consumer IN ITEMS skate3_deck_viewer skate3_retail_stats_tests skate3_music_system_tests)
  target_link_libraries(${_stats_consumer} PRIVATE skate3_retail_tu3)
endforeach()
if(SKATE3_HAVE_GAME_FILES)
  # The game's own path: stats definitions, crossbar and frontend files from the TU3 image it maps from your files.
  add_test(NAME retail_stats_tu3 COMMAND skate3_retail_stats_tests "${SKATE3_RETAIL_DATA_DIR}/big" "${SKATE3_RETAIL_XEX}"
           "${SKATE3_RETAIL_XEXP}")
  # ==== career story ==== which song plays around a challenge, on the silent output
  add_test(NAME challenge_music COMMAND skate3_music_system_tests "${SKATE3_RETAIL_DATA_DIR}" "${SKATE3_RETAIL_XEX}" "${SKATE3_RETAIL_XEXP}")
endif()
add_executable(skate3_grain_player_tests grain_player_tests.cpp)
add_test(NAME grain_player_runtime COMMAND skate3_grain_player_tests)
add_executable(skate3_grain_audio_assets_tests grain_audio_assets_tests.cpp)
target_link_libraries(skate3_grain_audio_assets_tests PRIVATE skate3_assets)
add_executable(skate3_collision_audio_probe collision_audio_probe.cpp)
target_link_libraries(skate3_collision_audio_probe PRIVATE skate3_assets winmm)

# Read-only check of the speech projects' event databases and banks (spch_speech.hpp) against the game's archives.
add_executable(skate3_spch_check spch_check.cpp)
target_link_libraries(skate3_spch_check PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_spch_check PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
# ==== career story ==== what the camera man, Reda and a contest's announcers say by themselves (challenge_reactions.hpp), and when a voice line may be said
add_executable(skate3_challenge_reactions_tests challenge_reactions_tests.cpp)
target_link_libraries(skate3_challenge_reactions_tests PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_challenge_reactions_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME challenge_reaction_rules COMMAND skate3_challenge_reactions_tests)
# Read-only check of the magazine / billboard cover data and composite (magazine_cover.hpp) against the game's archives.
add_executable(skate3_magazine_check magazine_check.cpp)
target_link_libraries(skate3_magazine_check PRIVATE skate3_assets)
target_compile_definitions(skate3_magazine_check PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_executable(skate3_magazine_cover_tests magazine_cover_tests.cpp)
target_link_libraries(skate3_magazine_cover_tests PRIVATE skate3_assets)
target_compile_definitions(skate3_magazine_cover_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME magazine_cover COMMAND skate3_magazine_cover_tests)
# ==== career story ==== the player's team in the world: a district's surfaces and their pictures, on the game's data
add_executable(skate3_team_brand_tests team_brand_tests.cpp)
target_link_libraries(skate3_team_brand_tests PRIVATE skate3_assets)
target_compile_definitions(skate3_team_brand_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
if(SKATE3_GAME_DATA_DIR)
  add_test(NAME team_brand COMMAND skate3_team_brand_tests "${SKATE3_GAME_DATA_DIR}")
endif()
# The kinematic skater's feet-on-board step (npc_feet.hpp).
add_executable(skate3_npc_feet_tests npc_feet_tests.cpp)
target_link_libraries(skate3_npc_feet_tests PRIVATE skate3_anim_host)
target_compile_definitions(skate3_npc_feet_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME npc_feet COMMAND skate3_npc_feet_tests)
target_compile_definitions(skate3_collision_audio_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_executable(skate3_attrib_field_probe attrib_field_probe.cpp)
target_link_libraries(skate3_attrib_field_probe PRIVATE skate3_assets)
# Retail particle data probe (research/PARTICLES.md): catalogue, waypoint emitters, particle textures.
add_executable(skate3_particle_probe particle_probe.cpp)
target_link_libraries(skate3_particle_probe PRIVATE skate3_assets)
# Headless checks of the retail particle runtime (particle_system.hpp); with SKATE3_GAME_DATA_DIR also the user's catalogue.
add_executable(skate3_particle_system_tests particle_system_tests.cpp)
target_link_libraries(skate3_particle_system_tests PRIVATE skate3_assets)
target_include_directories(skate3_particle_system_tests PRIVATE ${CMAKE_SOURCE_DIR}/renderer/include)
add_test(NAME particle_system_runtime COMMAND skate3_particle_system_tests)
# The TU3 trick-name display port (trick_display_manager.hpp: PhysOutModule_Hud feed + TrickDisplayManager).
add_executable(skate3_trick_display_name_tests trick_display_manager_tests.cpp)
target_link_libraries(skate3_trick_display_name_tests PRIVATE skate3_core)
add_test(NAME trick_display_name COMMAND skate3_trick_display_name_tests)
# The deck viewer's console line filter (console_filter.hpp).
add_executable(skate3_console_filter_tests console_filter_tests.cpp)
target_compile_definitions(skate3_console_filter_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME console_filter COMMAND skate3_console_filter_tests)
# The Discord status (discord_presence.hpp): its JSON and the client against a stand-in Discord on a private pipe.
add_executable(skate3_discord_presence_tests discord_presence_tests.cpp)
target_compile_definitions(skate3_discord_presence_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME discord_presence COMMAND skate3_discord_presence_tests)
# ==== iso playtest ==== the pack on the end of skate 3.exe and its unpacking (playtest_layout.hpp); --where diagnoses a start.
add_executable(skate3_playtest_layout_tests playtest_layout_tests.cpp)
target_link_libraries(skate3_playtest_layout_tests PRIVATE skate3_assets skate3_xex)
target_compile_definitions(skate3_playtest_layout_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME playtest_layout COMMAND skate3_playtest_layout_tests)
add_executable(skate3_grind_audio_probe grind_audio_probe.cpp)
target_link_libraries(skate3_grind_audio_probe PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_grind_audio_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_executable(skate3_foot_drag_audio_probe foot_drag_audio_probe.cpp)
target_link_libraries(skate3_foot_drag_audio_probe PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_foot_drag_audio_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_executable(skate3_squeaks_audio_probe squeaks_audio_probe.cpp)
target_link_libraries(skate3_squeaks_audio_probe PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_squeaks_audio_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_executable(skate3_wheel_skid_audio_probe wheel_skid_audio_probe.cpp)
target_link_libraries(skate3_wheel_skid_audio_probe PRIVATE skate3_assets winmm)
target_compile_definitions(skate3_wheel_skid_audio_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
add_executable(skate3_mixmap_format_tests mixmap_format_tests.cpp)
add_executable(skate3_mixmap_tables_tests mixmap_tables_tests.cpp)
add_test(NAME mixmap_tables_spec COMMAND skate3_mixmap_tables_tests)
add_executable(skate3_mixmap_runtime_tests mixmap_runtime_tests.cpp)
add_executable(skate3_mixmap_runtime_unit_tests mixmap_runtime_unit_tests.cpp)
add_test(NAME mixmap_runtime_unit COMMAND skate3_mixmap_runtime_unit_tests)
if(SKATE3_GAME_DATA_DIR)
  set(_mixmap_sk8 "${SKATE3_GAME_DATA_DIR}/audio/MixMapSK8.mxb")
else()
  get_filename_component(_mixmap_sk8 "${CMAKE_SOURCE_DIR}/../data/audio/MixMapSK8.mxb" ABSOLUTE)
endif()
if(EXISTS "${_mixmap_sk8}")
  add_test(NAME mixmap_sk8_retail_format COMMAND skate3_mixmap_format_tests "${_mixmap_sk8}")
  add_test(NAME mixmap_sk8_graph_build COMMAND skate3_mixmap_runtime_tests "${_mixmap_sk8}")
endif()
if(SKATE3_GAME_DATA_DIR)
  set(_grain_audio_db "${SKATE3_GAME_DATA_DIR}/big/db.big")
else()
  get_filename_component(_grain_audio_db "${CMAKE_SOURCE_DIR}/../data/big/db.big" ABSOLUTE)
endif()
get_filename_component(_grain_audio_pcm "${CMAKE_CURRENT_SOURCE_DIR}/../../private/game-audio/grains" ABSOLUTE)
if(EXISTS "${_grain_audio_db}" AND EXISTS "${_grain_audio_pcm}")
  add_test(NAME grain_audio_retail_assets COMMAND skate3_grain_audio_assets_tests "${_grain_audio_db}" "${_grain_audio_pcm}")
endif()
add_executable(skate3_cas_animation_tests cas_animation_tests.cpp)
target_link_libraries(skate3_cas_animation_tests PRIVATE skate3_anim_host)
add_test(NAME cas_animation_playback COMMAND skate3_cas_animation_tests)
if(EXISTS "${CMAKE_SOURCE_DIR}/private/cas/cas_edit_male.clip")
  add_test(NAME cas_animation_owned_edit_idle COMMAND skate3_cas_animation_tests "${CMAKE_SOURCE_DIR}/private/cas/cas_edit_male.clip")
endif()
# ==== Create-A-Skater ==== the CAS banks decoded at run time (cas_bank.hpp: cac_edit_<gender>.abin, the miscload.big gestures)
# against the baked clips they replace, when the game data (and those files) are present.
add_executable(skate3_cas_bank_tests cas_bank_tests.cpp)
target_link_libraries(skate3_cas_bank_tests PRIVATE skate3_anim_host skate3_assets)
set(_cas_bank_data "${SKATE3_GAME_DATA_DIR}")
if(_cas_bank_data)
  add_test(NAME cas_bank_tests COMMAND skate3_cas_bank_tests "${_cas_bank_data}" "${CMAKE_SOURCE_DIR}")
endif()
# ==== Free Play characters ==== every roster skater built from the game's marquee.big (marquee_skater.hpp)
add_executable(skate3_marquee_skater_tests marquee_skater_tests.cpp)
target_link_libraries(skate3_marquee_skater_tests PRIVATE skate3_assets)
if(_cas_bank_data AND EXISTS "${_cas_bank_data}/content/marquee.big" AND EXISTS "${CMAKE_SOURCE_DIR}/private/menu/freeplay-roster.txt")
  add_test(NAME marquee_skater_tests COMMAND skate3_marquee_skater_tests "${_cas_bank_data}" "${CMAKE_SOURCE_DIR}")
endif()
add_executable(skate3_presentation_pose_tests presentation_pose_tests.cpp)
target_link_libraries(skate3_presentation_pose_tests PRIVATE skate3_debug_viewer skate3_core)
add_test(NAME presentation_pose_interpolation COMMAND skate3_presentation_pose_tests)
# ==== helpers ==== TU3 presentation twist / helper joints (presentation_helpers.hpp, 82474A80).
add_executable(skate3_npc_intents_tests npc_intents_tests.cpp)
add_test(NAME npc_intents_retail_rules COMMAND skate3_npc_intents_tests)
add_executable(skate3_challenge_route_tests challenge_route_tests.cpp)
target_link_libraries(skate3_challenge_route_tests PRIVATE skate3_assets skate3_anim_host skate3_core)
add_test(NAME challenge_route_chains COMMAND skate3_challenge_route_tests "${SKATE3_GAME_DATA_DIR}/big")
add_executable(skate3_challenge_rider_tests challenge_rider_tests.cpp)
target_link_libraries(skate3_challenge_rider_tests PRIVATE skate3_assets skate3_anim_host skate3_core)
add_test(NAME challenge_rider_rules COMMAND skate3_challenge_rider_tests "${SKATE3_P_camera_s3cam}")
add_executable(skate3_npc_graph_smoke npc_graph_smoke.cpp)
target_link_libraries(skate3_npc_graph_smoke PRIVATE skate3_anim_host)
add_test(NAME npc_graph_smoke COMMAND skate3_npc_graph_smoke "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}")
# The AI nose manual: Manual + BoardAdjust held in the air land straight in B_NOSE_MANUAL (no HoldPattern: the retail AI sends it only for variants).
add_test(NAME npc_graph_smoke_manual COMMAND skate3_npc_graph_smoke "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}")
set_tests_properties(npc_graph_smoke_manual PROPERTIES ENVIRONMENT "SMOKE_MANUAL=nose;SMOKE_NOHOLD=1" PASS_REGULAR_EXPRESSION "manual hold[\r\n]+  tick    0  RollingForwards +B_NOSE_MANUAL|npc graph smoke skipped")
# A pinned skater brakes with its foot, then stands with one foot down, and pushes off from there.
add_test(NAME npc_graph_smoke_pinned COMMAND skate3_npc_graph_smoke "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}")
set_tests_properties(npc_graph_smoke_pinned PROPERTIES ENVIRONMENT "SMOKE_PIN=1" PASS_REGULAR_EXPRESSION "B_BRAKE_CYC[\r\n]+-- pinned[\r\n]+.*ForceBrake +R_STAND_IDLE2_N_0_CYC[\r\n]+-- push[\r\n]+.*B_PUSH_INTO|npc graph smoke skipped")
# Recorded tricks by the buttons of their scoring_trick records: a hand on the board while rolling, a kickflip held on to a triple one, a grab in the air.
add_test(NAME npc_graph_smoke_buttons COMMAND skate3_npc_graph_smoke "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}")
set_tests_properties(npc_graph_smoke_buttons PROPERTIES ENVIRONMENT "SMOKE_BUTTONS=1" PASS_REGULAR_EXPRESSION "-- gnd_bsgrab[\r\n]+[^-]*BLEND_FSGRAB_INTO.*-- air[\r\n]+[^-]*B_KICKFLIP_CYC2[^-]*B_KICKFLIP_OUT3.*-- bsgrab[\r\n]+[^-]*GR_GRAB_N_FS_0_INTO.*-- land[\r\n]+[^-]*BLEND_LAND|npc graph smoke skipped")
add_executable(skate3_npc_line_replay npc_line_replay.cpp)
add_executable(skate3_mission_dmo_check mission_dmo_check.cpp)
target_link_libraries(skate3_mission_dmo_check PRIVATE skate3_assets)
add_executable(skate3_indicator_spline_check indicator_spline_check.cpp)
target_link_libraries(skate3_indicator_spline_check PRIVATE skate3_assets)
add_executable(skate3_clip_bank_list clip_bank_list.cpp)
target_link_libraries(skate3_clip_bank_list PRIVATE skate3_anim_host skate3_core)
add_executable(skate3_save_dmo_probe save_dmo_probe.cpp)
target_link_libraries(skate3_save_dmo_probe PRIVATE skate3_assets)
target_link_libraries(skate3_npc_line_replay PRIVATE skate3_assets skate3_anim_host skate3_core)
add_executable(skate3_presentation_helpers_tests presentation_helpers_tests.cpp)
target_link_libraries(skate3_presentation_helpers_tests PRIVATE skate3_anim_host)
add_test(NAME presentation_helpers_units COMMAND skate3_presentation_helpers_tests)
# ==== exposure ==== config.ini exposure_ev: read, clamp, and the Up / Down write-back (playtest_config.hpp).
add_executable(skate3_playtest_config_tests playtest_config_tests.cpp)
target_compile_features(skate3_playtest_config_tests PRIVATE cxx_std_20)
add_test(NAME playtest_config_exposure COMMAND skate3_playtest_config_tests)
# ==== debug leftovers ==== TU3's Manual Cam step (manual_cam.hpp, CameraPresentation::UpdateManualCam 827A0490).
add_executable(skate3_manual_cam_tests manual_cam_tests.cpp)
target_compile_features(skate3_manual_cam_tests PRIVATE cxx_std_20)
add_test(NAME manual_cam_step COMMAND skate3_manual_cam_tests)
get_filename_component(_deck_viewer_private "${CMAKE_CURRENT_SOURCE_DIR}/../../private" ABSOLUTE)
# Evaluated graph pose -> 24 physical parts, word-exact against the S3POSE03
# export that fed the drives before (owned stock data; data-gated).
if(SKATE3_HAS_TU3_CODE) # physics_bone_frame transcription
  add_executable(skate3_anim_parts_tests anim_parts_tests.cpp)
  target_link_libraries(skate3_anim_parts_tests PRIVATE skate3_anim_host skate3_core)
endif()
if(TARGET skate3_anim_parts_tests AND SKATE3_HAS_STOCK
   AND SKATE3_HAS_P_skater_drives_s3skel AND SKATE3_HAS_P_ollie_s3pose)
  add_test(NAME anim_parts_s3pose03 COMMAND skate3_anim_parts_tests "${SKATE3_STOCK_ASSET_ROOT}"
           "${SKATE3_P_skater_drives_s3skel}" "${SKATE3_P_ollie_s3pose}")
endif()
# Air reckoning port (air_reckoning.hpp: Reckoning::UpdateAirStates 82D8DBD8,
# BodySpin, BodyFlip) bit-exact against the private Rust reference trace
# (research/private/air-reckoning-ref-stage); settings from db.big. The runner
# skips (exit 0) when the trace or db.big is absent.
add_executable(skate3_air_reckoning_tests air_reckoning_tests.cpp)
target_link_libraries(skate3_air_reckoning_tests PRIVATE skate3_anim_host skate3_core)
get_filename_component(_air_reckoning_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/air-reckoning-ref-stage/trace.txt" ABSOLUTE)
set(_air_reckoning_db "${SKATE3_GAME_DATA_DIR}/big/db.big") # skate 3 files/prepared (cmake/Skate3GameFiles.cmake)
add_test(NAME air_reckoning_vs_rust COMMAND skate3_air_reckoning_tests "${_air_reckoning_trace}" "${_air_reckoning_db}")
# Air trajectory selector port (air_trajectory.*: TrajectorySelector 82D67848 /
# 82D68800, world trajectory query 82E099A0, PhysicsAir launch scheduling and
# the KnownAir 184/437 clock) word-exact against the private Rust recording
# (research/private/air-trajectory-ref-stage); settings from db.big. With the
# University package the recording's cropped retail triangles are also compared
# with this decoder's RWCM triangles. Skips (exit 0) when the recording or
# db.big is absent.
add_executable(skate3_air_trajectory_tests air_trajectory_tests.cpp air_trajectory.cpp)
target_link_libraries(skate3_air_trajectory_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
get_filename_component(_air_trajectory_reference
  "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/air-trajectory-ref-stage/out/air_trajectory_reference.txt" ABSOLUTE)
set(_air_trajectory_university "")
if(EXISTS "${_deck_viewer_private}/University.skate")
  set(_air_trajectory_university "${_deck_viewer_private}/University.skate")
elseif(SKATE3_STOCK_ASSET_ROOT)
  get_filename_component(_air_trajectory_installation "${SKATE3_STOCK_ASSET_ROOT}" DIRECTORY)
  if(EXISTS "${_air_trajectory_installation}/maps/University.skate")
    set(_air_trajectory_university "${_air_trajectory_installation}/maps/University.skate")
  endif()
endif()
add_test(NAME air_trajectory_vs_rust COMMAND skate3_air_trajectory_tests "${_air_trajectory_reference}"
         "${_air_reckoning_db}" "${_air_trajectory_university}")
# Grinds port (grind_world / grind_core / grind_game / grind_state: the static
# University grind provider 82C1EAD8, the grind manager 82D8A828 / 82D8AB08 with
# its contact / surface / balance / engagement / control / jumper leaves, the
# trajectory grind evaluator 82D69D68 / 82D6A840, the grind force / orientation
# / launch leaves, Fill 82D40EA0, the chromosome / names and the camera
# conditioner) word-exact against the private Rust recording
# (research/private/grind-ref-stage). Skips (exit 0) without the recording,
# db.big or the University package.
add_executable(skate3_grind_tests grind_tests.cpp grind_world.cpp grind_core.cpp grind_game.cpp grind_state.cpp air_trajectory.cpp)
target_link_libraries(skate3_grind_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
get_filename_component(_grind_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/grind-ref-stage/trace.txt" ABSOLUTE)
if(_air_trajectory_university)
  set(_grind_university "${_air_trajectory_university}")
else()
  set(_grind_university "${CMAKE_CURRENT_SOURCE_DIR}/../../private/University.skate")
endif()
# Fourth argument: the user's TU3 image for the grind friction check against TU3's own table (skipped when absent).
if(SKATE3_SCORING_TU3_IMAGE)
  set(_grind_tu3_image "${SKATE3_SCORING_TU3_IMAGE}")
else()
  set(_grind_tu3_image "${CMAKE_SOURCE_DIR}/private/menu/tu3-mapped.bin")
endif()
add_test(NAME grind_vs_rust COMMAND skate3_grind_tests "${_grind_trace}" "${_air_reckoning_db}" "${_grind_university}" "${_grind_tu3_image}")
# KnownAir port (known_air.hpp: InitTrajectoryInfo 82D35508, CalculateBodyFlipSpeed
# 82D35F40, CalculateBodySpinSpeed 82D360B0, Update 82D35C58, Enter 82D352D0)
# word-exact against the private Rust trace (research/private/known-air-ref-stage,
# the skate-core air/known functions through a recording runtime); settings from
# db.big. Skips (exit 0) when the trace or db.big is absent.
add_executable(skate3_known_air_tests known_air_tests.cpp air_trajectory.cpp)
target_link_libraries(skate3_known_air_tests PRIVATE skate3_anim_host skate3_core)
get_filename_component(_known_air_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/known-air-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME known_air_vs_rust COMMAND skate3_known_air_tests "${_known_air_trace}" "${_air_reckoning_db}")
# Deck wobble port (deck_wobble.hpp: SkateboardWobble 82BF2E48 / 82BF2F18 / 82BF2FB8
# and the PostWipeoutCheck apply): the skate-core skeleton_output wobble tests and
# the stock physics_deck_wobble settings from db.big (skipped when absent).
add_executable(skate3_deck_wobble_tests deck_wobble_tests.cpp)
target_link_libraries(skate3_deck_wobble_tests PRIVATE skate3_anim_host skate3_core)
add_test(NAME deck_wobble_rust_tests COMMAND skate3_deck_wobble_tests "${_air_reckoning_db}")
# Physical player state selector port (state_selector.hpp: CalcSuggestedState
# 82D8ADE8 and its predicates; run by the viewer's state selection). The skate-core selector tests;
# the private Rust StateSelector trace (research/private/state-selector-ref-stage,
# skips with exit 0 when absent); the stock thresholds through StockCollections
# against the reference collections listing (data-gated).
add_executable(skate3_state_selector_tests state_selector_tests.cpp)
target_link_libraries(skate3_state_selector_tests PRIVATE skate3_anim_host)
add_test(NAME state_selector_rust_tests COMMAND skate3_state_selector_tests)
get_filename_component(_state_selector_trace
  "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/state-selector-ref-stage/selector-trace.txt" ABSOLUTE)
add_test(NAME state_selector_vs_rust COMMAND skate3_state_selector_tests --vs-rust "${_state_selector_trace}")
set(_state_selector_db "${SKATE3_GAME_DATA_DIR}/big/db.big") # skate 3 files/prepared (cmake/Skate3GameFiles.cmake)
get_filename_component(_state_selector_listing
  "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/anim-collections/collections.tsv" ABSOLUTE)
if(EXISTS "${_state_selector_db}" AND EXISTS "${_state_selector_listing}")
  add_test(NAME state_selector_stock_settings COMMAND skate3_state_selector_tests --stock "${_state_selector_db}"
           "${_state_selector_listing}")
endif()

# Skeleton IK / foot IK port (foot_ik.hpp: GeneralUpdate 82BDCA38's six stages,
# Math::_TwoBoneIKSolve 8296F8C0, PostWipeoutCheck 82BF0680 / 82BF0C28 /
# 82BEDC10). The skate-core foot_ik unit tests ported plus synthetic stage
# checks; the stock settings from db.big (data-gated); and the private Rust
# differential trace (research/private/foot-ik-ref-stage: FootIkState::update,
# two-bone solves, interpolation / inverse; skips with exit 0 when absent).
# ==== retail object moving ==== TU3 PhysState_OffBoard_Pushing units (offboard_pushing.hpp: ComputeTargetHandIK 82D45D30, the hand
# blend 82D46218 / 82D463D8, CalculateSkeletonPosition 82D46610); --stock checks the TU3 keys in db.big (skips without it).
add_executable(skate3_dmo_marker_tests dmo_marker_tests.cpp) # ==== object dropper ==== the session marker's objects (dmo_marker.hpp)
target_link_libraries(skate3_dmo_marker_tests PRIVATE skate3_assets skate3_core)
add_test(NAME dmo_marker_units COMMAND skate3_dmo_marker_tests)
add_executable(skate3_offboard_pushing_tests offboard_pushing_tests.cpp)
target_link_libraries(skate3_offboard_pushing_tests PRIVATE skate3_anim_host skate3_core)
add_test(NAME offboard_pushing_units COMMAND skate3_offboard_pushing_tests)
if(EXISTS "${_air_reckoning_db}")
  add_test(NAME offboard_pushing_stock COMMAND skate3_offboard_pushing_tests --stock "${_air_reckoning_db}")
endif()
add_executable(skate3_foot_ik_tests foot_ik_tests.cpp foot_ik_vs_rust.cpp)
target_link_libraries(skate3_foot_ik_tests PRIVATE skate3_anim_host skate3_core)
add_test(NAME foot_ik_rust_tests COMMAND skate3_foot_ik_tests)
if(EXISTS "${_air_reckoning_db}")
  add_test(NAME foot_ik_stock_settings COMMAND skate3_foot_ik_tests --stock "${_air_reckoning_db}")
endif()
get_filename_component(_foot_ik_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/foot-ik-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME foot_ik_vs_rust COMMAND skate3_foot_ik_tests --vs-rust "${_foot_ik_trace}")
# ==== living world ==== the navmesh's tile-border bridges (a mesh built by the test) and the pedestrian locomotion
# (living_world_locomotion.hpp) on the retail pedestrian bank and db.big's livingworld_entity_animation.
add_executable(skate3_living_world_tests living_world_tests.cpp)
target_link_libraries(skate3_living_world_tests PRIVATE skate3_debug_viewer skate3_core skate3_anim_host skate3_assets skate3_missions)
target_compile_definitions(skate3_living_world_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_test(NAME living_world_navmesh COMMAND skate3_living_world_tests)
# ==== retail direct ==== the living world's district files built from the game data, compared with a converted reference folder
# (run by hand: skate3_living_world_data_check <game data> <reference private/livingworld> <out> [world ...])
add_executable(skate3_living_world_data_check living_world_data_check.cpp living_world_data.cpp)
target_link_libraries(skate3_living_world_data_check PRIVATE skate3_debug_viewer skate3_core skate3_anim_host skate3_assets)
target_compile_definitions(skate3_living_world_data_check PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(SKATE3_HAS_STOCK AND EXISTS "${_air_reckoning_db}")
  add_test(NAME living_world_locomotion_stock COMMAND skate3_living_world_tests --stock "${SKATE3_STOCK_ASSET_ROOT}" "${_air_reckoning_db}")
endif()
# Board physics-to-animation blend port (board_animation.hpp: capture 82C04368,
# blend 82C041C0, target velocity 82C04270) against the Rust reference trace in
# the private research/private/board-animation-ref-stage (skips without it).
# ==== replay editor ==== the recorder's own clock across board resets (viewer/examples/replay_host.hpp ReplayRecorder)
add_executable(skate3_replay_recorder_tests replay_recorder_tests.cpp)
target_link_libraries(skate3_replay_recorder_tests PRIVATE skate3_debug_viewer skate3_assets)
target_include_directories(skate3_replay_recorder_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../viewer/examples)
add_test(NAME replay_recorder_tests COMMAND skate3_replay_recorder_tests)
# ==== replay sound ==== the Replay Editor's recording of the game's sound (viewer/src/replay_sound.hpp), on made-up times
add_executable(skate3_replay_sound_tests replay_sound_tests.cpp)
if(MSVC)
  target_compile_options(skate3_replay_sound_tests PRIVATE /W4 /WX /permissive-)
endif()
add_test(NAME replay_sound_tests COMMAND skate3_replay_sound_tests)
add_executable(skate3_board_animation_tests board_animation_tests.cpp)
target_link_libraries(skate3_board_animation_tests PRIVATE skate3_anim_host skate3_core)
get_filename_component(_board_animation_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/board-animation-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME board_animation_vs_rust COMMAND skate3_board_animation_tests "${_board_animation_trace}")
# ==== world DMOs ==== the dynamic-object census rules (world_dmos.hpp, research/WORLD_DMOS.md); data-free
add_executable(skate3_world_dmos_tests world_dmos_tests.cpp)
target_link_libraries(skate3_world_dmos_tests PRIVATE skate3_assets)
if(MSVC)
  target_compile_options(skate3_world_dmos_tests PRIVATE /W4 /WX /permissive-)
endif()
add_test(NAME world_dmos_census COMMAND skate3_world_dmos_tests)

if(TARGET skate3_missions)
  target_link_libraries(skate3_deck_viewer PRIVATE skate3_missions)
  target_compile_definitions(skate3_deck_viewer PRIVATE SKATE3_HAS_MISSIONS=1)
  if(TARGET skate3_challenge) # ==== career story ==== the catalogue from the retail archives, the retail challenge runtime
    target_link_libraries(skate3_deck_viewer PRIVATE skate3_challenge)
    target_compile_definitions(skate3_deck_viewer PRIVATE SKATE3_HAS_CHALLENGE=1)
  endif()
  # ==== career story ==== the run-time challenge database and the retail Lua chunks over the user's own db.big + DLC packs
  # (assets/challenge_db.hpp, missions/lua_chunk.hpp; research/CAREER_STORY.md)
  add_executable(skate3_challenge_db_check challenge_db_check.cpp)
  target_link_libraries(skate3_challenge_db_check PRIVATE skate3_challenge skate3_missions skate3_assets)
  if(MSVC)
    target_compile_options(skate3_challenge_db_check PRIVATE /W4 /WX /permissive-)
  endif()
  # The career's progression graphs run without the game (challenge/progression.hpp)
  add_executable(skate3_progression_run progression_run.cpp)
  target_link_libraries(skate3_progression_run PRIVATE skate3_challenge skate3_missions skate3_assets)
  if(MSVC)
    target_compile_options(skate3_progression_run PRIVATE /W4 /WX /permissive-)
  endif()
  # A challenge's retail state graph run without the game: every native the host has not bound is a reporting stub
  add_executable(skate3_challenge_run challenge_run.cpp)
  target_link_libraries(skate3_challenge_run PRIVATE skate3_challenge skate3_missions skate3_assets)
  if(MSVC)
    target_compile_options(skate3_challenge_run PRIVATE /W4 /WX /permissive-)
  endif()
  # The run-time challenge catalogue (challenge/retail_catalog.hpp) built from the retail files, compared with a Python-packed bundle
  add_executable(skate3_retail_catalog_check retail_catalog_check.cpp)
  target_link_libraries(skate3_retail_catalog_check PRIVATE skate3_challenge skate3_missions skate3_assets)
  if(MSVC)
    target_compile_options(skate3_retail_catalog_check PRIVATE /W4 /WX /permissive-)
  endif()
  # ==== career story ==== the mission NPC tables (sign-up characters, leaders, indicators, props) built from the retail files
  # (challenge/retail_npcs.hpp), each authored character checked against content/marquee.big
  add_executable(skate3_retail_npcs_check retail_npcs_check.cpp)
  target_link_libraries(skate3_retail_npcs_check PRIVATE skate3_challenge skate3_missions skate3_assets)
  if(MSVC)
    target_compile_options(skate3_retail_npcs_check PRIVATE /W4 /WX /permissive-)
  endif()
  # ==== career story ==== the game side of a challenge without the renderer: the deck viewer's MissionHost + ChallengeBridge
  # (viewer/examples/challenge_bridge.hpp: the retail state graph against the game's own objective runtime) with a scripted player
  add_executable(skate3_challenge_bridge_check challenge_bridge_check.cpp)
  target_link_libraries(skate3_challenge_bridge_check PRIVATE skate3_challenge skate3_missions skate3_assets skate3_debug_viewer skate3_retail_tu3 skate3_core skate3_anim_host Xinput9_1_0)
  target_compile_definitions(skate3_challenge_bridge_check PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MSVC)
    target_compile_options(skate3_challenge_bridge_check PRIVATE /bigobj)
  endif()
  # ==== career story ==== the career host on the retail progression graphs (viewer/examples/retail_career.hpp)
  add_executable(skate3_retail_career_tests retail_career_tests.cpp)
  target_link_libraries(skate3_retail_career_tests PRIVATE skate3_challenge skate3_missions skate3_assets skate3_debug_viewer Xinput9_1_0)
  target_include_directories(skate3_retail_career_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../viewer/examples)
  target_compile_definitions(skate3_retail_career_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MSVC)
    target_compile_options(skate3_retail_career_tests PRIVATE /bigobj)
  endif()
  # The whole career played without the game, saved and loaded on the way, and what every challenge pays (research/CAREER_STORY.md 60)
  add_executable(skate3_career_walk career_walk.cpp)
  target_link_libraries(skate3_career_walk PRIVATE skate3_challenge skate3_missions skate3_assets skate3_debug_viewer Xinput9_1_0)
  target_compile_definitions(skate3_career_walk PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MSVC)
    target_compile_options(skate3_career_walk PRIVATE /bigobj)
  endif()
  if(SKATE3_GAME_DATA_DIR AND EXISTS "${SKATE3_GAME_DATA_DIR}/big/db.big")
    add_test(NAME retail_career_tests COMMAND skate3_retail_career_tests "${SKATE3_GAME_DATA_DIR}" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_db_retail COMMAND skate3_challenge_db_check "${SKATE3_GAME_DATA_DIR}" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ==== career story ==== each line the voices of a challenge ask for has a sentence in the game's own speech banks
    add_test(NAME challenge_voice_lines COMMAND skate3_spch_check "${SKATE3_GAME_DATA_DIR}" --reactions)
    # ==== career story ==== the first challenges of the career through the game-side flow (MissionHost + ChallengeBridge on the retail
    # state graph, objectives forced, the end dialog answered with Continue): each must end Owned
    add_test(NAME challenge_bridge_ftl_univ_02 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" ftl_univ_02 --leader-arrive 400 --force 500 --choice 900:continue --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_photo_univ_08 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" photo_univ_08 --force 400 --frames 1600 --choice 1300:continue --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_film_univ_05 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" film_univ_05 --force 400 --force 430 --choice 1200:continue --frames 1500 --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ... and one of each kind left once on the way: quit and signed up for again, restarted, bailed out of, tried again at the end
    foreach(path again restart bail retry)
      add_test(NAME challenge_path_${path} COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" --all --no-dlc --path ${path}
               --only ftl_univ_02,photo_univ_08,film_univ_05,tut_sksc_02,hom_univ_03_sp,ots_univ_01,otl_univ_01,photo_anyw_11,street_univ_01,race_univ_01,1up_sksc_01 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endforeach()
    # ... Commuter Calamity with one of its world script's ten people knocked down: Owned (two of them would be Killed It)
    add_test(NAME challenge_bridge_hom_indu_02 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" hom_indu_02 --knock 520:1 --choice 1200:continue --frames 1500 --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ... a Hall of Meat of the story, whose bails show their score in place of the trick names
    add_test(NAME challenge_bridge_hom_univ_01 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" hom_univ_01_sp --frames 900 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(challenge_bridge_hom_univ_01 PROPERTIES PASS_REGULAR_EXPRESSION "a bail shows its score.*the trick names are hidden")
    # ... an Own the Spot's two score boxes: the score to reach over the best one so far
    add_test(NAME challenge_bridge_ots_univ_01 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" ots_univ_01 --trace --frames 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(challenge_bridge_ots_univ_01 PROPERTIES PASS_REGULAR_EXPRESSION "score rows: \\[ID_COMMON_TARGET\\] \\[0 / 700\\] \\[ID_DPO_PERSONALBEST\\] \\[0 / 0\\]")
    # ... a race's standings: the player at the first gate, somebody at the second one 38.29 m on, at nine metres a second
    add_test(NAME challenge_bridge_race_dwtn_02 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_dwtn_02 --trace --frames 240 --goto 200:racegate_01 --rider 200:1:racegate_02 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(challenge_bridge_race_dwtn_02 PROPERTIES PASS_REGULAR_EXPRESSION ": #--\\] \\[Player: #\\+04\\.25\\]")
    # ... its five opponents ride their recorded lines to the finish: nobody stops, jumps or rides inside another
    add_test(NAME challenge_ride_race_dwtn_02 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_dwtn_02 --ride 1 --ground none --frames 6000 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ... and a 1-Up's pro scores what it lands on its own lines
    add_test(NAME challenge_ride_1up_dwtn_01 COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" 1up_dwtn_01 --contest 0 --ground none --trace --frames 3000 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(challenge_ride_1up_dwtn_01 PROPERTIES PASS_REGULAR_EXPRESSION "contest skater 1 lands a sequence")
    # ... and a challenge's world script: what it spawns, and what it leaves for the goals
    add_test(NAME challenge_world_scripts COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" --props --no-dlc WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # races, nothing forced (research/RACES.md): first in time, first but late, second, out of time; then a team race that the
    # player's team wins 8 to 7 with the player second, and loses 6 to 9 with the player third
    add_test(NAME challenge_bridge_race_killed COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_dwtn_02 --goto 900:racegate_FINISH --choice 1500:continue --expect killed WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_race_owned COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_dwtn_02 --frames 5200 --goto 4400:racegate_FINISH --choice 4900:continue --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_race_lost COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_dwtn_02 --rider 900:1:racegate_FINISH --goto 1000:racegate_FINISH --choice 1600:quit --expect abandoned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_race_timeout COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_dwtn_02 --frames 12500 --choice 11800:quit --expect abandoned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_race_team_won COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_univ_02 --rider 900:3:race_univ_02_racegate_FINISH --goto 1000:race_univ_02_racegate_FINISH --choice 1700:continue --expect killed WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_race_team_lost COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" race_univ_02 --rider 900:3:race_univ_02_racegate_FINISH --rider 950:4:race_univ_02_racegate_FINISH --goto 1000:race_univ_02_racegate_FINISH --choice 1700:quit --expect abandoned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # the travel challenges: a teleporter ridden into, signed up for and confirmed; the same declined; the goto ridden into
    add_test(NAME challenge_bridge_teleport_yes COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" tele_sksc_01 --trace --frames 300 --goto 10:away --goto 60:tele_sksc_01 --press 120:sign-up --press 180:yes WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(challenge_bridge_teleport_yes PROPERTIES PASS_REGULAR_EXPRESSION "Teleport.ToWorldFileLocation\\(0.*missing natives=0")
    add_test(NAME challenge_bridge_teleport_no COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" tele_sksc_01 --trace --frames 300 --goto 10:away --goto 60:tele_sksc_01 --press 120:sign-up --press 180:no WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(challenge_bridge_teleport_no PROPERTIES PASS_REGULAR_EXPRESSION "wait_for_confirmation -> wait_for_teleport_volume" FAIL_REGULAR_EXPRESSION "ToWorldFileLocation")
    add_test(NAME challenge_bridge_goto COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" goto_ind_01 --goto 100:away --goto 200:goto --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ==== own the spot ==== every spot skated through its own objective (one point short, then the Kill It target), its goal and
    # target on screen; every Spot Battle played to its end by two auto-players
    add_test(NAME challenge_bridge_own_the_spots COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" --all --only ots_ WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ==== contests ==== whole contests won and lost by what the player lands (no forced objective); the contestants score their own lines
    foreach(contest street_univ_01 vert_univ_01)
      add_test(NAME challenge_bridge_${contest}_won COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" ${contest} --contest 60000 --frames 80000 --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
      add_test(NAME challenge_bridge_${contest}_lost COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" ${contest} --contest 100 --frames 80000 --expect abandoned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endforeach()
    # (vert_univ_04, a timed run: the points count only when he reaches the end of the path; street_dwtn_01: its volumes are in a misspelt group)
    add_test(NAME challenge_bridge_vert_univ_04_won COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" vert_univ_04 --contest 60000 --goto 3000:spotvolume_010 --frames 80000 --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME challenge_bridge_street_dwtn_01_won COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" street_dwtn_01 --contest 60000 --frames 80000 --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # (vert_mmcp_01: second in a round of three solo runs, first in the jam after it: a tie for the most points is a win)
    add_test(NAME challenge_bridge_vert_mmcp_01_tie COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" vert_mmcp_01 --contest 1760 --frames 80000 --expect owned WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    # ==== mission characters ==== Goofy vs Regular: a goofy player's team is the goofy list, the opponents the regular one
    add_test(NAME challenge_bridge_goofy_vs_regular COMMAND skate3_challenge_bridge_check "${SKATE3_GAME_DATA_DIR}" street_indu_03 --goofy --frames 60
             --expect-ai "1:busenitz_contests|kalis_contest|koston_contests" --expect-ai "2:busenitz_contests|kalis_contest|koston_contests"
             --expect-ai 3:cole_contests --expect-ai 4:reynolds_contest --expect-ai 5:lizardking_contests WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(EXISTS "${SKATE3_GAME_DATA_DIR}/content/marquee.big") # ==== career story ==== every character of a challenge or cutscene builds from the game files
      add_test(NAME retail_npcs_characters COMMAND skate3_retail_npcs_check "${SKATE3_GAME_DATA_DIR}" --build "${CMAKE_SOURCE_DIR}" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
    foreach(_walk "owned" "yes;--yes" "killed_reloaded;--killed;--yes;--reload;1" "random_reloaded;--order;7;--reload;10" "rewards;--rewards")
      list(POP_FRONT _walk _walk_name)
      add_test(NAME career_walk_${_walk_name} COMMAND skate3_career_walk "${SKATE3_GAME_DATA_DIR}" ${_walk} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endforeach()
  endif()
  # ==== saves ==== the port's career <-> SKATER.P (viewer/examples/career_save.hpp)
  add_executable(skate3_career_save_tests career_save_tests.cpp)
  target_link_libraries(skate3_career_save_tests PRIVATE skate3_missions skate3_assets)
  target_include_directories(skate3_career_save_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../viewer/examples)
  if(MSVC)
    target_compile_options(skate3_career_save_tests PRIVATE /W4 /WX /permissive-)
  endif()
  set(_career_avcid "${CMAKE_SOURCE_DIR}/local/saves/avcid/SKATER.P") # optional: one of your own Xbox character saves
  # The challenge / action names come from the converted mission export (private/mission-data, research/DEV_SETUP.md Tier 3).
  if(EXISTS "${CMAKE_SOURCE_DIR}/private/mission-data/missions.csv")
    add_test(NAME career_save_tests COMMAND skate3_career_save_tests "${CMAKE_SOURCE_DIR}/private/mission-data" "${_career_avcid}")
  endif()
endif()
# PhysicsGround ordinary riding port (ground_riding.hpp: manual controller 82C047F0, heading,
# speed wobble, ground force, speed model, slide friction, pumping, straighten, anti flip,
# braking / push / propulsion, the 82D39338..82D39A18 corrections, ground state, FillPhysOut,
# steering, and the 82D38800 composition) plus the DeckLab body services behind it
# (deck_lab.cpp: queue consumer 82C037DC, 82C07000, 82C075B8, 82D389DC torque, 82C06F58 mass)
# word-exact against the private Rust trace research/private/ground-riding-ref-stage (the
# read-only skate-core functions; board.rs update runs against a recording mock). Skips
# (exit 0) when the trace is absent. The second test checks that Settings::load accepts the
# stock db.big (skipped when it is absent).
add_executable(skate3_ground_riding_tests ground_riding_tests.cpp)
target_link_libraries(skate3_ground_riding_tests PRIVATE skate3_anim_host skate3_core)
get_filename_component(_ground_riding_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/ground-riding-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME ground_riding_vs_rust COMMAND skate3_ground_riding_tests "${_ground_riding_trace}")
add_test(NAME ground_riding_stock_settings COMMAND skate3_ground_riding_tests --stock "${_air_reckoning_db}")
# Speed wobble (SpeedWobble 82C0DBE8 / UpdateSpeedWobble 82C03638, research/SPEED_WOBBLE.md): the stock values per
# physics mode and the port's speed_wobble against two TU3 recordings' deck roll (private stretches; skipped when absent).
get_filename_component(_speed_wobble_tu3 "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/speed-wobble/tu3-wobble-stretches.txt" ABSOLUTE)
add_test(NAME speed_wobble_tu3 COMMAND skate3_ground_riding_tests --tu3-wobble "${_air_reckoning_db}" "${_speed_wobble_tu3}")

# Wipeout owner port (wipeout.hpp: the request checks Ground 82D8F9E0 / Air 82D90358 /
# plants / grind Post 82D43098 and WipeoutGround 300's state functions; skeleton_feedback.hpp:
# SkeletonCollision 82BD4A30, pose errors 82BEBEA8, contact spy, BoardGround 82C07D20;
# wipeout_owner.hpp: the stock settings, the ragdoll collision modes and the update order).
# Unit checks; the stock settings from db.big with the skater profile (data-gated); and the
# private Rust differential trace (research/private/wipeout-ref-stage: the read-only
# skate-core wipeout / feedback functions; skips with exit 0 when absent).
add_executable(skate3_wipeout_tests wipeout_tests.cpp wipeout_vs_rust.cpp grind_core.cpp air_trajectory.cpp)
target_link_libraries(skate3_wipeout_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME wipeout_rust_tests COMMAND skate3_wipeout_tests)
if(EXISTS "${_air_reckoning_db}" AND SKATE3_HAS_P_skater_drives_s3skel)
  add_test(NAME wipeout_stock_settings COMMAND skate3_wipeout_tests --stock "${_air_reckoning_db}" "${SKATE3_P_skater_drives_s3skel}")
  if(SKATE3_HAS_STOCK AND SKATE3_HAS_P_board_v4_s3deck AND SKATE3_HAS_P_skater_rig_s3rig AND SKATE3_HAS_P_skater_parents_s3parents)
    add_test(NAME wipeout_opponent_tumbles COMMAND skate3_wipeout_tests --tumble "${_air_reckoning_db}" "${SKATE3_STOCK_ASSET_ROOT}/private/stock/data/anim/OnBoard.abin"
             "${SKATE3_P_board_v4_s3deck}" "${SKATE3_P_skater_drives_s3skel}" "${SKATE3_P_skater_rig_s3rig}" "${SKATE3_P_skater_parents_s3parents}")
  endif()
endif()
get_filename_component(_wipeout_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/wipeout-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME wipeout_vs_rust COMMAND skate3_wipeout_tests --vs-rust "${_wipeout_trace}" "${_air_reckoning_db}"
         "${SKATE3_P_skater_drives_s3skel}")

# ==== wallride ====
# Wall ride feed (wallride.hpp: the wall probe 82C01F10 and its sixth StartBoard query,
# the contact response 82D93DF0, the wall-jump launch packet and Ground Exit restore, the
# toolkit's filtered normal 82C013F0, BoardGround 82C07D20 as the riding outputs' wheel
# normal). Unit checks from the reference tests; the stock settings from db.big; and the
# private Rust differential trace (research/private/wallride-ref-stage, with the cropped
# University world it records; skips with exit 0 when absent).
add_executable(skate3_wallride_tests wallride_tests.cpp air_trajectory.cpp grind_core.cpp)
target_link_libraries(skate3_wallride_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME wallride_rust_tests COMMAND skate3_wallride_tests)
add_test(NAME wallride_stock_settings COMMAND skate3_wallride_tests --stock "${_air_reckoning_db}")
get_filename_component(_wallride_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/wallride-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME wallride_vs_rust COMMAND skate3_wallride_tests --vs-rust "${_wallride_trace}" "${_air_reckoning_db}")
# ==== end wallride ====
# ==== slide/revert ====
# SlideGround 101 / RevertGround 102 port (slide_revert.hpp: RevertState Enter 82D43488 / Update
# 82D43518 / correction 82D43800, the revert pumping 82D435FC..36A0, Slide Enter 82D3A700 / Exit
# 82D3A828, angular correction 82D3AB14..AE4C, sliding force 82D925E0 and the UpdateSkateboard
# 82D3A900 composition). The ported Rust unit tests; the stock settings from db.big (data-gated);
# and the private Rust differential trace (research/private/slide-revert-ref-stage; skips with
# exit 0 when absent; with db.big the trace's Collections settings line is compared too).
add_executable(skate3_slide_revert_tests slide_revert_tests.cpp)
target_link_libraries(skate3_slide_revert_tests PRIVATE skate3_anim_host skate3_core)
add_test(NAME slide_revert_rust_tests COMMAND skate3_slide_revert_tests)
if(EXISTS "${_air_reckoning_db}")
  add_test(NAME slide_revert_stock_settings COMMAND skate3_slide_revert_tests --stock "${_air_reckoning_db}")
endif()
get_filename_component(_slide_revert_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/slide-revert-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME slide_revert_vs_rust COMMAND skate3_slide_revert_tests --vs-rust "${_slide_revert_trace}" "${_air_reckoning_db}")
# ==== end slide/revert ====
# ==== plants ====
# Plant states port (plants.hpp: Boneless 602, FootPlant 601 / the KnownAir footplant
# 82D36728, HandPlant 600 and the shared plant skeleton roots) word-exact against the
# private Rust trace research/private/plants-ref-stage (verbatim copies of the
# crate-private skate-game plant code over the read-only skate-core leaves, recorded
# trajectory queries / grind surface probes) plus the stock settings from db.big.
# Skips (exit 0) when the trace or db.big is absent.
add_executable(skate3_plants_tests plants_vs_rust.cpp air_trajectory.cpp grind_core.cpp)
target_link_libraries(skate3_plants_tests PRIVATE skate3_anim_host skate3_core)
get_filename_component(_plants_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/plants-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME plants_vs_rust COMMAND skate3_plants_tests "${_plants_trace}" "${_air_reckoning_db}")
# ==== end plants ====
# ==== offboard ==== (README "Off-board"; the TU3 off-board owner: BipedGround 500, board possession,
# BipedAir 501 / LandingOnDeck 503). Each port replays its private Rust trace word for word
# (research/private/offboard-ref-stage/<member>/trace.txt: the read-only skate-core off-board
# functions and verbatim copies of the crate-private skate-game adapters) and skips (exit 0)
# when the trace, db.big or the stock install is absent.
get_filename_component(_offboard_stage "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/offboard-ref-stage" ABSOLUTE)
# The viewer's off-board owner (offboard_owner.hpp) runs the contact toolkit / Ground geometry world adapter.
target_sources(skate3_deck_viewer PRIVATE offboard_contacts.cpp)
target_link_libraries(skate3_deck_viewer PRIVATE skate3_assets)
# Biped ground controller (skate-core player/offboard controller 82D7C818, cadence, movement
# intent / velocity, ground motion, surface frame, slide, contact correction, ground entry /
# input / job / sync / query consume / reckoning / lifecycle; physics_biped settings).
add_executable(skate3_offboard_controller_tests offboard_controller_vs_rust.cpp)
target_link_libraries(skate3_offboard_controller_tests PRIVATE skate3_anim_host skate3_core)
add_test(NAME offboard_controller_vs_rust COMMAND skate3_offboard_controller_tests "${_offboard_stage}/controller/trace.txt"
         "${_air_reckoning_db}" "${SKATE3_STOCK_ASSET_ROOT}")
# OffboardGroundAnalyzer contact toolkit (82D81068 / 82D811C8) and the Ground geometry
# query submission, against the static University world (the trajectory world queries).
add_executable(skate3_offboard_contacts_tests offboard_contacts_vs_rust.cpp offboard_contacts.cpp air_trajectory.cpp)
target_link_libraries(skate3_offboard_contacts_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME offboard_contacts_vs_rust COMMAND skate3_offboard_contacts_tests "${_offboard_stage}/contacts/trace.txt"
         "${_air_reckoning_db}" "${_air_trajectory_university}")
# board_world::split_query_runs (HOST, frame rate): compact query meshes for the appended DMO / park triangles return the same
# line candidates and ground-geometry line hits as the merged ones. Data-free.
add_executable(skate3_board_world_split_tests board_world_split_tests.cpp offboard_contacts.cpp air_trajectory.cpp)
target_link_libraries(skate3_board_world_split_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME board_world_split_query_runs COMMAND skate3_board_world_split_tests)
# SkateboardController board possession (HoldSkateboard 82D75370, LetGoOfSkateboard 82D75440,
# UpdateState 82D75F00, Fill 82D76D20, the hand drives 82D74FD8), toggle-board retrieval and
# the grab-scene registry.
add_executable(skate3_offboard_possession_tests offboard_possession_vs_rust.cpp)
target_link_libraries(skate3_offboard_possession_tests PRIVATE skate3_anim_host skate3_core)
add_test(NAME offboard_possession_vs_rust COMMAND skate3_offboard_possession_tests "${_offboard_stage}/possession/trace.txt"
         "${_air_reckoning_db}")
# BipedAir 501 (the recovered path), the Ground air launch and the off-board air trajectory
# selector, the hippy jump and LandingOnDeck 503 (82D79F00, 82D4D418, 82D78B28, 82D78D30, 82D794A0).
add_executable(skate3_offboard_air_tests offboard_air_vs_rust.cpp offboard_contacts.cpp air_trajectory.cpp)
target_link_libraries(skate3_offboard_air_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME offboard_air_vs_rust COMMAND skate3_offboard_air_tests "${_offboard_stage}/air/trace.txt"
         "${_air_reckoning_db}" "${_air_trajectory_university}" "${SKATE3_STOCK_ASSET_ROOT}")
# The viewer's off-board glue (offboard_owner.hpp: board SetTransform 82C0B2C8, the Biped skeleton
# frames 82BDE060, the Biped hook targets, the driven collision policy 82D914B0, the skeleton line
# tests 82DB63C0 over the University world).
add_executable(skate3_offboard_integration_tests offboard_integration_vs_rust.cpp offboard_contacts.cpp air_trajectory.cpp grind_core.cpp)
target_link_libraries(skate3_offboard_integration_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME offboard_integration_vs_rust COMMAND skate3_offboard_integration_tests "${_offboard_stage}/integration/trace.txt"
         "${_air_trajectory_university}")
# ==== end offboard ====
# ==== hippy ==== (README "Off-board", hippy takeoff): the ProcessAnimAttributes 82BDA0D0 jump pass with the
# HippyJumping strength suffix, and the viewer's dumped LandingOnDeck 503 takeoffs (State::enter, the
# manager trajectory, Skeleton 82BE0858) against research/private/hippy-ref-stage/trace.txt; skips
# (exit 0) when the trace is absent.
add_executable(skate3_hippy_jump_tests hippy_jump_vs_rust.cpp offboard_contacts.cpp air_trajectory.cpp)
target_link_libraries(skate3_hippy_jump_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
get_filename_component(_hippy_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/hippy-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME hippy_jump_vs_rust COMMAND skate3_hippy_jump_tests "${_hippy_trace}")
# ==== end hippy ====
# ==== surfaces ====
# TU3 surface types (surfaces.hpp, README "Surfaces"): the wheel surface vote 82C08818 ->
# Collision+16 (FillPhysOut 82C02FE0) -> ProcessInput's state variant override and SurfacePhysics
# 82D86018 -> Processed2540 / 2544 / 2552 (the five physics_surfaces ground profiles), the
# special-surface publication 82DB8120 (State65 / State69, Collision 3481 / 28 -> Processed2488
# bit 30 / 2924) and the FilteredState stairs counter. The ported Rust unit tests; the stock
# profiles from db.big (data-gated); and the private Rust differential trace
# (research/private/surfaces-ref-stage; skips with exit 0 when absent).
add_executable(skate3_surfaces_tests surfaces_tests.cpp)
target_link_libraries(skate3_surfaces_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME surfaces_rust_tests COMMAND skate3_surfaces_tests)
if(EXISTS "${_air_reckoning_db}")
  add_test(NAME surfaces_stock_settings COMMAND skate3_surfaces_tests --stock "${_air_reckoning_db}")
endif()
get_filename_component(_surfaces_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/surfaces-ref-stage/trace.txt" ABSOLUTE)
add_test(NAME surfaces_vs_rust COMMAND skate3_surfaces_tests --vs-rust "${_surfaces_trace}" "${_air_reckoning_db}")
# ==== end surfaces ====
# ==== respawn / camera ==== the TU3 checkpoint history (respawn.hpp: skate-core player/respawn.rs and
# the skate-game respawn scene, probe query and teleport spawn) and the camera subject pieces
# (include/skate3/camera_compass.hpp: the orbit / follow / camera compass headings, the subject
# transform selection, the effective skeleton root) against the private Rust trace
# (research/private/respawn-camera-ref-stage); skips when the trace is absent.
get_filename_component(_respawn_camera_trace "${CMAKE_CURRENT_SOURCE_DIR}/../../research/private/respawn-camera-ref-stage/trace.txt" ABSOLUTE)
add_executable(skate3_respawn_camera_tests respawn_camera_vs_rust.cpp offboard_contacts.cpp air_trajectory.cpp)
target_link_libraries(skate3_respawn_camera_tests PRIVATE skate3_anim_host skate3_core skate3_assets)
add_test(NAME respawn_camera_vs_rust COMMAND skate3_respawn_camera_tests "${_respawn_camera_trace}" "${_air_reckoning_db}"
         "${_air_trajectory_university}")
# ==== end respawn / camera ====

if(MSVC)
  target_compile_options(skate3_deck_viewer PRIVATE /bigobj)
  # main.cpp's run_viewer keeps about 620 KB of locals in one frame, and the owners it calls add 200 KB more, which left the default
  # 1 MB main-thread stack a few KB short (Party Play 2026-11-15: a stack overflow, or an access violation past the guard page, while
  # loading a free-play scene). 16 MB is reserved, and committed only as it is used.
  target_link_options(skate3_deck_viewer PRIVATE /STACK:16777216)
endif()

# TU3 ScoreModule port (research/SCORING_1TO1.md): rule tests on synthetic data, and TU3-derived scenarios on the user's own
# db.big + TU3 image (tools/prepare_tu3.py) when both are present.
add_executable(skate3_scoring_tests ../../tests/scoring_tests.cpp)
target_link_libraries(skate3_scoring_tests PRIVATE skate3_core)
add_test(NAME scoring_rules COMMAND skate3_scoring_tests)
add_executable(skate3_scoring_retail_tests ../../tests/scoring_retail_tests.cpp)
target_link_libraries(skate3_scoring_retail_tests PRIVATE skate3_core skate3_assets)
# The scoring vault tests: the prepared db.big and the build's own TU3 image (cmake/Skate3GameFiles.cmake); -D values win.
set(SKATE3_SCORING_DB "" CACHE FILEPATH "Retail db.big for the scoring vault tests")
set(SKATE3_SCORING_TU3_IMAGE "" CACHE FILEPATH "TU3 image for the scoring tests")
if(NOT SKATE3_SCORING_DB AND SKATE3_GAME_DATA_DIR)
  set(SKATE3_SCORING_DB "${SKATE3_GAME_DATA_DIR}/big/db.big")
endif()
set(_scoring_image_built OFF)
if(NOT SKATE3_SCORING_TU3_IMAGE)
  if(SKATE3_TU3_CODE_FROM_GAME)
    set(SKATE3_SCORING_TU3_IMAGE "${SKATE3_TU3_CODE_DIR}/tu3-mapped.bin")
    set(_scoring_image_built ON)
  else()
    set(SKATE3_SCORING_TU3_IMAGE "${CMAKE_SOURCE_DIR}/private/menu/tu3-mapped.bin")
  endif()
endif()
if(EXISTS "${SKATE3_SCORING_DB}" AND (_scoring_image_built OR EXISTS "${SKATE3_SCORING_TU3_IMAGE}"))
  add_test(NAME scoring_retail_vault COMMAND skate3_scoring_retail_tests "${SKATE3_SCORING_DB}" "${SKATE3_SCORING_TU3_IMAGE}")
endif()
# ==== vari fix ==== the PhysOut -> scoring adapter (score_feed.hpp): the scorer reads the previous animation tick's packet, as
# TU3's physics tick does; goofy fakie-out-of-a-manual dark catches against the console numbers (1,182 / 1,148).
add_executable(skate3_score_feed_tests score_feed_tests.cpp)
target_link_libraries(skate3_score_feed_tests PRIVATE skate3_core skate3_assets skate3_anim_host)
if(EXISTS "${SKATE3_SCORING_DB}" AND (_scoring_image_built OR EXISTS "${SKATE3_SCORING_TU3_IMAGE}"))
  add_test(NAME score_feed_goofy_dark_catch COMMAND skate3_score_feed_tests "${SKATE3_SCORING_DB}" "${SKATE3_SCORING_TU3_IMAGE}")
  # Opponents' hand plants: the twelve recorded ones of a vert contest, each change of pose scored by the graph under its recorded name (but two of a tenth of a second).
  add_test(NAME npc_line_replay_plants COMMAND skate3_npc_line_replay "${SKATE3_STOCK_ASSET_ROOT}" "${SKATE3_GAME_DATA_DIR}" "${SKATE3_SCORING_TU3_IMAGE}" regular vert_univ_03)
  set_tests_properties(npc_line_replay_plants PROPERTIES ENVIRONMENT "REPLAY_ALL=1" PASS_REGULAR_EXPRESSION "plants 24/26|line replay skipped")
endif()
# ==== Party Play ==== Hall of Meat's bail bonus (hom_bail.hpp) on the retail scoring_wipeouts curves
add_executable(skate3_hom_bail_tests hom_bail_tests.cpp)
target_link_libraries(skate3_hom_bail_tests PRIVATE skate3_core skate3_assets)
if(EXISTS "${SKATE3_SCORING_DB}")
  set(_hom_bones "${_cas_bank_data}/content/marquee.big") # the bones of its x-ray (hom_visuals.hpp)
  if(NOT EXISTS "${_hom_bones}")
    set(_hom_bones "")
  endif()
  add_test(NAME hom_bail_bonus COMMAND skate3_hom_bail_tests "${SKATE3_SCORING_DB}" ${_hom_bones})
endif()
# ==== camera ==== TU3's game clock rate: the Low graph's slow motion (sim_rate.hpp)
add_executable(skate3_sim_rate_tests sim_rate_tests.cpp)
target_link_libraries(skate3_sim_rate_tests PRIVATE skate3_core)
add_test(NAME sim_rate COMMAND skate3_sim_rate_tests)
# ==== career story ==== the queue of the challenges' presentation groups
add_executable(skate3_presentation_director_tests presentation_director_tests.cpp)
target_link_libraries(skate3_presentation_director_tests PRIVATE skate3_missions)
add_test(NAME presentation_director COMMAND skate3_presentation_director_tests)
