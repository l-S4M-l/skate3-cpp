// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/runtime.hpp"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}
#include <cstdlib>
namespace skate3::missions {
namespace {
struct Budget{std::size_t used=0;};
void* allocate(void* data,void* pointer,std::size_t old_size,std::size_t new_size){auto& budget=*static_cast<Budget*>(data);if(!pointer)old_size=0;if(!new_size){budget.used-=old_size;std::free(pointer);return nullptr;}if(new_size>old_size&&new_size-old_size>8*1024*1024-budget.used)return nullptr;auto* result=std::realloc(pointer,new_size);if(result)budget.used=budget.used-old_size+new_size;return result;}
void limit(lua_State* state,lua_Debug*){luaL_error(state,"Map filter instruction budget exceeded");}
void field(lua_State* state,const char* key,const char* value){lua_pushstring(state,value);lua_setfield(state,-2,key);}
}
PredicateResult evaluate_map_filter(const Mission& mission,const MapFilter& filter){
 Budget budget;lua_State* state=lua_newstate(allocate,&budget);PredicateResult result;result.objective=filter.id;if(!state){result.error="Map filter VM allocation failed";return result;}
 lua_sethook(state,limit,LUA_MASKCOUNT,100000);
 lua_newtable(state);field(state,"ClassKey","challenges");lua_newtable(state);
 lua_pushinteger(state,mission.challenge_type);lua_setfield(state,-2,"ChallengeType");lua_pushboolean(state,mission.team_challenge);lua_setfield(state,-2,"Teams");lua_pushboolean(state,mission.debug_only);lua_setfield(state,-2,"DebugOnly");lua_newtable(state);
 lua_pushinteger(state,static_cast<lua_Integer>(mission.map_tags.size()));lua_setfield(state,-2,"Count");
 for(std::size_t i=0;i<mission.map_tags.size();++i){lua_pushlstring(state,mission.map_tags[i].data(),mission.map_tags[i].size());lua_rawseti(state,-2,static_cast<int>(i+1));}
 lua_setfield(state,-2,"MapCategoryTags");lua_setfield(state,-2,"GlobalData");lua_setglobal(state,"item");
 lua_newtable(state);lua_newtable(state);field(state,"challenges","challenges");field(state,"map_commands","map_commands");lua_setfield(state,-2,"ClassName");lua_setglobal(state,"Attrib");
 lua_newtable(state);lua_newtable(state);
 // Numeric values are read from original challenge_global_data templates;
 // names correspond to the original map_filter predicates using those types.
 const std::pair<const char*,int> types[]={{"Tutorial",0},{"OneUp",32},{"OwnTheSpot",9},{"Film",7},{"SpotPhoto",38},{"DeathRace",19},{"Follow",23},{"HallOfMeat",31},{"HallOfMeatBattle",33},{"OwnTheLot",52},{"Street",8},{"Vert",15},{"SKATE",4},{"AnywherePhoto",37},{"AnywhereFilm",39}};
 for(const auto& [name,value]:types){lua_pushinteger(state,value);lua_setfield(state,-2,name);}
 lua_setfield(state,-2,"eChallengeTypes");lua_setglobal(state,"Challenge");
 if(luaL_loadbuffer(state,filter.source.data(),filter.source.size(),filter.id.c_str())||lua_pcall(state,0,1,0))result.error=lua_tostring(state,-1)?lua_tostring(state,-1):"Map filter failed";
 else if(!lua_isboolean(state,-1))result.error="Map filter returned a non-boolean";
 else result.value=lua_toboolean(state,-1)!=0;
 lua_close(state);return result;
}
}
