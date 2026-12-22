// SPDX-License-Identifier: GPL-3.0-only
// ==== Hall of Meat ==== a world script instance (Sk8 world scripting): the retail handlers of a scripted spot that spawn its
// people, run on their own Lua state so their shared variables outlive the handler. RECOVERED: the handlers are
// `function h_<key>(self, message, vars, sharedvars, globalvars)` chunks (db.big skatercollections, class 9BBB506A777245F5,
// worldscripting_stategraph/<graph>/oncommand_<command>/execute/stateenter); a challenge's objective scripts read the shared
// variables with WorldScripting.GetSharedVars (82D03FF0). research/HOM_BAIL_VISUALS.md "World scripts".
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct lua_State;

namespace skate3::missions {

class WorldScript {
public:
    // The game's side. A `place` is a locator's name, or "spline:N" (the start of Model.Spline[N], 1-based). Handles are > 0;
    // spawn returns 0 when the model is not there (Pedestrian.Spawn 828A96C8 -> 828A57B8 returns null then).
    struct Host {
        std::function<int(const std::string& model, const std::string& place)> spawn;
        std::function<void(int handle)> unspawn;
        std::function<std::string()> available_model; // Pedestrian.GetAvailableModel 828A9CF8: one of the loaded models
        std::function<void(int handle, const std::string& shape, float height)> show_arrow; // Pedestrian.ShowVI 828A97A8 (its colour: blue or default, both the blue)
    };
    explicit WorldScript(std::size_t splines); // how many splines self.Model.Spline holds
    ~WorldScript();
    WorldScript(const WorldScript&) = delete;
    WorldScript& operator=(const WorldScript&) = delete;

    // Runs one retail handler chunk; the error text, empty when it ran through.
    // shortcut: no timers, moving splines or vehicles (hom_dwtn_05's traffic, the skate school): only what the two Hall of Meat
    // spots whose people are objectives use; add AttachVehicle / Start / AddDistanceEvent here when those are wanted.
    std::string run(std::span<const std::uint8_t> retail_chunk, const Host& host);
    // The shared variables: numbers by name, a table's items as "name.index".
    std::map<std::string, double> shared() const;

private:
    lua_State* lua_{};
    int shared_ref_{};
    const Host* host_{};
    static int native(lua_State* l);
    static int call(lua_State* l, WorldScript& self, const char* name);
};

} // namespace skate3::missions
