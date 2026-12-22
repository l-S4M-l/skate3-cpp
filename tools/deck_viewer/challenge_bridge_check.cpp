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
//        [--contest SCORE]                    plays a contest: the player stands in a spot of the round and lands a sequence worth SCORE
//                                             every 6 s (0: he bails each one), as the game's scoring feed reports it; dialogs: Continue;
//                                             the first --goto takes him out of the spot for good
//        [--points FRAME:POINTS] ...          a banked score for the owned group (score challenges: Own the Spot)
//        [--goto FRAME:NAME] ...              the scripted player moves into the trigger volume named NAME, else the first whose name contains it;
//                                             NAME `away`: 200 m above where he is
//        [--press FRAME:sign-up|yes|no] ...   a teleporter's D-pad Up, and the answer to a yes / no popup
//        [--rider FRAME:ID:NAME] ...          challenge AI skater ID moves into that volume (race opponents)
//        [--volumes]                          list the challenge's trigger volumes
//        [--leader-arrive FRAME]              the leader reaches FTLEndVolume
//        [--wipeout FRAME]                    the player bails (one tick)
//        [--bail FRAME:key=N,...] ...         a bail (ticks, default 60) whose values the objectives read: score, seconds, bones (broken ones),
//                                             people (they also knock the world script's first people down), cars, objects, push (score x 100;
//                                             pushes: how often), tweak (0..3; 4: each in turn), gesture (1); line=1: a landed
//                                             line of that length instead of a bail. Prints what completed
//        [--stored 1|2]                       the career already has the challenge Owned (1) / Killed (2): a Kill It replay
//        [--quit FRAME] [--restart FRAME]     the pause menu's Quit Challenge / Restart Challenge
//        [--leader-distance METERS]           FollowTheLeader distance fed to the predicates (default 5)
//        [--leader-distance-at FRAME:METERS]  ... changed from that frame on
//        [--expect owned|killed|abandoned|running]   exit 1 unless the challenge ended that way
//
//   skate3_challenge_bridge_check <game data folder> --all [--frames N] [--no-dlc] [--tsv] [--only PART]   (ids that hold PART)
//
// Every challenge of the retail catalogue, each on a fresh host: sign up, accept, let the graph reach its running state,
// complete the owned objectives one by one, answer the end dialog with Continue. An Own the Spot is skated instead: a line one
// point short of its target in its volume, then one worth the Kill It target. A Spot Battle or Hall of Meat battle is a Party
// Play game (the game runs those on party_play_host.hpp, not on this bridge): two auto-players play it. One row per challenge (--tsv: tab
// separated: id, family, district, vault, graph, outcome, end state, frames, script errors) and a summary; exit 1 when a
// challenge with a sign-up does not end Owned / Killed, or an Own the Spot's goal and target rows are not on screen.
#include "../../viewer/examples/challenge_bridge.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include "skate3/missions/challenge_data.hpp"
#include "skate3/missions/challenge_natives.hpp"
#include "retail_tu3.hpp"
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>

using namespace skate3;

namespace {
struct Battle { std::string outcome = "running", state; int frames = 0; std::size_t errors = 0; };
// A battle from its first state to CompleteChallenge, as skate3_challenge_lab --party-all plays it. Player 0 lands the best lines.
Battle play_battle(const missions::ChallengeDatabase& db, const missions::ChallengeDatabase::Challenge& c) {
    Battle battle;
    const auto graph = db.graph(c);
    const auto self = db.data(c);
    missions::HeadlessPartyGame game(2);
    game.auto_play = true;
    game.self = self;
    missions::ChallengeRuntime runtime(graph, self, c.key);
    missions::ChallengeContext context;
    context.game_mode = 2;
    context.challenge_name = c.name;
    context.challenge_type = c.type;
    game.context = &context;
    missions::register_challenge_natives(runtime, game, context);
    runtime.start();
    while (!game.finished() && battle.frames < 72000) {
        game.frame(runtime, battle.frames++);
        runtime.tick();
        for (const auto& line : runtime.take_log())
            if (line.starts_with("ERROR") || line.starts_with("MISSING")) ++battle.errors;
        game.take_log();
    }
    battle.state = runtime.state();
    if (game.finished() && !runtime.failed()) battle.outcome = "finished (Party Play)";
    return battle;
}
// The spot is found, and announced, when the player first enters its OTSTriggerBoundary with discovery allowed.
bool found_by_entering(const missions::Catalog& catalog, const missions::Mission& m) {
    std::set<std::string, std::less<>> found;
    viewer::host::MissionHost host(catalog, std::filesystem::path{}, "", m.district, true, false);
    viewer::host::MissionHost::RetailCareer career;
    career.available = career.completed = [](std::string_view) { return false; };
    career.discovery_allowed = [] { return true; };
    career.discovered = [&](std::string_view id) { return found.contains(id); };
    career.discover = [&](std::string_view id) { found.emplace(id); };
    host.set_retail_career(std::move(career));
    for (const auto& volume : m.volumes)
        if (m.spot_trigger_volume_id && volume.id == *m.spot_trigger_volume_id) host.step(volume.center, 1);
    return found.contains(m.id) && host.take_spot_found() && !host.take_spot_found();
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 3) {
        std::cerr << "usage: skate3_challenge_bridge_check <game data folder> <challenge id> [--frames N] [--trace] [--force FRAME[:GROUP]] "
                     "[--choice FRAME:continue|retry|quit] [--leader-arrive FRAME] [--wipeout FRAME] [--quit FRAME] [--restart FRAME] [--expect owned|killed|abandoned|running] "
                     "[--goofy] [--expect-ai ID:NAME[|NAME...]]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    const std::string id = argv[2];
    int frames = 1800, stored = 0;
    bool trace = false, no_dlc = false;
    float leader_distance = 5.f;
    std::multimap<int, int> forces;
    std::map<int, std::string> choices;
    std::multimap<int, double> points;
    std::map<int, float> sequences;
    int sequence_every = 0;
    float sequence_every_score = 0.f;
    std::map<int, std::string> gotos, presses;
    std::map<int, float> distance_changes;
    std::multimap<int, std::pair<int, std::string>> rider_moves;
    bool list_volumes = false;
    std::set<int> arrivals, wipeouts, quits, restarts;
    std::map<int, std::map<std::string, int>> bails; // ==== Hall of Meat ====
    std::string expect;
    std::optional<float> contest_score;
    bool goofy = false;                      // ==== mission characters ==== the local skater's natural stance
    std::map<int, std::string> expected_ai;  // AI id -> the ai_characters names he may have, '|' between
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
        else if (arg == "--bail") {
            std::istringstream spec(next());
            std::string part;
            std::getline(spec, part, ':');
            auto& values = bails[std::atoi(part.c_str())];
            while (std::getline(spec, part, ','))
                if (const auto equals = part.find('='); equals != std::string::npos) values[part.substr(0, equals)] = std::atoi(part.c_str() + equals + 1);
        }
        else if (arg == "--quit") quits.insert(std::atoi(next().c_str()));
        else if (arg == "--restart") restarts.insert(std::atoi(next().c_str()));
        else if (arg == "--expect") expect = next();
        else if (arg == "--stored") stored = std::atoi(next().c_str());
        else if (arg == "--contest") contest_score = static_cast<float>(std::atof(next().c_str()));
        else if (arg == "--goofy") goofy = true;
        else if (arg == "--expect-ai") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) expected_ai[std::atoi(spec.c_str())] = spec.substr(colon + 1);
        }
        else if (arg == "--force") {
            const auto spec = next();
            const auto colon = spec.find(':');
            forces.emplace(std::atoi(spec.c_str()), colon == std::string::npos ? 0 : std::atoi(spec.c_str() + colon + 1));
        } else if (arg == "--volumes") {
            list_volumes = true;
        } else if (arg == "--goto") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) gotos[std::atoi(spec.c_str())] = spec.substr(colon + 1);
        } else if (arg == "--press") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) presses[std::atoi(spec.c_str())] = spec.substr(colon + 1);
        } else if (arg == "--rider") {
            const auto spec = next();
            const auto first = spec.find(':');
            const auto second = first == std::string::npos ? first : spec.find(':', first + 1);
            if (second != std::string::npos) rider_moves.emplace(std::atoi(spec.c_str()), std::make_pair(std::atoi(spec.c_str() + first + 1), spec.substr(second + 1)));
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
    // The scorer's data (db.big + the user's TU3 image, next to the data folder): the AI contestants' tricks are scored with it.
    viewer::RetailScoring scoring;
    if (const auto xex = data.parent_path() / "default.xex", update = data.parent_path().parent_path() / "tu3" / "default.xexp"; std::filesystem::exists(xex) && std::filesystem::exists(update))
        viewer::load_retail_scoring(data / "big" / "db.big", {}, scoring, viewer::load_tu3_image(xex, update));
    else std::cout << "CHALLENGE_BRIDGE no default.xex + tu3/default.xexp beside the data folder: contestants are scored by the model" << std::endl;
    const auto score_contests = [&](viewer::host::ChallengeBridge& bridge) {
        if (scoring.ready()) { bridge.contest_scoring = &scoring; bridge.contest_big_dir = data / "big"; }
    };
    if (id == "--all") {
        bool tsv = false;
        std::string only;
        for (int i = 3; i < argc; ++i) {
            tsv = tsv || std::string(argv[i]) == "--tsv";
            if (std::string(argv[i]) == "--only" && i + 1 < argc) only = argv[i + 1];
        }
        if (frames == 1800) frames = 3600;
        std::map<std::string, std::size_t> outcomes;
        std::size_t total = 0, bad = 0;
        auto* const out = std::cout.rdbuf();
        const missions::ChallengeDatabase party(data / "big" / "db.big", packs);
        for (const auto& m : catalog.missions) {
            if (m.id.find(only) == std::string::npos) continue;
            std::ostringstream log; // the host / graph chatter of one challenge
            std::cout.rdbuf(log.rdbuf());
            std::string outcome = "no sign-up", state, graph, vault;
            int used = 0;
            std::size_t errors = 0;
            try {
                if (const auto records = challenge::find_challenge(db, m.id)) vault = records->definition.vault;
                viewer::host::MissionHost host(catalog, std::filesystem::path{}, m.id, m.district, true, false);
                viewer::host::ChallengeBridge bridge(db, catalog, host, false);
                score_contests(bridge);
                // The sign-up poster when the host has one for it; else started as the Challenge Map / an end-screen Retry starts it.
                bool accepted = false, direct = false;
                const auto event = party.challenge(m.id);
                const bool battle = event && (event->type == 53 || event->type == 33);
                if (battle) {
                    const auto played = play_battle(party, *event);
                    graph = event->graph;
                    outcome = played.outcome;
                    state = played.state;
                    used = played.frames;
                    errors = played.errors;
                } else try {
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
                    int timed_frames = 0, skated = 0;
                    const missions::Volume* spot = nullptr; // Own the Spot: the volume its objective asks for
                    if (m.family.find("own_the_spot") != std::string::npos && !m.owned_objectives.empty() && !m.killed_it_groups.empty())
                        for (const auto& volume : m.volumes)
                            if (volume.supported && m.objectives[m.owned_objectives.front()].source.find(std::to_string(volume.id)) != std::string::npos) spot = &volume;
                    // Contests play several timed rounds (about 100 s each) with a results dialog between them.
                    const bool contest = m.family.find("street") != std::string::npos || m.family.find("vert") != std::string::npos || m.family.find("demos") != std::string::npos;
                    const int limit = contest || m.family.find("1ups") != std::string::npos ? frames * 12 : frames; // several rounds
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
                        telemetry.sequence_completed = telemetry.sequence_ended = false;
                        telemetry.sequence_points.reset();
                        if (spot && bridge.running() && !bridge.pinned(0) && answer_at < 0) {
                            // In from beyond its long end for each line: a spot whose objective is always live (ots_indu_02..05, mode 0) forgets
                            // the volume with a low line, in TU3 too (82C6F430), so it has to be entered again.
                            ++skated;
                            at = spot->center;
                            if (skated % 180 < 45 || skated % 180 >= 100)
                                for (std::size_t axis = 0; axis < 3; ++axis) at[axis] += spot->axes[0][axis] * (spot->half[0] + 1.f);
                            if (skated == 58) { // the goal in the objective box, the target and the personal best in the two DPOs
                                const auto box = host.objective_hud_model();
                                const auto dpo = bridge.dpo_model();
                                if (box.objectives.empty() || box.objectives.front() != "ID_CHALLENGE_OBJECTIVE_BEAT_OWNSPOT" || !dpo || dpo->title != "ID_COMMON_TARGET" ||
                                    dpo->second != static_cast<float>(m.owned_point_requirement) || !dpo->other || dpo->other->title != "ID_DPO_PERSONALBEST")
                                    throw std::runtime_error("the spot's goal or target is not on screen");
                            }
                            if (skated % 180 == 60) telemetry.in_sequence = true;
                            if (skated % 180 == 90) {
                                telemetry.in_sequence = false;
                                telemetry.sequence_completed = telemetry.sequence_ended = true;
                                telemetry.sequence_points = static_cast<float>(skated < 180 ? m.owned_point_requirement - 1 : m.killed_it_groups.front().point_requirement);
                            }
                        }
                        // Once the graph evaluates its objectives (no pin on the player), complete the next owned objective every half second.
                        // The owned group first; once it is complete and the challenge keeps running (Own the Spot goes on for Kill It),
                        // the Kill It groups after 10 s.
                        if (auto* objectives = host.objective_runtime(); objectives && !spot && bridge.running() && !bridge.pinned(0) && frame - last_force >= 30 && answer_at < 0)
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
                        // A race: once the heat runs, the scripted player rides the record's gates, then its split triggers (the last
                        // one is the finish), one every half second.
                        if (bridge.state() == "run_heat" && ++heat_frames > 120 && (heat_frames - 121) % 30 == 0) {
                            if (race_route.empty())
                                for (const auto* list : {"Gates", "SplitTimeTriggers"})
                                    for (const auto& leg : bridge.race_points(list)) race_route.insert(race_route.end(), leg.begin(), leg.end());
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
                    if (m.spot_trigger_volume_id && !found_by_entering(catalog, m)) outcome += " (cannot be discovered)";
                }
            } catch (const std::exception& error) {
                outcome = std::string("error: ") + error.what();
            }
            std::cout.rdbuf(out);
            const auto text = log.str();
            for (std::size_t pos = 0; (pos = text.find("CHALLENGE_LUA", pos)) != std::string::npos; ++pos) ++errors;
            ++total;
            ++outcomes[outcome.starts_with("error") ? "error" : outcome];
            const bool ok = outcome.starts_with("owned") || outcome.starts_with("killed") || outcome.starts_with("finished") || outcome == "no sign-up";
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
    bridge.completion_type = [&](std::string_view) { return stored; };
    score_contests(bridge);
    bridge.player_regular = !goofy;
    std::map<int, std::string> ai; // who each spawned AI skater is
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
    int spawned = 0, people_down = 0; // ==== Hall of Meat ==== a world script's people: the bail's `people` knock the first ones down
    host.set_people({[&](const std::string&, const std::array<float, 16>&) { return ++spawned; }, [&](int) { --spawned; },
                     [&](int handle) { return handle <= people_down; }, [] { return std::string("male_adult_1"); }});
    int contest_frames = 0, contest_answer = -1;
    if (list_volumes)
        for (const auto& volume : mission->volumes)
            std::cout << "CHALLENGE_BRIDGE volume 0x" << std::hex << volume.id << std::dec << ' ' << volume.name << (volume.supported ? "" : " (not a box: " + volume.unsupported_reason + ")") << " centre " << volume.center[0] << ',' << volume.center[1] << ',' << volume.center[2] << std::endl;
    const auto volume_named = [&](const std::string& part) -> const missions::Volume* {
        for (const auto& volume : mission->volumes) // the exact name first (volume_1 beside volume_10, race_univ_02_racegate_FINISH beside .._FINISH_OL)
            if (volume.supported && volume.name == part) return &volume;
        for (const auto& volume : mission->volumes)
            if (volume.supported && volume.name.find(part) != std::string::npos) return &volume;
        return nullptr;
    };
    for (int frame = 1; frame <= frames && !(contest_score && finished); ++frame) {
        telemetry.tick = static_cast<std::uint64_t>(frame);
        telemetry.wiping_out = wipeouts.contains(frame);
        const auto next_bail = bails.upper_bound(frame); // ==== Hall of Meat ==== the values grow over its ticks; the last one ends it
        const auto bail_ticks = [](const std::map<std::string, int>& values) { const auto it = values.find("ticks"); return it == values.end() ? 60 : it->second; };
        const auto bail = next_bail == bails.begin() || frame - std::prev(next_bail)->first >= bail_ticks(std::prev(next_bail)->second) ? bails.end() : std::prev(next_bail);
        telemetry.wipeout_over = false;
        telemetry.in_sequence = telemetry.sequence_completed = false;
        telemetry.gesturing = false;
        telemetry.bail = {};
        people_down = 0;
        if (bail != bails.end()) {
            const int tick = frame - bail->first + 1, ticks = bail_ticks(bail->second);
            const auto value = [&](const char* key, int none) { const auto it = bail->second.find(key); return it == bail->second.end() ? none : it->second; };
            const bool line = value("line", 0) != 0;
            telemetry.wiping_out = !line;
            telemetry.wipeout_over = !line && tick == ticks;
            telemetry.in_sequence = line && tick < ticks;
            telemetry.sequence_completed = line && tick == ticks;
            telemetry.gesturing = value("gesture", 0) != 0;
            auto& out = telemetry.bail;
            out.score = value("score", 0) * tick / ticks;
            out.seconds = static_cast<float>(value("seconds", 0) * tick) / static_cast<float>(ticks);
            out.tweak = value("tweak", -1) == 4 ? (tick - 1) * 4 / ticks : value("tweak", -1);
            for (int bone = 0; bone < std::min(value("bones", 0), 25) && tick >= 10; ++bone) out.bones[static_cast<std::size_t>(bone)] = 4;
            out.pedestrians = value("people", 0);
            people_down = tick >= 10 ? out.pedestrians : 0;
            out.vehicles = value("cars", 0);
            out.dmos = value("objects", 0);
            out.pushed_off = tick % std::max(1, ticks / (value("pushes", 1) + 1)) == 0 && tick < ticks && value("push", -1) >= 0;
            out.push_off_score = out.pushed_off ? static_cast<float>(value("push", 0)) / 100.f : 0.f;
        }
        if (const auto it = distance_changes.find(frame); it != distance_changes.end()) leader_distance = it->second;
        host.set_leader_telemetry(leader_distance, leader_distance);
        if (arrivals.contains(frame)) host.leader_arrived();
        if (const auto it = presses.find(frame); it != presses.end()) {
            if (it->second == "sign-up") { // SignUpHUD::UpdateDPadUp 826660F0
                const auto* activity = bridge.runtime().activity(id);
                bridge.runtime().post({challenge::hash32("cMsgTeleporterSignUp"), {{"ActivityKey", static_cast<float>(activity ? activity->graph.id : 0)}}});
            } else bridge.runtime().post({challenge::hash32(it->second == "yes" ? "cMsgHUDYes" : "cMsgHUDNo"), {}});
        }
        if (const auto it = gotos.find(frame); it != gotos.end()) {
            if (it->second == "away") at[1] += 200.f;
            else if (const auto* volume = volume_named(it->second)) {
                at = volume->center;
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] player moved into " << volume->name << std::endl;
            } else {
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] no box volume named *" << it->second << "*" << std::endl;
            }
        }
        const auto moves = rider_moves.equal_range(frame);
        for (auto it = moves.first; it != moves.second; ++it)
            if (const auto* volume = volume_named(it->second.second)) {
                bridge.set_rider(it->second.first, volume->center);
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
        if (contest_score) { // no forced objective, no faked message: what score_feed.hpp reports of a sequence, through MissionHost::step
            const bool riding = bridge.running() && bridge.state() == "run_round" && !bridge.pinned(0);
            contest_frames = riding ? contest_frames + 1 : 0;
            if (!gotos.empty() && frame >= gotos.begin()->first) {} // --goto took him elsewhere (a timed run's end)
            else if (const auto* spot = riding ? bridge.contest_spot() : nullptr) at = spot->center;
            else if (mission->start) at = {(*mission->start)[12], (*mission->start)[13], (*mission->start)[14]};
            const int beat = contest_frames % 360;
            telemetry.in_sequence = beat > 120 && beat < 240;
            telemetry.in_air = beat > 120 && beat < 180;
            telemetry.air_finished = beat == 180;
            telemetry.air_height = telemetry.air_distance = telemetry.air_finished ? *contest_score / 1000.f : 0.f;
            telemetry.air_wiped = *contest_score <= 0.f;
            telemetry.grind_finished_length = beat == 230 && *contest_score > 0.f ? std::optional<float>(*contest_score / 1000.f) : std::nullopt;
            telemetry.completed_tricks.clear();
            telemetry.completed_trick_groups.clear();
            if (beat == 230 && *contest_score > 0.f) { // a grab and a grind: enough for every round's trick rule
                telemetry.completed_tricks = {"grab", "grind"};
                telemetry.completed_trick_groups = {{"grab"}, {"grind"}};
            }
            telemetry.sequence_ended = beat == 240;
            telemetry.sequence_wiped = telemetry.sequence_ended && *contest_score <= 0.f;
            telemetry.sequence_completed = telemetry.sequence_ended && !telemetry.sequence_wiped;
            telemetry.sequence_tricks = telemetry.sequence_ended ? 3 : 0;
            telemetry.sequence_types.fill(0);
            if (telemetry.sequence_ended) telemetry.sequence_types[1] = telemetry.sequence_types[4] = telemetry.sequence_types[5] = 1; // an air, a grab and a grind
            telemetry.sequence_grind = telemetry.sequence_completed ? *contest_score / 1000.f : 0.f;
            telemetry.sequence_points = telemetry.sequence_completed ? contest_score : std::nullopt;
            if (frame == contest_answer) bridge.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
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
        if (telemetry.wipeout_over.value_or(false))
            if (const auto* objectives = host.objective_runtime()) {
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] bail over:";
                for (std::size_t group = 0; group < objectives->group_count(); ++group) {
                    std::size_t done = 0;
                    for (const auto index : objectives->group_objectives(group)) done += objectives->group_status(group, index) == missions::ObjectiveStatus::complete;
                    std::cout << " group " << group << ' ' << done << '/' << objectives->group_objectives(group).size() << " (" << objectives->group_points(group) << " points";
                    for (const auto index : objectives->group_objectives(group))
                        if (objectives->group_status(group, index) != missions::ObjectiveStatus::complete) std::cout << ", open " << mission->objectives[index].name;
                    std::cout << ')';
                }
                std::cout << std::endl;
            }
        for (int skater = 1; skater < 7 && bridge.running(); ++skater)
            if (bridge.spawned(skater) && !ai.contains(skater)) {
                ai[skater] = bridge.ai_character(skater).value_or("");
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] AI skater " << skater << ": " << (ai[skater].empty() ? "(a team mate of the player's)" : ai[skater]) << " \""
                          << bridge.hud_name(skater) << "\"\n";
            }
        while (const auto central = bridge.take_central()) {
            ++centrals;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] central message " << central->key << " colour " << central->colour << " audio " << central->audio << (central->modified ? " (modified)" : "") << '\n';
        }
        if (const auto dialog = bridge.take_end_dialog()) {
            ++dialogs;
            contest_answer = frame + 30;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] end dialog won=" << dialog->won << " killed=" << dialog->killed << " title=" << dialog->title << " options";
            for (const auto option : dialog->options) std::cout << ' ' << option;
            std::cout << '\n';
        }
        if (const auto type = bridge.take_finished()) {
            finished = type;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] finished type " << *type << '\n';
        }
    }
    const std::string outcome = finished ? (*finished == 2 ? "killed" : *finished == 1 ? "owned" : "abandoned") : bridge.running() ? "running" : "stopped";
    std::cout << "CHALLENGE_BRIDGE end: " << id << " outcome=" << outcome << " state=" << bridge.state() << " completions=" << host.completions() << " failures=" << host.failures()
              << " presented wins=" << host.presented_wins() << " end dialogs=" << dialogs << " central messages=" << centrals << " missing natives=" << bridge.runtime().missing_natives().size() << '\n';
    for (const auto& name : bridge.runtime().missing_natives()) std::cout << "CHALLENGE_BRIDGE missing native " << name << '\n';
    std::set<std::string> seen;
    for (const auto& [skater, names] : expected_ai) {
        const auto who = ai.contains(skater) ? ai[skater] : std::string("nobody");
        if (("|" + names + "|").find("|" + who + "|") == std::string::npos || !seen.insert(who).second) {
            std::cout << "CHALLENGE_BRIDGE FAILED: AI skater " << skater << " is " << who << ", expected one of " << names << ", each once\n";
            return 1;
        }
    }
    if (!expect.empty() && expect != outcome) {
        std::cout << "CHALLENGE_BRIDGE FAILED: expected " << expect << '\n';
        return 1;
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "CHALLENGE_BRIDGE error: " << error.what() << '\n';
    return 1;
}
