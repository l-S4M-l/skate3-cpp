# The retail challenge runtime: the game's own state graphs (db.big / DLC vaults, read at run time through
# assets::ChallengeDb) run in the port's Lua behind C++ natives. research/CAREER_STORY.md.
add_library(skate3_challenge STATIC
  src/graph_data.cpp
  src/lua_values.cpp
  src/managers.cpp
  src/offline_natives.cpp
  src/progression.cpp
  src/progression_rewards.cpp
  src/retail_catalog.cpp
  src/retail_catalog_lua.cpp
  src/retail_npcs.cpp
  src/runtime.cpp
  src/world_scripts.cpp)
target_include_directories(skate3_challenge PUBLIC include)
target_link_libraries(skate3_challenge PUBLIC skate3_assets skate3_missions PRIVATE skate3_lua51)
target_compile_features(skate3_challenge PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(skate3_challenge PRIVATE /W4 /WX /permissive-)
endif()
