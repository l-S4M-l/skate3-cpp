// SPDX-License-Identifier: GPL-3.0-only
// Runs the career's progression state graphs without the game (challenge/progression.hpp): the retail graphs and
// actions are real, what a reward / unlock / screen IS in the game is printed instead. No file is written.
//
//   skate3_progression_run <game data folder> [--trace] [--no-dlc] [--frames N]
//                          [--start] [--complete <challenge>[:killed]] ... [--rewards a,b,c,d,e,f] [--list]
//
// --start runs `starting_stategraph` (a new career) and each DLC pack's `*_starting_stategraph`; each --complete marks
// that challenge Owned (or Killed), in order, and runs what follows; --rewards sets the six RewardData counters first
// (board sales are the sum of the first four). After each step the newly activated challenges, the actions that fired
// and the requests made to the game are printed.
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/progression.hpp"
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
    if (argc < 2) {
        std::cerr << "usage: skate3_progression_run <game data folder> [--trace] [--no-dlc] [--frames N] [--start] [--complete <challenge>[:killed]] ... [--rewards a,b,c,d,e,f] [--list]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    bool trace = false, no_dlc = false, start = false, list = false;
    int frames = 1200; // per step: a completion late in the career can queue a few hundred graphs (one runs at a time)
    std::vector<std::string> completes;
    std::string rewards;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--trace") trace = true;
        else if (arg == "--no-dlc") no_dlc = true;
        else if (arg == "--start") start = true;
        else if (arg == "--list") list = true;
        else if (arg == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
        else if (arg == "--complete" && i + 1 < argc) completes.emplace_back(argv[++i]);
        else if (arg == "--rewards" && i + 1 < argc) rewards = argv[++i];
    }
    const auto packs = no_dlc ? std::vector<std::filesystem::path>{} : assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);

    struct CountingHost : challenge::Host {
        std::map<std::string, std::vector<std::string>> requests; // name -> first string / key argument of each call
        void request(const challenge::Request& request) override {
            std::string detail;
            for (const auto& arg : request.args) {
                if (const auto* text = std::get_if<std::string>(&arg)) detail += (detail.empty() ? "" : ", ") + *text;
                else if (const auto* number = std::get_if<float>(&arg)) detail += (detail.empty() ? "" : ", ") + std::to_string(static_cast<long long>(*number));
                else if (const auto* flag = std::get_if<bool>(&arg)) detail += (detail.empty() ? "" : ", ") + std::string(*flag ? "true" : "false");
                else if (const auto* id = std::get_if<challenge::U64>(&arg)) detail += (detail.empty() ? "" : ", ") + std::string("key:") + std::to_string(id->value);
            }
            requests[request.name].push_back(detail);
        }
    } host;
    challenge::Progression progression(db, &host);
    progression.runtime().trace = trace;
    std::size_t errors = 0;
    progression.log = [&](std::string_view text) {
        if (text.starts_with("CHALLENGE_LUA")) ++errors;
        std::cout << text << '\n';
    };
    if (!rewards.empty()) {
        std::size_t at = 0, slot = 0;
        while (at <= rewards.size() && slot < 6) {
            const auto comma = rewards.find(',', at);
            progression.rewards[slot++] = std::strtoull(rewards.substr(at, comma == std::string::npos ? std::string::npos : comma - at).c_str(), nullptr, 10);
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
    }
    std::set<std::uint64_t> known_active;
    std::size_t known_fired = 0;
    const auto settle = [&](const std::string& step) {
        int used = 0;
        for (; used < frames; ++used) {
            progression.update();
            if (used > 2 && !progression.busy()) break;
        }
        std::cout << "PROGRESSION_RUN " << step << ": frames=" << used << (progression.busy() ? " STILL RUNNING " + progression.running_name() : std::string()) << '\n';
        std::string activated;
        std::size_t count = 0;
        for (const auto key : progression.active_challenges)
            if (known_active.insert(key).second) {
                ++count;
                if (list || count <= 40) activated += ' ' + progression.name_of(key);
            }
        std::cout << "  challenges activated (" << count << "):" << activated << '\n';
        std::cout << "  actions fired:";
        for (; known_fired < progression.fired_log.size(); ++known_fired) std::cout << ' ' << progression.fired_log[known_fired];
        std::cout << "\n  active actions=" << progression.active_actions.size() << " flagged=" << progression.flagged_actions.size() << '\n';
        for (auto& [name, calls] : host.requests) {
            std::cout << "  " << name << " x" << calls.size() << ':';
            std::size_t shown = 0;
            for (const auto& call : calls)
                if (list || shown++ < 12) std::cout << " [" << call << ']';
            std::cout << '\n';
        }
        host.requests.clear();
    };
    const auto graph_named = [&](std::string_view vault, std::string_view name) { return db.find(vault, "progression_stategraph", name); };
    if (start) {
        // TU3's career start: the packs' unlock files (EnumerateContent), then SetFlags(4): every persistent action that has
        // not fired (the base starting_action and each pack's own), then the challenges the unlock table names (827CFE50).
        const auto files = challenge::load_dlc_unlocks(progression, packs);
        std::cout << "PROGRESSION_RUN " << files << " DLC unlock files, " << progression.dlc_unlocks.size() << " DLC unlocks\n";
        progression.game_load();
        settle("new career (SetFlags 4: persistent actions)");
        progression.activate_unlocked_challenges();
        settle("challenges the packs unlock (category CHALLENGES)");
    }
    (void)graph_named;
    for (const auto& entry : completes) {
        const auto colon = entry.find(':');
        const auto id = entry.substr(0, colon);
        const bool killed = colon != std::string::npos && entry.substr(colon + 1) == "killed";
        const auto paid = progression.complete_challenge(id, killed ? 2 : 1); // Challenge.EActivityCompletionType: Owned 1, Killed 2
        std::cout << "PROGRESSION_RUN paid " << id << ": cash " << paid.cash << " board sales " << paid.board_sales << " rewards";
        for (const auto key : paid.rewards) {
            const auto item = progression.reward(key);
            std::cout << ' ' << (item ? std::string(challenge::Progression::unlock_category_name(item->category)) + ":" + item->name : progression.name_of(key));
        }
        std::cout << '\n';
        settle("completed " + id + (killed ? " (Killed It)" : " (Owned)"));
        progression.reward_summary_done();
    }
    std::cout << "PROGRESSION_RUN totals: board sales " << progression.rewards[0] + progression.rewards[1] + progression.rewards[2] + progression.rewards[3] << " cash " << progression.rewards[4]
              << " unlocks " << progression.unlocks.size() << " teammates " << progression.teammates << " milestones " << progression.tracker.milestones << " rewards to show " << progression.tracker.shown.size() << '\n';
    if (list)
        for (const auto& unlock : progression.unlocks) std::cout << "  unlock " << challenge::Progression::unlock_category_name(unlock.category) << ' ' << unlock.name << '\n';
    const auto missing = progression.runtime().missing_natives();
    std::cout << "PROGRESSION_RUN end: active challenges=" << progression.active_challenges.size() << " active actions=" << progression.active_actions.size()
              << " fired=" << progression.fired_log.size() << " lua errors=" << errors << " missing natives=" << missing.size() << '\n';
    for (const auto& name : missing) std::cout << "  missing " << name << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "PROGRESSION_RUN error: " << error.what() << '\n';
    return 1;
}
