// SPDX-License-Identifier: GPL-3.0-only
// Runs one challenge's retail state graph without the game (challenge/runtime.hpp): the mechanics are real (states,
// messages, ChangeState, vars, timers, the records behind `self`), every native the port has not bound is a stub that
// reports itself. Shows how far a graph gets and which natives it needs. No file is written.
//
//   skate3_challenge_run <game data folder> <challenge id> [--frames N] [--trace] [--no-dlc]
//                        [--post FRAME:cMsgClassName[:Field=number,...]] ... [--force FRAME] ...
//
// --force completes, at that frame, the first objective of the first objective group that is not complete yet (what
// TU3's debug native Objectives.ForceObjectiveComplete does); repeat it to complete several.
//
// --post queues a message at a frame (e.g. --post 120:cMsgHudLoaded), to step a graph past the points where it waits for
// the game.
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/managers.hpp"
#include "skate3/challenge/natives.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include "skate3/challenge/runtime.hpp"
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace skate3;

int main(int argc, char** argv) try {
    if (argc < 3) {
        std::cerr << "usage: skate3_challenge_run <game data folder> <challenge id> [--frames N] [--trace] [--no-dlc] [--post FRAME:cMsgName[:Field=n,...]]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    const std::string id = argv[2];
    int frames = 600;
    bool trace = false, no_dlc = false;
    std::multimap<int, challenge::Message> posts;
    std::multiset<int> forces;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--trace") trace = true;
        else if (arg == "--no-dlc") no_dlc = true;
        else if (arg == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
        else if (arg == "--force" && i + 1 < argc) forces.insert(std::atoi(argv[++i]));
        else if (arg == "--post" && i + 1 < argc) {
            const std::string spec = argv[++i];
            const auto colon = spec.find(':');
            if (colon == std::string::npos) continue;
            const auto rest = spec.substr(colon + 1);
            const auto second = rest.find(':');
            challenge::Message message;
            message.id = challenge::hash32(rest.substr(0, second));
            if (second != std::string::npos) {
                std::size_t at = second + 1;
                while (at < rest.size()) {
                    const auto comma = rest.find(',', at);
                    const auto field = rest.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                    if (const auto equals = field.find('='); equals != std::string::npos)
                        message.fields.emplace_back(field.substr(0, equals), static_cast<float>(std::atof(field.c_str() + equals + 1)));
                    if (comma == std::string::npos) break;
                    at = comma + 1;
                }
            }
            posts.emplace(std::atoi(spec.c_str()), std::move(message));
        }
    }
    const auto packs = no_dlc ? std::vector<std::filesystem::path>{} : assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    // The catalogue gives the objective groups their predicates (run every frame on an empty telemetry frame here: nothing
    // completes by itself, but the scripts are compiled and evaluated as in the game).
    challenge::RetailCatalogOptions catalog_options;
    catalog_options.game_data = data;
    catalog_options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, catalog_options);
    if (id == "--all") {
        // Every challenge definition with a state graph, each in a fresh runtime with no game behind it and nothing forced:
        // where its graph ends up, script errors, and natives nobody bound. Exit 1 on any script error or missing native.
        std::map<std::string, std::map<std::string, std::size_t>> ends; // graph -> end state -> challenges
        std::map<std::string, std::string> first_error;                // error text (challenge id masked) -> an example id
        std::set<std::string> all_missing;
        std::size_t total = 0, with_errors = 0;
        for (const auto& challenge_id : challenge::challenge_ids(db)) {
            challenge::Runtime one(db);
            challenge::bind_offline_natives(one);
            challenge::Managers one_managers(one, nullptr);
            one_managers.set_catalog(&catalog);
            one.on_shutdown = [&](challenge::Activity& gone) { one_managers.shutdown(gone); };
            std::size_t errors = 0;
            std::string error;
            one.log = [&](std::string_view text) {
                if (text.starts_with("CHALLENGE_LUA") && !errors++) error = std::string(text);
            };
            if (!one.start_main(challenge_id)) continue;
            auto* activity = one.activity(challenge_id);
            const std::string graph = activity->graph.name;
            for (int frame = 0; frame < frames; ++frame) {
                one_managers.evaluate(missions::Frame{});
                one_managers.update();
                one.update();
            }
            ++total;
            ++ends[graph][activity->graph.state_name()];
            for (const auto& name : one.missing_natives()) all_missing.insert(name);
            if (errors) {
                ++with_errors;
                if (const auto at = error.find(" [" + challenge_id + "]"); at != std::string::npos) error.erase(at, challenge_id.size() + 3);
                first_error.emplace(error, challenge_id);
            }
        }
        std::cout << "CHALLENGE_SWEEP challenges=" << total << " frames=" << frames << " with script errors=" << with_errors << " missing natives=" << all_missing.size() << '\n';
        for (const auto& [graph, states] : ends) {
            std::cout << "CHALLENGE_SWEEP " << graph << ':';
            for (const auto& [state, count] : states) std::cout << ' ' << state << '=' << count;
            std::cout << '\n';
        }
        for (const auto& name : all_missing) std::cout << "CHALLENGE_SWEEP missing " << name << '\n';
        for (const auto& [text, example] : first_error) std::cout << "CHALLENGE_SWEEP error (e.g. " << example << ") " << text.substr(0, 300) << '\n';
        return with_errors || !all_missing.empty() ? 1 : 0;
    }
    challenge::Runtime runtime(db);
    challenge::bind_offline_natives(runtime);
    // No game behind it: every request is printed (when tracing) and finishes at once.
    struct PrintingHost : challenge::Host {
        challenge::Runtime* runtime{};
        bool trace{};
        void request(const challenge::Request& request) override {
            if (!trace) return;
            std::cout << "[" << runtime->frame() << "] HOST " << request.name << '(';
            bool first = true;
            for (const auto& arg : request.args) {
                if (!first) std::cout << ", ";
                first = false;
                if (const auto* b = std::get_if<bool>(&arg)) std::cout << (*b ? "true" : "false");
                else if (const auto* n = std::get_if<float>(&arg)) std::cout << *n;
                else if (const auto* t = std::get_if<std::string>(&arg)) std::cout << '"' << *t << '"';
                else if (std::holds_alternative<challenge::U64>(arg)) std::cout << "0x" << std::hex << std::get<challenge::U64>(arg).value << std::dec;
                else if (std::holds_alternative<challenge::LightPointer>(arg)) std::cout << "<ptr>";
                else std::cout << "nil";
            }
            if (!request.list.empty()) {
                std::cout << (first ? "{" : ", {");
                for (std::size_t k = 0; k < request.list.size(); ++k) std::cout << (k ? "," : "") << request.list[k];
                std::cout << '}';
            }
            std::cout << ")\n";
        }
    } host;
    host.runtime = &runtime;
    host.trace = trace;
    challenge::Managers managers(runtime, &host);
    managers.set_catalog(&catalog);
    runtime.on_shutdown = [&](challenge::Activity& gone) { managers.shutdown(gone); };
    runtime.trace = trace;
    std::size_t errors = 0;
    runtime.log = [&](std::string_view text) {
        if (text.starts_with("CHALLENGE_LUA")) ++errors;
        std::cout << "[" << runtime.frame() << "] " << text << '\n';
    };
    int completed_type = -1;
    runtime.on_complete = [&](challenge::Activity& activity, int type, bool is_main) {
        completed_type = type;
        std::cout << "[" << runtime.frame() << "] CHALLENGE_COMPLETE " << activity.id << " type=" << type << " main=" << is_main << '\n';
    };
    if (!runtime.start_main(id)) {
        std::cerr << "CHALLENGE_RUN no challenge with a state graph: " << id << '\n';
        return 1;
    }
    auto* activity = runtime.activity(id);
    std::cout << "CHALLENGE_RUN " << id << " graph=" << activity->graph.name << " states=" << activity->graph.tmpl->def.states.size() << '\n';
    std::string last_state;
    for (int frame = 1; frame <= frames; ++frame) {
        const auto range = posts.equal_range(frame);
        for (auto it = range.first; it != range.second; ++it) runtime.post(it->second);
        for (auto n = forces.count(frame); n > 0; --n) {
            bool done = false;
            for (const auto& group : managers.groups()) {
                for (std::size_t k = 0; k < group->objectives.size() && !done; ++k)
                    if (group->objectives[k].state != challenge::ObjectiveState::complete) {
                        std::cout << "[" << runtime.frame() << "] CHALLENGE_RUN force objective " << k << " of a group with " << group->objectives.size() << '\n';
                        managers.complete(*group, static_cast<int>(k));
                        done = true;
                    }
                if (done) break;
            }
        }
        managers.evaluate(missions::Frame{});
        managers.update();
        runtime.update();
        if (const auto state = activity->graph.state_name(); state != last_state) {
            std::cout << "[" << runtime.frame() << "] CHALLENGE_RUN state " << state << '\n';
            last_state = state;
        }
    }
    const auto missing = runtime.missing_natives();
    std::cout << "CHALLENGE_RUN end: state=" << activity->graph.state_name() << " active=" << activity->graph.active << " timers=" << runtime.timers().size()
              << " lua errors=" << errors << " completed type=" << completed_type << " missing natives=" << missing.size() << '\n';
    std::cout << "CHALLENGE_RUN missing:";
    for (const auto& name : missing) std::cout << ' ' << name;
    std::cout << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "CHALLENGE_RUN error: " << error.what() << '\n';
    return 1;
}
