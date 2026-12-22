// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/world_script.hpp"
#include "skate3/missions/lua_chunk.hpp"
#include <new>
#include <stdexcept>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

namespace skate3::missions {

WorldScript::WorldScript(std::size_t splines) : lua_(luaL_newstate()) {
    if (!lua_) throw std::bad_alloc();
    luaL_openlibs(lua_);
    lua_newtable(lua_);
    shared_ref_ = luaL_ref(lua_, LUA_REGISTRYINDEX);
    const auto bind = [&](const char* module, std::initializer_list<const char*> names) {
        if (module) lua_newtable(lua_);
        for (const char* name : names) {
            const std::string full = module ? std::string(module) + "." + name : std::string(name);
            lua_pushlightuserdata(lua_, this);
            lua_pushstring(lua_, full.c_str());
            lua_pushcclosure(lua_, native, 2);
            if (module) lua_setfield(lua_, -2, name);
            else lua_setglobal(lua_, name);
        }
        if (module) lua_setglobal(lua_, module);
    };
    bind(nullptr, {"ChangeState"});
    bind("Location", {"GetTransform"});
    bind("Spline", {"GetTransform"});
    bind("Pedestrian", {"Spawn", "Unspawn", "ShowVI", "GetAvailableModel"});
    bind("Vehicle", {"Spawn", "Unspawn"});
    lua_newtable(lua_); // self.Model.Spline
    lua_newtable(lua_);
    lua_newtable(lua_);
    for (std::size_t i = 1; i <= splines; ++i) {
        lua_pushstring(lua_, ("spline:" + std::to_string(i)).c_str());
        lua_rawseti(lua_, -2, static_cast<int>(i));
    }
    lua_setfield(lua_, -2, "Spline");
    lua_setfield(lua_, -2, "Model");
    lua_setglobal(lua_, "self");
}

WorldScript::~WorldScript() { lua_close(lua_); }

int WorldScript::native(lua_State* l) {
    return call(l, *static_cast<WorldScript*>(lua_touserdata(l, lua_upvalueindex(1))), lua_tostring(l, lua_upvalueindex(2)));
}

// Raises no Lua error: a longjmp must not cross these frames (missions/src/objective_runtime.cpp, host_call_impl).
int WorldScript::call(lua_State* l, WorldScript& self, const char* name) try {
    const std::string_view api = name;
    const auto text = [&](int i) { const char* s = lua_type(l, i) == LUA_TSTRING ? lua_tostring(l, i) : nullptr; return std::string(s ? s : ""); };
    const Host& host = *self.host_;
    if (api == "Location.GetTransform" || api == "Spline.GetTransform") { lua_pushvalue(l, 1); return 1; } // the place's own token
    if (api == "Pedestrian.GetAvailableModel") {
        const auto model = host.available_model ? host.available_model() : std::string();
        if (model.empty()) lua_pushnil(l);
        else lua_pushstring(l, model.c_str());
        return 1;
    }
    if (api == "Pedestrian.Spawn") {
        const auto model = text(1);
        const int handle = host.spawn && !model.empty() ? host.spawn(model, text(2)) : 0;
        if (handle > 0) lua_pushinteger(l, handle);
        else lua_pushnil(l);
        return 1;
    }
    if (api == "Pedestrian.Unspawn") {
        if (host.unspawn && lua_isnumber(l, 1)) host.unspawn(static_cast<int>(lua_tointeger(l, 1)));
        return 0;
    }
    if (api == "Pedestrian.ShowVI") {
        if (host.show_arrow && lua_isnumber(l, 1)) host.show_arrow(static_cast<int>(lua_tointeger(l, 1)), text(2), static_cast<float>(lua_tonumber(l, 4)));
        return 0;
    }
    if (api == "Vehicle.Spawn") { lua_pushnil(l); return 1; } // hom_dwtn_09 asks for "suv01"; livingworld.big only has suv_01 / suv_02
    return 0; // ChangeState (the handler is run directly), Vehicle.Unspawn
} catch (...) {
    return 0;
}

std::string WorldScript::run(std::span<const std::uint8_t> retail_chunk, const Host& host) {
    host_ = &host;
    std::string error;
    try {
        const auto chunk = host_chunk(retail_chunk);
        const auto info = chunk_info(retail_chunk);
        if (info.global.empty() || luaL_loadbuffer(lua_, reinterpret_cast<const char*>(chunk.data()), chunk.size(), "world script") || lua_pcall(lua_, 0, 0, 0)) {
            error = info.global.empty() ? "not a handler chunk" : lua_tostring(lua_, -1);
        } else {
            lua_getglobal(lua_, info.global.c_str());
            lua_getglobal(lua_, "self");
            lua_newtable(lua_); // message
            lua_newtable(lua_); // vars
            lua_rawgeti(lua_, LUA_REGISTRYINDEX, shared_ref_);
            lua_newtable(lua_); // globalvars
            if (lua_pcall(lua_, 5, 0, 0)) error = lua_tostring(lua_, -1);
        }
    } catch (const std::exception& e) { error = e.what(); }
    lua_settop(lua_, 0);
    host_ = nullptr;
    return error;
}

std::map<std::string, double> WorldScript::shared() const {
    std::map<std::string, double> out;
    lua_rawgeti(lua_, LUA_REGISTRYINDEX, shared_ref_);
    for (lua_pushnil(lua_); lua_next(lua_, -2); lua_pop(lua_, 1)) {
        if (lua_type(lua_, -2) != LUA_TSTRING) continue;
        const std::string name = lua_tostring(lua_, -2);
        if (lua_isnumber(lua_, -1)) out[name] = lua_tonumber(lua_, -1);
        else if (lua_istable(lua_, -1))
            for (int i = 1, n = static_cast<int>(lua_objlen(lua_, -1)); i <= n; ++i) {
                lua_rawgeti(lua_, -1, i);
                if (lua_isnumber(lua_, -1)) out[name + "." + std::to_string(i)] = lua_tonumber(lua_, -1);
                lua_pop(lua_, 1);
            }
    }
    lua_settop(lua_, 0);
    return out;
}

} // namespace skate3::missions
