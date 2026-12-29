// SPDX-License-Identifier: GPL-3.0-only
// The world scripts of the running challenge (RECOVERED: cWorldScripting 82D031D0, natives 828A8430..828AAE00;
// research/PRESENTATION_DIRECTOR.md): small state graphs (db.big `worldscripting_stategraph`) that put things into the world. An
// instance comes with a challenge's own stream (missions::Mission::WorldScript). The presentation events 58 and 59 start one of its
// graphs by a word, and the goals' scripts read the table its scripts keep (WorldScripting.GetSharedVars).
#pragma once
#include "skate3/challenge/runtime.hpp"
#include "skate3/missions/runtime.hpp"
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::challenge {

class WorldScripts {
public:
    WorldScripts(Runtime& runtime, const assets::ChallengeDb& db);
    // The challenge's stream is there; it goes, and with it what its scripts put into the world and remember.
    void begin(const missions::Catalog& catalog, const missions::Mission& mission);
    void end();
    // 82D031D0: the script's graph for that word starts (again). Nothing for an unknown script or word.
    void command(std::uint64_t script, std::string_view word);
    bool running(std::uint64_t script) const; // one of its graphs is not at its end yet: event 59 waits
    // The numbers of the script's table; "pedHandles." = there is an inner table, "pedHandles.3" = its third item. Nothing: the
    // challenge has no such script.
    std::optional<std::map<std::string, double>> shared(std::uint64_t script) const;
    // The places where a challenge's scripts put people when it begins (the word `start`): the game loads as many with the district.
    static std::vector<std::array<float, 16>> people(const assets::ChallengeDb& db, const missions::Catalog& catalog, const missions::Mission& mission);

    // The game's side: a prop by its model's id (dmo_models AssetID) at a place; its serial, 0 when it cannot be made.
    std::function<std::uint32_t(std::uint64_t model, const std::array<float, 16>& at)> spawn_prop;
    std::function<void(std::uint32_t serial)> remove_prop;
    // A pedestrian's model that is loaded, "" for none; one put at a place: his number, 0 when there is nobody left.
    std::function<std::string()> person_model;
    std::function<std::uint32_t(const std::string& model, const std::array<float, 16>& at)> spawn_person;
    std::function<void(std::uint32_t person)> remove_person;
    // The indicators over people, by their numbers: a ribbon_indicator and a ribbon_spline_colour collection, the height over the feet.
    struct Indicator { std::uint64_t ribbon{}, colour{}; float height{}; };
    const std::map<std::uint32_t, Indicator>& indicators() const { return indicators_; }

private:
    struct Instance {
        const missions::Mission::WorldScript* record{};
        std::string table; // the registry name of its shared variables
        std::map<std::uint32_t, Graph*> graphs;
        std::set<const Graph*> busy;
        std::vector<std::uint32_t> props, people;
    };
    Runtime& runtime_;
    const assets::ChallengeDb& db_;
    const missions::Catalog* catalog_{};
    const missions::Mission* mission_{};
    std::map<std::uint64_t, Instance> instances_;
    std::map<std::uint32_t, Indicator> indicators_;
    std::deque<std::array<float, 16>> places_; // HOST: the matrices the scripts hold, each by its address
    Instance* current();                       // the instance whose graph is running a handler
    LightPointer keep(const std::array<float, 16>& place);
    const std::array<float, 16>* place(const void* pointer) const;
    void leave(Instance& instance); // what its last run spawned
};

} // namespace skate3::challenge
