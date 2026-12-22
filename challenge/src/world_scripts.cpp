// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/challenge/world_scripts.hpp"
#include "skate3/challenge/progression.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <utility>
extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace skate3::challenge {
namespace {
constexpr std::string_view kBank = "data/db/skatercollections"; // the world scripts' graphs and the props they name
constexpr std::array<float, 16> kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

void read_numbers(lua_State* L, const std::string& prefix, std::map<std::string, double>& out) {
    for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1)) {
        std::string name = prefix;
        if (lua_type(L, -2) == LUA_TSTRING) name += lua_tostring(L, -2);
        else if (lua_type(L, -2) == LUA_TNUMBER) name += std::to_string(static_cast<long long>(lua_tonumber(L, -2)));
        else continue;
        if (lua_type(L, -1) == LUA_TNUMBER) out[name] = lua_tonumber(L, -1);
        else if (lua_istable(L, -1) && prefix.empty()) {
            out[name + "."] = 0; // (also an empty one is there)
            read_numbers(L, name + ".", out);
        }
    }
}
} // namespace

WorldScripts::WorldScripts(Runtime& runtime, const assets::ChallengeDb& db) : runtime_(runtime), db_(db) {
    runtime.bind("Location", "GetTransform", [this](Call& call) { // 828A9D80: the location manager's default place for an unknown name
        const auto* found = mission_ ? catalog_->locator(*mission_, call.string(1)) : nullptr;
        return call.push(keep(found ? found->matrix : kIdentity));
    });
    // shortcut: always the spline's start (0 percent), all that hom_indu_02 asks for; read the whole spline once hom_dwtn_05's cars run.
    runtime.bind("Spline", "GetTransform", [this](Call& call) {
        const auto id = call.u64(1);
        if (const auto* s = current(); s && id)
            for (const auto& [spline, start] : s->record->splines)
                if (spline == *id) return call.push(keep(start));
        return call.push(keep(kIdentity));
    });
    runtime.bind("Dmo", "Spawn", [this](Call& call) { // 828A65F0: the handle of a prop that could not be spawned is 0 here
        auto* s = current();
        const auto* at = place(call.pointer(2));
        std::uint32_t serial = 0;
        if (s && at && spawn_prop)
            if (const auto model = db_.find(kBank, "dmo_models", call.string(1)))
                if (const auto* asset = db_.field(model, 0x73061AB91FDAE615ull); asset && !asset->array && asset->raw.size() >= 8) { // AssetID
                    std::uint64_t id = 0;
                    for (std::size_t i = 0; i < 8; ++i) id = id << 8 | asset->raw[i];
                    serial = spawn_prop(id, *at);
                }
        if (serial) s->props.push_back(serial);
        return call.push(static_cast<float>(serial));
    });
    runtime.bind("Dmo", "Unspawn", [this](Call& call) {
        const auto serial = static_cast<std::uint32_t>(call.integer(1));
        if (auto* s = current(); s && std::erase(s->props, serial) && remove_prop) remove_prop(serial);
        return 0;
    });
    runtime.bind("Pedestrian", "GetAvailableModel", [this](Call& call) { // 828A60E0: nil when no model is loaded
        const auto model = person_model ? person_model() : std::string{};
        return model.empty() ? 0 : call.push(model);
    });
    runtime.bind("Pedestrian", "Spawn", [this](Call& call) { // 828A57B8: 0 when it fails
        auto* s = current();
        const auto* at = place(call.pointer(2));
        const auto person = s && at && spawn_person ? spawn_person(call.string(1), *at) : 0u;
        if (person) s->people.push_back(person);
        return call.push(static_cast<float>(person));
    });
    runtime.bind("Pedestrian", "Unspawn", [this](Call& call) {
        const auto person = static_cast<std::uint32_t>(call.integer(1));
        indicators_.erase(person);
        if (auto* s = current(); s && std::erase(s->people, person) && remove_person) remove_person(person);
        return 0;
    });
    runtime.bind("Pedestrian", "ShowVI", [this](Call& call) { // 828A5BA0: nothing for somebody the script did not put there
        const auto person = static_cast<std::uint32_t>(call.integer(1));
        if (const auto* s = current(); s && std::find(s->people.begin(), s->people.end(), person) != s->people.end())
            indicators_[person] = {assets::attrib_hash64(call.string(2)), assets::attrib_hash64(call.string(3)), call.number(4)};
        return 0;
    });
    runtime.bind("Pedestrian", "HideVI", [this](Call& call) {
        indicators_.erase(static_cast<std::uint32_t>(call.integer(1)));
        return 0;
    });
}

std::vector<std::array<float, 16>> WorldScripts::people(const assets::ChallengeDb& db, const missions::Catalog& catalog, const missions::Mission& mission) {
    std::vector<std::array<float, 16>> out;
    if (mission.world_scripts.empty()) return out;
    Runtime runtime(db);
    WorldScripts scripts(runtime, db);
    scripts.spawn_person = [&](const std::string&, const std::array<float, 16>& at) {
        out.push_back(at);
        return static_cast<std::uint32_t>(out.size());
    };
    scripts.begin(catalog, mission);
    for (const auto& script : mission.world_scripts) scripts.command(script.id, "start");
    for (int i = 0; i < 4; ++i) runtime.update();
    return out;
}

void WorldScripts::begin(const missions::Catalog& catalog, const missions::Mission& mission) {
    end();
    catalog_ = &catalog;
    mission_ = &mission;
    for (const auto& record : mission.world_scripts) {
        char table[64];
        std::snprintf(table, sizeof table, "SharedVarsTable_0x%016llx", static_cast<unsigned long long>(record.id));
        auto& s = instances_[record.id];
        s.record = &record;
        s.table = table;
    }
}

void WorldScripts::end() {
    for (auto& [id, s] : instances_) {
        leave(s);
        for (const auto& [word, graph] : s.graphs) runtime_.remove_graph(graph);
        lua_pushnil(runtime_.lua());
        lua_setfield(runtime_.lua(), LUA_REGISTRYINDEX, s.table.c_str());
    }
    instances_.clear();
    places_.clear();
    catalog_ = nullptr;
    mission_ = nullptr;
}

void WorldScripts::command(std::uint64_t script, std::string_view word) {
    const auto it = instances_.find(script);
    if (it == instances_.end()) return;
    auto& s = it->second;
    std::string low(word);
    for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto hash = Progression::fnv1_32(low);
    const auto key = s.record->commands.find(hash);
    if (key == s.record->commands.end()) return;
    auto& graph = s.graphs[hash];
    if (!graph) {
        graph = runtime_.add_graph(db_.find(kBank, assets::attrib_hash64("worldscripting_stategraph"), key->second), script ^ key->second);
        if (!graph) return;
        graph->shared = s.table;
        graph->push_self = [record = s.record](Call& call) { // self.Model.Spline
            auto* L = call.lua();
            lua_newtable(L);
            lua_newtable(L);
            lua_newtable(L);
            for (std::size_t i = 0; i < record->splines.size(); ++i) {
                call.push(U64{record->splines[i].first});
                lua_rawseti(L, -2, static_cast<int>(i) + 1);
            }
            lua_setfield(L, -2, "Spline");
            lua_setfield(L, -2, "Model");
            return 1;
        };
        graph->on_complete = [&s](Graph& done) { s.busy.erase(&done); };
    }
    leave(s); // HOST: TU3 spawns a second set over the first when a retry gives the command again
    runtime_.reset(*graph); // 82D05250, then 82D051A8
    s.busy.insert(graph);
    runtime_.start(*graph);
}

bool WorldScripts::running(std::uint64_t script) const {
    const auto it = instances_.find(script);
    return it != instances_.end() && !it->second.busy.empty();
}

std::optional<std::map<std::string, double>> WorldScripts::shared(std::uint64_t script) const {
    const auto it = instances_.find(script);
    if (it == instances_.end()) return std::nullopt;
    std::map<std::string, double> out;
    auto* L = runtime_.lua();
    lua_getfield(L, LUA_REGISTRYINDEX, it->second.table.c_str());
    if (lua_istable(L, -1)) read_numbers(L, {}, out);
    lua_pop(L, 1);
    return out;
}

WorldScripts::Instance* WorldScripts::current() {
    const auto* graph = runtime_.current_graph();
    for (auto& [id, s] : instances_)
        if (graph && s.table == graph->shared) return &s;
    return nullptr;
}

LightPointer WorldScripts::keep(const std::array<float, 16>& at) { return LightPointer{&places_.emplace_back(at)}; }

const std::array<float, 16>* WorldScripts::place(const void* pointer) const {
    const auto it = std::find_if(places_.begin(), places_.end(), [&](const auto& at) { return &at == pointer; });
    return it == places_.end() ? nullptr : &*it;
}

void WorldScripts::leave(Instance& s) {
    for (const auto serial : std::exchange(s.props, {}))
        if (remove_prop) remove_prop(serial);
    for (const auto person : std::exchange(s.people, {})) {
        indicators_.erase(person);
        if (remove_person) remove_person(person);
    }
}

} // namespace skate3::challenge
