// SPDX-License-Identifier: GPL-3.0-only
// The game side of a challenge without the renderer: the deck viewer's MissionHost (sign-up, objective predicates, career)
// and ChallengeBridge (the challenge's retail state graph) driven by a scripted player. What main.cpp does per frame, minus
// the world: accept, step, advance; objectives are completed by force, the leader / wipeout / end-dialog answers are scripted.
// No file is written.
//
//   skate3_challenge_bridge_check <game data folder> <challenge id> [--frames N] [--trace] [--no-dlc]
//        [--force FRAME[:GROUP]] ...          complete the next open objective of an objective group (0 = owned, 1.. = Kill It)
//        [--choice FRAME:continue|retry|quit] ...  answer the end dialog
//        [--sequence FRAME:SCORE] ...         the player lands a sequence worth SCORE (1-Up, Own the Lot accumulation)
//        [--sequence-every N:SCORE]           such a sequence every N frames while the player is free to skate
//        [--points FRAME:POINTS] ...          a banked score for the owned group (score challenges: Own the Spot)
//        [--goto FRAME:NAME] ...              the scripted player moves into the trigger volume whose name contains NAME
//        [--rider FRAME:ID:NAME] ...          challenge AI skater ID moves into that volume (race opponents)
//        [--skate FRAME:SCORE:NAME] ...       the scripted player grinds in the volume named NAME and lands the sequence 20 frames
//                                             later for SCORE, through the objective's own predicate (--wipeout FRAME+20: bails)
//        [--session N]                        N skaters in an online session (player ids 0..N-1, no teams): the only mode in which
//                                             a Domination has a winner; the port has no such mode in the game yet
//        [--rival FRAME:ID:OBJECTIVE:SCORE] ... session skater ID lands SCORE on objective OBJECTIVE (0-based) of the challenge
//        [--volumes]                          list the challenge's trigger volumes
//        [--leader-arrive FRAME]              the leader reaches FTLEndVolume
//        [--wipeout FRAME]                    the player bails (one tick)
//        [--quit FRAME] [--restart FRAME]     the pause menu's Quit Challenge / Restart Challenge
//        [--leader-distance METERS]           FollowTheLeader distance fed to the predicates (default 5)
//        [--leader-distance-at FRAME:METERS]  ... changed from that frame on
//        [--expect owned|killed|abandoned|running|won|lost]   exit 1 unless the challenge ended that way (won / lost: the
//                                             player's place in the final results of a --session)
//
//   skate3_challenge_bridge_check <game data folder> --all [--frames N] [--no-dlc] [--tsv]
//
// Every challenge of the retail catalogue, each on a fresh host: sign up, accept, let the graph reach its running state,
// complete the owned objectives one by one, answer the end dialog with Continue. One row per challenge (--tsv: tab
// separated: id, family, district, vault, graph, outcome, end state, frames, script errors) and a summary; exit 1 when a
// challenge with a sign-up does not end Owned / Killed.
#include "../../viewer/examples/challenge_bridge.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <tuple>
#include <set>
#include <sstream>
#include <string>

using namespace skate3;

int main(int argc, char** argv) try {
    if (argc < 3) {
        std::cerr << "usage: skate3_challenge_bridge_check <game data folder> <challenge id> [--frames N] [--trace] [--force FRAME[:GROUP]] "
                     "[--choice FRAME:continue|retry|quit] [--leader-arrive FRAME] [--wipeout FRAME] [--quit FRAME] [--restart FRAME] [--expect owned|killed|abandoned|running|won|lost]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    const std::string id = argv[2];
    int frames = 1800;
    bool trace = false, no_dlc = false;
    float leader_distance = 5.f;
    std::multimap<int, int> forces;
    std::map<int, std::string> choices;
    std::multimap<int, double> points;
    std::map<int, float> sequences;
    int sequence_every = 0;
    float sequence_every_score = 0.f;
    std::map<int, std::string> gotos;
    std::map<int, float> distance_changes;
    std::multimap<int, std::pair<int, std::string>> rider_moves;
    std::map<int, std::pair<float, std::string>> skates;
    std::multimap<int, std::tuple<int, int, float>> rivals;
    int session = 1;
    bool list_volumes = false;
    std::set<int> arrivals, wipeouts, quits, restarts;
    std::string expect;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (arg == "--trace") trace = true;
        else if (arg == "--no-dlc") no_dlc = true;
        else if (arg == "--frames") frames = std::atoi(next().c_str());
        else if (arg == "--leader-distance") leader_distance = static_cast<float>(std::atof(next().c_str()));
        else if (arg == "--leader-distance-at") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) distance_changes[std::atoi(spec.c_str())] = static_cast<float>(std::atof(spec.c_str() + colon + 1));
        }
        else if (arg == "--leader-arrive") arrivals.insert(std::atoi(next().c_str()));
        else if (arg == "--wipeout") wipeouts.insert(std::atoi(next().c_str()));
        else if (arg == "--quit") quits.insert(std::atoi(next().c_str()));
        else if (arg == "--restart") restarts.insert(std::atoi(next().c_str()));
        else if (arg == "--expect") expect = next();
        else if (arg == "--force") {
            const auto spec = next();
            const auto colon = spec.find(':');
            forces.emplace(std::atoi(spec.c_str()), colon == std::string::npos ? 0 : std::atoi(spec.c_str() + colon + 1));
        } else if (arg == "--volumes") {
            list_volumes = true;
        } else if (arg == "--goto") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) gotos[std::atoi(spec.c_str())] = spec.substr(colon + 1);
        } else if (arg == "--rider") {
            const auto spec = next();
            const auto first = spec.find(':');
            const auto second = first == std::string::npos ? first : spec.find(':', first + 1);
            if (second != std::string::npos) rider_moves.emplace(std::atoi(spec.c_str()), std::make_pair(std::atoi(spec.c_str() + first + 1), spec.substr(second + 1)));
        } else if (arg == "--session") {
            session = std::atoi(next().c_str());
        } else if (arg == "--skate") {
            std::istringstream spec(next());
            int frame = 0;
            float score = 0.f;
            char colon = 0;
            std::string name;
            if (spec >> frame >> colon >> score >> colon && std::getline(spec, name)) skates[frame] = {score, name};
        } else if (arg == "--rival") {
            std::istringstream spec(next());
            int frame = 0, rival = 0, objective = 0;
            float score = 0.f;
            char colon = 0;
            if (spec >> frame >> colon >> rival >> colon >> objective >> colon >> score) rivals.emplace(frame, std::make_tuple(rival, objective, score));
        } else if (arg == "--sequence") { // FRAME:SCORE: the player lands a sequence worth SCORE (the owned group's next objective completes)
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) {
                sequences.emplace(std::atoi(spec.c_str()), static_cast<float>(std::atof(spec.c_str() + colon + 1)));
            }
        } else if (arg == "--sequence-every") { // N:SCORE: such a sequence every N frames while the player is free to skate
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) {
                sequence_every = std::atoi(spec.c_str());
                sequence_every_score = static_cast<float>(std::atof(spec.c_str() + colon + 1));
            }
        } else if (arg == "--points") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) points.emplace(std::atoi(spec.c_str()), std::atof(spec.c_str() + colon + 1));
        } else if (arg == "--choice") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) choices[std::atoi(spec.c_str())] = spec.substr(colon + 1);
        }
    }
    const auto packs = no_dlc ? std::vector<std::filesystem::path>{} : assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    challenge::RetailCatalogOptions catalog_options;
    catalog_options.game_data = data;
    catalog_options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, catalog_options);
    if (id == "--all") {
        bool tsv = false;
        for (int i = 3; i < argc; ++i) tsv = tsv || std::string(argv[i]) == "--tsv";
        if (frames == 1800) frames = 3600;
        std::map<std::string, std::size_t> outcomes;
        std::size_t total = 0, bad = 0;
        auto* const out = std::cout.rdbuf();
        for (const auto& m : catalog.missions) {
            std::ostringstream log; // the host / graph chatter of one challenge
            std::cout.rdbuf(log.rdbuf());
            std::string outcome = "no sign-up", state, graph, vault;
            int used = 0;
            std::size_t errors = 0;
            try {
                if (const auto records = challenge::find_challenge(db, m.id)) vault = records->definition.vault;
                viewer::host::MissionHost host(catalog, std::filesystem::path{}, m.id, m.district, true, false);
                viewer::host::ChallengeBridge bridge(db, catalog, host, false);
                // The sign-up poster when the host has one for it; else started as the Challenge Map / an end-screen Retry starts it.
                bool accepted = false, direct = false;
                try {
                    host.map_signup(m.id);
                    accepted = host.accept_selected();
                } catch (const std::exception&) {
                    accepted = direct = host.restart(m.id);
                }
                if (accepted) {
                    missions::Point at{};
                    if (m.start) at = {(*m.start)[12], (*m.start)[13], (*m.start)[14]};
                    viewer::host::GameplayTelemetry telemetry;
                    telemetry.on_ground = true;
                    std::optional<int> finished;
                    int answer_at = -1, last_force = 0, heat_frames = 0;
                    std::vector<missions::Point> race_route;
                    std::size_t race_next = 0, timed_next = 0;
                    int timed_frames = 0;
                    // Contests play several timed rounds (about 100 s each) with a results dialog between them.
                    const bool contest = m.family.find("street") != std::string::npos || m.family.find("vert") != std::string::npos || m.family.find("demos") != std::string::npos;
                    const int limit = contest || m.family.find("1ups") != std::string::npos || m.family.find("dominations") != std::string::npos ? frames * 12 : frames; // several rounds; a Domination ends with its 180 s clock only
                    for (int frame = 1; frame <= limit && !finished; ++frame) {
                        used = frame;
                        telemetry.tick = static_cast<std::uint64_t>(frame);
                        host.set_leader_telemetry(leader_distance, leader_distance);
                        // Score challenges read the player's last landed sequence when their objective completes (an Own the Lot
                        // accumulation, a 1-Up run): a big one is on record while the sweep completes objectives.
                        if (bridge.running() && frame % 120 == 0 && !bridge.pinned(0) &&
                            (m.family.find("accumulation") != std::string::npos || m.family.find("1ups") != std::string::npos || m.family.find("own_the_lots") != std::string::npos ||
                             [&] { const auto* running = bridge.runtime().activity(m.id); return running && running->graph.name.find("accumulation") != std::string::npos; }()))
                            bridge.test_sequence(20000.f);
                        // A timed-run round only counts when the run reaches its end volume before the time is up: after 20 s of the
                        // round the scripted player visits the challenge's volumes, one every half second.
                        if (contest && bridge.running() && bridge.state() == "run_round" && bridge.contest_run_type() >= 3) {
                            if (++timed_frames > 1200 && (timed_frames - 1201) % 30 == 0) {
                                std::size_t seen = 0;
                                for (const auto& volume : m.volumes)
                                    if (volume.supported && seen++ == timed_next) { at = volume.center; break; }
                                ++timed_next;
                            }
                        } else timed_frames = 0, timed_next = 0;
                        // A contest scores the player's landed sequences: one every 5 s of a round, worth more than any model contestant.
                        if (contest && bridge.running() && bridge.state() == "run_round" && !bridge.pinned(0) && frame % 300 == 0) bridge.test_sequence(60000.f);
                        // Once the graph evaluates its objectives (no pin on the player), complete the next owned objective every half second.
                        // The owned group first; once it is complete and the challenge keeps running (Own the Spot goes on for Kill It),
                        // the Kill It groups after 10 s.
                        if (auto* objectives = host.objective_runtime(); objectives && bridge.running() && !bridge.pinned(0) && frame - last_force >= 30 && answer_at < 0)
                            for (std::size_t group = 0; group < objectives->group_count() && frame - last_force >= 30; ++group) {
                                if (group > 0 && frame - last_force < 600) break;
                                for (const auto index : objectives->group_objectives(group))
                                    if (objectives->group_status(group, index) != missions::ObjectiveStatus::complete) {
                                        if (m.family.find("own_the_spot") != std::string::npos && objectives->group_points(0) < 1000000.0) objectives->add_group_points(0, 1000000.0); // a score challenge: a Kill It score first
                                        objectives->set_group_status(group, index, missions::ObjectiveStatus::complete);
                                        last_force = frame;
                                        break;
                                    }
                            }
                        // A race: once the heat runs, the scripted player rides its gates in order (the gate / spot volumes by their
                        // number, one every half second), then the finish (the volume named *finish*; the online variant's
                        // "..._FINISH_OL" only for an `_ol` race).
                        if (bridge.state() == "run_heat" && ++heat_frames > 120 && (heat_frames - 121) % 30 == 0) {
                            if (race_route.empty()) {
                                const bool online = m.id.ends_with("_ol");
                                std::vector<std::tuple<int, int, std::string, missions::Point>> order; // finish last, number, name
                                for (const auto& volume : m.volumes) {
                                    if (!volume.supported) continue;
                                    std::string name = volume.name;
                                    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                    const bool finish = name.find("finish") != std::string::npos;
                                    if (!finish && name.find("gate") == std::string::npos && name.find("spotvolume") == std::string::npos) continue;
                                    if (name.find("clear") != std::string::npos || name.find("barrier") != std::string::npos || name.find("_pre") != std::string::npos) continue;
                                    if (finish && name.ends_with("_ol") != online) continue;
                                    int number = 9999;
                                    if (const auto digits = name.find_last_of("0123456789"); digits != std::string::npos) {
                                        auto first = digits;
                                        while (first > 0 && std::isdigit(static_cast<unsigned char>(name[first - 1]))) --first;
                                        number = std::atoi(name.substr(first, digits - first + 1).c_str());
                                    }
                                    order.emplace_back(finish ? 1 : 0, number, name, volume.center);
                                }
                                std::sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return std::tie(std::get<0>(x), std::get<1>(x), std::get<2>(x)) < std::tie(std::get<0>(y), std::get<1>(y), std::get<2>(y)); });
                                for (const auto& entry : order) race_route.push_back(std::get<3>(entry));
                            }
                            if (race_next < race_route.size()) at = race_route[race_next++];
                        }
                        if (frame == answer_at) bridge.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
                        host.step(at, static_cast<std::uint64_t>(frame), &telemetry);
                        bridge.advance(1.f / 60.f);
                        while (bridge.take_central()) {}
                        if (bridge.take_end_dialog()) answer_at = frame + 30;
                        finished = bridge.take_finished();
                        if (!bridge.running() && !finished && frame > 2) break; // no retail graph
                    }
                    outcome = finished ? (*finished == 2 ? "killed" : *finished == 1 ? "owned" : "abandoned") : bridge.running() ? "running" : "no graph";
                    state = bridge.state();
                    if (const auto* activity = bridge.runtime().activity(m.id)) graph = activity->graph.name;
                    if (direct) outcome += " (no sign-up poster)";
                }
            } catch (const std::exception& error) {
                outcome = std::string("error: ") + error.what();
            }
            std::cout.rdbuf(out);
            const auto text = log.str();
            for (std::size_t pos = 0; (pos = text.find("CHALLENGE_LUA", pos)) != std::string::npos; ++pos) ++errors;
            ++total;
            ++outcomes[outcome.starts_with("error") ? "error" : outcome];
            const bool ok = outcome.starts_with("owned") || outcome.starts_with("killed") || outcome == "no sign-up";
            if (!ok) ++bad;
            const char tab = 9;
            if (tsv) std::cout << m.id << tab << m.family << tab << m.district << tab << vault << tab << graph << tab << outcome << tab << state << tab << used << tab << errors << std::endl;
            else if (!ok || errors) std::cout << "CHALLENGE_BRIDGE " << m.id << " (" << m.family << ", " << graph << "): " << outcome << " state=" << state << " frames=" << used << " script errors=" << errors << std::endl;
        }
        std::cout << "CHALLENGE_BRIDGE sweep: challenges=" << total;
        for (const auto& [name, count] : outcomes) std::cout << ' ' << name << '=' << count;
        std::cout << std::endl;
        return bad ? 1 : 0;
    }
    const auto* mission = catalog.find(id);
    if (!mission) {
        std::cerr << "CHALLENGE_BRIDGE no challenge in the retail catalogue: " << id << '\n';
        return 1;
    }
    // Content-browser admission: any challenge can be signed up for, whatever the career has unlocked.
    viewer::host::MissionHost host(catalog, std::filesystem::path{}, id, mission->district, true, false);
    viewer::host::ChallengeBridge bridge(db, catalog, host, trace);
    if (session > 1) { // the answers of TU3's network game (Challenge.GameMode.OnlineChallenge 5)
        auto& runtime = bridge.runtime();
        runtime.bind("Challenge", "GetGameMode", [](challenge::Call& call) { return call.push(5); });
        runtime.bind("Online", "GetNumOnlineSkaters", [session](challenge::Call& call) { return call.push(session); });
        runtime.bind("Online", "LeaveGame", [](challenge::Call&) { return 0; });
    }
    // The sign-up poster when the host has one for it; else started as the Challenge Map / a Retry starts it.
    bool accepted = false;
    try {
        host.map_signup(id);
        accepted = host.accept_selected();
    } catch (const std::exception&) {
        std::cout << "CHALLENGE_BRIDGE " << id << " has no walk-up sign-up in the host: started directly" << std::endl;
        accepted = host.restart(id);
    }
    if (!accepted) {
        std::cerr << "CHALLENGE_BRIDGE the sign-up did not accept: " << id << std::endl;
        return 1;
    }
    missions::Point at{};
    if (mission->start) at = {(*mission->start)[12], (*mission->start)[13], (*mission->start)[14]};
    viewer::host::GameplayTelemetry telemetry;
    telemetry.on_ground = true;
    std::optional<int> finished;
    std::size_t dialogs = 0, centrals = 0;
    if (list_volumes)
        for (const auto& volume : mission->volumes)
            std::cout << "CHALLENGE_BRIDGE volume 0x" << std::hex << volume.id << std::dec << ' ' << volume.name << (volume.supported ? "" : " (not a box: " + volume.unsupported_reason + ")") << " centre " << volume.center[0] << ',' << volume.center[1] << ',' << volume.center[2] << std::endl;
    const auto volume_named = [&](const std::string& part) -> const missions::Volume* {
        for (const auto& volume : mission->volumes) // the full name first: spot_vol_01 is also a part of spot_vol_010
            if (volume.supported && volume.name == part) return &volume;
        for (const auto& volume : mission->volumes)
            if (volume.supported && volume.name.find(part) != std::string::npos) return &volume;
        return nullptr;
    };
    for (int frame = 1; frame <= frames; ++frame) {
        telemetry.tick = static_cast<std::uint64_t>(frame);
        telemetry.wiping_out = wipeouts.contains(frame);
        if (const auto it = distance_changes.find(frame); it != distance_changes.end()) leader_distance = it->second;
        host.set_leader_telemetry(leader_distance, leader_distance);
        if (arrivals.contains(frame)) host.leader_arrived();
        if (const auto it = gotos.find(frame); it != gotos.end()) {
            if (const auto* volume = volume_named(it->second)) {
                at = volume->center;
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] player moved into " << volume->name << std::endl;
            } else {
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] no box volume named *" << it->second << "*" << std::endl;
            }
        }
        telemetry.sequence_completed = false;
        telemetry.sequence_points.reset();
        telemetry.grind_finished_length.reset();
        telemetry.completed_trick_groups.clear();
        if (const auto it = skates.find(frame); it != skates.end()) {
            if (const auto* volume = volume_named(it->second.second)) {
                at = volume->center;
                telemetry.in_sequence = telemetry.grinding = true;
            } else {
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] no box volume named *" << it->second.second << "*" << std::endl;
            }
        } else if (const auto landed = skates.find(frame - 20); landed != skates.end() && telemetry.in_sequence) {
            telemetry.in_sequence = telemetry.grinding = false;
            telemetry.sequence_completed = true;
            telemetry.sequence_points = telemetry.wiping_out ? 0.f : landed->second.first;
            telemetry.grind_finished_length = 5.f;
            telemetry.completed_trick_groups.push_back({"grinds"});
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] the player " << (telemetry.wiping_out ? "bails" : "lands") << " in " << landed->second.second << " for " << *telemetry.sequence_points << std::endl;
        }
        const auto rival_landings = rivals.equal_range(frame);
        for (auto it = rival_landings.first; it != rival_landings.second; ++it) {
            const auto [rival, objective, score] = it->second;
            const bool known = bridge.test_rival_sequence(rival, objective, score);
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] skater " << rival << (known ? " lands " : " has no group for ") << score << " on objective " << objective << std::endl;
        }
        const auto moves = rider_moves.equal_range(frame);
        for (auto it = moves.first; it != moves.second; ++it)
            if (const auto* volume = volume_named(it->second.second)) {
                bridge.set_rider(it->second.first, volume->center, 1.f);
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << it->second.first << " moved into " << volume->name << std::endl;
            }
        if (quits.contains(frame)) bridge.quit();
        if (restarts.contains(frame)) bridge.restart();
        const auto scored = points.equal_range(frame);
        for (auto it = scored.first; it != scored.second; ++it)
            if (auto* objectives = host.objective_runtime()) {
                objectives->add_group_points(0, it->second);
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] " << it->second << " points banked (owned group total " << objectives->group_points(0) << ")" << std::endl;
            }
        {
            std::optional<float> landed;
            if (const auto it = sequences.find(frame); it != sequences.end()) landed = it->second;
            else if (sequence_every > 0 && frame % sequence_every == 0) landed = sequence_every_score;
            // Only while the player skates (a pinned player is waiting for a turn or a countdown).
            if (auto* objectives = host.objective_runtime(); landed && objectives && bridge.running() && !bridge.pinned(0)) {
                bridge.test_sequence(*landed);
                for (const auto index : objectives->group_objectives(0)) {
                    if (objectives->group_status(0, index) == missions::ObjectiveStatus::complete) continue;
                    objectives->set_group_status(0, index, missions::ObjectiveStatus::complete);
                    std::cout << "CHALLENGE_BRIDGE [" << frame << "] the player lands a sequence: " << *landed << std::endl;
                    break;
                }
            }
        }
        const auto range = forces.equal_range(frame);
        for (auto it = range.first; it != range.second; ++it) {
            auto* objectives = host.objective_runtime();
            const auto group = static_cast<std::size_t>(it->second);
            if (!objectives || group >= objectives->group_count()) {
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] force: no objective group " << group << '\n';
                continue;
            }
            bool done = false;
            for (const auto index : objectives->group_objectives(group)) {
                if (objectives->group_status(group, index) == missions::ObjectiveStatus::complete) continue;
                objectives->set_group_status(group, index, missions::ObjectiveStatus::complete);
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] force objective " << index << " of group " << group << '\n';
                done = true;
                break;
            }
            if (!done) std::cout << "CHALLENGE_BRIDGE [" << frame << "] force: group " << group << " is already complete\n";
        }
        if (const auto it = choices.find(frame); it != choices.end())
            bridge.end_choice(it->second == "retry" ? viewer::host::ChallengeBridge::Choice::retry
                              : it->second == "quit" ? viewer::host::ChallengeBridge::Choice::quit : viewer::host::ChallengeBridge::Choice::continue_);
        host.step(at, static_cast<std::uint64_t>(frame), &telemetry);
        bridge.advance(1.f / 60.f);
        while (const auto central = bridge.take_central()) {
            ++centrals;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] central message " << central->key << " colour " << central->colour << " audio " << central->audio << (central->modified ? " (modified)" : "") << '\n';
        }
        if (const auto dialog = bridge.take_end_dialog()) {
            ++dialogs;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] end dialog won=" << dialog->won << " killed=" << dialog->killed << " title=" << dialog->title << " options";
            for (const auto option : dialog->options) std::cout << ' ' << option;
            std::cout << '\n';
        }
        if (const auto type = bridge.take_finished()) {
            finished = type;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] finished type " << *type << '\n';
        }
    }
    const auto results = bridge.results_tables();
    if (session > 1)
        for (const auto& table : results)
            for (const auto& row : table.rows) std::cout << "CHALLENGE_BRIDGE result " << row.place << ' ' << row.name << " points " << row.score << " score " << row.number << '\n';
    const std::string outcome = session > 1 && bridge.state() == "complete" && !results.empty() ? (results.back().self_rank == 1 ? "won" : "lost") : finished ? (*finished == 2 ? "killed" : *finished == 1 ? "owned" : "abandoned") : bridge.running() ? "running" : "stopped";
    std::cout << "CHALLENGE_BRIDGE end: " << id << " outcome=" << outcome << " state=" << bridge.state() << " completions=" << host.completions() << " failures=" << host.failures()
              << " presented wins=" << host.presented_wins() << " end dialogs=" << dialogs << " central messages=" << centrals << " missing natives=" << bridge.runtime().missing_natives().size() << '\n';
    for (const auto& name : bridge.runtime().missing_natives()) std::cout << "CHALLENGE_BRIDGE missing native " << name << '\n';
    if (!expect.empty() && expect != outcome) {
        std::cout << "CHALLENGE_BRIDGE FAILED: expected " << expect << '\n';
        return 1;
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "CHALLENGE_BRIDGE error: " << error.what() << '\n';
    return 1;
}
