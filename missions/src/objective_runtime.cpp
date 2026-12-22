// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/runtime.hpp"
#include "skate3/assets/attrib_vlt.hpp"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}
#include <algorithm>
#include <cctype>
#include <charconv>
#include <initializer_list>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <stdexcept>
#include <utility>

namespace skate3::missions {
namespace {
enum Api { in_sequence, sequence_completed, off_board, wiping_out, session_marker, group_current, group_this_frame, in_volume, entered_volume,
           follow_add, follow_remove, leader_distance, nearest_ai_distance, generic_value, generic_member, set_fraction, set_marker, host_call,
           create_guid, group_points, group_completed, objective_status, group_reset,
           flow_activate, flow_deactivate, flow_reset };
// Host natives that are side-effect requests: the scripts ignore their result (ObjectDropper.SetCatalogFilter, Terrain.Lock ...).
// They are recorded for the host and never fail for missing telemetry.
bool request_only(std::string_view key){
    for(const char* k:{"ObjectivePoints.AwardSequencePointsImmediately","ObjectDropper.SetCatalogFilter","ObjectDropper.SetCachedOrientation","Terrain.Lock","Terrain.Unlock","Terrain.UnlockTerrain",
                       "Terrain.LockTerrainPiecesInVolume","Terrain.CullTerrainPiecesInVolume","DMOs.ReleaseDMOVolumeTester"})if(key==k)return true;
    return false;
}
struct Shared {                                   // runtime state the Lua natives write
    std::optional<int> follow_indicator, fraction;
    std::uint32_t point_requirement{};
    std::size_t completed_objectives{};
    std::vector<std::string> unique_tricks;      // the group's +128 list (at most 32) and its pending one (+528)
    std::optional<std::string> pending_unique;
    std::vector<std::pair<Api, std::uint32_t>> flow_changes;
    const std::vector<std::uint32_t>* objective_order{};
    const std::vector<ObjectiveStatus>* objective_statuses{};
    std::vector<std::pair<std::string,std::vector<NativeValue>>> requests;
    std::uint64_t effects{}; // host natives that changed the world (Terrain.Spawn / Lock / Cull ..., the dropper's filter)
};
// What one objective saw since its last reset (ScoringEvents): the fields its natives read. RECOVERED offsets in runtime.hpp.
struct History {
    std::deque<ScoringEvents::Trick> tricks;      // the last 32
    double sequence_points{},grind_last{},grind_max{},grind_sum{},grind_total{},air_height{},air_spin{},air_flips{};
    void sequence_begin(){sequence_points=grind_max=grind_sum=0;} // OnSequenceBegin 0x82C6DA68
    void add(const ScoringEvents& e){
        for(const auto& t:e.tricks){if(tricks.size()==32)tricks.pop_front();tricks.push_back(t);}
        if(e.air){air_height=e.air->height;air_spin=e.air->spin_degrees;air_flips=e.air->body_flips;}
        if(e.grind_length){grind_last=*e.grind_length;grind_max=(std::max)(grind_max,grind_last);grind_sum+=grind_last;}
        if(e.sequence_score){grind_total+=grind_sum;sequence_points=*e.sequence_score;} // OnSequenceComplete 0x82C6DB50
    }
    const double* value(std::string_view key)const{
        for(const auto& [name,v]:std::initializer_list<std::pair<std::string_view,const double*>>{
                {"ObjectivePoints.GetSequencePoints",&sequence_points},{"Grind.GetLastGrindLength",&grind_last},{"Grind.GetMaxGrindLengthInSequence",&grind_max},
                {"Grind.GetTotalGrindLengthInSequence",&grind_sum},{"Grind.GetTotalGrindLength",&grind_total},{"ObjectiveAir.GetAirHeight",&air_height},
                {"ObjectiveAir.GetDegreesOfSpin",&air_spin},{"ObjectiveAir.GetNumBodyFlips",&air_flips}})if(name==key)return v;
        return nullptr;
    }
};
// One objective's Lua state: its completion predicate and its hint callbacks, compiled into the same state with one `vars` table
// (TU3 pushes the objective's persistent vars for every script it runs: DoFullCompletionTest 0x82C752A8 -> PushVars 0x82E93068).
struct Script {
    lua_State* lua{};
    const Mission* mission{};
    const Frame* frame{};
    const std::set<std::uint64_t>* inside{};
    const std::set<std::uint64_t>* entered{};
    Shared* shared{};
    const History* history{};                     // set on a tick whose host gives ScoringEvents
    bool sequence_gated{};
    std::size_t allocated{};
    int budget{}, vars_ref{LUA_NOREF};
    std::vector<int> function_refs;               // [0] completion, [1..] hints
    std::vector<std::string> compile_errors;
    static void* allocate(void* context,void* pointer,std::size_t old_size,std::size_t new_size){
        auto& p=*static_cast<Script*>(context);if(!pointer)old_size=0;
        if(!new_size){std::free(pointer);p.allocated-=old_size;return nullptr;}
        if(new_size>8*1024*1024||p.allocated-old_size>8*1024*1024-new_size)return nullptr;
        void* result=std::realloc(pointer,new_size);if(result)p.allocated=p.allocated-old_size+new_size;return result;
    }
    static int init_vars(lua_State* l){
        luaL_checktype(l,1,LUA_TTABLE);luaL_checktype(l,2,LUA_TSTRING);
        lua_pushvalue(l,2);lua_rawget(l,1);const bool missing=lua_isnil(l,-1)!=0;lua_pop(l,1);
        if(missing){lua_pushvalue(l,2);lua_pushvalue(l,3);lua_rawset(l,1);}return 0;
    }
    static Script& self(lua_State* l){return *static_cast<Script*>(lua_touserdata(l,lua_upvalueindex(1)));}
    static NativeValue to_native(lua_State* l,int index){
        switch(lua_type(l,index)){
        case LUA_TBOOLEAN:return NativeValue{lua_toboolean(l,index)!=0};
        case LUA_TNUMBER:return NativeValue{static_cast<double>(lua_tonumber(l,index))};
        case LUA_TSTRING:{std::size_t n{};const char* s=lua_tolstring(l,index,&n);return NativeValue{std::string(s,n)};}
        case LUA_TTABLE:{ // a list argument (SetCatalogFilter({model})): its items joined with ',' (HOST encoding)
            std::string joined;const int count=static_cast<int>(lua_objlen(l,index));
            for(int i=1;i<=count;++i){lua_rawgeti(l,index,i);std::size_t n{};const char* s=lua_tolstring(l,-1,&n);if(s){if(!joined.empty())joined+=',';joined.append(s,n);}lua_pop(l,1);}
            return NativeValue{joined};}
        default:return NativeValue{};
        }
    }
    static void push_native(lua_State* l,const NativeValue& v){
        if(std::holds_alternative<bool>(v))lua_pushboolean(l,std::get<bool>(v));
        else if(std::holds_alternative<double>(v))lua_pushnumber(l,static_cast<lua_Number>(std::get<double>(v)));
        else if(std::holds_alternative<std::string>(v)){const auto& s=std::get<std::string>(v);lua_pushlstring(l,s.data(),s.size());}
        else if(const auto* t=std::get_if<std::map<std::string,double>>(&v)){lua_newtable(l);for(const auto& [k,n]:*t){lua_pushlstring(l,k.data(),k.size());lua_pushnumber(l,static_cast<lua_Number>(n));lua_rawset(l,-3);}}
        else lua_pushnil(l);
    }
    // -1 missing telemetry, -2 host exception, else the number of values pushed.
    __declspec(noinline) static int host_call_impl(lua_State* l,Script& p,const char* key){
        try{
            std::vector<NativeValue> args;for(int i=1,n=lua_gettop(l);i<=n;++i)args.push_back(to_native(l,i));
            const bool request=request_only(key);
            if(request)p.shared->requests.emplace_back(key,args);
            if(request||std::string_view(key)=="Terrain.Spawn")++p.shared->effects;
            std::optional<NativeValue> value;if(p.frame->host)value=p.frame->host(key,args);
            if(value){push_native(l,*value);return 1;}
            return request?0:-1;
        }catch(...){return -2;}
    }
    __declspec(noinline) static bool queue_flow_change(Shared& shared, Api command, std::uint32_t objective){
        try{shared.flow_changes.emplace_back(command, objective);return true;}
        catch(...){return false;}
    }
    static int dispatch(lua_State* l){
        auto& p=self(l);const auto api=static_cast<Api>(lua_tointeger(l,lua_upvalueindex(2)));
        if(!p.frame)return luaL_error(l,"mission frame unavailable");
        const std::optional<bool>* scalar=nullptr;
        switch(api){
        case in_sequence:scalar=&p.frame->in_sequence;break;
        case sequence_completed:scalar=&p.frame->sequence_completed;break;
        case off_board:scalar=&p.frame->went_off_board;break;
        case wiping_out:scalar=&p.frame->wiping_out;break;
        case session_marker:scalar=&p.frame->used_session_marker;break;
        case set_marker:scalar=&p.frame->set_session_marker;break;
        default:break;
        }
        if(api==create_guid){luaL_checkstring(l,1);lua_pushvalue(l,1);return 1;} // DMOs / WorldScripting.CreateGuid("decimal"): the GUID token itself (HOST)
        if(api==host_call){
            // Lua is built as C: luaL_error longjmps, and MSVC x64 must not unwind a longjmp through a frame with C++ EH state. The
            // host call (vectors, std::function, try / catch) runs in host_call_impl, which returns before any error is raised here.
            const char* key=lua_tostring(l,lua_upvalueindex(3));
            const int pushed=host_call_impl(l,p,key);
            if(pushed==-2)return luaL_error(l,"host native %s failed",key);
            if(pushed<0)return luaL_error(l,"missing gameplay telemetry %s",key);
            return pushed;
        }
        if(api==generic_value||api==generic_member){
            const char* key=lua_tostring(l,lua_upvalueindex(3));
            if(api==generic_value){
                if(p.history){
                    if(const double* own=p.history->value(key)){lua_pushnumber(l,static_cast<lua_Number>(*own));return 1;}
                    // 0x82C69DE8: the group's unique tricks and the one the last landed sequence brought
                    if(std::string_view(key)=="ObjectiveInfo.NumUniqueTrickDone"){
                        lua_pushinteger(l,static_cast<lua_Integer>(p.shared->unique_tricks.size()+(p.shared->pending_unique?1:0)));return 1;}
                }
                const auto it=p.frame->values.find(key);
                if(it==p.frame->values.end())return luaL_error(l,"missing gameplay telemetry %s",key);
                if(p.frame->booleans.contains(key))lua_pushboolean(l,it->second!=0.0);else lua_pushnumber(l,static_cast<lua_Number>(it->second));return 1;
            }
            if(p.history&&std::string_view(key)=="Tricks.DidSpecificTrick"){ // 0x82C66810
                const char* name=luaL_checkstring(l,1);bool did=false;
                for(const auto& t:p.history->tricks)did=did||t.name==name;
                lua_pushboolean(l,did);return 1;
            }
            if(p.sequence_gated&&std::string_view(key)=="Tricks.DidSpecificTrick"&&p.frame->sequence_tricks){
                lua_pushboolean(l,p.frame->sequence_tricks->contains(luaL_checkstring(l,1)));
                return 1;
            }
            const auto it=p.frame->memberships.find(key);
            if(it==p.frame->memberships.end())return luaL_error(l,"missing gameplay telemetry %s",key);
            lua_pushboolean(l,it->second.contains(luaL_checkstring(l,1)));return 1;
        }
        if(api==group_points){lua_pushnumber(l,static_cast<lua_Number>(p.shared->point_requirement));return 1;}
        if(api==group_completed){
            // 0x82C69D50 -> 0x82C6F5A8 (includePoints, includeFractions; both true when absent): without the second the "n of N" rows do
            // not count (their own number would count itself). The points objective is not one of these (GetGroupPointsRequirement).
            const bool fractions=lua_isnoneornil(l,2)||lua_toboolean(l,2)!=0;
            int count=0;for(const auto i:*p.shared->objective_order)
                count+=(*p.shared->objective_statuses)[i]==ObjectiveStatus::complete&&(fractions||p.mission->objectives[i].checkbox_row);
            lua_pushinteger(l,count);return 1;
        }
        if(api==group_reset){
            if(!queue_flow_change(*p.shared,api,0))return luaL_error(l,"objective group reset failed");
            return 0;
        }
        if(api==objective_status||api==flow_activate||api==flow_deactivate||api==flow_reset){
            const auto index=luaL_checkinteger(l,1);
            if(index<0||static_cast<std::size_t>(index)>=p.shared->objective_order->size())
                return luaL_error(l,"objective index out of range");
            const auto objective=(*p.shared->objective_order)[static_cast<std::size_t>(index)];
            if(api==objective_status){
                lua_pushinteger(l,static_cast<lua_Integer>((*p.shared->objective_statuses)[objective]));
                return 1;
            }
            if(!queue_flow_change(*p.shared,api,objective))return luaL_error(l,"objective flow update failed");
            return 0;
        }
        if(api==set_fraction){p.shared->fraction=static_cast<int>(luaL_optinteger(l,1,0));return 0;}
        if(api==follow_add){p.shared->follow_indicator=static_cast<int>(luaL_checkinteger(l,1));return 0;}
        if(api==follow_remove){luaL_checkinteger(l,1);p.shared->follow_indicator.reset();return 0;}
        if(api==leader_distance||api==nearest_ai_distance){
            const auto& d=api==leader_distance?p.frame->distance_to_leader:p.frame->distance_to_nearest_ai_skater;
            if(!d)return luaL_error(l,"missing leader AI telemetry");lua_pushnumber(l,*d);return 1;
        }
        if(scalar){if(!scalar->has_value())return luaL_error(l,"missing semantic gameplay telemetry (API %d)",int(api));lua_pushboolean(l,**scalar);return 1;}
        if(api==group_current&&p.history){ // 0x82C668F0
            const char* name=luaL_checkstring(l,1);bool did=false;
            for(const auto& t:p.history->tricks)did=did||t.groups.find(name)!=t.groups.end();
            lua_pushboolean(l,did);return 1;
        }
        if(api==group_current||api==group_this_frame){
            const auto& groups=api==group_this_frame?p.frame->trick_groups_this_frame:
                p.sequence_gated&&p.frame->sequence_trick_groups?p.frame->sequence_trick_groups:p.frame->trick_groups;
            if(!groups)return luaL_error(l,"missing semantic trick-group telemetry");
            const char* name=luaL_checkstring(l,1);lua_pushboolean(l,groups->find(name)!=groups->end());return 1;
        }
        std::uint64_t id{};
        if(lua_type(l,1)==LUA_TSTRING){
            std::size_t length{};const char* s=lua_tolstring(l,1,&length);const auto result=std::from_chars(s,s+length,id);
            if(result.ec!=std::errc{}||result.ptr!=s+length)return luaL_error(l,"invalid decimal trigger GUID");
        }else if(lua_type(l,1)==LUA_TNUMBER){
            const double n=lua_tonumber(l,1);
            // RECOVERED: TU3 reads the id from the number's text ("%.14g" 0x82918D80, then its leading digits 0x82AE8F78), so a volume id
            // written without quotes is "2.4422e+15" -> 2, no volume: photo_univ_01's fail volume and photo_dwtn_02's hint never answer yes.
            if(n>=1e14){lua_pushboolean(l,false);return 1;}
            if(!std::isfinite(n)||n<0||n>9007199254740991.0||std::floor(n)!=n)return luaL_error(l,"trigger GUID requires an exact decimal string");
            id=static_cast<std::uint64_t>(n);
        }else return luaL_error(l,"trigger GUID must be string or exact number");
        // ==== career story ==== the second argument is the editor's "<district>|<volume name>" label. TU3 looks the volume up by
        // its id alone (ObjectiveTrigger.EnteredVolume 0x82C65438: the objective's entered-volume list of ids), and some DLC records
        // carry another district's label (otl_mmcn_01_gap_01_0), so the label no longer has to match: the id decides.
        (void)luaL_checkstring(l,2);
        const Volume* volume=nullptr;for(const auto& v:p.mission->volumes)if(v.id==id){volume=&v;break;}
        if(!volume)return luaL_error(l,"unresolved trigger GUID");
        if(!volume->supported)return luaL_error(l,"authored trigger query disabled: %s",volume->unsupported_reason.c_str());
        const auto* set=api==in_volume?p.inside:p.entered;
        lua_pushboolean(l,set->find(id)!=set->end());return 1;
    }
    static void hook(lua_State* l,lua_Debug*){
        lua_getfield(l,LUA_REGISTRYINDEX,"mission.predicate");auto* p=static_cast<Script*>(lua_touserdata(l,-1));lua_pop(l,1);
        p->budget-=1000;if(p->budget<=0)luaL_error(l,"mission instruction budget exceeded");
    }
    void module(const char* name,std::initializer_list<std::pair<const char*,Api>> functions){
        lua_getglobal(lua,name);if(lua_isnil(lua,-1)){lua_pop(lua,1);lua_newtable(lua);lua_pushvalue(lua,-1);lua_setglobal(lua,name);}
        for(const auto& [method,api]:functions){lua_pushlightuserdata(lua,this);lua_pushinteger(lua,api);lua_pushcclosure(lua,dispatch,2);lua_setfield(lua,-2,method);}lua_pop(lua,1);
    }
    // Natives answered from Frame::values / Frame::memberships, added to the module tables by name.
    void generic(const char* module_name,const char* method,Api api){
        lua_getglobal(lua,module_name);if(lua_isnil(lua,-1)){lua_pop(lua,1);lua_newtable(lua);lua_pushvalue(lua,-1);lua_setglobal(lua,module_name);}
        const std::string key=std::string(module_name)+"."+method;
        lua_pushlightuserdata(lua,this);lua_pushinteger(lua,api);lua_pushstring(lua,key.c_str());lua_pushcclosure(lua,dispatch,3);lua_setfield(lua,-2,method);lua_pop(lua,1);
    }
    // A module whose every function is a host native: an __index metamethod hands out a host_call closure per name.
    static int host_index(lua_State* l){
        auto* p=static_cast<Script*>(lua_touserdata(l,lua_upvalueindex(1)));
        luaL_checkstring(l,2);
        lua_pushlightuserdata(l,p);lua_pushinteger(l,host_call);
        lua_pushvalue(l,lua_upvalueindex(2));lua_pushliteral(l,".");lua_pushvalue(l,2);lua_concat(l,3); // "Module.Function" (no C++ string: see host_call)
        lua_pushcclosure(l,dispatch,3);
        lua_pushvalue(l,2);lua_pushvalue(l,-2);lua_rawset(l,1);return 1;
    }
    void host_module(const char* name){
        lua_getglobal(lua,name);if(lua_isnil(lua,-1)){lua_pop(lua,1);lua_newtable(lua);lua_pushvalue(lua,-1);lua_setglobal(lua,name);}
        lua_newtable(lua);lua_pushlightuserdata(lua,this);lua_pushstring(lua,name);lua_pushcclosure(lua,host_index,2);lua_setfield(lua,-2,"__index");
        lua_setmetatable(lua,-2);lua_pop(lua,1);
    }
    // A deep copy of a vars value (tables up to 4 levels: the park tutorials keep lists such as catalogFilter in vars).
    static void copy_value(lua_State* l,int index,int depth){
        index=index<0?lua_gettop(l)+index+1:index;
        if(lua_type(l,index)!=LUA_TTABLE){lua_pushvalue(l,index);return;}
        if(depth>4)luaL_error(l,"mission vars nested too deeply");
        lua_newtable(l);const int out=lua_gettop(l);lua_pushnil(l);
        while(lua_next(l,index)){
            const int kind=lua_type(l,-1);
            if(kind!=LUA_TBOOLEAN&&kind!=LUA_TNUMBER&&kind!=LUA_TSTRING&&kind!=LUA_TTABLE)luaL_error(l,"mission vars hold a non-data value");
            lua_pushvalue(l,-2);copy_value(l,-2,depth+1);lua_rawset(l,out);lua_pop(l,1);
        }
    }
    // Protected transaction: the vars are copied before the call; a missing API / error must not leave partially changed vars.
    static int transaction(lua_State* l){
        auto& p=self(l);luaL_checktype(l,1,LUA_TTABLE);const int function_ref=static_cast<int>(lua_tointeger(l,2));
        copy_value(l,1,0);const int copy=lua_gettop(l);
        lua_pushvalue(l,copy);lua_setfield(l,LUA_REGISTRYINDEX,"mission.pending"); // the working copy, kept if the script errors after a world change
        lua_rawgeti(l,LUA_REGISTRYINDEX,function_ref);lua_pushvalue(l,copy);lua_call(l,1,1);
        if(!lua_isboolean(l,-1))return luaL_error(l,"objective script did not return boolean");
        lua_pushvalue(l,copy);(void)p;return 2; // result, transactional vars
    }
    Script(const Mission& m,const Objective& o,Shared* s):mission(&m),shared(s),sequence_gated(o.trigger_activation_mode==5u){
        lua=lua_newstate(allocate,this);if(!lua)throw std::runtime_error("Cannot create mission Lua state");
        lua_pushlightuserdata(lua,this);lua_setfield(lua,LUA_REGISTRYINDEX,"mission.predicate");
        lua_pushcfunction(lua,init_vars);lua_setglobal(lua,"InitVars");
        module("ObjectiveLocomotion",{{"IsInSequence",in_sequence},{"SequenceCompleted",sequence_completed},{"WentOffBoard",off_board}});
        module("ObjectiveTrigger",{{"IsInVolume",in_volume},{"EnteredVolume",entered_volume}});
        module("ObjectiveSessionMarker",{{"JustUsedSessionMarker",session_marker},{"JustSetSessionMarker",set_marker}});
        module("Tricks",{{"DidSpecificTrickGroup",group_current},{"DidSpecificTrickGroupThisFrame",group_this_frame}});
        module("Wipeout",{{"IsWipingOut",wiping_out}});
        module("Leader",{{"AddFollowIndicator",follow_add},{"RemoveFollowIndicator",follow_remove},
                         {"GetDistanceToSkater",leader_distance},{"GetDistanceToNearestAISkater",nearest_ai_distance}});
        for(const char* method:{"IsGrinding","GetLastGrindLength","GetMaxGrindLengthInSequence","GetTotalGrindLengthInSequence","GetTotalGrindLength"})generic("Grind",method,generic_value);
        for(const char* method:{"AirCompleted","GetDegreesOfSpin","GetCurrentDegreesOfSpin","GetNumBodyFlips","GetAirHeight"})generic("ObjectiveAir",method,generic_value);
        for(const char* method:{"GetSequencePoints","GetFinishedSequenceScore","GetAccumulatedPoints","IsSequenceNewlyCompletePoints"})generic("ObjectivePoints",method,generic_value);
        // ObjectivePoints.AwardSequencePointsImmediately(bool) (photo_univ_02's completion): a request to the scoring (recorded for the host;
        // the immediate award itself is not ported), never missing telemetry.
        {lua_getglobal(lua,"ObjectivePoints");lua_pushlightuserdata(lua,this);lua_pushinteger(lua,host_call);lua_pushstring(lua,"ObjectivePoints.AwardSequencePointsImmediately");lua_pushcclosure(lua,dispatch,3);lua_setfield(lua,-2,"AwardSequencePointsImmediately");lua_pop(lua,1);}
        module("ObjectivePoints",{{"GetGroupPointsRequirement",group_points}});
        module("ObjectiveInfo",{{"GetTotalNumCompletedObjectives",group_completed}});
        generic("ObjectiveInfo","NumUniqueTrickDone",generic_value);
        generic("ObjectiveGameInfo","IsOnlineGame",generic_value);
        generic("ObjectiveGameInfo","GetNumSkaters",generic_value);
        for(const char* method:{"IsManualing","IsNoseManualing","IsTailManualing","ManualDistance","ManualTime","NoseManualTime","TailManualTime"})generic("Manual",method,generic_value);
        for(const char* method:{"IsOffBoard","IsOnBoard","IsOnGround"})generic("ObjectiveLocomotion",method,generic_value);
        generic("Tricks","DidSpecificTrick",generic_member);
        generic("Tricks","DidSpecificTrickThisFrame",generic_member);
        generic("Tricks","BeganTrick",generic_member);
        generic("Tricks","BeganTrickGroup",generic_member);
        generic("ObjectiveLocomotion","IsInAir",generic_value);
        generic("Wipeout","IsWipeoutOver",generic_value);
        generic("Stance","IsFakie",generic_value);
        module("Flow",{{"GetObjectiveStatus",objective_status},{"ActivateObjective",flow_activate},
                       {"DeactivateObjective",flow_deactivate},{"ResetObjective",flow_reset}});
        module("Reset",{{"ResetAllObjectives",group_reset}});
        lua_getglobal(lua,"Flow");
        lua_newtable(lua);
        for(const auto& [name,status]:std::initializer_list<std::pair<const char*,ObjectiveStatus>>{
                {"Disabled",ObjectiveStatus::disabled},{"Enabled",ObjectiveStatus::enabled},{"Active",ObjectiveStatus::active},
                {"Complete",ObjectiveStatus::complete},{"Failed",ObjectiveStatus::failed}}){
            lua_pushinteger(lua,static_cast<lua_Integer>(status));
            lua_setfield(lua,-2,name);
        }
        lua_pushvalue(lua,-1);
        lua_setglobal(lua,"eObjectiveStatus");
        lua_setfield(lua,-2,"eObjectiveStatus");
        lua_pop(lua,1);
        {lua_getglobal(lua,"ObjectiveGameInfo");lua_pushlightuserdata(lua,this);lua_pushinteger(lua,set_fraction);lua_pushcclosure(lua,dispatch,2);lua_setfield(lua,-2,"SetFractionValue");lua_pop(lua,1);}
        // ==== career chain ==== the skate.Park / DMO natives the park missions call (film_univ_09, film_skpk_univ_01, tut_skpk_01..05):
        // answered by the host (Frame::host) by name; Grind.IsGrindingGUID too.
        for(const char* name:{"DMOs","Dmo","ObjectDropper","Terrain","WorldScripting"})host_module(name);
        // 2026-11-12 Anywhere photos: AnywherePhoto.HasUserPlacedPhotographer / GetDistanceToPhotographer and Input.IsLeft/RightBumperHeld
        // (photo_anyw_*) are answered by the host (the photographer the LB quick menu places; the pad).
        for(const char* name:{"AnywherePhoto","Input"})host_module(name);
        {lua_getglobal(lua,"Grind");lua_pushlightuserdata(lua,this);lua_pushinteger(lua,host_call);lua_pushstring(lua,"Grind.IsGrindingGUID");lua_pushcclosure(lua,dispatch,3);lua_setfield(lua,-2,"IsGrindingGUID");lua_pop(lua,1);}
        for(const char* name:{"DMOs","WorldScripting"}){lua_getglobal(lua,name);lua_pushlightuserdata(lua,this);lua_pushinteger(lua,create_guid);lua_pushcclosure(lua,dispatch,2);lua_setfield(lua,-2,"CreateGuid");lua_pop(lua,1);}
        // DMOs.InvalidTesterID() is a function in TU3's binding table (0x82323BF0 -> 0x82C649F0); the sentinel value is HOST (-1).
        {lua_getglobal(lua,"DMOs");lua_pushcfunction(lua,[](lua_State* l){lua_pushinteger(l,-1);return 1;});lua_setfield(lua,-2,"InvalidTesterID");lua_pop(lua,1);}
        // ObjectiveContextual.EEntityType: Sk8::Score::EEntityType (TU3 key enum, RECOVERED values; INFERRED to be the type these
        // natives take: DMOs.IsOverDMO(Dumpster), DMOs.IsOnDMO(Rail)).
        lua_newtable(lua);lua_newtable(lua);
        for(const auto& [name,value]:std::initializer_list<std::pair<const char*,int>>{{"Barrier",14},{"Bench",15},{"Box",16},{"Chair",17},{"Dumpster",18},{"GarbageBin",19},
                {"Keg",20},{"Mailbox",21},{"ManniePad",22},{"NewspaperBox",23},{"OilDrum",24},{"Planter",25},{"Pylon",26},{"QuarterPipe",27},{"Rail",28},{"Ramp",29},{"Table",30}}){
            lua_pushinteger(lua,value);lua_setfield(lua,-2,name);}
        lua_setfield(lua,-2,"EEntityType");lua_setglobal(lua,"ObjectiveContextual");
        const auto compile=[&](const std::string& name,const std::string& source){
            const std::string wrapper="return function(vars)\n"+source+"\nend";
            std::string error;
            if(source.empty())error="Original script source unavailable";
            else if(luaL_loadbuffer(lua,wrapper.data(),wrapper.size(),name.c_str())||lua_pcall(lua,0,1,0)){error=lua_tostring(lua,-1);lua_settop(lua,0);}
            function_refs.push_back(error.empty()?luaL_ref(lua,LUA_REGISTRYINDEX):LUA_NOREF);compile_errors.push_back(error);
        };
        compile(o.name,o.source);
        for(const auto& h:o.hints)compile(h.name,h.source);
        for(const auto& f:o.failures)compile(f.name,f.source); // after the hints: refs 1 + hints.size() + k
        lua_newtable(lua);vars_ref=luaL_ref(lua,LUA_REGISTRYINDEX);
    }
    ~Script(){if(lua)lua_close(lua);}
    void clear_vars(){luaL_unref(lua,LUA_REGISTRYINDEX,vars_ref);lua_newtable(lua);vars_ref=luaL_ref(lua,LUA_REGISTRYINDEX);} // TU3 82C75C48
    Script(const Script&)=delete;Script& operator=(const Script&)=delete;
    // Script k (0 = completion, 1.. = hints) against this tick's frame.
    PredicateResult run(std::size_t k,const std::string& name,const Frame& f,const std::set<std::uint64_t>& occupied,const std::set<std::uint64_t>& newly_entered){
        PredicateResult result;result.objective=name;result.hint=k>0;
        if(!compile_errors[k].empty()){result.error="compile: "+compile_errors[k];return result;}
        frame=&f;inside=&occupied;entered=&newly_entered;budget=100000;
        const auto effects_before=shared->effects;
        const auto flow_before=shared->flow_changes.size();
        lua_settop(lua,0);lua_pushlightuserdata(lua,this);lua_pushcclosure(lua,transaction,1);lua_rawgeti(lua,LUA_REGISTRYINDEX,vars_ref);lua_pushinteger(lua,function_refs[k]);
        lua_sethook(lua,hook,LUA_MASKCOUNT,1000);const int error=lua_pcall(lua,2,2,0);lua_sethook(lua,nullptr,0,0);
        if(error){
            shared->flow_changes.resize(flow_before);
            result.error=lua_tostring(lua,-1);
            // Missing telemetry rolls the vars back, unless the script already changed the world this call (a Terrain.Spawn before the
            // error): then its vars are kept as retail Lua would (no transaction there), so the change is not repeated every tick.
            if(shared->effects!=effects_before){lua_getfield(lua,LUA_REGISTRYINDEX,"mission.pending");
                if(lua_istable(lua,-1)){luaL_unref(lua,LUA_REGISTRYINDEX,vars_ref);vars_ref=luaL_ref(lua,LUA_REGISTRYINDEX);}else lua_pop(lua,1);}
        }
        else{result.value=lua_toboolean(lua,-2)!=0;luaL_unref(lua,LUA_REGISTRYINDEX,vars_ref);vars_ref=luaL_ref(lua,LUA_REGISTRYINDEX);}
        lua_settop(lua,0);frame=nullptr;inside=entered=nullptr;return result;
    }
};
// The predicate text with comments, blanks and semicolons removed is `return true` (optionally in a do ... end block).
bool always_true(const std::string& source){
    std::string bare;bare.reserve(source.size());
    for(std::size_t i=0;i<source.size();++i){
        if(source[i]=='-'&&i+1<source.size()&&source[i+1]=='-'){while(i<source.size()&&source[i]!='\n')++i;continue;}
        const unsigned char c=static_cast<unsigned char>(source[i]);
        if(std::isspace(c)||c==';')continue;
        bare.push_back(static_cast<char>(c));
    }
    return bare=="doreturntrueend"||bare=="returntrue";
}
struct ObjectiveGroupRuntime {
    const Mission& definition;
    Shared shared;
    std::vector<std::unique_ptr<Script>> scripts;   // per Mission::objectives entry; null when not in the group
    std::vector<ObjectiveStatus> status;
    std::vector<bool> script_disabled;
    std::vector<std::uint32_t> group;               // the objective group, in authored order
    bool authored{};
    bool evaluate{true};                            // ==== career story ==== Objectives.SetEvaluationStatus
    double points{};
    std::set<std::uint64_t> previous;
    std::optional<Point> previous_position; // the last tick's tracked point (the swept trigger overlap)
    // RECOVERED (Lua ObjectiveTrigger.EnteredVolume 0x82C65438): the volume id is looked up in the objective's own entered-volume list
    // (objective +1696, filled by cChallengeObjective::TriggerEnterMsg 0x82C74290), not the tick's enters: "entered since the
    // objective went live". Cleared when it is (re)activated / reset, and for sequence-gated (mode 5) objectives at each sequence
    // begin and after its completion (OnSequenceBegin / OnSequenceComplete reset them; INFERRED list clear).
    std::vector<std::set<std::uint64_t>> entered_since;
    // ==== career story ==== per objective, the hint that fired last tick: a hint whose predicate stays true starts its presentation
    // once, not every tick (DIY Skate Park's IsInCatalogMode hint restarted its callout / dropper filters 650 times; INFERRED edge)
    std::vector<std::string> firing_hint;
    std::vector<History> history;                   // per objective, what it saw while Active (ScoringEvents)
    std::vector<ScoringEvents::Trick> landing;      // the group's +408: the tricks completed since the last sequence end (at most 12)
    bool was_in_sequence{},was_wipeout_over{};
    std::vector<RuntimeEvent> events;
    void start_events(std::size_t i,std::string_view source,const std::vector<PresentationEvent>& list){
        for(const auto& e:list)events.push_back(RuntimeEvent{definition.objectives[i].name,std::string(source),e});
    }
    // cChallengeObjective::ResetObjective 0x82C73EB8: the entered volumes, the tricks and the last air / grind / sequence.
    void forget(std::size_t i){
        if(i>=entered_since.size())return;
        entered_since[i].clear();history[i]=History{};
    }
    // cChallengeObjective::ActivateObjective 0x82C75850 (RECOVERED): Disabled -> Active when ActivationMode is Global (0), else Enabled
    // (waiting for its trigger: mode 1 ScoringBoundary, mode 5 sequence); Enabled / Active count as activated; Complete / Failed do not.
    bool activate(std::size_t i){
        auto& s=status[i];
        if(script_disabled[i])return false;
        if(s==ObjectiveStatus::enabled||s==ObjectiveStatus::active)return true;
        if(s!=ObjectiveStatus::disabled)return false;
        const auto mode=definition.objectives[i].trigger_activation_mode.value_or(0);
        // INFERRED: mode 1 (ScoringBoundary) without a boundary volume is entered at once; the boundary-enter path (TriggerEnterMsg) is
        // not ported. Mode 5 waits for the sequence (OnSequenceBegin 0x82C6DA68).
        s=mode==5u?ObjectiveStatus::enabled:ObjectiveStatus::active;
        forget(i);
        start_events(i,"activate",definition.objectives[i].activation_events);
        return true;
    }
    // cChallengeObjectiveGroup::ActivateObjectives 0x82C6D168 (RECOVERED) on the challenge's ObjectiveFlow {type, count}.
    void activate_group(){
        const auto count=definition.flow_count>0?definition.flow_count:1u;
        if(definition.flow_type==0){for(auto i:group)activate(i);return;}
        if(definition.flow_type==2){std::uint32_t left=count;for(auto i:group){if(!left)break;activate(i);--left;}return;}
        std::uint32_t activated=0;
        for(auto i:group){
            if(activated<count){if(activate(i))++activated;}
            else if(status[i]==ObjectiveStatus::enabled||status[i]==ObjectiveStatus::active)status[i]=ObjectiveStatus::disabled;
        }
    }
    ObjectiveGroupRuntime(const Mission& m, const std::vector<std::uint32_t>& members,
                          std::uint32_t point_requirement, bool probe_without_members):definition(m){
        shared.point_requirement=point_requirement;
        shared.objective_order=&group;
        shared.objective_statuses=&status;
        status.assign(definition.objectives.size(),ObjectiveStatus::disabled);
        script_disabled.assign(definition.objectives.size(),false);
        entered_since.assign(definition.objectives.size(),{});
        firing_hint.assign(definition.objectives.size(),{});
        history.assign(definition.objectives.size(),{});
        scripts.resize(definition.objectives.size());
        for(auto i:members)if(i<definition.objectives.size()&&std::find(group.begin(),group.end(),i)==group.end())group.push_back(i);
        // No authored group (a synthetic probe, a definition the packer found no ObjectivesOwned for): every objective is evaluated,
        // as before S3MIS020; group_complete() stays false for it.
        authored=!group.empty();
        if(!authored&&probe_without_members)for(std::uint32_t i=0;i<definition.objectives.size();++i)group.push_back(i);
        for(auto i:group)scripts[i]=std::make_unique<Script>(definition,definition.objectives[i],&shared);
        activate_group();
    }
    bool complete() const {
        return authored && shared.completed_objectives==group.size();
    }
    bool force_next(){
        for(auto i:group){
            if(status[i]!=ObjectiveStatus::active&&status[i]!=ObjectiveStatus::enabled)continue;
            status[i]=ObjectiveStatus::complete;
            ++shared.completed_objectives;
            activate_group();
            return true;
        }
        return false;
    }
    // Reset the current objective group after its Lua callback has returned. cChallengeObjectiveGroup::ResetObjectives 0x82C6F430
    // (RECOVERED) also drops every objective's vars (0x82C75C48: their global table becomes nil), those of the script that called it
    // too: film_dwtn_03's scripts clear nothing themselves after a bail. The group's list of unique tricks is emptied.
    void reset_group(){
        shared.completed_objectives=0;
        shared.unique_tricks.clear();shared.pending_unique.reset();
        points=0;
        for(auto i:group){
            status[i]=ObjectiveStatus::disabled;
            script_disabled[i]=false;
            forget(i);
            scripts[i]->clear_vars();
        }
        activate_group();
    }
    // Commands run in script order after the protected callback. An explicit deactivation
    // survives automatic flow activation until the master objective activates that row again.
    bool apply_flow_changes(){
        bool reset=false;
        for(const auto& [command, i]:shared.flow_changes){
            if(command==group_reset){reset_group();reset=true;continue;}
            if(command==flow_deactivate){
                if(status[i]==ObjectiveStatus::active||status[i]==ObjectiveStatus::enabled)status[i]=ObjectiveStatus::disabled;
                script_disabled[i]=true;
                continue;
            }
            script_disabled[i]=false;
            if(command==flow_reset){
                if(status[i]==ObjectiveStatus::complete)--shared.completed_objectives;
                status[i]=ObjectiveStatus::disabled;
                forget(i);
                activate_group();
            }else activate(i);
        }
        shared.flow_changes.clear();
        return reset;
    }
    // A line that ends as the next one runs on is two lines: the next tick is a begin again.
    void track_sequence(const Frame& frame){
        if(frame.in_sequence.has_value())was_in_sequence=*frame.in_sequence&&!frame.sequence_completed.value_or(false);
    }
    // OnTrickComplete 0x82C72160 and OnSequenceComplete 0x82C6DBEC (RECOVERED): a landed sequence brings the first of its tricks that is in
    // the challenge's unique trick group and not in the list yet; the next landed sequence replaces it when no script took it.
    void track_unique_tricks(const ScoringEvents& e,bool sequence_ended,bool landed){
        if(!definition.unique_trick_group)return;
        for(const auto& t:e.tricks)if(landing.size()<12)landing.push_back(t);
        if(landed){
            shared.pending_unique.reset();
            for(const auto& t:landing){
                const bool counts=std::any_of(t.groups.begin(),t.groups.end(),[&](const auto& g){return assets::attrib_hash64(g)==definition.unique_trick_group;});
                if(!counts||shared.unique_tricks.size()>=32||std::find(shared.unique_tricks.begin(),shared.unique_tricks.end(),t.name)!=shared.unique_tricks.end())continue;
                shared.pending_unique=t.name;break;
            }
        }
        if(sequence_ended)landing.clear();
    }
    std::vector<PredicateResult> update(const Frame&);
};
std::vector<PredicateResult> ObjectiveGroupRuntime::update(const Frame& frame){
    auto& im=*this;
    std::set<std::uint64_t> inside,entered;
    // PROVISIONAL skater trigger body: 0.3 m radius, 0.5 m under to 1.5 m over the tracked body point, swept from the last tick
    // (a teleport-sized jump is not swept). The native overlap is the physics trigger's (TriggerEnterMsg 0x82C74290).
    const Point from=[&]{if(!im.previous_position)return frame.position;const auto& p=*im.previous_position;
        const float d0=p[0]-frame.position[0],d1=p[1]-frame.position[1],d2=p[2]-frame.position[2];return d0*d0+d1*d1+d2*d2>4.f*4.f?frame.position:p;}();
    for(const auto& v:im.definition.volumes)if(v.supported&&v.overlaps(from,frame.position,0.3f,0.5f,1.5f)){inside.insert(v.id);if(!im.previous.contains(v.id))entered.insert(v.id);}
    im.previous_position=frame.position;
    const bool sequence=frame.in_sequence.value_or(false)||frame.sequence_completed.value_or(false);
    const bool landed=frame.sequence_completed.value_or(false)&&!frame.wiping_out.value_or(false),line_was_open=im.was_in_sequence;
    if (sequence && !im.was_in_sequence) {
        // OnSequenceBegin 82C6DB2C activates enabled mode-5 objectives and
        // GetAllCurrentlyCollidingTriggers 82C75960 seeds their entered list.
        for (const auto i : im.group) {
            im.history[i].sequence_begin();
            if (im.status[i] == ObjectiveStatus::enabled && im.definition.objectives[i].trigger_activation_mode == 5u) {
                im.status[i] = ObjectiveStatus::active;
                im.entered_since[i] = inside;
            }
        }
    }
    im.track_sequence(frame);
    // OnSequenceComplete 82C6DB50 puts the mode-5 objectives back to Enabled: after their evaluation, or without one when the line
    // was bailed.
    const auto sequence_over=[&]{
        for(auto i:im.group)if(im.definition.objectives[i].trigger_activation_mode==5u){
            if(im.status[i]==ObjectiveStatus::active)im.status[i]=ObjectiveStatus::enabled;
            im.entered_since[i].clear();im.history[i].tricks.clear();
        }
    };
    if(!sequence)sequence_over();
    // The objectives evaluated this tick: the Active ones. Snapshot first: one activated by a completion this tick is evaluated
    // from the next tick.
    const auto is_live=[&](std::size_t i){return im.status[i]==ObjectiveStatus::active;};
    std::vector<std::size_t> live;
    for(auto i:im.group)if(is_live(i))live.push_back(i);
    std::vector<PredicateResult> results;
    for(auto i:im.group)if(std::find(live.begin(),live.end(),i)==live.end()){PredicateResult r;r.objective=im.definition.objectives[i].name;results.push_back(std::move(r));}
    for(auto i:live){
        im.entered_since[i].insert(entered.begin(),entered.end());
        if(frame.scoring)im.history[i].add(*frame.scoring);
        im.scripts[i]->history=frame.scoring?&im.history[i]:nullptr;
    }
    if(frame.scoring)im.track_unique_tricks(*frame.scoring,(sequence||line_was_open)&&!im.was_in_sequence,landed);
    const auto finished_score=frame.values.find("ObjectivePoints.GetFinishedSequenceScore");
    bool banked_this_tick=false,not_enough_reported=false,stopped=false,completed_one=false;
    std::set<std::size_t> ran;
    // cChallengeObjectiveGroup::EvaluateCompletionObjetive 0x82C6E4B0: the Active objectives whose evaluation triggers match the message.
    const auto run_matching=[&](std::uint32_t trigger){for(auto i:live){
        if(!is_live(i))continue;
        const auto& objective=im.definition.objectives[i];auto& script=*im.scripts[i];
        const auto triggers=objective.evaluation_triggers.value_or(0)?*objective.evaluation_triggers:Objective::every_tick;
        if(!(triggers&trigger))continue;
        ran.insert(i);
        const auto& entered_list=im.entered_since[i];
        // ExecuteHintObjectives 0x82C755B8: in order, the first hint returning true starts its presentation group, the rest wait.
        const auto hints=[&]{
            bool any=false;
            for(std::size_t h=0;h<objective.hints.size();++h){
                auto r=script.run(h+1,objective.hints[h].name,frame,inside,entered_list);
                const bool fired=r.error.empty()&&r.value.value_or(false);
                results.push_back(std::move(r));
                if(fired){any=true;
                    if(im.firing_hint[i]!=objective.hints[h].name||!(triggers&Objective::every_tick)){im.firing_hint[i]=objective.hints[h].name;im.start_events(i,objective.hints[h].name,objective.hints[h].events);}
                    break;}
            }
            if(!any)im.firing_hint[i].clear();
        };
        // EvaluateFailureObjectives 0x82C75490: the first failure handler returning true fails the objective (objectivefailed).
        const auto failures=[&]()->bool{
            for(std::size_t k=0;k<objective.failures.size();++k){
                auto r=script.run(1+objective.hints.size()+k,objective.failures[k].name,frame,inside,entered_list);
                const bool failed=r.error.empty()&&r.value.value_or(false);r.hint=true;results.push_back(std::move(r));
                if(failed&&im.authored){im.status[i]=ObjectiveStatus::failed;
                    im.start_events(i,objective.failures[k].name,objective.failures[k].events);
                    im.events.push_back(RuntimeEvent{objective.name,objective.failures[k].name,PresentationEvent{kObjectiveFailedEvent,"",objective.failures[k].text}});return true;}
            }
            return false;};
        // DoFullCompletionTest 0x82C752A8: B053106604767956 == 1 runs the hints and failures before the completion predicate (a failure
        // then skips it), else after it while the objective is still incomplete.
        if(objective.hints_first){
            hints();
            const bool failed=failures();
            if(im.apply_flow_changes()){stopped=true;break;}
            if(failed||!is_live(i))continue;
        }
        auto r=script.run(0,objective.name,frame,inside,entered_list);
        // ==== career story ==== a predicate that is only `return true` (1up_sequence_anywhere: "a landed sequence, anywhere").
        // TU3 does not poll: EvaluateCompletionObjetive 0x82C6E4B0 runs on an evaluation trigger, for these the SequenceComplete
        // pass of OnSequenceComplete 0x82C6DB50. Polled every tick it would complete at once and again after every reset, so here
        // it counts on the tick a sequence is landed, in the challenges whose graph groups the list itself (INFERRED: the objective's own trigger set is not read from the data).
        const bool done=r.error.empty()&&r.value.value_or(false)&&
            (!(im.definition.graph_group&&always_true(objective.source))||(frame.sequence_completed.value_or(false)&&!frame.wiping_out.value_or(false)));
        results.push_back(std::move(r));
        if(im.apply_flow_changes()){stopped=true;break;}
        if(!is_live(i))continue;
        if(done&&im.authored){
            // TU3 82C6DB50 -> 82C6F2B8 asks each objective's points script on a finished sequence. RECOVERED for Own the Spot, whose
            // points scripts are all IsSequenceNewlyCompletePoints (82C652A0); INFERRED for the other score challenges.
            // Only bank a landed score when this group's predicate qualifies.
            if(!banked_this_tick&&frame.sequence_completed.value_or(false)&&finished_score!=frame.values.end()){
                im.points+=finished_score->second;
                banked_this_tick=true;
            }
            const bool last=im.shared.completed_objectives+1==im.group.size();
            // ==== career story ==== a banked score that does not reach the requirement: didnotgetenoughpoints (once per banked sequence)
            if(last&&banked_this_tick&&!not_enough_reported&&im.points<im.shared.point_requirement){
                not_enough_reported=true;
                im.events.push_back(RuntimeEvent{objective.name,std::string(),PresentationEvent{kNotEnoughPointsEvent,std::string(),std::string()}});
            }
            if(!last||im.points>=im.shared.point_requirement){
                im.status[i]=ObjectiveStatus::complete;
                ++im.shared.completed_objectives;
                completed_one=true;
                im.activate_group(); // OnObjectiveCompleted 0x82C6F7D8 -> ActivateObjectives
            }
        }else if(!done&&!objective.hints_first){
            hints();failures();
            if(im.apply_flow_changes()){stopped=true;break;}
        }
    }};
    // One pass per message, then one more for "another objective completed" when it completed something (0x82C6DD30, 0x82C6F998).
    // INFERRED order within a tick: the update's own pass first, the sequence's end last but for the wipeout's.
    const auto message=[&](std::uint32_t bit){
        if(stopped)return;
        completed_one=false;run_matching(bit);
        if(completed_one&&!stopped)run_matching(Objective::on_completion);
    };
    message(Objective::every_tick);
    if(frame.wiping_out.value_or(false))message(Objective::in_wipeout);
    if(!entered.empty())message(Objective::on_volume);
    if(frame.used_session_marker.value_or(false)||frame.set_session_marker.value_or(false))message(Objective::on_marker);
    if(frame.scoring&&frame.scoring->board_change)message(Objective::on_board_change);
    if(frame.scoring&&frame.scoring->air)message(Objective::on_air);
    if(frame.scoring&&frame.scoring->grind_length)message(Objective::on_grind);
    if(landed)message(Objective::on_sequence); // never after a bail (0x82C6DB50, message +40 / +41)
    if(frame.wiping_out.has_value()){
        const auto over=frame.values.find("Wipeout.IsWipeoutOver");
        const bool now=over!=frame.values.end()&&over->second!=0.0;
        if(now&&!im.was_wipeout_over)message(Objective::on_wipeout_over);
        im.was_wipeout_over=now;
    }
    for(auto i:live)if(!ran.contains(i)){PredicateResult r;r.objective=im.definition.objectives[i].name;results.push_back(std::move(r));}
    if(frame.sequence_completed.value_or(false))sequence_over();
    im.previous=std::move(inside);return results;
}
} // namespace

struct ObjectiveRuntime::Impl {
    Mission definition;
    ObjectiveGroupRuntime owned;
    std::vector<std::unique_ptr<ObjectiveGroupRuntime>> killed_it;

    explicit Impl(const Mission& mission)
        :definition(mission),owned(definition,definition.owned_objectives,definition.owned_point_requirement,true){
        for(const auto& group:definition.killed_it_groups){
            if(group.objectives.empty())continue;
            killed_it.push_back(std::make_unique<ObjectiveGroupRuntime>(definition,group.objectives,group.point_requirement,false));
        }
    }
};
ObjectiveRuntime::ObjectiveRuntime(const Mission& m):impl_(std::make_unique<Impl>(m)){}
ObjectiveRuntime::~ObjectiveRuntime()=default;
ObjectiveRuntime::ObjectiveRuntime(ObjectiveRuntime&&) noexcept=default;
ObjectiveRuntime& ObjectiveRuntime::operator=(ObjectiveRuntime&&) noexcept=default;
const Mission& ObjectiveRuntime::mission()const{return impl_->definition;}
std::optional<int> ObjectiveRuntime::follow_indicator()const{return impl_->owned.shared.follow_indicator;}
std::optional<int> ObjectiveRuntime::fraction_value()const{return impl_->owned.shared.fraction;}
ObjectiveStatus ObjectiveRuntime::status(std::size_t objective,bool killed_it)const{
    if(killed_it&&impl_->killed_it.empty())return ObjectiveStatus::disabled;
    const auto& status=killed_it?impl_->killed_it.front()->status:impl_->owned.status;
    return objective<status.size()?status[objective]:ObjectiveStatus::disabled;
}
bool ObjectiveRuntime::group_complete()const{return impl_->owned.complete();}
bool ObjectiveRuntime::killed_it_complete()const{
    return std::any_of(impl_->killed_it.begin(),impl_->killed_it.end(),[](const auto& group){return group->complete();});
}
std::vector<RuntimeEvent> ObjectiveRuntime::take_events(){
    // The Owned group drives the current objective card and failure route. An alternative Kill It objective failing
    // does not fail the entire challenge. Retail replay-specific visibility is still pending.
    for(const auto& group:impl_->killed_it)group->events.clear();
    return std::exchange(impl_->owned.events,{});
}
std::vector<std::pair<std::string,std::vector<NativeValue>>> ObjectiveRuntime::take_requests(){
    auto requests=std::exchange(impl_->owned.shared.requests,{});
    for(const auto& group:impl_->killed_it){
        auto more=std::exchange(group->shared.requests,{});
        for(auto& request:more)requests.push_back(std::move(request));
    }
    return requests;
}
bool ObjectiveRuntime::force_next(bool killed_it){
    if(!killed_it)return impl_->owned.force_next();
    if(impl_->killed_it.empty())return false;
    return impl_->killed_it.front()->force_next();
}
void ObjectiveRuntime::reset_objective(std::size_t objective){
    auto& group=impl_->owned;
    if(objective>=group.status.size())return;
    if(group.status[objective]==ObjectiveStatus::complete)--group.shared.completed_objectives;
    group.status[objective]=ObjectiveStatus::disabled;
    group.forget(objective);
    group.activate_group();
}
void ObjectiveRuntime::reset(){impl_=std::make_unique<Impl>(impl_->definition);}
// ==== career story ==== group-level access (runtime.hpp)
namespace {
ObjectiveGroupRuntime* group_at(ObjectiveGroupRuntime& owned,std::vector<std::unique_ptr<ObjectiveGroupRuntime>>& killed_it,std::size_t group){
    if(group==0)return &owned;
    return group-1<killed_it.size()?killed_it[group-1].get():nullptr;
}
}
std::size_t ObjectiveRuntime::group_count()const{return 1+impl_->killed_it.size();}
const std::vector<std::uint32_t>& ObjectiveRuntime::group_objectives(std::size_t group)const{
    static const std::vector<std::uint32_t> none;
    const auto* g=group_at(impl_->owned,impl_->killed_it,group);
    return g?g->group:none;
}
ObjectiveStatus ObjectiveRuntime::group_status(std::size_t group,std::size_t objective)const{
    const auto* g=group_at(impl_->owned,impl_->killed_it,group);
    return g&&objective<g->status.size()?g->status[objective]:ObjectiveStatus::disabled;
}
void ObjectiveRuntime::set_group_status(std::size_t group,std::size_t objective,ObjectiveStatus status){
    auto* g=group_at(impl_->owned,impl_->killed_it,group);
    if(!g||objective>=g->status.size()||g->status[objective]==status)return;
    if(g->status[objective]==ObjectiveStatus::complete&&g->shared.completed_objectives)--g->shared.completed_objectives;
    g->status[objective]=status;
    if(status==ObjectiveStatus::complete){++g->shared.completed_objectives;g->activate_group();} // OnObjectiveCompleted 0x82C6F7D8
}
void ObjectiveRuntime::reset_group(std::size_t group){if(auto* g=group_at(impl_->owned,impl_->killed_it,group))g->reset_group();}
void ObjectiveRuntime::set_group_evaluation(std::size_t group,bool on){if(auto* g=group_at(impl_->owned,impl_->killed_it,group))g->evaluate=on;}
double ObjectiveRuntime::group_points(std::size_t group)const{const auto* g=group_at(impl_->owned,impl_->killed_it,group);return g?g->points:0.0;}
void ObjectiveRuntime::add_group_points(std::size_t group,double points){if(auto* g=group_at(impl_->owned,impl_->killed_it,group))g->points+=points;}
void ObjectiveRuntime::set_group_point_requirement(std::size_t group,std::uint32_t points){if(auto* g=group_at(impl_->owned,impl_->killed_it,group))g->shared.point_requirement=points;}
std::vector<RuntimeEvent> ObjectiveRuntime::take_group_events(std::size_t group){
    auto* g=group_at(impl_->owned,impl_->killed_it,group);
    return g?std::exchange(g->events,{}):std::vector<RuntimeEvent>{};
}
std::size_t ObjectiveRuntime::add_last_unique_trick(std::size_t group){
    auto* g=group_at(impl_->owned,impl_->killed_it,group);
    if(!g)return 0;
    if(auto pending=std::exchange(g->shared.pending_unique,{}))g->shared.unique_tricks.push_back(std::move(*pending));
    return g->shared.unique_tricks.size();
}
std::vector<std::string> ObjectiveRuntime::unique_tricks(std::size_t group)const{
    const auto* g=group_at(impl_->owned,impl_->killed_it,group);
    return g?g->shared.unique_tricks:std::vector<std::string>{};
}
std::vector<PredicateResult> ObjectiveRuntime::update(const Frame& frame){
    for(float coordinate:frame.position)if(!std::isfinite(coordinate))throw std::invalid_argument("Nonfinite mission position telemetry");
    std::vector<PredicateResult> results;
    // RECOVERED 82C71E28 / 82C71E80: OnSequenceBegin / OnSequenceComplete are skipped while evaluation is off (group +68), so a line
    // begun then never activates a mode-5 objective (Own the Spot: outside the area, during a bail, just after a low line).
    if(impl_->owned.evaluate)results=impl_->owned.update(frame);else impl_->owned.track_sequence(frame);
    for(const auto& group:impl_->killed_it){
        if(!group->evaluate){group->track_sequence(frame);continue;}
        auto more=group->update(frame);
        for(auto& result:more)results.push_back(std::move(result));
    }
    return results;
}
} // namespace skate3::missions
