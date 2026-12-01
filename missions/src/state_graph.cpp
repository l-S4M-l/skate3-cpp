// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/state_graph.hpp"
#include "skate3/missions/lua_chunk.hpp"
extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
#include <stdexcept>

namespace skate3::missions {

const StateDef* GraphDef::state(std::string_view wanted) const {
    for (const auto& s : states)
        if (s.name == wanted) return &s;
    return nullptr;
}

ChallengeLua::ChallengeLua() : state_(luaL_newstate()) {
    if (!state_) throw std::runtime_error("Lua: out of memory");
    // The libraries the retail bytecode uses (string / table / math members and the base print / assert): no io, os, package.
    static const luaL_Reg libraries[] = {{"", luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}};
    for (const auto& library : libraries) {
        lua_pushcfunction(state_, library.func);
        lua_pushstring(state_, library.name);
        lua_call(state_, 1, 0);
    }
    // No file access from scripts.
    for (const char* name : {"dofile", "loadfile", "load", "loadstring"}) {
        lua_pushnil(state_);
        lua_setglobal(state_, name);
    }
}

ChallengeLua::~ChallengeLua() {
    if (state_) lua_close(state_);
}

void ChallengeLua::run_retail_chunk(std::span<const std::uint8_t> retail, std::string_view name) {
    const auto chunk = host_chunk(retail);
    const std::string label(name);
    if (luaL_loadbuffer(state_, reinterpret_cast<const char*>(chunk.data()), chunk.size(), label.c_str()) != 0 || lua_pcall(state_, 0, 0, 0) != 0) {
        std::string message = lua_tostring(state_, -1) ? lua_tostring(state_, -1) : "unknown Lua error";
        lua_pop(state_, 1);
        throw std::runtime_error("Lua chunk " + label + ": " + message);
    }
}

std::string ChallengeLua::check_retail_chunk(std::span<const std::uint8_t> retail, std::string_view name) {
    std::vector<std::uint8_t> chunk;
    try {
        chunk = host_chunk(retail);
    } catch (const std::exception& error) {
        return error.what();
    }
    const std::string label(name);
    std::string result;
    if (luaL_loadbuffer(state_, reinterpret_cast<const char*>(chunk.data()), chunk.size(), label.c_str()) != 0)
        result = lua_tostring(state_, -1) ? lua_tostring(state_, -1) : "unknown Lua error";
    lua_pop(state_, 1);
    return result;
}

std::string ChallengeLua::check_source(std::string_view source, std::string_view name) {
    const std::string label(name);
    std::string result;
    if (luaL_loadbuffer(state_, source.data(), source.size(), label.c_str()) != 0)
        result = lua_tostring(state_, -1) ? lua_tostring(state_, -1) : "unknown Lua error";
    lua_pop(state_, 1);
    return result;
}

bool ChallengeLua::has_global_function(std::string_view name) const {
    lua_getglobal(state_, std::string(name).c_str());
    const bool yes = lua_isfunction(state_, -1);
    lua_pop(state_, 1);
    return yes;
}

} // namespace skate3::missions
