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
//        [--contest SCORE]                    plays a contest: its AI skaters ride (as with --ride 1) and score what they land; the player
//                                             stands in a spot of the round and lands a sequence worth SCORE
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
//        [--knock FRAME:N]                    the first N people of its world script lie on the ground for two seconds
//        [--pad FRAME:LT,RT,LX,LY,RX,RY] ...  the triggers and sticks from that frame on
//        [--quit FRAME] [--restart FRAME]     the pause menu's Quit Challenge / Restart Challenge
//        [--leader-distance METERS]           FollowTheLeader distance fed to the predicates (default 5)
//        [--leader-distance-at FRAME:METERS]  ... changed from that frame on
//        [--expect owned|killed|abandoned|running]   exit 1 unless the challenge ended that way
//        [--ride SEED]                        its AI skaters ride their recorded lines (challenge_rider.hpp; straight over to a line that
//                                             begins far away) and every results screen is answered with Continue; what each one did, exit 1
//                                             when one stood still between its start and its end, jumped, or rode inside another
//        [--ground FOLDER]                    ... on the district's own ground, and over the walkable mesh when that folder has its .s3navmesh;
//                                             also exit 1 when one floats, sinks or goes through a wall
//
//   skate3_challenge_bridge_check <game data folder> --all [--frames N] [--no-dlc] [--tsv] [--part K/N] [--only ID,ID] [--path quit|again|restart|bail|retry]
//        (an ID that ends in _: all that begin with it)
//
// Every challenge of the retail catalogue, each on a fresh host: sign up, accept, let the graph reach its running state,
// complete the owned objectives one by one, answer the end dialog with Continue. An Own the Spot is skated instead: a line one
// point short of its target in its volume, then one worth the Kill It target. A Spot Battle or Hall of Meat battle is a Party
// Play game (the game runs those on party_play_host.hpp, not on this bridge): two auto-players play it. One row per challenge (--tsv: tab
// separated: id, family, district, vault, graph, outcome, end state, frames, script errors) and a summary; exit 1 when a
// challenge with a sign-up does not end Owned / Killed, or an Own the Spot's goal and target rows are not on screen.
// --part K/N: every Nth challenge from the Kth (N runs side by side).
// --path: a second into its play, each challenge is left once by the pause menu's Quit (quit; again: and then signed up for anew) or
// Restart, or by a bail; retry answers the first end dialog that offers it. All but quit should then end as the plain sweep does.
//
//   skate3_challenge_bridge_check <game data folder> --scripts [--no-dlc]
//
// Every objective, hint, failure and points script of the catalogue on a scripted run that visits the challenge's volumes and has
// every kind of event in it (a sequence, tricks, a grind, an air, a manual, a bail, markers). Lists what a script could not ask
// or do, and the goals' teleports to a place that is not in the data; exit 1 when there is any (the retail data has some).
//
//   skate3_challenge_bridge_check <game data folder> --props [--no-dlc]
//
// What the challenges do to the world's props (operations, world scripts), one line each, then Connect the Pipes' world script run twice:
// exit 1 unless it spawns its three props at their places, leaves their handles for the goals and takes the first three away again,
// and Commuter Calamity's puts its ten people at the bus stop, the static outside a boundary grows with the time and goes, the posters
// list the goals the original's do, and a finished challenge is played again for the goals chosen.
#include "../../viewer/examples/challenge_bridge.hpp"
#include "challenge_ai_lines.hpp"
#include "challenge_rider.hpp"
#include "living_world_nav.hpp"
#include "npc_intents.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/trick_guide.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include "skate3/collision.hpp"
#include "skate3/viewer/debug_viewer.hpp"
#include "skate3/missions/challenge_data.hpp"
#include "skate3/missions/challenge_natives.hpp"
#include "retail_tu3.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <random>
#include <tuple>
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
// The spot is found, once, when the player first enters its OTSTriggerBoundary with discovery allowed.
bool found_by_entering(const missions::Catalog& catalog, const missions::Mission& m) {
    std::vector<std::string> found;
    viewer::host::MissionHost host(catalog, std::filesystem::path{}, "", m.district, true, false);
    viewer::host::MissionHost::RetailCareer career;
    career.available = career.completed = [](std::string_view) { return false; };
    career.discovery_allowed = [] { return true; };
    career.discovered = [&](std::string_view id) { return std::find(found.begin(), found.end(), id) != found.end(); };
    career.discover = [&](std::string_view id) { found.emplace_back(id); };
    host.set_retail_career(std::move(career));
    for (const auto& volume : m.volumes)
        if (m.spot_trigger_volume_id && volume.id == *m.spot_trigger_volume_id) host.step(volume.center, 1), host.step(volume.center, 2);
    return std::count(found.begin(), found.end(), m.id) == 1;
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
    int frames = 1800, ride = 0;
    std::filesystem::path ground;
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
    std::map<int, viewer::host::GameplayTelemetry::Pad> pads;
    std::map<int, std::size_t> knocks;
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
        else if (arg == "--ride") ride = std::atoi(next().c_str());
        else if (arg == "--ground") ground = next();
        else if (arg == "--leader-distance") leader_distance = static_cast<float>(std::atof(next().c_str()));
        else if (arg == "--leader-distance-at") {
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) distance_changes[std::atoi(spec.c_str())] = static_cast<float>(std::atof(spec.c_str() + colon + 1));
        }
        else if (arg == "--leader-arrive") arrivals.insert(std::atoi(next().c_str()));
        else if (arg == "--wipeout") wipeouts.insert(std::atoi(next().c_str()));
        else if (arg == "--quit") quits.insert(std::atoi(next().c_str()));
        else if (arg == "--restart") restarts.insert(std::atoi(next().c_str()));
        else if (arg == "--pad") { // FRAME:LT,RT,LX,LY,RX,RY
            std::istringstream spec(next());
            int at = 0;
            spec >> at;
            auto& pad = pads[at];
            for (auto* value : {&pad.left_trigger, &pad.right_trigger, &pad.left[0], &pad.left[1], &pad.right[0], &pad.right[1]}) spec.ignore() >> *value;
        }
        else if (arg == "--knock") { // FRAME:N: the first N people of the challenge's world script lie on the ground for two seconds
            const auto spec = next();
            if (const auto colon = spec.find(':'); colon != std::string::npos) knocks[std::atoi(spec.c_str())] = static_cast<std::size_t>(std::atoi(spec.c_str() + colon + 1));
        }
        else if (arg == "--expect") expect = next();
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
    challenge::RetailCatalogStats stats;
    const auto catalog = challenge::build_retail_catalog(db, catalog_options, nullptr, &stats);
    if (id == "--scripts") {
        std::map<std::string, std::set<std::string>> problems; // error -> the scripts
        std::size_t scripts = 0;
        auto* const out = std::cout.rdbuf();
        for (const auto& m : catalog.missions) {
            for (const auto& o : m.objectives) {
                scripts += 1 + o.hints.size() + o.failures.size() + !o.points_valid.empty();
                const auto places = [&](const std::vector<missions::PresentationEvent>& events) {
                    for (const auto& event : events)
                        if (event.type == 8 && !event.arg1.empty() && !catalog.place(m, event.arg1)) problems["event: a teleport to a place that is not in the data"].insert(o.name + " -> " + event.arg1);
                };
                places(o.activation_events), places(o.completion_events), places(o.failure_events);
                for (const auto& hint : o.hints) places(hint.events);
                for (const auto& failure : o.failures) places(failure.events);
            }
            std::ostringstream log;
            std::cout.rdbuf(log.rdbuf());
            try {
                viewer::host::MissionHost host(catalog, std::filesystem::path{}, m.id, m.district, true, false);
                if (host.restart(m.id)) {
                    host.set_retail_graph(true); // nothing ends the challenge
                    host.set_leader_telemetry(5.f, 5.f);
                    host.set_native_host([](std::string_view api, const auto&) -> std::optional<missions::NativeValue> { // the live park's (main.cpp)
                        if (api.starts_with("Terrain.") || api.starts_with("ObjectDropper.")) return missions::NativeValue{1.0};
                        return std::nullopt;
                    });
                    challenge::Runtime runtime(db);
                    challenge::WorldScripts world_scripts(runtime, db); // (every command it has was given)
                    viewer::host::MissionWorldView view; // (its people are all down)
                    world_scripts.spawn_person = [&](const std::string&, const auto&) { return view.people_down.emplace_back(static_cast<std::uint32_t>(view.people_down.size()) + 1); };
                    world_scripts.begin(catalog, m);
                    for (const auto& script : m.world_scripts) world_scripts.command(script.id, "start"), world_scripts.command(script.id, "spawnDMOs");
                    if (!m.world_scripts.empty()) for (int i = 0; i < 4; ++i) runtime.update();
                    host.set_shared_vars([&](std::uint64_t script) { return world_scripts.shared(script); });
                    host.set_world_view(view);
                    std::vector<missions::Point> places(1, m.start ? missions::Point{(*m.start)[12], (*m.start)[13], (*m.start)[14]} : missions::Point{});
                    for (const auto& volume : m.volumes) places.push_back(volume.center);
                    const missions::Frame::Trick trick{"fs_kickflip", {"fliptricks", "grinds", "fsgrabs", "multi_trick", "ground_tricks", "manuals"}};
                    constexpr int phases = 14;
                    for (int tick = 1; tick <= phases * static_cast<int>(places.size() + 2); ++tick) {
                        const int phase = tick % phases;
                        viewer::host::GameplayTelemetry t;
                        t.tick = static_cast<std::uint64_t>(tick);
                        t.in_sequence = phase >= 1 && phase <= 7;
                        t.on_ground = phase < 4 || phase > 5;
                        t.in_air = !t.on_ground;
                        t.grinding = phase == 2;
                        t.manualing = phase == 6;
                        t.manual_time = t.manual_length = 5;
                        t.speed = 5;
                        if (phase == 2) t.events.begun_tricks = {trick.name}, t.events.begun_trick_groups = trick.groups;
                        if (phase == 3) t.events.tricks = {trick}, t.events.grind_length = 20.f, t.events.pushes = 1, t.events.pump = 1.f;
                        if (phase == 6) t.events.air_finished = true, t.events.air_height = 5, t.events.air_spin_degrees = 360, t.events.air_body_flips = 1;
                        if (phase == 8) t.events.sequence_ended = t.events.sequence_completed = true, t.events.sequence_points = 50000;
                        t.wiping_out = phase >= 9 && phase <= 11;
                        if (t.wiping_out) t.bail.emplace().scoring = phase < 11, t.bail->score = 500000, t.bail->seconds = 9, t.bail->tweak = 0, t.bail->bones.fill(4), t.events.push_off = 1.f;
                        if (phase == 12) host.note_session_marker_set();
                        if (phase == 13) host.note_session_marker_used();
                        auto* objectives = host.objective_runtime();
                        for (std::size_t group = 0; group < objectives->group_count(); ++group)
                            for (std::size_t place = 0; place < objectives->group_size(group); ++place) objectives->set_group_status(group, place, missions::ObjectiveStatus::active);
                        host.step(places[static_cast<std::size_t>(tick / phases) % places.size()], static_cast<std::uint64_t>(tick), &t);
                        for (const auto& result : host.objective_results())
                            if (!result.error.empty()) problems[(result.value ? "script: " : "PORT: ") + result.error].insert(result.objective.starts_with(m.id) ? result.objective : m.id + " " + result.objective);
                    }
                }
            } catch (const std::exception& error) {
                problems[std::string("exception: ") + error.what()].insert(m.id);
            }
            std::cout.rdbuf(out);
        }
        for (const auto& [error, who] : problems) {
            std::cout << error << "  [" << who.size() << "]";
            for (const auto& name : who) std::cout << ' ' << name;
            std::cout << std::endl;
        }
        std::cout << "OBJECTIVE_SCRIPTS " << catalog.missions.size() << " challenges, " << scripts << " scripts, " << problems.size() << " different problems" << std::endl;
        return problems.empty() ? 0 : 1;
    }
    if (id == "--props") {
        for (const auto& m : catalog.missions) {
            for (const auto& o : m.prop_operations)
                std::cout << m.id << '\t' << (o.type == 0 ? "Reset" : o.type == 1 ? "Clear" : o.type == 2 ? "Save" : "?") << '\t' << o.volume.name << (o.volume.supported ? "" : " (not a box)")
                          << (m.redo_props_on_restart ? "\tagain on a restart" : "") << '\n';
            for (const auto& s : m.world_scripts) std::cout << m.id << "\tscript " << s.id << '\t' << s.commands.size() << " commands, " << s.splines.size() << " splines\n";
            for (const auto& s : m.scenes) std::cout << m.id << "\tscene " << s << '\n';
            for (const auto& s : m.signup_scenes) std::cout << m.id << "\tfirst sign-up " << s << '\n';
        }
        bool there = true; // every cutscene a challenge names is in the scene directory, the DLC packs' with them (some records hold an empty or a dummy name)
        {
            const auto& directory = assets::trick_guide::scene_file(data / "big" / "miscboot.big", "scene");
            const auto word = [&](std::size_t at) { return std::uint32_t(directory[at]) << 24 | std::uint32_t(directory[at + 1]) << 16 | std::uint32_t(directory[at + 2]) << 8 | directory[at + 3]; };
            std::set<std::uint32_t> known;
            for (std::size_t i = 0; i < word(8); ++i) known.insert(word(16 + i * 104));
            for (const auto& m : catalog.missions)
                for (const auto* list : {&m.scenes, &m.signup_scenes})
                    for (const auto& s : *list)
                        if (!known.contains(assets::trick_guide::scene_hash(s)) && !s.starts_with('#') && !s.starts_with("No NIS")) {
                            std::cout << m.id << " names a scene that is not there: " << s << '\n';
                            there = false;
                        }
            std::cout << "SCENES of every challenge: " << (there ? "ok" : "WRONG") << std::endl;
        }
        const auto* lesson = catalog.find("tut_skpk_02");
        if (!lesson) return 1;
        challenge::Runtime runtime(db);
        challenge::WorldScripts scripts(runtime, db);
        std::vector<std::pair<std::uint64_t, std::array<float, 16>>> spawned;
        std::vector<std::uint32_t> removed;
        scripts.spawn_prop = [&](std::uint64_t model, const std::array<float, 16>& at) { spawned.emplace_back(model, at); return static_cast<std::uint32_t>(spawned.size()); };
        scripts.remove_prop = [&](std::uint32_t serial) { removed.push_back(serial); };
        constexpr std::uint64_t script = 3202084649600025325ull;
        scripts.begin(catalog, *lesson);
        bool ok = scripts.shared(script) && scripts.shared(script)->empty() && !scripts.shared(1);
        for (int run = 0; run < 2; ++run) {
            scripts.command(script, "spawnDMOs");
            ok = ok && scripts.running(script);
            for (int i = 0; i < 4; ++i) runtime.update();
            ok = ok && !scripts.running(script);
        }
        const auto vars = scripts.shared(script).value_or(std::map<std::string, double>{});
        const std::map<std::string, double> handles{{"dmoHandle1", 4}, {"dmoHandle2", 5}, {"dmoHandle3", 6}};
        const auto* place = catalog.locator(*lesson, "Pylon_DMO_1004");
        for (const auto& [model, at] : spawned) std::cout << "tut_skpk_02 spawns model " << model << " at " << at[12] << ',' << at[13] << ',' << at[14] << '\n';
        ok = ok && vars == handles && spawned.size() == 6 && spawned[0].first == 187346538694407ull && spawned[2].first == 421877522859783ull && place && spawned[1].second == place->matrix &&
             removed == std::vector<std::uint32_t>{1, 2, 3};
        scripts.end();
        ok = ok && removed.size() == 6 && !scripts.shared(script);
        std::cout << "WORLD_SCRIPTS Connect the Pipes: " << (ok ? "ok" : "WRONG") << std::endl;
        const auto* calamity = catalog.find("hom_indu_02"); // the first stands at the start of a spline, the others at nine locators
        const auto people = calamity ? challenge::WorldScripts::people(db, catalog, *calamity) : std::vector<std::array<float, 16>>{};
        bool queue = people.size() == 10 && std::abs(people[0][12] + 119.84f) < .01f && std::abs(people[0][14] + 197.87f) < .01f;
        for (std::size_t i = 1; queue && i < people.size(); ++i) {
            const auto* stand = catalog.locator(*calamity, "hom_indu_02_ws_pedgather_0" + std::to_string(i));
            queue = stand && stand->matrix == people[i];
        }
        std::cout << "WORLD_SCRIPTS Commuter Calamity's people: " << (queue ? "ok" : "WRONG") << std::endl;
        const auto plays = [&](const char* challenge, std::vector<std::string> names) { const auto* m = catalog.find(challenge); return m && m->scenes == names; };
        const bool scenes = plays("ftl_univ_01", {"07_ProChallenge_Dyrdek"}) && plays("street_univ_01", {"Sk3_Win_Med_3_Stoked"}) && plays("race_indu_01", {"Win_Med_2_SurprisedWin"}) && plays("ots_univ_01", {"ots_univ_01_intro"}) && plays("photo_anyw_11", {});
        std::cout << "CUTSCENES with characters: " << (scenes ? "ok" : "WRONG") << std::endl;
        challenge::Managers effects(runtime, nullptr); // Effects.StartEffect(OOB, 5): half static after half the time, none once the player is back
        effects.start_effect(challenge::Managers::OOB, 5.f);
        for (int i = 0; i < 150; ++i) effects.update();
        const float half = effects.out_of_bounds();
        effects.reset_effect(challenge::Managers::OOB);
        const bool grain = std::abs(half - .5f) < .01f && effects.out_of_bounds() == 0.f;
        std::cout << "STATIC outside a boundary: " << (grain ? "ok" : "WRONG") << std::endl;
        // The camera man calls the player over at a film's sign-up, once; and the pause menu of a film lists its goals, a contest's does not.
        const auto *film = catalog.find("film_univ_01"), *contest = catalog.find("street_univ_01"), *early = catalog.find("film_univ_05");
        bool call = film && film->start && contest && early && film->called_out && !early->called_out && film->lists_objectives && early->lists_objectives && !contest->lists_objectives;
        if (call) {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, film->id, film->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.step({(*film->start)[12], (*film->start)[13], (*film->start)[14]}, 1);
            bridge.advance(1, 0.f);
            const auto lines = bridge.take_speech_requests();
            bridge.advance(2, 0.f);
            call = std::count_if(lines.begin(), lines.end(), [](const auto& line) { return line.character == 40 && line.id == 703; }) >= 1 && bridge.take_speech_requests().empty();
        }
        std::cout << "CAMERA MAN at a sign-up, goals in the pause menu: " << (call ? "ok" : "WRONG") << std::endl;
        // What a sign-up poster lists: goals with their numbers and without the hidden ones; a race's and an Own the Spot's own lines; nothing for a lesson.
        viewer::host::MissionHost posters(catalog, std::filesystem::path{}, "film_univ_05", "DIST_University", true, false);
        const auto lists = [&](const char* challenge, std::vector<std::string> own, std::vector<std::string> kill) {
            const auto* m = catalog.find(challenge);
            const bool same = m && posters.goal_rows(*m, false) == own && posters.goal_rows(*m, true) == kill && posters.killable(*m) == !kill.empty();
            if (!same) std::cout << challenge << " lists other goals\n";
            return same;
        };
        const bool race = lists("race_dwtn_02", {"Win the Race"}, {"Win The Race In Under 01:05.00"}), spot = lists("ots_univ_01", {"Beat a score of 700"}, {"Beat a score of 1,000"}),
                   hides = lists("film_dwtn_03", {"Manual each table"}, {"Manual Then Unique Flip Off Each Table"}), follow = lists("ftl_univ_02", {"Stay within 300.0 ft"}, {}),
                   smack = lists("hom_indu_06", {"Bail into 5 smackable objects"}, {"Bail into 8 smackable objects"}), lesson_goals = lists("tut_sksc_01", {}, {});
        const bool goals = race && spot && hides && follow && smack && lesson_goals;
        std::cout << "GOALS on the sign-up poster: " << (goals ? "ok" : "WRONG") << std::endl;
        // A finished challenge from the Challenge Map again: to own it the card has the Own It goals, to kill it the Kill It goals.
        // A goal's guide lines are up while it is live: those of the goals on the card, of a film with steps the step's alone.
        using Goals = std::set<std::string>;
        const auto card = [&](const missions::Mission* m, int replay, int finished = 0) {
            std::pair<std::size_t, Goals> out{99, {}};
            if (!m || !m->start) return out;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.map_signup(m->id, replay);
            host.accept_selected();
            viewer::host::GameplayTelemetry telemetry;
            telemetry.on_ground = true;
            for (int frame = 1; frame <= 1800 && bridge.state() != "challenge_running"; ++frame) {
                telemetry.tick = static_cast<std::uint64_t>(frame);
                host.step({(*m->start)[12], (*m->start)[13], (*m->start)[14]}, telemetry.tick, &telemetry);
                bridge.advance(1.f / 60.f);
            }
            if (bridge.state() != "challenge_running") return out;
            while (finished-- > 0) host.objective_runtime()->force_next();
            out.first = host.card_group();
            for (const auto& guide : m->spline_indicators)
                if (host.guides_up(guide.objective)) out.second.insert(m->objectives[guide.objective].name);
            return out;
        };
        const auto to_own = card(film, 0), to_kill = card(film, 1);
        const bool replays = to_own.first == 0 && to_kill.first == 1;
        std::cout << "OWN IT or KILL IT again: " << (replays ? "ok" : "WRONG") << std::endl;
        const auto* moving = catalog.find("film_univ_09");
        const std::vector<Goals> glowing{to_own.second, to_kill.second, card(moving, -1).second, card(moving, -1, 1).second, card(moving, -1, 3).second};
        const bool guided = glowing == std::vector<Goals>{{"film_univ_01_1", "film_univ_01_2", "film_univ_01_3", "film_univ_01_4", "film_univ_01_4b"},
                                                          {"film_univ_01_6", "film_univ_01_7", "film_univ_01_8", "film_univ_01_9", "film_univ_01_9b"}, {}, {"tut_univ_01_0"}, {"tut_univ_01_1"}};
        for (std::size_t i = 0; !guided && i < glowing.size(); ++i)
            for (const auto& goal : glowing[i]) std::cout << "guide lines, case " << i << ": " << goal << '\n';
        std::cout << "GUIDE LINES of the live goals: " << (guided ? "ok" : "WRONG") << std::endl;
        // A film that wants different tricks lists the ones that counted, and the trick display's lines about big airs are off meanwhile.
        const auto counted = [&]() -> std::vector<std::string> {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, film->id, film->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const auto rail = std::find_if(film->volumes.begin(), film->volumes.end(), [](const auto& volume) { return volume.id == 2415451017807622ull; });
            if (rail == film->volumes.end() || bridge.film_tricks() || !bridge.trick_context()) return {};
            host.restart(film->id);
            viewer::host::GameplayTelemetry telemetry;
            telemetry.on_ground = true;
            for (int frame = 1, played = 0; frame <= 2400; ++frame) {
                telemetry.tick = static_cast<std::uint64_t>(frame);
                telemetry.events = {};
                if (bridge.state() == "challenge_running") ++played;
                if (played == 80) return bridge.film_tricks() && !bridge.trick_context() ? *bridge.film_tricks() : std::vector<std::string>{};
                telemetry.in_sequence = telemetry.grinding = played >= 10 && played < 40;
                if (played == 30) telemetry.events.tricks = {{"boardslide", {"grinds"}}};
                telemetry.events.sequence_ended = telemetry.events.sequence_completed = played == 40;
                host.step(rail->center, telemetry.tick, &telemetry);
                bridge.advance(1.f / 60.f);
            }
            return {};
        };
        // An Own the Spot's set-up drops the line the player is in, once.
        const auto drops = [&](const char* challenge) {
            const auto* m = catalog.find(challenge);
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            int times = 0;
            for (int frame = 1; frame <= 120; ++frame) { bridge.advance(1.f / 60.f); times += bridge.take_reset_scoring(); }
            return times;
        };
        const bool clean = drops("ots_univ_01") == 1 && drops("film_univ_01") == 0;
        std::cout << "OWN THE SPOT starts with a clean line: " << (clean ? "ok" : "WRONG") << std::endl;
        // A 1-Up: whoever does not beat the score to beat gets a letter.
        const auto letter = [&] {
            const auto* m = catalog.find("1up_sksc_01");
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            for (int frame = 1; frame <= 6000; ++frame) {
                bridge.advance(1.f / 60.f);
                if (const auto letters = bridge.take_letters()) return letters->count == 1 && !letters->skate && letters->local;
            }
            return false;
        };
        const bool spelled = letter(), listed = call && counted() == std::vector<std::string>{"boardslide"};
        std::cout << "LETTERS of a 1-Up: " << (spelled ? "ok" : "WRONG") << std::endl;
        std::cout << "TRICKS a film has counted: " << (listed ? "ok" : "WRONG") << std::endl;
        // Signing up: what is said at the poster, on accepting and on declining it; an Own the Spot starts at once; where two challenges have
        // their sign-up the player is asked which; and over a running challenge (a Retry) D-pad up signs up for nothing.
        using Line = std::pair<int, int>;
        const auto says = [&](const char* challenge, Line poster, Line accept, Line decline) {
            const auto* m = catalog.find(challenge);
            const auto is = [](const missions::Mission::SpokenLine& line, Line wanted) { return line.character == wanted.first && line.id == wanted.second; };
            return m && is(m->poster_line, poster) && is(m->accept_line, accept) && is(m->decline_line, decline);
        };
        const bool lines_said = says("photo_univ_05", {37, 6837}, {37, 0}, {37, 1703}) && says("film_univ_07", {104, 0}, {40, 0}, {5, 1703}) &&
                                says("otl_univ_01", {104, 0}, {77, 1704}, {77, 1703}) && says("tut_sksc_01", {104, 0}, {40, 0}, {31, 5706});
        const auto up_at = [&](const char* challenge, auto&& prepare) {
            const auto* m = catalog.find(challenge);
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            prepare(host);
            host.step({(*m->start)[12], (*m->start)[13], (*m->start)[14]}, 1);
            host.input(XINPUT_GAMEPAD_DPAD_UP, false, false, false);
            return std::tuple{host.modal(), host.take_signup_choice(), host.active_mission() ? host.active_mission()->id : std::string()};
        };
        const auto nothing = [](auto&) {};
        const bool ups = up_at("film_univ_01", nothing) == std::tuple{true, false, std::string()} && up_at("hom_indu_04", nothing) == std::tuple{false, true, std::string()} &&
                         up_at("film_univ_01", [](auto& host) { host.select_signup("ots_univ_01"); }) == std::tuple{false, false, std::string("ots_univ_01")} &&
                         up_at("film_univ_01", [](auto& host) { host.restart("film_univ_01"); }) == std::tuple{false, false, std::string("film_univ_01")} &&
                         up_at("film_univ_01", [](auto& host) { host.set_signup_allowed(false); }) == std::tuple{false, false, std::string()};
        // An anywhere photo has no place: the story's own sign-up brings its poster where the player is (photo_anyw_11 at the first milestone).
        const bool placeless = [&] {
            const auto* photo = catalog.find("photo_anyw_11");
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, "", "DIST_University", true, false);
            if (!photo || !host.select_signup(photo->id)) return false;
            assets::MissionEntryModel poster;
            host.fill(poster, {"Ann"}); // (its text names the first teammate)
            return host.modal() && poster.view == assets::MissionEntryModel::View::confirmation && poster.title == photo->title &&
                   poster.description.find("Ann") != std::string::npos && poster.description.find('{') == std::string::npos && host.accept_selected() && host.active_mission() && host.active_mission()->id == photo->id;
        }();
        std::cout << "SIGNING UP: " << (lines_said && ups && placeless ? "ok" : !lines_said ? "WRONG (the lines)" : !ups ? "WRONG (D-pad up)" : "WRONG (a photo without a place)") << std::endl;
        // An Own the Lot's sign: the list of its games by kind; A brings a game's own poster, B the list again, and A on the poster starts the game.
        bool chosen = false;
        if (const auto* lot = catalog.find("otl_univ_01")) {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, "", lot->district, true, false);
            viewer::host::MissionHost::RetailCareer career;
            career.available = career.discovered = [](std::string_view) { return true; };
            career.completed = [](std::string_view id) { return id == "otl_univ_01_gap_01"; };
            host.set_retail_career(std::move(career));
            host.set_graph_flow(true);
            host.map_signup(lot->id);
            assets::MissionEntryModel poster;
            const auto press = [&](WORD button) {
                host.input(button, false, false, false);
                host.input(0, false, false, false);
                host.fill(poster);
            };
            const auto called = [&](const char* game) { return catalog.find(game)->title; };
            const std::vector<std::pair<std::string, int>> all{{"ID_CHALLENGE_TYPE_ACCUMULATION", 2}, {'#' + called("otl_univ_01_accu_02"), 0}, {"ID_CHALLENGE_TYPE_GAP", 2}, {'#' + called("otl_univ_01_gap_01"), 1},
                                                               {"ID_CHALLENGE_TYPE_TAG", 2}, {'#' + called("otl_univ_01_tag_01"), 0}, {'#' + called("otl_univ_01_tag_02"), 0}, {"ID_OTL_OFFLINE_SIMULPLAY", 2},
                                                               {'#' + called("otl_univ_01_simul_01"), 0}, {"ID_CHALLENGE_TYPE_GROUPTRICKLIST", 2}, {'#' + called("otl_univ_01_trick_01"), 0}};
            press(0);
            const bool listed_all = poster.title == lot->title && poster.lot_games == all;
            host.lot_row = 6;
            press(XINPUT_GAMEPAD_A);
            const bool shown_one = host.modal() && poster.title == called("otl_univ_01_tag_02") && poster.lot_games.empty();
            press(XINPUT_GAMEPAD_B);
            const bool back = host.modal() && poster.title == lot->title && poster.lot_games == all;
            host.lot_row = 6;
            press(XINPUT_GAMEPAD_A);
            press(XINPUT_GAMEPAD_A);
            chosen = listed_all && shown_one && back && !host.modal() && host.active_mission() && host.active_mission()->id == "otl_univ_01_tag_02";
            if (!chosen) std::cout << "GAMES list " << listed_all << ", a poster " << shown_one << ", back " << back << ", started " << (host.active_mission() ? host.active_mission()->id : "-") << '\n';
        }
        std::cout << "GAMES of an Own the Lot: " << (chosen ? "ok" : "WRONG") << std::endl;
        // Goofy vs Regular: two pros of the player's own stance beside them, the three of the other one against them; by their proper names.
        const auto* versus = catalog.find("street_indu_03");
        const auto names = [&](bool regular) {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, versus->id, versus->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            bridge.player_regular = regular;
            bridge.side_mates = {2, 0};
            bridge.localize = [](const std::string& key) { return std::optional(key); };
            host.restart(versus->id);
            for (int frame = 1; frame <= 60; ++frame) bridge.advance(1.f / 60.f);
            std::vector<std::string> out;
            for (int skater = 1; skater <= 5; ++skater) out.push_back(bridge.hud_name(skater));
            return out;
        };
        const std::string busenitz = "ID_COMMON_DENNIS_BUSENITZ", kalis = "ID_COMMON_JOSH_KALIS", koston = "ID_COMMON_ERIC_KOSTON", cole = "ID_COMMON_CHRIS_COLE", reynolds = "ID_COMMON_ANDREW_REYNOLDS",
                          lizard = "ID_COMMON_LIZARDKING";
        const bool sides = versus && names(true) == std::vector{lizard, cole, busenitz, kalis, koston} && names(false) == std::vector{koston, busenitz, cole, reynolds, lizard};
        std::cout << "GOOFY VS REGULAR's skaters: " << (sides ? "ok" : "WRONG") << std::endl;
        // The scenes of a first sign-up: the career's first two contests share one, an Own the Lot's come with its first game, which waits for
        // them at its start; no second time.
        std::map<std::string, int, std::less<>> seen;
        bool waited = true;
        const auto introduced = [&](const missions::Mission* m) {
            std::vector<std::string> shown;
            if (!m) return shown;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            bridge.presents_nis = true;
            bridge.managers().discovery = seen;
            host.restart(m->id);
            for (int frame = 0, left = 0; frame < 900; ++frame) {
                bridge.advance(1.f / 60.f);
                if (bridge.take_player_move()) bridge.player_arrived();
                if (left > 0 && --left == 0) bridge.nis_finished();
                waited = waited && (left == 0 || (bridge.state() != "setup_challenge" && bridge.state() != "wait_for_load" && bridge.state() != "countdown"));
                if (left > 0) continue;
                if (const auto nis = bridge.take_nis_request()) { shown.push_back(nis->scene); left = 200; }
            }
            seen = bridge.managers().discovery;
            return shown;
        };
        const auto lot_game = std::find_if(catalog.missions.begin(), catalog.missions.end(), [](const auto& m) { return m.lot_parent_key == assets::attrib_hash64("otl_univ_01"); });
        const auto first_contest = introduced(catalog.find("street_univ_01")), second_contest = introduced(catalog.find("vert_univ_01"));
        const auto* game = lot_game == catalog.missions.end() ? nullptr : &*lot_game;
        const auto first_game = introduced(game), second_game = introduced(game);
        const std::string series = "07_Street_Tranny_Series";
        const bool first_signups = std::count(first_contest.begin(), first_contest.end(), series) == 1 && std::count(second_contest.begin(), second_contest.end(), series) == 0 && waited &&
                                   first_game == std::vector<std::string>{"05_Meet_OTL_Ambassador", "otl_univ_01_intro"} && second_game.empty();
        std::cout << "SCENES of a first sign-up: " << (first_signups ? "ok" : waited ? "WRONG" : "WRONG (the game does not wait)") << std::endl;
        // The Challenge Map: its lists in the original's order, the team challenges on top with an empty line under them, the rows in their groups
        // and by name.
        assets::ChallengeMapModel map;
        const auto worlds = viewer::host::WorldDirectory::from_game_data(data, {});
        posters.set_worlds(&worlds);
        const std::vector<std::string> mates{"Ann", "Bob", "Cem", "Dee"};
        posters.populate_map(map, mates);
        const auto plain = [](const std::u16string& text) { std::string out; for (const char16_t c : text) out += c < 128 ? static_cast<char>(c) : '?'; return out; };
        const auto rows = [&](const std::vector<assets::ChallengeMapModel::Item>& items) { // a heading in brackets
            std::vector<std::string> out;
            for (const auto& item : items) out.push_back(item.header ? '[' + plain(item.text) + ']' : plain(item.text));
            return out;
        };
        const auto lists_shown = rows(map.listings.at(0).items);
        const auto list = [&](std::string_view name) {
            for (const auto& tab : map.listings) for (const auto& item : tab.items) if (plain(item.text) == name) return rows(item.children);
            return std::vector<std::string>();
        };
        const auto headings = [&](std::string_view name) { auto all = list(name); std::erase_if(all, [](const std::string& row) { return !row.starts_with('['); }); return all; };
        const auto photos = list("Photo");
        const auto easy = std::find(photos.begin(), photos.end(), "The Easy Spot");
        const bool ordered = lists_shown == std::vector<std::string>{"Team Challenges", "[   ]", "1-Up", "Deathrace", "Film", "Getting Started", "Hall Of Meat", "Own The Lot", "Own The Spot", "Photo",
                                                                     "Pros", "Team Promos", "Street Contests", "Training", "Tranny Contests"},
                   grouped = headings("Team Challenges") == std::vector<std::string>{"[ID_PATH_NAME_PROMO_ADS]", "[ID_PATH_NAME_PROMO_BILLBOARDS]", "[ID_PATH_NAME_PROMO_FILM]", "[ID_PATH_NAME_RACE]", "[ID_PATH_NAME_STREET]",
                                                                                     "[ID_PATH_NAME_VERT]"} &&
                             headings("Street Contests").empty() && easy != photos.end() && easy + 1 != photos.end() && easy[1] == "TSM Cover";
        if (!ordered || !grouped)
            for (const auto& tab : map.listings)
                for (const auto& item : tab.items) {
                    std::cout << plain(item.text) << ':';
                    for (const auto& row : rows(item.children)) std::cout << ' ' << row << ';';
                    std::cout << '\n';
                }
        std::cout << "CHALLENGE MAP's lists: " << (ordered && grouped ? "ok" : ordered ? "WRONG (their rows)" : "WRONG (their order)") << std::endl;
        // Every row with a place has its challenge's icon; Skate School, the parks and the packs' worlds have their own pictures, a park no icons.
        const auto drawn = [&](const char* challenge, const char* icon, const char* picture, bool park, const char* world) {
            for (const auto& tab : map.listings)
                for (const auto& item : tab.items)
                    for (const auto& row : item.children)
                        if (row.mission_id == challenge) return row.map_icon == icon && row.map_texture == picture && row.map_park == park && row.map_world == world && row.map_offset.has_value() == !park;
            return false;
        };
        bool pictured = drawn("photo_univ_05", "mini_spotphoto", "", false, "") && drawn("tut_sksc_01", "mini_tutorial", "map_skateschool", false, "") &&
                        drawn("film_univ_09", "mini_spotfilm", "map_skatepark_basic", true, "") &&
                        (no_dlc || drawn("otl_dwmc_01", "mini_activities", "map_danny", false, "dlc_dw_megacompound"));
        for (const auto& tab : map.listings)
            for (const auto& item : tab.items)
                for (const auto& row : item.children)
                    if (row.map_offset && row.map_icon.empty()) { std::cout << row.mission_id << " has no icon\n"; pictured = false; }
        std::cout << "CHALLENGE MAP's icons and pictures: " << (pictured ? "ok" : "WRONG") << std::endl;
        // The Locations tab leaves out what the career has not opened yet: the parks, the Maloof courses and the Black Box park; never Skate School.
        std::set<std::uint32_t> given;
        viewer::host::MissionHost newcomer(catalog, std::filesystem::path{}, "", "DIST_University", false, false);
        newcomer.set_worlds(&worlds);
        newcomer.unlock_query = [&](std::uint32_t, std::uint32_t item) { return given.contains(item); };
        const auto places = [&] {
            assets::ChallengeMapModel tabs;
            newcomer.populate_map(tabs);
            std::set<std::string> out;
            for (const auto& item : tabs.listings.back().items) for (const auto& row : item.children) if (!row.header) out.insert(row.mission_id);
            return out;
        };
        const auto standing = newcomer.career_standing();
        const auto offered = places();
        for (const char* name : {"startpark", "industrialpark", "downtownpark", "megapark", "dist_maloof_street", "dist_maloof_vert", "dist_blackboxpark"}) given.insert(assets::native_unlock_name_hash(name));
        const auto later = places();
        std::vector<std::string> opened;
        for (const auto& map_row : later) if (!offered.contains(map_row)) opened.push_back(map_row);
        const bool locks = opened == std::vector<std::string>{"fe:dist_blackboxpark", "fe:dist_maloof_street", "fe:dist_maloof_vert", "park:dist_downtownpark_full", "park:dist_industrialpark_full",
                                                              "park:dist_megapark_full", "park:dist_startpark_full", "park:dist_startpark_progression"} &&
                           offered.contains("fe:dist_skateschool") && offered.contains("fe:dist_university_library") && newcomer.career_standing() != standing;
        if (!locks) {
            std::cout << "at first:";
            for (const auto& map_row : offered) std::cout << ' ' << map_row;
            std::cout << "\nopened:";
            for (const auto& map_row : opened) std::cout << ' ' << map_row;
            std::cout << '\n';
        }
        std::cout << "CHALLENGE MAP's locked places: " << (locks ? "ok" : "WRONG") << std::endl;
        // The team's photos and films: four of each teammate, skated as them and naming them.
        std::map<int, int> starring;
        bool named = true;
        for (const auto& m : catalog.missions) ++starring[m.teammate];
        for (const auto& tab : map.listings)
            for (const auto& item : tab.items)
                for (const auto& row : item.children)
                    if (const auto* m = catalog.find(row.mission_id); m && m->teammate)
                        if (const auto words = plain(row.description); words.find('{') != std::string::npos || words.find(mates.at(static_cast<std::size_t>(m->teammate - 1))) == std::string::npos) {
                            std::cout << m->id << ": " << words << '\n';
                            named = false;
                        }
        starring.erase(0);
        const bool team = named && starring == std::map<int, int>{{1, 4}, {2, 4}, {3, 4}, {4, 4}};
        std::cout << "PHOTOS AND FILMS of the team: " << (team ? "ok" : "WRONG") << std::endl;
        // The round minimap: between challenges what can be started around here; in a race and a follow challenge the other skaters, the next gates or
        // the finish. A contest has none, a lesson hides it while it needs the screen. And only a race is seen from the high camera.
        struct Dial { bool shown{}, high{}; std::vector<std::string> pictures; };
        const auto dial = [&](const char* challenge, std::string_view state) {
            Dial out;
            const auto* m = catalog.find(challenge);
            if (!m) return out;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            const auto play = [&] { bridge.advance(1.f / 60.f); if (bridge.take_player_move()) bridge.player_arrived(); };
            for (int frame = 0; frame < 2400 && bridge.state() != state; ++frame) play();
            for (int frame = 0; frame < 10; ++frame) play();
            const auto type = m->challenge_type;
            if (type == 19) bridge.set_rider(1, {});
            out.shown = bridge.state() == state && bridge.minimap_shown();
            out.high = bridge.high_camera();
            for (const auto& icon : bridge.minimap_icons(type == 23 ? std::optional(missions::Point{}) : std::nullopt)) out.pictures.push_back(icon.picture);
            std::cout << "MINIMAP " << challenge << ' ' << bridge.state() << (out.shown ? " shown" : " hidden");
            for (const auto& picture : out.pictures) std::cout << ' ' << picture;
            std::cout << '\n';
            return out;
        };
        posters.step({}, 1);
        const auto around = posters.minimap_icons();
        const auto has = [&](std::string_view picture) { return std::any_of(around.begin(), around.end(), [&](const auto& icon) { return icon.picture == picture; }); };
        const auto race_dial = dial("race_univ_01", "run_heat"), follow_dial = dial("ftl_univ_02", "challenge_running"), contest_dial = dial("street_univ_01", "run_round"),
                   bail_dial = dial("hom_univ_02_sp", "run_challenge"), film_dial = dial("film_univ_05", "challenge_running");
        bool dials = has("mini_spotphoto") && has("mini_teleport") && !has("mini_spotfound") && !has("") && race_dial.shown && race_dial.pictures.size() == 4 && race_dial.pictures.front() == "mini_skater" &&
                     race_dial.pictures[1].starts_with("mini_gate") && follow_dial.shown && follow_dial.pictures == std::vector<std::string>{"mini_skater", "mini_gate_final"} && !contest_dial.shown &&
                     bail_dial.shown && bail_dial.pictures.empty() && film_dial.shown && film_dial.pictures.empty() &&
                     race_dial.high && !follow_dial.high && !contest_dial.high && !bail_dial.high && !film_dial.high;
        for (const auto& m : catalog.missions)
            if (m.skaters_on_map != (m.challenge_type == 19 || m.challenge_type == 23)) { std::cout << m.id << ": other skaters on the minimap\n"; dials = false; }
        std::cout << "MINIMAP: " << (dials ? "ok" : "WRONG") << " (" << around.size() << " icons in University)" << std::endl;
        // The markers the graphs put up: a contest round's until its results page is left, each as its record says.
        const auto markers = [&](const char* challenge, std::string_view state) {
            const auto* m = catalog.find(challenge);
            if (!m) return std::vector<viewer::host::ChallengeBridge::Marker>{};
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            for (int frame = 0; frame < 20000 && bridge.state() != state; ++frame) {
                bridge.advance(1.f / 60.f);
                if (bridge.take_player_move()) bridge.player_arrived();
                if (bridge.take_end_dialog()) bridge.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
            }
            return bridge.markers();
        };
        const auto round_up = markers("street_dwtn_01", "run_round");
        std::size_t of_round = 0;
        for (const auto* m = catalog.find("street_dwtn_01"); const auto& vi : m ? m->spline_indicators : decltype(m->spline_indicators){})
            if (vi.objective == missions::Mission::kRoundIndicator + 1)
                of_round += std::any_of(round_up.begin(), round_up.end(), [&](const auto& up) { return up.ribbon == vi.ribbon_indicator && up.colour == vi.ribbon_colour && up.at == vi.transform; }) ? 1u : 100u;
        const bool marked = of_round > 0 && of_round == round_up.size() && markers("street_dwtn_01", "cleanup_round").empty();
        std::cout << "MARKERS of a contest's round: " << (marked ? "ok" : "WRONG") << " (" << round_up.size() << ")" << std::endl;
        // Who falls off a race's course, or rides down beside it, is put back on it.
        const auto put_back = [&](const char* race_id, const char* trap, const char* place, bool fall) {
            const auto* m = catalog.find(race_id);
            const auto* back = m ? catalog.locator(*m, place) : nullptr;
            if (!back || !m->start) return false;
            const missions::Point start{(*m->start)[12], (*m->start)[13], (*m->start)[14]};
            missions::Point in = start;
            for (const auto& volume : m->volumes)
                if (volume.name == trap) in = volume.center;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            viewer::host::GameplayTelemetry telemetry;
            telemetry.on_ground = true;
            std::optional<viewer::host::ChallengeBridge::PlayerMove> put;
            const auto play = [&](missions::Point at, int frames) {
                while (frames-- > 0) {
                    host.step(at, ++telemetry.tick, &telemetry);
                    bridge.advance(1.f / 60.f);
                    if (const auto move = bridge.take_player_move()) { put = move; bridge.player_arrived(); }
                }
            };
            for (int frame = 0; frame < 3600 && bridge.state() != "run_heat"; ++frame) play(start, 1);
            put.reset();
            telemetry.on_ground = !fall;
            telemetry.wiping_out = fall;
            play(in, 10);
            telemetry.wiping_out = false;
            telemetry.wipeout_over = fall;
            play(in, 1);
            telemetry.wipeout_over = false;
            telemetry.on_ground = true;
            play(start, 60);
            return bridge.state() == "run_heat" && put && put->at == back->matrix;
        };
        const bool returned = put_back("race_univ_04", "race_univ_04_reset_01_vol", "race_univ_04_reset_01_locators", true) &&
                              !put_back("race_univ_04", "race_univ_04_reset_01_vol", "race_univ_04_reset_01_locators", false) &&
                              put_back("race_dwtn_02", "race_dwtn_02_bail_gap_2_volume_1", "race_dwtn_02_bail_gap_2_respawn_1", true) &&
                              put_back("race_indu_01", "race_indu_01_barriervolume_01", "race_indu_01_spawnloc_01", false) &&
                              put_back("race_indu_03", "race_indu_03_barriervolume_06", "race_indu_03_spawnloc_06", true);
        std::cout << "BACK ON THE COURSE of a race: " << (returned ? "ok" : "WRONG") << std::endl;
        // OWNED and KILLED IT stay for as long as the graph has them up, and only a film's, photo's or race's KILLED IT turns the picture grey: the ticks
        // of each, once the goals of the own (0) or a kill group are met.
        using Ticks = std::array<int, 3>;
        const auto badges = [&](const char* id, std::size_t group) {
            Ticks up{};
            const auto* m = catalog.find(id);
            if (!m || !m->start) return up;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            viewer::host::GameplayTelemetry telemetry;
            telemetry.on_ground = true;
            for (int frame = 0; frame < 3600; ++frame) {
                host.step({(*m->start)[12], (*m->start)[13], (*m->start)[14]}, ++telemetry.tick, &telemetry);
                bridge.advance(1.f / 60.f);
                if (bridge.take_player_move()) bridge.player_arrived();
                const bool own = bridge.owned_it_shown(), kill = bridge.killed_it_shown();
                up[0] += own, up[1] += kill, up[2] += bridge.killed_it_picture();
                if (up[0] + up[1] && !own && !kill) break;
                auto* goals = host.objective_runtime();
                if (!goals || group >= goals->group_count() || !goals->group_evaluation(group) || bridge.pinned(0) || frame % 30) continue;
                for (std::size_t i = 0; i < goals->group_size(group); ++i)
                    if (goals->group_status(group, i) != missions::ObjectiveStatus::complete) { goals->set_group_status(group, i, missions::ObjectiveStatus::complete); break; }
            }
            return up;
        };
        const std::array badge_ticks{badges("film_univ_02", 1), badges("hom_univ_01_sp", 1), badges("tut_sksc_03", 0)};
        const bool badged = badge_ticks == std::array{Ticks{0, 199, 199}, Ticks{0, 199, 0}, Ticks{211, 0, 0}};
        std::cout << "BADGES of a film, a Hall of Meat and a lesson: " << (badged ? "ok" : "WRONG") << std::endl;
        if (!badged) for (const auto& up : badge_ticks) std::cout << "  owned " << up[0] << ", killed " << up[1] << ", grey " << up[2] << " ticks" << std::endl;
        // A Domination's spot belongs to who lands a line there as its goal asks, and the better one counts: its marker, its place on the round minimap and
        // the score box say so.
        const auto dominated = [&] {
            const auto* m = catalog.find("dom_univ_01");
            if (!m || !m->start) return false;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            viewer::host::GameplayTelemetry telemetry;
            const auto play = [&](missions::Point at, int frames) {
                while (frames-- > 0) {
                    host.step(at, ++telemetry.tick, &telemetry);
                    bridge.advance(1.f / 60.f);
                    if (bridge.take_player_move()) bridge.player_arrived();
                }
            };
            const missions::Point start{(*m->start)[12], (*m->start)[13], (*m->start)[14]};
            for (int frame = 0; frame < 3600 && bridge.state() != "run_challenge"; ++frame) play(start, 1);
            // How many spots are the player's on the ground and on the map, and what the box says.
            using Shown = std::tuple<std::size_t, std::size_t, std::size_t, std::size_t, std::string>;
            const auto shown = [&] {
                const auto markers = bridge.markers();
                const auto icons = bridge.minimap_icons(std::nullopt);
                const auto box = bridge.dpo_model();
                const auto mine = [](const auto& marker) { return marker.ribbon == 0x769C2AEE9C86C11Aull && marker.colour == 0x5D7D090ED988F3D3ull; };
                const auto red = [&](const auto& icon) { return icon.colour[0] == .502f && std::any_of(markers.begin(), markers.end(), [&](const auto& marker) { return mine(marker) && marker.at[12] == icon.x && marker.at[14] == icon.z; }); };
                return Shown{markers.size(), std::count_if(markers.begin(), markers.end(), mine), icons.size(), std::count_if(icons.begin(), icons.end(), red),
                             box ? box->boxes[0].title + " " + std::to_string(std::lround(box->boxes[0].first)) + "/" + std::to_string(std::lround(box->boxes[0].second)) : std::string("-")};
            };
            const auto land = [&](const char* spot, float points) {
                missions::Point in = start;
                for (const auto& volume : m->volumes)
                    if (volume.name == spot) in = volume.center;
                telemetry.in_sequence = true;
                play(start, 2);
                play(in, 10);
                telemetry.in_sequence = false;
                telemetry.events.sequence_ended = telemetry.events.sequence_completed = true;
                telemetry.events.sequence_points = points;
                play(in, 1);
                telemetry.events = {};
                play(in, 5);
                return shown();
            };
            const bool open = shown() == Shown{10, 0, 9, 0, "-"};
            const bool taken = land("dom_univ_01_spot_1_volume_1", 500.f) == Shown{10, 1, 9, 1, "#Player 500/500"};
            const bool asks = land("dom_univ_01_spot_2_volume_1", 800.f) == Shown{10, 1, 9, 1, "# 0/0"}; // (this one wants a grind)
            const bool best = land("dom_univ_01_spot_1_volume_1", 300.f) == Shown{10, 1, 9, 1, "#Player 300/500"} && land("dom_univ_01_spot_1_volume_1", 900.f) == Shown{10, 1, 9, 1, "#Player 900/900"};
            play(start, 5);
            return open && taken && asks && best && shown() == Shown{10, 1, 9, 1, "-"};
        }();
        std::cout << "SPOTS of a Domination: " << (dominated ? "ok" : "WRONG") << std::endl;
        // The pause menu is off while a challenge sets up and fades, and there with the HUD where the player skates, in every kind of graph. There the
        // session marker follows the challenge's record, and at the end it goes or stays.
        struct Play { const char* state; bool set, use, use_in_bail, gone_at_the_end; };
        bool pausing = true;
        for (const auto& [challenge, play] : std::map<std::string, Play>{
                 {"film_univ_01", {"challenge_running", true, true, false, false}}, {"photo_univ_08", {"challenge_running", true, true, true, true}},
                 {"ftl_univ_02", {"challenge_running", false, false, false, true}}, {"tut_sksc_01", {"challenge_running", false, false, false, false}},
                 {"tut_sksc_04", {"challenge_running", true, false, false, false}}, /* its first goal locks the use until one is set */ {"ots_univ_01", {"challenge_running", true, true, true, true}},
                 {"street_univ_01", {"run_round", true, true, true, true}}, {"race_univ_01", {"run_heat", false, false, false, true}},
                 {"hom_univ_02_sp", {"run_challenge", true, true, true, true}}, {"1up_dwtn_01", {"perform_run", false, false, false, true}}}) {
            const auto* m = catalog.find(challenge);
            if (!m) { pausing = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            int off = 0, open = 0, too_soon = 0;
            for (int frame = 0; frame < 3600 && open < 60; ++frame) {
                bridge.advance(1.f / 60.f);
                if (bridge.take_player_move()) bridge.player_arrived();
                off += !bridge.pause_menu_enabled();
                too_soon += bridge.countdown() && bridge.countdown_seconds().value_or(0.f) > 0.f && bridge.quick_menu_allowed();
                open = bridge.state() == play.state && bridge.pause_menu_enabled() && !bridge.hud_hidden() ? open + 1 : 0;
            }
            const bool set = bridge.marker_set_allowed(), use = bridge.marker_use_allowed(), phone = bridge.quick_menu_allowed();
            viewer::host::GameplayTelemetry bail;
            bail.wiping_out = true;
            host.step({}, 1, &bail);
            const bool use_in_bail = bridge.marker_use_allowed();
            (void)bridge.take_marker_clear();
            bridge.quit();
            for (int frame = 0; frame < 600 && bridge.running(); ++frame) bridge.advance(1.f / 60.f);
            const bool gone = bridge.take_marker_clear();
            if (open == 60 && off && phone && !too_soon && set == play.set && use == play.use && use_in_bail == play.use_in_bail && gone == play.gone_at_the_end) continue;
            std::cout << "PAUSE MENU " << challenge << ": off for " << off << " ticks, state " << bridge.state() << ", quick menu " << phone << ", in the countdown " << too_soon
                      << "; marker set " << set << " use " << use << " in a bail " << use_in_bail << " gone at the end " << gone << (bridge.running() ? ", still running" : "") << '\n';
            pausing = false;
        }
        std::cout << "PAUSE MENU, HUD and MARKER of a challenge: " << (pausing ? "ok" : "WRONG") << std::endl;
        // The goal card: only up from where its graph shows it, and there the goals the original lists (at most four, steps only when they are due).
        struct Card { const char *up_from, *state; std::size_t goals; };
        bool carded = true;
        for (const auto& [challenge, expected] : std::map<std::string, Card>{
                 {"film_univ_01", {"countdown", "challenge_running", 1}}, {"photo_univ_08", {"countdown", "challenge_running", 1}}, {"ftl_univ_02", {"countdown", "challenge_running", 1}},
                 {"ots_univ_01", {"challenge_running", "challenge_running", 1}}, {"otl_univ_01_trick_01", {"countdown", "run_challenge", 4}}, {"hom_univ_04_sp", {"wait_for_assetload", "run_challenge", 1}},
                 {"hom_indu_03", {"wait_for_assetload", "run_challenge", 4}}, {"tut_skpk_03", {"challenge_running", "challenge_running", 1}}, {"film_skpk_univ_01", {"countdown", "challenge_running", 1}},
                 {"demo_indu_01", {"nis_overview", "run_round", 1}}, {"race_univ_01", {"", "run_heat", 0}}, {"street_univ_01", {"", "run_round", 0}}, {"1up_dwtn_01", {"", "perform_run", 0}}}) {
            const auto* m = catalog.find(challenge);
            if (!m) { carded = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            std::string up_in;
            int in_state = 0;
            missions::Point stands{0.f, 5000.f, 0.f};
            viewer::host::GameplayTelemetry riding; // (the goals' own clocks run with the skater's ticks)
            riding.on_ground = true;
            for (int frame = 0; frame < 3600 && in_state < 180; ++frame) { // (a lesson's card waits for the move to its start)
                bridge.advance(1.f / 60.f);
                if (const auto move = bridge.take_player_move()) stands = {move->at[12], move->at[13], move->at[14]}, bridge.player_arrived();
                riding.tick = static_cast<std::uint64_t>(frame) + 1;
                host.step(stands, riding.tick, &riding);
                if (up_in.empty() && host.objective_hud_model().visible) up_in = bridge.state();
                in_state += bridge.state() == expected.state;
            }
            const auto model = host.objective_hud_model();
            const bool park = m->id.starts_with("tut_skpk_") || m->id == "film_skpk_univ_01";
            std::cout << "CARD " << challenge << ": up from " << (up_in.empty() ? "never" : up_in) << ", in " << bridge.state() << ' ' << model.objectives.size() << " goals";
            for (const auto& goal : model.objectives) std::cout << " | " << goal;
            std::cout << '\n';
            if (in_state == 180 && up_in == expected.up_from && model.visible == (expected.goals > 0) && (!expected.goals || model.objectives.size() == expected.goals) && model.skatepark_tutorial == park) continue;
            std::cout << "CARD " << challenge << ": WRONG, visible " << model.visible << ", in the park tutorial " << model.skatepark_tutorial << '\n';
            carded = false;
        }
        std::cout << "GOAL CARD of a challenge: " << (carded ? "ok" : "WRONG") << std::endl;
        // Where a challenge's end puts the player, and the park challenges that find the park untouched at a restart or leave it so when given up.
        struct End { const char *world, *locator; bool when_given_up, fresh_world; };
        const char *univ_world = "dist_university", *story_park = "dist_startpark_progression", *lesson_park = "dist_startpark_tutorialsignup";
        const std::map<std::string, End> ends{
            {"ftl_univ_02", {univ_world, "ftl_univ_02_end_locator_01", false, false}}, {"photo_univ_08", {univ_world, "photo_univ_08_end_locator_01", false, false}},
            {"photo_univ_09", {univ_world, "photo_univ_09_end_locator_01", false, false}}, {"film_univ_05", {univ_world, "film_univ_05_end_locator_01", false, false}},
            {"film_univ_06", {univ_world, "film_univ_06_end_locator_01", false, false}}, {"vert_skp5_01", {univ_world, "vert_skp5_01_end_locator_01", true, false}},
            {"film_univ_09", {story_park, "tut_univ_01_end_locator_01", false, true}}, {"film_skpk_univ_01", {story_park, "tut_skpk_univ_01_challengelocator_01", true, true}},
            {"tut_skpk_01", {lesson_park, "tut_park_01_challengelocator_01", true, true}}, {"tut_skpk_02", {lesson_park, "tut_park_02_challengelocator_02", true, true}},
            {"tut_skpk_03", {lesson_park, "tut_park_03_challengelocator_03", true, true}}, {"tut_skpk_04", {lesson_park, "tut_park_04_challengelocator_04", true, true}},
            {"tut_skpk_05", {lesson_park, "tut_park_05_challengelocator_05", true, true}}};
        bool ended = true;
        for (const auto& m : catalog.missions) {
            const auto row = ends.find(m.id);
            const auto* end = m.end_place ? &*m.end_place : nullptr;
            const bool right = row == ends.end() ? !end : end && end->world == row->second.world && end->locator == row->second.locator && end->when_given_up == row->second.when_given_up &&
                                                              end->fresh_world == row->second.fresh_world && std::any_of(stats.locators.begin(), stats.locators.end(), [&](const auto& l) { return viewer::host::MissionHost::iequals(l.name, end->locator); });
            if (right && m.fresh_world_on_restart == (row != ends.end() && row->second.fresh_world)) continue;
            std::cout << "END " << m.id << ": " << (end ? end->locator + " in " + end->world : std::string("no place")) << (end && end->when_given_up ? ", also given up" : "")
                      << (end && end->fresh_world ? ", world anew" : "") << (m.fresh_world_on_restart ? ", world anew at a restart" : "") << '\n';
            ended = false;
        }
        for (const char* challenge : {"tut_skpk_01", "vert_skp5_01", "ftl_univ_02"}) {
            const auto* m = catalog.find(challenge);
            if (!m) { ended = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            float dark = 0.f; // the pause menu's Restart is black over everything only in a lesson, until the player is back
            const auto play = [&](int frames) { for (int frame = 0; frame < frames && (frame == 0 || bridge.running()); ++frame) { bridge.advance(1.f / 60.f); dark = (std::max)(dark, bridge.loading_fade()); if (bridge.take_player_move()) bridge.player_arrived(); } };
            host.restart(m->id);
            play(900);
            const bool at_first = bridge.take_fresh_world() || bridge.loading_fade() != 0.f;
            dark = 0.f;
            host.restart(m->id);
            play(1);
            const bool anew = bridge.take_fresh_world();
            play(180);
            const bool faded = dark == (m->id.starts_with("tut_") ? 1.f : 0.f) && bridge.loading_fade() == 0.f;
            bridge.quit();
            play(600);
            const auto end = bridge.take_end_place();
            if (faded && !at_first && anew == m->fresh_world_on_restart && end.has_value() == m->end_place->when_given_up && (!end || end->fresh_world == m->end_place->fresh_world)) continue;
            std::cout << "END " << challenge << ": world anew " << at_first << ' ' << anew << ", black " << dark << ", given up " << (end ? end->locator : std::string("nowhere")) << (bridge.running() ? ", still running" : "") << '\n';
            ended = false;
        }
        // ... and where the park editor puts the player back, with props for its cursor only in "Connect the Pipes".
        for (const auto& [challenge, back_at] : std::map<std::string, std::string>{
                 {"tut_skpk_01", "tut_park_01_spawn_indicator"}, {"tut_skpk_02", "tut_park_02_spawnpoint"}, {"tut_skpk_03", "tut_park_03_spawnpoint"}, {"tut_skpk_04", "tut_park_04_spawnpoint"},
                 {"tut_skpk_05", "tut_park_05_spawnpoint"}, {"film_skpk_univ_01", "tut_skpk_univ_01_spawnpoint"}, {"film_univ_09", ""}}) {
            const auto* m = catalog.find(challenge);
            if (m && m->editor_exit == back_at && m->editor_takes_props == (challenge == "tut_skpk_02") && (back_at.empty() || catalog.place(*m, back_at))) continue;
            std::cout << "EDITOR " << challenge << ": back at '" << (m ? m->editor_exit : std::string("?")) << "', props " << (m && m->editor_takes_props) << '\n';
            ended = false;
        }
        // A walk-in teleporter lands on its exit's spawn slot: by the exit's own point these four dropped the player under the Skate School.
        for (const char* door : {"tele_sksc_01", "tele_sksc_02", "tele_sksc_03", "tele_sksc_04"}) {
            const auto* lift = catalog.find(door);
            if (lift && lift->teleport && lift->teleport->transform[13] >= 0.f && lift->teleport->transform[12] <= -20.f) continue;
            std::cout << "TELEPORT " << door << ": does not lead back to the top\n";
            ended = false;
        }
        // The object dropper opens in the challenges about parks only.
        for (const auto& m : catalog.missions) {
            const bool parks = m.id.starts_with("tut_skpk_") || m.id == "film_skpk_univ_01";
            if (m.object_dropper == parks) continue;
            std::cout << "EDITOR " << m.id << ": the object dropper opens " << m.object_dropper << '\n';
            ended = false;
        }
        for (const char* challenge : {"tut_skpk_01", "ots_univ_01"}) {
            const auto* m = catalog.find(challenge);
            if (!m) { ended = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            const bool before = host.dropper_allowed();
            host.restart(m->id);
            if (before && host.dropper_allowed() == m->object_dropper) continue;
            std::cout << "EDITOR " << challenge << ": the object dropper opens " << before << ", in the challenge " << host.dropper_allowed() << '\n';
            ended = false;
        }
        std::cout << "END PLACES and fresh parks: " << (ended ? "ok" : "WRONG") << std::endl;
        // How a challenge counts: whether a manual keeps a line going, away from its spot and inside the volume that is named for it.
        bool counting = true;
        for (const auto& [challenge, volume] : std::map<std::string, std::string>{
                 {"ots_univ_01", ""}, {"ots_indu_01", "ots_indu_01_spotvolume_01"}, {"ots_indu_02", "ots_indu_02_spotvolume_01"}, {"ots_indu_03", "ots_indu_03_scoreboundary_01"},
                 {"ots_indu_04", "ots_indu_04_scoreboundary_01"}, {"ots_indu_05", "ots_indu_05_scoreboundary_01"}, {"film_dwtn_03", "film_dwtn_cPlaza_01_manspotvolume_04"},
                 {"otl_indu_02_tag_02", "otl_indu_02_tag_02_volume_010"}}) {
            const auto* m = catalog.find(challenge);
            if (!m) { counting = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            std::uint64_t tick = 0;
            const auto at = [&](missions::Point point) { host.step(point, ++tick); bridge.advance(1.f / 60.f); bridge.advance(1.f / 60.f); return bridge.manuals_connect(); };
            host.restart(m->id);
            const bool away = at({0.f, 5000.f, 0.f});
            const auto named_one = std::find_if(m->volumes.begin(), m->volumes.end(), [&](const auto& v) { return v.name == volume; });
            const bool there_too = named_one != m->volumes.end() && at(named_one->center), gone = at({0.f, 5000.f, 0.f});
            if (!away && there_too == !volume.empty() && !gone) continue;
            std::cout << "MANUALS " << challenge << ": connect away " << away << ", in " << (volume.empty() ? "no volume" : volume) << ' ' << there_too << ", away again " << gone << '\n';
            counting = false;
        }
        // ... and whether the multiplier counts: before a contest's first round, in each of its rounds, or in the whole challenge.
        for (const auto& [challenge, wanted] : std::map<std::string, std::vector<bool>>{
                 {"ots_univ_01", {false}}, {"photo_univ_08", {false}}, {"1up_univ_01", {false}}, {"film_univ_01", {true}}, {"ftl_univ_02", {true}}, {"tut_sksc_01", {true}},
                 {"hom_univ_02_sp", {true}}, {"otl_univ_01_accu_01", {true}}, {"race_univ_01", {true}}, {"street_univ_01", {false, true, true}},
                 {"street_univ_02", {false, true, true, false}}, {"demo_indu_01", {false, true}}, {"vert_univ_04", {false, true}}, {"1up_mmcn_01", {false}}, {"photo_dwmc_02", {true}}}) {
            const auto* m = catalog.find(challenge);
            if (!m && no_dlc && (challenge == "1up_mmcn_01" || challenge == "photo_dwmc_02")) continue;
            if (!m) { counting = false; std::cout << "MULTIPLIER " << challenge << ": not in the catalogue\n"; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const bool free = bridge.multiplier_active();
            host.restart(m->id);
            bridge.advance(1.f / 60.f);
            std::vector<bool> active{bridge.multiplier_active()};
            for (std::size_t round = 1; round < wanted.size(); ++round) {
                bridge.request({"SequenceConnector.SetContestRound", {static_cast<float>(round)}});
                active.push_back(bridge.multiplier_active());
            }
            if (free && active == wanted) continue;
            std::cout << "MULTIPLIER " << challenge << ": free skate " << free << ", then";
            for (const bool now_active : active) std::cout << ' ' << now_active;
            std::cout << '\n';
            counting = false;
        }
        std::cout << "SCORING rules of a challenge: " << (counting ? "ok" : "WRONG") << std::endl;
        // What the voices know of a challenge: its host, the kind of contest, the teams' numbers, the points it wants; and the words of the scripts' own lines.
        struct Heard { int type, host; bool team; std::array<std::uint32_t, 2> team_bits; float target; std::uint32_t sponsor; };
        bool voiced = true;
        for (const auto& [challenge, wanted] : std::map<std::string, Heard>{
                 {"street_indu_01", {8, 36, true, {1, 4}, 0.f, 0}}, {"street_indu_03", {8, 36, true, {0x200, 0x100}, 0.f, 0}}, {"street_univ_01", {8, 36, false, {1, 0}, 0.f, 0}},
                 {"demo_indu_01", {2, 35, false, {1, 0}, 5000.f, 0}}, {"vert_indu_02", {15, 35, true, {1, 0x80}, 0.f, 1}}, {"film_univ_01", {7, 40, false, {1, 0}, 0.f, 0}},
                 {"tut_sksc_01", {0, 31, false, {1, 0}, 0.f, 0}}}) {
            const auto* m = catalog.find(challenge);
            if (!m) { voiced = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const int before = bridge.speech_facts().type;
            host.restart(m->id);
            bridge.advance(1.f / 60.f);
            const auto heard = bridge.speech_facts();
            bridge.player_regular = false; // (the game tells the stance after the start when a challenge starts on arrival)
            auto goofy_bits = bridge.speech_facts().team_bits;
            if (m->id == "street_indu_03") std::swap(goofy_bits[0], goofy_bits[1]);
            if (goofy_bits == wanted.team_bits && before == 55 && heard.type == wanted.type && heard.host == wanted.host && heard.team == wanted.team && heard.team_bits == wanted.team_bits && heard.target == wanted.target && heard.sponsor == wanted.sponsor) continue;
            std::cout << "VOICES " << challenge << ": type " << before << " then " << heard.type << ", host " << heard.host << ", team " << heard.team << ' ' << heard.team_bits[0] << '/' << heard.team_bits[1] << ", target "
                      << heard.target << ", sponsor " << heard.sponsor << '\n';
            voiced = false;
        }
        if (const auto* m = catalog.find("street_indu_01")) {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            bridge.advance(1.f / 60.f);
            (void)bridge.take_speech_requests();
            const auto words = [&](float character, float line, float param, const char* native = "ChallengeSpeech.PlayMissionSpeech") {
                bridge.request({native, {character, line, param, 36.f}});
                const auto asked = bridge.take_speech_requests();
                return asked.empty() ? std::array<std::uint32_t, 4>{~0u, ~0u, ~0u, ~0u} : asked.front().words;
            };
            const auto score = [&](float skater, float earned) { bridge.request({"HUD2.LeaderboardHUDSetInt", {0.f, skater, earned}}); };
            using Words = std::array<std::uint32_t, 4>;
            for (const float skater : {0.f, 1.f}) bridge.request({"Online.SetTeam", {skater, 1.f}}); // the player and a team mate; two of the others
            for (const float skater : {2.f, 3.f}) bridge.request({"Online.SetTeam", {skater, 2.f}});
            score(0.f, 100.f); score(1.f, 50.f); score(2.f, 90.f); score(3.f, 60.f);
            const bool level = words(36.f, 498.f, 2.f) == Words{0, 2}; // 150 each: no team's name, the second round
            score(3.f, 61.f);
            const bool others = words(36.f, 498.f, 3.f) == Words{4, 4};
            score(1.f, 52.f);
            const bool ours = words(36.f, 498.f, 1.f) == Words{1, 1};
            const auto facts = bridge.speech_facts();
            const bool standings = facts.standings.size() == 4 && facts.standings[0].id == 0 && facts.standings[1].id == 2 && facts.standings[1].side == 1 && facts.standings[3].id == 1 && facts.standings[3].mate && facts.standings[3].side == 0;
            const bool lines = words(36.f, 403.f, 2.f) == Words{2} && words(36.f, 411.f, -100.f) == Words{0, 0, 1} && words(40.f, 702.f, 0.f) == Words{4} && words(40.f, 705.f, -1.f) == Words{~0u} && words(40.f, 703.f, 0.f) == Words{} &&
                               words(1.f, 1223.f, 5.f, "ChallengeSpeech.PlaySkaterSpeech") == Words{0, 0x10} && words(1.f, 1223.f, 0.f, "ChallengeSpeech.PlaySkaterSpeech") == Words{};
            if (!(level && others && ours && standings && lines)) { voiced = false; std::cout << "VOICES street_indu_01: level " << level << ", the others " << others << ", ours " << ours << ", standings " << standings << ", lines " << lines << '\n'; }
        }
        // Who says what when a cutscene's take asks for it: the host, a team contest's own introduction (or nobody), one of the skaters in it but never the first.
        for (const auto& [challenge, wanted] : std::map<std::string, std::array<std::pair<int, int>, 2>>{{"street_indu_01", {{{36, 7279}, {36, 7253}}}}, {"vert_dwtn_01", {{{35, 7331}, {35, 7253}}}},
                 {"race_dwtn_03", {{{0, 0}, {0, 7253}}}}}) {
            const auto* m = catalog.find(challenge);
            if (!m) { voiced = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            bridge.advance(1.f / 60.f);
            (void)bridge.take_speech_requests();
            bridge.skater_speech_character = [](int skater) { return skater == 1 ? 7 : skater == 2 ? 100 : 0x27; }; // a pro, the first teammate, somebody without a voice
            bridge.teammate_is_male = [](int) { return false; };
            using Said = std::pair<int, int>; // who, which line (the first teammate's own one)
            const auto who = [&](const std::vector<int>& cast) {
                bridge.say_in_scene(39, 910, cast);
                const auto asked = bridge.take_speech_requests();
                return asked.empty() ? Said{-1, 0} : asked.front().scene ? Said{asked.front().character, asked.front().id} : Said{-2, 0};
            };
            const auto intro = bridge.scene_line(0, 7257), other = bridge.scene_line(0, 7253);
            const bool cast = who({2, 1}) == Said{7, 910} && who({1, 0, 2}) == Said{94, 912} && who({1, 0, 3}) == Said{-1, 0} && who({}) == Said{-1, 0};
            std::map<Said, int> taunts; // at the start of a round, by the two of them who can speak
            bridge.seed(7);
            for (int round = 0; round < 400; ++round) {
                for (const float skater : {1.f, 2.f, 3.f}) bridge.request({"AI.SpawnAIAtLocation", {skater}});
                bridge.request({"ChallengeSpeech.PlayMissionSpeech", {36.f, 403.f, 1.f, 36.f}});
                for (const auto& said : bridge.take_speech_requests()) if (said.id != 403) ++taunts[{said.character, said.id}];
            }
            const int pro = taunts[{7, 400}], mate = taunts[{94, 414}];
            if (intro == wanted[0] && other == wanted[1] && cast && taunts.size() == 2 && pro + mate == 400 && mate > 70 && mate < 130) continue;
            std::cout << "VOICES " << challenge << ": introduction " << intro.first << '/' << intro.second << ", another line " << other.first << '/' << other.second << ", in a scene " << cast << ", taunts " << pro << " / " << mate << " of " << taunts.size() << " kinds\n";
            voiced = false;
        }
        for (const auto& [challenge, wanted] : std::map<std::string, std::array<bool, 2>>{{"street_mmcp_01", {true, true}}, {"vert_skp5_01", {true, false}}, {"street_univ_01", {false, false}}}) { // where they fill a big park
            const auto* m = catalog.find(challenge);
            if (!m) { voiced = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const int before = bridge.sound().type;
            host.restart(m->id);
            bridge.advance(1.f / 60.f);
            const auto& sound = bridge.sound();
            if (before == 55 && sound.type == static_cast<int>(m->challenge_type) && sound.big_park == wanted[0] && sound.maloof == wanted[1] && sound.lesson_time == 0) continue;
            std::cout << "VOICES " << challenge << ": type " << before << " / " << sound.type << ", a big park " << sound.big_park << ", Maloof " << sound.maloof << '\n';
            voiced = false;
        }
        for (const auto& [challenge, wanted] : std::map<std::string, bool>{{"film_univ_01", true}, {"film_anyw_11", true}, {"film_univ_09", false}, {"photo_univ_07", false}}) { // whose reels sound as through a film camera
            const auto* m = catalog.find(challenge);
            if (!m) { voiced = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            host.restart(m->id);
            bridge.advance(1.f / 60.f);
            if (bridge.sound().film_camera == wanted) continue;
            std::cout << "VOICES " << challenge << ": a film camera's sound " << bridge.sound().film_camera << '\n';
            voiced = false;
        }
        std::cout << "VOICES of a challenge: " << (voiced ? "ok" : "WRONG") << std::endl;
        // What plays in a challenge: the music type, whether it is a photo, whether a Restart brings another song; the run's start and the end page's Continue reach the music.
        bool tuned = true;
        for (const auto& [challenge, wanted] : std::map<std::string, std::array<int, 3>>{{"film_univ_01", {3, 0, 0}}, {"photo_univ_07", {3, 1, 0}}, {"tut_sksc_01", {3, 0, 1}},
                 {"street_univ_01", {1, 0, 0}}, {"race_univ_01", {2, 0, 0}}, {"ftl_univ_02", {0, 0, 0}}}) {
            const auto* m = catalog.find(challenge);
            if (!m) { tuned = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const int before = bridge.music().kind;
            std::vector<int> heard;
            const auto listen = [&] { for (const auto& trigger : bridge.take_music_triggers()) heard.push_back(trigger.trigger); };
            host.restart(m->id);
            for (int step = 0; step < 3600 && heard.empty(); ++step) {
                bridge.advance(1.f / 60.f);
                if (bridge.take_player_move()) bridge.player_arrived();
                if (wanted[0] == 3) listen();
                else break;
            }
            const auto music = bridge.music();
            if (wanted[0] == 3) {
                host.restart(m->id);
                bridge.advance(1.f / 60.f);
                bridge.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
                listen();
            } else if (wanted[0] == 1) { // (loading a contest's sounds says nothing, unloading them ends its music)
                listen();
                heard.clear();
                for (const float sound : {2.f, 5.f}) bridge.request({"ChallengeSFX.PlayChallengeSFX", {sound}});
                listen();
            }
            const auto said = [&](float who) { bridge.request({"ChallengeSpeech.PlayMissionSpeech", {who, 703.f, -1.f}}); };
            (void)bridge.take_hush(), (void)bridge.take_speech_requests();
            said(40.f), bridge.request({"Challenge.NotifyChallengeRunning", {}}), said(35.f);
            const bool hush = challenge == "street_univ_01" || challenge == "ftl_univ_02"; // (the run's start cuts off who is still talking)
            const bool cut = bridge.take_hush() == hush && bridge.take_speech_requests().size() == (hush ? 1u : 2u);
            const std::vector<int> expected = wanted[0] == 1 ? std::vector<int>{-2} : wanted[0] != 3 ? std::vector<int>{} : wanted[2] ? std::vector<int>{11, -1, 12} : std::vector<int>{11, 12};
            if (before == 0 && std::array<int, 3>{music.kind, music.photo, music.restarts} == wanted && heard == expected && cut) continue;
            std::cout << "MUSIC " << challenge << ": " << before << " then " << music.kind << ' ' << music.photo << ' ' << music.restarts << ", triggers";
            for (const int trigger : heard) std::cout << ' ' << trigger;
            std::cout << (cut ? "" : ", the voices at the run's start") << '\n';
            tuned = false;
        }
        std::cout << "MUSIC of a challenge: " << (tuned ? "ok" : "WRONG") << std::endl;
        // A contest's crowd (crowd_audio.hpp): its data at the load, each round's countdown, the others' points, a Restart, and that it leaves with the
        // contest. street_dwtn_04 has none.
        bool crowded = true;
        for (const std::string where : {"street_dwtn_01", "street_dwtn_04"}) {
            const auto* m = catalog.find(where);
            if (!m) { crowded = false; continue; }
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            std::string told;
            const auto skate = [&](int ticks) {
                for (; ticks > 0; --ticks) {
                    bridge.advance(1.f / 60.f);
                    if (bridge.take_player_move()) bridge.player_arrived();
                    for (const auto& cue : bridge.take_crowd_cues()) {
                        const std::string what{"LCRUp"[static_cast<int>(cue.kind)]};
                        if (what != "p" || !told.ends_with('p')) told += what;
                        if (what == "p" ? cue.points <= 0 : what == "L" && (cue.tuning != assets::attrib_hash64("small_crowd_am_besttrick") || cue.banks != std::vector<int>{3, 4, 1} || cue.scene_state != 4u || cue.round_state != 32u)) told += '?';
                    }
                }
            };
            host.restart(m->id);
            skate(3600);
            host.restart(m->id);
            skate(900);
            bridge.quit();
            skate(600);
            if (told == (where == "street_dwtn_01" ? "LCpRCU" : "")) continue;
            std::cout << "CROWD " << where << ": " << told << '\n';
            crowded = false;
        }
        std::cout << "CROWD of a contest: " << (crowded ? "ok" : "WRONG") << std::endl;
        // The screen is black from the accept (the poster's own fade comes first) or a Retry until the graph has everything in place.
        const auto black_after = [](viewer::host::ChallengeBridge& bridge, int ticks) {
            for (int step = 0; step < ticks; ++step) {
                bridge.advance(1.f / 60.f);
                if (bridge.take_player_move()) bridge.player_arrived();
            }
            return bridge.loading_fade();
        };
        bool darkened = false;
        if (const auto* m = catalog.find("film_univ_01")) {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false), started_host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false), started_bridge(db, catalog, started_host, false);
            host.poster_fades = true;
            host.map_signup(m->id);
            host.input(XINPUT_GAMEPAD_A, false, false, false);
            const bool waits = host.poster_accepted() && !host.active_mission();
            host.accept_selected();
            bridge.dark = true;
            const float accepted = black_after(bridge, 1), in_the_run = black_after(bridge, 900);
            bridge.end_choice(viewer::host::ChallengeBridge::Choice::retry);
            const float retried = black_after(bridge, 1), again = black_after(bridge, 900);
            started_host.restart(m->id);
            const float begins = black_after(started_bridge, 1), set_up = black_after(started_bridge, 60), at_last = black_after(started_bridge, 900);
            darkened = waits && accepted == 1.f && in_the_run == 0.f && retried == 1.f && again == 0.f && begins < .1f && set_up == 1.f && at_last == 0.f;
            if (!darkened)
                std::cout << "BLACK the poster " << waits << ", accepted " << accepted << " then " << in_the_run << ", Retry " << retried << " then " << again << ", without a poster " << begins << ' ' << set_up << ' ' << at_last << '\n';
        }
        std::cout << "BLACK round a challenge's start: " << (darkened ? "ok" : "WRONG") << std::endl;
        // The end of a photo that is no magazine cover: the pick dips the picture to half black, then its scene goes and the end page comes, whose Retry has another song.
        // (With a magazine page the answer is that page's, and a Retry keeps the song.)
        // Which photo that is, its own data say: the first two each name what the other's name suggests.
        const auto printed = [&](std::string_view id, std::string_view record) { const auto* photo = catalog.find(id); return photo && photo->photo_effects == assets::attrib_hash64(record); };
        const bool covers = printed("photo_univ_07", "photo_univ_08") && printed("photo_univ_08", "default") && printed("photo_univ_05", "photo_univ_05") && (no_dlc || printed("photo_artg_01", "photo_dwtn_01"));
        bool picked = false;
        if (const auto* m = catalog.find("photo_univ_08"); m && covers) {
            using Choice = viewer::host::ChallengeBridge::Choice;
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const auto picker = [&] { // the run, its goals, the photo's scene; whether the picker is up
                const float in_the_run = black_after(bridge, 900);
                while (host.objective_runtime() && host.objective_runtime()->force_next()) black_after(bridge, 1);
                std::optional<viewer::host::ChallengeBridge::EndDialog> dialog;
                for (int step = 0; step < 900 && !dialog; ++step) black_after(bridge, 1), dialog = bridge.take_end_dialog();
                (void)bridge.take_nis_kill();
                (void)bridge.take_music_triggers();
                return in_the_run == 0.f && dialog && dialog->photos >= 0 && dialog->won;
            };
            const auto heard = [&] {
                std::vector<int> triggers;
                for (const auto& trigger : bridge.take_music_triggers()) triggers.push_back(trigger.trigger);
                return triggers;
            };
            host.restart(m->id);
            const bool first = picker();
            bridge.photo_taken(std::nullopt);
            const float dip = black_after(bridge, 23);
            const bool waits = !bridge.take_end_dialog() && !bridge.take_nis_kill();
            black_after(bridge, 1);
            const auto page = bridge.take_end_dialog();
            const bool scene_gone = bridge.take_nis_kill();
            const float back = black_after(bridge, 30);
            bridge.end_choice(Choice::retry);
            const auto songs = heard();
            const float retried = black_after(bridge, 1);
            const bool second = picker();
            bridge.photo_taken(Choice::retry);
            const float page_dip = black_after(bridge, 23), page_retried = black_after(bridge, 1);
            const auto kept = heard();
            picked = first && dip > .4f && dip < .5f && waits && page && page->photos < 0 && page->won && page->lit && page->options == std::array{10, 11, 12, 12} && page->title == "ID_CHALLENGE_PHOTO_UNIV_08_TITLE" && scene_gone && back == 0.f &&
                     songs == std::vector{12, viewer::host::ChallengeBridge::kMusicRestarted} && retried == 1.f && second && page_dip > .4f && page_dip < .5f && page_retried == 1.f && kept.empty();
            if (!picked)
                std::cout << "PHOTO picker " << first << ", dip " << dip << ", waits " << waits << ", its page " << page.has_value() << ' ' << (page ? page->title : "") << ", scene gone " << scene_gone << ", then " << back
                          << ", triggers " << songs.size() << ", Retry " << retried << ", again " << second << ", a magazine page's Retry " << page_dip << ' ' << page_retried << ", triggers " << kept.size() << '\n';
        }
        std::cout << "PHOTO that is no magazine cover: " << (picked ? "ok" : covers ? "WRONG" : "WRONG (which one that is)") << std::endl;
        // A field no record fills is nil for the scripts, not 0 or false: a Hall of Meat puts the player back at its sign-up place (EndTeleport == nil), and a demo that
        // reached its target shows the reel (a KilledItScore of 0 took the branch without one).
        bool unfilled = false;
        if (const auto *fall = catalog.find("hom_univ_01_sp"), *demo = catalog.find("demo_indu_01"); fall && demo) {
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, fall->id, fall->district, true, false), demo_host(catalog, std::filesystem::path{}, demo->id, demo->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false), demo_bridge(db, catalog, demo_host, false);
            bool page = false, over = false, reel = false;
            host.restart(fall->id);
            black_after(bridge, 900);
            while (host.objective_runtime() && host.objective_runtime()->force_next()) black_after(bridge, 1);
            for (int step = 0; step < 900 && !page; ++step) black_after(bridge, 1), page = bridge.take_end_dialog().has_value();
            bridge.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
            std::optional<viewer::host::ChallengeBridge::PlayerMove> back;
            for (int step = 0; step < 60 && !over; ++step) {
                bridge.advance(1.f / 60.f);
                if (const auto move = bridge.take_player_move()) back = move, bridge.player_arrived();
                over = bridge.take_finished().has_value();
            }
            const auto sign_up = catalog.place(*fall, "hom_univ_01_challengelocator_01");
            demo_host.restart(demo->id);
            for (int step = 0; step < 9000 && !reel; ++step) {
                if (step % 300 == 0 && demo_bridge.state() == "run_round") demo_bridge.test_sequence(3000.f);
                black_after(demo_bridge, 1);
                reel = demo_bridge.state() == "highlight";
            }
            unfilled = page && over && back && sign_up && back->at == *sign_up && reel;
            if (!unfilled)
                std::cout << "NOTHING a Hall of Meat's page " << page << ", over " << over << ", the player moved " << back.has_value() << ", its sign-up place " << sign_up.has_value() << "; a demo's reel " << reel << " in "
                          << demo_bridge.state() << '\n';
        }
        std::cout << "NOTHING in a field: " << (unfilled ? "ok" : "WRONG") << std::endl;
        // A Hall of Meat's score box counts what a bail inside the goal's place has brought.
        bool scored = false;
        if (const auto* m = catalog.find("hom_dwtn_06_sp")) {
            const auto at_goal = std::find_if(m->volumes.begin(), m->volumes.end(), [](const auto& volume) { return volume.name == "hom_dwtn_06_volume_1"; });
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            viewer::host::GameplayTelemetry falling;
            const auto step = [&](int count) {
                for (; count > 0; --count) {
                    bridge.advance(1.f / 60.f);
                    if (bridge.take_player_move()) bridge.player_arrived();
                    ++falling.tick;
                    if (at_goal != m->volumes.end()) host.step(at_goal->center, falling.tick, &falling);
                }
                const auto box = bridge.dpo_model();
                return box ? std::array{box->boxes[0].first, box->boxes[0].second} : std::array{-1.f, -1.f};
            };
            host.restart(m->id);
            for (int tries = 0; tries < 3600 && bridge.state() != "run_challenge"; ++tries) step(1);
            const auto before = step(10);
            falling.wiping_out = true;
            falling.bail.emplace().scoring = true;
            step(60);
            falling.bail->scoring = false;
            falling.bail->score = 60000.f;
            step(1);
            falling.bail.reset();
            falling.wiping_out = false;
            const auto after = step(3);
            scored = before == std::array{0.f, 200000.f} && after == std::array{60000.f, 200000.f};
            if (!scored) std::cout << "SCORE BOX in " << bridge.state() << ": " << before[0] << " / " << before[1] << " then " << after[0] << " / " << after[1] << '\n';
        }
        std::cout << "SCORE BOX of a Hall of Meat: " << (scored ? "ok" : "WRONG") << std::endl;
        // A contest's results: the round's table after every round, led or not, with its own buttons and the standings with theirs; the reel once more brings them back;
        // nothing is left of them when their page has closed. A team contest's last page has the buttons no script has set. A team's members
        // are ranked among both teams, a race's have their times, a round of grind lengths is told in feet. Behind a round's page the world stays sharp.
        bool paged = false;
        if (const auto *single = catalog.find("street_univ_01"), *teams = catalog.find("street_indu_01"); single && teams) {
            using Choice = viewer::host::ChallengeBridge::Choice;
            using Option = assets::EndMissionOption;
            const auto next_page = [](viewer::host::MissionHost& host, viewer::host::ChallengeBridge& bridge) {
                std::optional<viewer::host::ChallengeBridge::EndDialog> dialog;
                std::vector<missions::Point> way; // a race: its gates, then its splits, one every half second
                viewer::host::GameplayTelemetry riding;
                riding.on_ground = true;
                for (int tries = 0, heat = 0; tries < 20000 && !dialog; ++tries) {
                    if (tries % 300 == 0 && bridge.state() == "run_round") bridge.test_sequence(50.f); // (too little to lead)
                    if (bridge.state() == "run_heat" && ++heat > 120) {
                        if (way.empty())
                            for (const auto* marks : {"Gates", "SplitTimeTriggers"})
                                for (const auto& leg : bridge.race_points(marks)) way.insert(way.end(), leg.begin(), leg.end());
                        ++riding.tick;
                        if (!way.empty()) host.step(way[(std::min)(static_cast<std::size_t>((heat - 121) / 30), way.size() - 1)], riding.tick, &riding);
                    }
                    bridge.advance(1.f / 60.f);
                    if (bridge.take_player_move()) bridge.player_arrived();
                    dialog = bridge.take_end_dialog();
                }
                return dialog;
            };
            viewer::host::MissionHost host(catalog, std::filesystem::path{}, single->id, single->district, true, false);
            viewer::host::ChallengeBridge bridge(db, catalog, host, false);
            const auto round_page = [&] {
                const auto dialog = next_page(host, bridge);
                const auto tables = bridge.results_tables();
                return dialog && dialog->won && !dialog->lit && tables.size() == 2 && tables[0].rows.size() == 4 && tables[0].self_rank == 4 &&
                       tables[0].options == std::vector{Option::Next, Option::HighlightReel, Option::Unknown, Option::Unknown} &&
                       tables[1].options == std::vector{Option::Continue, Option::Previous, Option::Unknown, Option::Unknown};
            };
            host.restart(single->id);
            const bool first = round_page();
            bridge.end_choice(Choice::highlights);
            const bool gone = bridge.results_tables().empty(), again = round_page();
            viewer::host::MissionHost team_host(catalog, std::filesystem::path{}, teams->id, teams->district, true, false);
            viewer::host::ChallengeBridge team_bridge(db, catalog, team_host, false);
            team_host.restart(teams->id);
            auto last = next_page(team_host, team_bridge);
            int rounds = 0;
            for (; last && last->won && !last->lit && last->options.front() == 0 && rounds < 9; ++rounds) team_bridge.end_choice(Choice::continue_), last = next_page(team_host, team_bridge);
            const auto ranked = [](const std::optional<assets::EndChallengeTeams>& result) { // (nobody of a team shares a rank)
                if (!result || result->teams[0].rows.empty() || result->teams[1].rows.empty()) return false;
                for (const auto& side : result->teams)
                    for (std::size_t k = 1; k < side.rows.size(); ++k)
                        if (std::stoi(side.rows[k][0].substr(1)) <= std::stoi(side.rows[k - 1][0].substr(1))) return false;
                return result->teams[0].rows[0][0] == "#1" || result->teams[1].rows[0][0] == "#1";
            };
            const auto result = team_bridge.team_results();
            const bool ended_right = last && last->lit && last->options == std::array{10, 11, 12, 12} && ranked(result) && result->final_results;
            const auto first_page = [&](const char* challenge) {
                const auto* m = catalog.find(challenge);
                if (!m) return std::optional<assets::EndChallengeTeams>{};
                viewer::host::MissionHost sides_host(catalog, std::filesystem::path{}, m->id, m->district, true, false);
                viewer::host::ChallengeBridge sides_bridge(db, catalog, sides_host, false);
                sides_host.restart(m->id);
                (void)next_page(sides_host, sides_bridge);
                return sides_bridge.team_results();
            };
            const auto team_race = first_page("race_univ_02"), grinds = first_page("vert_dwtn_01");
            const bool raced = ranked(team_race) && team_race->final_results && (std::min)(team_race->teams[0].place, team_race->teams[1].place) == 1 && team_race->type == 6 &&
                               team_race->teams[static_cast<std::size_t>(team_race->local_team)].rows[static_cast<std::size_t>(team_race->local_row)][3].find('.') != std::string::npos; // (its time, under a minute)
            const bool measured = ranked(grinds) && !grinds->final_results && grinds->type == 11 && grinds->teams[0].score.ends_with(" ft") && grinds->teams[1].rows[0][2].ends_with(" ft");
            paged = first && gone && again && rounds > 1 && ended_right && raced && measured;
            if (!paged) {
                std::cout << "RESULTS first " << first << ", gone " << gone << ", again " << again << "; a team contest: " << rounds << " rounds, the end " << ended_right << "; a team race " << raced << ", grind lengths " << measured << '\n';
                for (const auto& shown : {result, team_race, grinds})
                    if (shown)
                        for (const auto& side : shown->teams) {
                            std::cout << "  type " << shown->type << " final " << shown->final_results << ": " << side.name << " place " << side.place << " score " << side.score << '\n';
                            for (const auto& cells : side.rows) std::cout << "    " << cells[0] << ' ' << cells[1] << ' ' << cells[2] << ' ' << cells[3] << '\n';
                        }
            }
        }
        std::cout << "RESULTS of a contest: " << (paged ? "ok" : "WRONG") << std::endl;
        return chosen && paged && scored && unfilled && picked && darkened && tuned && crowded && voiced && ok && there && queue && scenes && grain && call && goals && replays && guided && clean && spelled && listed && lines_said && ups && placeless && sides && first_signups && ordered && grouped && pictured && locks && team && dials && marked && returned && badged && dominated && pausing && carded && ended && counting ? 0 : 1;
    }
    if (id == "--all") {
        bool tsv = false;
        std::size_t part = 1, parts = 1, place = 0;
        std::string path, only;
        for (int i = 3; i < argc; ++i) {
            if (std::string(argv[i]) == "--path" && i + 1 < argc) path = argv[i + 1];
            if (std::string(argv[i]) == "--only" && i + 1 < argc) only = ',' + std::string(argv[i + 1]) + ',';
            tsv = tsv || std::string(argv[i]) == "--tsv";
            if (std::string(argv[i]) == "--part" && i + 1 < argc)
                if (std::istringstream spec(argv[i + 1]); !(spec >> part && spec.ignore() && spec >> parts) || part < 1 || part > parts) {
                    std::cerr << "--part wants K/N\n";
                    return 2;
                }
        }
        const auto wanted = [&](const std::string& challenge) {
            if (only.empty() || only.find(',' + challenge + ',') != std::string::npos) return true;
            for (auto at = challenge.find('_'); at != std::string::npos; at = challenge.find('_', at + 1))
                if (only.find(',' + challenge.substr(0, at + 1) + ',') != std::string::npos) return true;
            return false;
        };
        if (frames == 1800) frames = 3600;
        std::map<std::string, std::size_t> outcomes;
        std::set<std::string> lost; // the places a graph named that are not in the data
        std::size_t total = 0, bad = 0;
        auto* const out = std::cout.rdbuf();
        const missions::ChallengeDatabase party(data / "big" / "db.big", packs);
        for (const auto& m : catalog.missions) {
            if (place++ % parts != part - 1 || !wanted(m.id)) continue;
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
                    bool detour = path.empty() || path == "retry", retry = path == "retry", retry_offered = false, second = path == "again";
                    int judged = 0, bail_at = -1, accepted_at = 0;
                    int answer_at = -1, last_force = 0, heat_frames = 0;
                    std::vector<missions::Point> race_route;
                    std::size_t race_next = 0, timed_next = 0;
                    int timed_frames = 0, skated = 0, black_frames = 0;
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
                        static const std::set<std::string> play{"challenge_running", "run_challenge", "run_round", "run_heat", "perform_run"};
                        if (auto* objectives = host.objective_runtime(); !detour && bridge.running() &&
                            (play.contains(bridge.state()) || (objectives && objectives->group_count() && objectives->group_evaluation(0) && (!bridge.pinned(0) || bridge.hold().pinned))) && ++judged > 60) {
                            detour = true;
                            if (path == "restart") host.restart(m.id);
                            else if (path == "bail") bail_at = frame;
                            else bridge.quit();
                        }
                        telemetry.wiping_out = frame == bail_at;
                        telemetry.bail.reset(); // a bail of one tick, as --wipeout below
                        if (bail_at > 0 && (frame == bail_at || frame == bail_at + 1)) telemetry.bail.emplace().scoring = telemetry.wiping_out;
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
                        telemetry.events = {};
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
                                if (box.objectives.empty() || box.objectives.front() != "ID_CHALLENGE_OBJECTIVE_BEAT_OWNSPOT" || !dpo || dpo->boxes[0].title != "ID_COMMON_TARGET" ||
                                    dpo->boxes[0].second != static_cast<float>(m.owned_point_requirement) || !dpo->two || dpo->boxes[1].title != "ID_DPO_PERSONALBEST")
                                    throw std::runtime_error("the spot's goal or target is not on screen");
                            }
                            if (skated % 180 == 60) telemetry.in_sequence = true;
                            if (skated % 180 == 90) {
                                telemetry.in_sequence = false;
                                telemetry.events.sequence_ended = telemetry.events.sequence_completed = true;
                                telemetry.events.sequence_points = static_cast<float>(skated < 180 ? m.owned_point_requirement - 1 : m.killed_it_groups.front().point_requirement);
                            }
                        }
                        // Once the graph evaluates its objectives and does not pin the player (a presentation event's pin, e.g. until
                        // the park editor has been open, is part of an objective), complete the next owned objective every half second.
                        // The owned group first; once it is complete and the challenge keeps running (Own the Spot goes on for Kill It),
                        // the Kill It groups after 10 s.
                        if (auto* objectives = host.objective_runtime(); detour && objectives && !spot && bridge.running() && (!bridge.pinned(0) || bridge.hold().pinned) && frame - last_force >= 30 && answer_at < 0)
                            for (std::size_t group = 0; group < objectives->group_count() && frame - last_force >= 30; ++group) {
                                if (group > 0 && frame - last_force < 600) break;
                                if (!objectives->group_evaluation(group)) continue;
                                for (std::size_t index = 0; index < objectives->group_size(group); ++index)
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
                        if (frame == answer_at) {
                            const bool again = retry && retry_offered;
                            bridge.end_choice(again ? viewer::host::ChallengeBridge::Choice::retry : viewer::host::ChallengeBridge::Choice::continue_);
                            if (again) retry = false, answer_at = -1;
                        }
                        host.step(at, static_cast<std::uint64_t>(frame), &telemetry);
                        bridge.advance(1.f / 60.f);
                        black_frames = bridge.loading_fade() == 1.f && play.contains(bridge.state()) ? black_frames + 1 : 0;
                        if (black_frames > 240 && m.id != "hom_ind_01") throw std::runtime_error("the run is black"); // (that placeholder's graph never opens the picture)
                        if (const auto move = bridge.take_player_move()) at = {move->at[12], move->at[13], move->at[14]};
                        while (bridge.take_central()) {}
                        bridge.take_speech_requests(); // every line is said at once
                        if (const auto dialog = bridge.take_end_dialog()) {
                            answer_at = frame + 30;
                            retry_offered = std::any_of(dialog->options.begin(), dialog->options.end(), [](int option) { return option == 1 || option == 10 || option == 11; });
                        }
                        finished = bridge.take_finished();
                        if (finished == 0 && second) { // quit: signed up for again
                            second = false;
                            finished.reset();
                            answer_at = -1, accepted_at = frame;
                            if (direct) host.restart(m.id);
                            else host.map_signup(m.id), host.accept_selected();
                        }
                        if (!bridge.running() && !finished && frame > accepted_at + 2) break; // no retail graph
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
            std::istringstream lines(text);
            for (std::string line; std::getline(lines, line);)
                if (line.find("no place named") != std::string::npos) lost.insert(line);
            ++total;
            ++outcomes[outcome.starts_with("error") ? "error" : outcome];
            const bool ok = outcome.starts_with("owned") || outcome.starts_with("killed") || outcome.starts_with("finished") || outcome == "no sign-up";
            if (!ok) ++bad;
            const char tab = 9;
            if (tsv) std::cout << m.id << tab << m.family << tab << m.district << tab << vault << tab << graph << tab << outcome << tab << state << tab << used << tab << errors << std::endl;
            else if (!ok || errors) std::cout << "CHALLENGE_BRIDGE " << m.id << " (" << m.family << ", " << graph << "): " << outcome << " state=" << state << " frames=" << used << " script errors=" << errors << std::endl;
        }
        for (const auto& line : lost) std::cout << line << '\n';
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
    // The scorer's data (db.big + the user's TU3 image, next to the data folder): the AI contestants' tricks are scored with it.
    viewer::RetailScoring scoring;
    if (contest_score) {
        if (!ride) ride = 1;
        if (const auto xex = data.parent_path() / "default.xex", update = data.parent_path().parent_path() / "tu3" / "default.xexp"; skate3::io::exists(xex) && skate3::io::exists(update))
            viewer::load_retail_scoring(data / "big" / "db.big", {}, scoring, viewer::load_tu3_image(xex, update));
        else std::cout << "CHALLENGE_BRIDGE no default.xex + tu3/default.xexp beside the data folder: contestants are scored by the model" << std::endl;
        if (scoring.ready()) bridge.contest_scoring = &scoring;
    }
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
    std::vector<std::uint32_t> people;
    std::uint32_t last_person = 0;
    bridge.world_scripts().person_model = [] { return std::string("somebody"); };
    bridge.world_scripts().spawn_person = [&](const std::string&, const auto&) { return people.emplace_back(++last_person); };
    bridge.world_scripts().remove_person = [&](std::uint32_t person) { std::erase(people, person); };
    viewer::host::GameplayTelemetry telemetry;
    telemetry.on_ground = true;
    std::optional<int> finished;
    std::size_t dialogs = 0, centrals = 0;
    bool held = false;
    bool bail_scores = false, tricks_hidden = false; // HOM.EnableHOMVisuals, and the HUD group that has the trick display
    int contest_frames = 0, contest_answer = -1;
    if (list_volumes)
        for (const auto& volume : mission->volumes)
            std::cout << "CHALLENGE_BRIDGE volume 0x" << std::hex << volume.id << std::dec << ' ' << volume.name << (volume.supported ? "" : " (not a box: " + volume.unsupported_reason + ")") << " centre " << volume.center[0] << ',' << volume.center[1] << ',' << volume.center[2] << std::endl;
    const auto volume_named = [&](const std::string& part) -> const missions::Volume* {
        for (const auto& volume : mission->volumes) // (race_univ_02_racegate_FINISH beside .._FINISH_OL)
            if (volume.supported && volume.name == part) return &volume;
        for (const auto& volume : mission->volumes)
            if (volume.supported && volume.name.find(part) != std::string::npos) return &volume;
        return nullptr;
    };
    namespace rider = viewer::challenge_rider;
    struct Longest { float now = 0.f, most = 0.f; void add(bool on, float dt) { now = on ? now + dt : 0.f; most = (std::max)(most, now); } };
    struct Ridden { rider::Rider on; Longest stood, inside, off_ground; float metres = 0.f, jump = 0.f, farthest = 0.f; int lines = 0, tricks = 0, walls = 0, put = 0, knocks = 0; bool knocking = false; };
    std::map<int, Ridden> riders;
    auto recorded = ride ? viewer::living_world::load_challenge_lines(data / "big", id) : std::nullopt;
    std::mt19937 chance(static_cast<unsigned>(ride));
    rider::Lines shared;
    if (recorded) {
        for (auto& path : recorded->lines.paths) rider::stand_up(path);
        shared.recorded = &recorded->lines;
    }
    shared.random = [&] { return std::uniform_real_distribution<float>(0.f, 1.f)(chance); };
    int filtered = -1;
    std::optional<CollisionWorld> world;
    std::optional<viewer::living_world::NavMesh> mesh;
    if (ride && !ground.empty()) {
        const auto name = mission->district.starts_with("DIST_") ? mission->district.substr(5) : mission->district;
        const auto stream = viewer::find_district_stream(name + ".skate", data / "big");
        if (!stream) throw std::runtime_error("no world stream for " + mission->district);
        const auto archive = stream->pack.empty() ? std::make_unique<assets::WorldArchive>(stream->data_dir, name) : std::make_unique<assets::WorldArchive>(assets::WorldStreamLocation{stream->pack, stream->directory});
        assets::DistrictLoadOptions only;
        only.textures = only.models = false;
        const auto district = assets::load_district(*archive, only);
        for (const auto& e : district.map.extensions) if (std::string_view(e.tag.data(), 4) == "RWCM") world.emplace(decode_rwcmset(e.payload));
        if (!world) throw std::runtime_error("no collision in " + mission->district);
        if (skate3::io::exists(ground / (name + ".s3navmesh"))) mesh = viewer::living_world::NavMesh::load(ground / (name + ".s3navmesh"));
        std::cout << "CHALLENGE_BRIDGE ground of " << name << ": " << world->asset().triangles.size() << " triangles, " << (mesh ? std::to_string(mesh->polygons.size()) : "no") << " mesh polygons" << std::endl;
        if (mesh) shared.corners = [&](const rider::V3& from, const rider::V3& to) { return rider::corners_on(*mesh, from, to); };
    }
    std::vector<std::string> hulls; // the challenge's own geometry and what its graph loads for a round, as main.cpp switches them on
    const auto use_hulls = [&] {
        std::vector<Triangle> triangles;
        auto archives = packs;
        archives.insert(archives.begin(), data / "content" / "missions.big");
        for (auto group : hulls) {
            for (auto& c : group) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& path : archives)
                try {
                    assets::WorldArchive archive(assets::WorldStreamLocation{path, "data/content/missions/" + group});
                    for (const auto& e : assets::load_district(archive, {}).map.extensions)
                        if (std::string_view(e.tag.data(), 4) == "RWCM") { const auto more = decode_rwcmset(e.payload).triangles; triangles.insert(triangles.end(), more.begin(), more.end()); }
                    break;
                } catch (const std::exception&) {} // (not in this archive, or nothing solid in it)
        }
        std::cout << "CHALLENGE_BRIDGE " << hulls.size() << " groups of its own: " << triangles.size() << " triangles" << std::endl;
        world->set_dynamic(std::move(triangles));
    };
    if (world) {
        hulls = mission->required_hulls.empty() ? std::vector<std::string>{mission->asset_group, mission->id} : mission->required_hulls;
        use_hulls();
    }
    const rider::HeightUnder floor_under = [&](float x, float y, float z, float depth) -> std::optional<float> {
        if (const auto hit = world->debug_raycast({x, y, z}, {0.f, -1.f, 0.f}, depth)) return hit->point.y;
        return std::nullopt;
    };
    for (int frame = 1; frame <= frames && !(contest_score && finished); ++frame) {
        telemetry.tick = static_cast<std::uint64_t>(frame);
        telemetry.wiping_out = wipeouts.contains(frame);
        telemetry.bail.reset(); // a bail of one tick: it scores, and on the next one it is over
        if (telemetry.wiping_out || wipeouts.contains(frame - 1)) telemetry.bail.emplace().scoring = telemetry.wiping_out;
        if (const auto it = pads.find(frame); it != pads.end()) telemetry.pad = it->second;
        if (!knocks.empty()) {
            const auto last = knocks.upper_bound(frame);
            viewer::host::MissionWorldView view;
            if (last != knocks.begin() && frame < std::prev(last)->first + 120) view.people_down.assign(people.begin(), people.begin() + static_cast<std::ptrdiff_t>((std::min)(people.size(), std::prev(last)->second)));
            host.set_world_view(std::move(view));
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
        if (restarts.contains(frame)) host.restart(id);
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
                for (std::size_t index = 0; index < objectives->group_size(0); ++index) {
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
            const bool lands = *contest_score > 0.f;
            telemetry.in_sequence = beat > 120 && beat < 240;
            telemetry.in_air = beat > 120 && beat < 180;
            auto& events = telemetry.events = {};
            if (beat == 180) events.air_finished = true, events.air_wiped = !lands, events.air_height = events.air_distance = *contest_score / 1000.f;
            if (beat == 230 && lands) events.grind_length = *contest_score / 1000.f;
            if (beat == 240) {
                events.sequence_ended = true, events.sequence_wiped = !lands, events.sequence_completed = lands;
                events.sequence_tricks = 3;
                events.sequence_types[1] = events.sequence_types[4] = events.sequence_types[5] = 1; // an air, a grab and a grind
                if (lands) events.sequence_points = *contest_score, events.sequence_grind = *contest_score / 1000.f;
            }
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
            for (std::size_t index = 0; index < objectives->group_size(group); ++index) {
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
        if (!bridge.simulation_paused()) host.step(at, static_cast<std::uint64_t>(frame), &telemetry);
        bridge.advance(0u, 1.f / 60.f, telemetry.pad);
        if (ride) {
            if (const auto asked = bridge.take_hull_requests(); world && !asked.empty()) {
                for (const auto& [group, load] : asked) { std::erase(hulls, group); if (load) hulls.push_back(group); }
                use_hulls();
            }
            if (const auto& filter = bridge.ai_filter(); recorded && std::exchange(filtered, filter.serial) != filter.serial) {
                shared.allowed = filter.every ? std::vector<bool>(recorded->names.size(), true) : recorded->allowed(filter.names);
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] AI lines: " << std::count(shared.allowed.begin(), shared.allowed.end(), true) << " of " << shared.allowed.size() << (filter.swap_tricks ? ", other tricks" : "") << '\n';
            }
            for (const auto& move : bridge.take_ai_teleports()) riders[move.id].on.place(move.at);
            for (auto& [who, r] : riders) {
                if (!bridge.spawned(who)) continue;
                rider::Rider::Tick tick;
                tick.dt = 1.f / 60.f; tick.id = who; tick.started = bridge.path_started(who); tick.pinned = bridge.pinned(who);
                if (world) tick.ground = &floor_under;
                if (const auto gap = bridge.race_gap(who)) tick.rate = viewer::npc_intents::adjusted_desired_speed(1.f, viewer::npc_intents::race_rubber_band(*gap, false, {}), {});
                const auto before = r.on.position();
                const float speed = r.on.speed();
                bool inside = false;
                for (const auto& [other, o] : riders)
                    if (other != who && bridge.spawned(other)) {
                        tick.others.push_back(o.on.as_other(other));
                        if (tick.started && !tick.pinned && rider::length(rider::sub(o.on.position(), before)) < 0.5f) {
                            inside = true;
                            if (trace) std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << who << " at " << before[0] << ',' << before[1] << ',' << before[2] << " is inside rider " << other << '\n';
                        }
                    }
                r.inside.add(inside, tick.dt);
                tick.others.push_back({0, {at[0], at[1], at[2]}, {}, std::nullopt}); // the player, who only stands where the challenge puts them
                const bool changed = r.on.advance(shared, tick, [&](std::size_t node) {
                    r.tricks += r.on.line()->nodes[node].event == 1;
                    bridge.judge_rider(who, r.on, true, tick.dt);
                });
                bridge.judge_rider(who, r.on, false, tick.dt);
                const float step = rider::length(rider::sub(r.on.position(), before));
                r.metres += step;
                if (changed && step > 1.f) { // (there was no way over)
                    ++r.put;
                    if (trace) std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << who << " is put onto its next line from " << before[0] << ',' << before[1] << ',' << before[2] << '\n';
                } else if (const float jump = step - (std::max)(speed, r.on.speed()) * tick.dt * 1.35f; tick.started && jump > r.jump) {
                    r.jump = jump;
                    if (trace) std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << who << " jumps " << step << " m at " << before[0] << ',' << before[1] << ',' << before[2] << '\n';
                }
                r.stood.add(tick.started && !tick.pinned && r.on.speed() < 0.3f, tick.dt);
                if (changed && r.on.on()) {
                    ++r.lines;
                    const auto& start = r.on.line()->nodes.front().position;
                    const bool over = r.on.line() != &recorded->lines.paths[r.on.on()->line];
                    if (over) r.farthest = (std::max)(r.farthest, r.on.line()->seconds());
                    if (trace) std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << who << (over ? " rides over to " : " on ") << recorded->names[r.on.on()->line] << " from " << start[0] << ',' << start[1] << ',' << start[2] << " at " << r.on.speed() << " m/s\n";
                }
                const auto now = r.on.position();
                bridge.set_rider(who, {now[0], now[1], now[2]});
                const bool knocking = std::hypot(now[0] - at[0], now[2] - at[2]) < 0.5f && std::abs(now[1] - at[1]) < 1.f && r.on.speed() > 2.5f;
                if (knocking && !r.knocking) {
                    ++r.knocks;
                    if (trace) std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << who << " runs into the player at " << now[0] << ',' << now[1] << ',' << now[2] << '\n';
                }
                r.knocking = knocking;
                if (world && r.on.on() && tick.started) { // as high over the ground as the recorded skater is on that node, or as one on its board / on foot
                    const bool over = r.on.line() != &recorded->lines.paths[r.on.on()->line];
                    const auto& node = r.on.line()->nodes[r.on.node()];
                    const auto recorded_at = viewer::living_world::sample_path(*r.on.line(), r.on.seconds()).position;
                    const auto here = floor_under(now[0], now[1] + 1.f, now[2], 3.f), there = floor_under(recorded_at[0], recorded_at[1] + 1.f, recorded_at[2], 3.f);
                    const float wrong = !here || (!over && !there) ? 0.f : now[1] - *here - (over ? node.flags & 8 ? 0.f : 0.09f : recorded_at[1] - *there);
                    const bool sinks = !(node.flags & 4) && std::abs(wrong) > 0.2f;
                    r.off_ground.add(sinks, tick.dt);
                    const auto way = rider::sub(now, before);
                    const auto way_length = rider::length(way);
                    const auto wall_hit = over && way_length > 1e-3f ? world->debug_raycast({before[0], before[1] + 0.6f, before[2]}, {way[0] / way_length, way[1] / way_length, way[2] / way_length}, way_length, false) : std::nullopt;
                    const bool wall = wall_hit && wall_hit->triangle < world->static_count(); // (the walkable mesh knows nothing of the props a contest puts up)
                    r.walls += wall;
                    if (trace && (sinks || wall)) std::cout << "CHALLENGE_BRIDGE [" << frame << "] rider " << who << " at " << now[0] << ',' << now[1] << ',' << now[2] << (wall ? " goes through a wall" : " is ") << (wall ? "" : std::to_string(wrong) + " m off the ground") << (over ? " on its way over" : "") << '\n';
                }
            }
        }
        if (held != bridge.simulation_paused()) std::cout << "CHALLENGE_BRIDGE [" << frame << "] the game is " << ((held = !held) ? "paused" : "running again") << '\n';
        if (bail_scores != bridge.hom_visuals()) std::cout << "CHALLENGE_BRIDGE [" << frame << "] a bail " << ((bail_scores = !bail_scores) ? "shows its score" : "shows no score") << '\n';
        if (tricks_hidden != bridge.trick_display_hidden()) std::cout << "CHALLENGE_BRIDGE [" << frame << "] the trick names are " << ((tricks_hidden = !tricks_hidden) ? "hidden" : "shown") << '\n';
        if (const auto move = bridge.take_player_move()) {
            at = {move->at[12], move->at[13], move->at[14]};
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] the player goes to " << at[0] << ',' << at[1] << ',' << at[2] << (move->on_board ? " on board" : " off board") << '\n';
        }
        for (int skater = 1; skater < 7 && bridge.running(); ++skater)
            if (bridge.spawned(skater) && !ai.contains(skater)) {
                ai[skater] = bridge.ai_character(skater).value_or("");
                std::cout << "CHALLENGE_BRIDGE [" << frame << "] AI skater " << skater << ": " << (ai[skater].empty() ? "(a team mate of the player's)" : ai[skater]) << " \""
                          << bridge.hud_name(skater) << "\"\n";
            }
        while (const auto central = bridge.take_central()) {
            ++centrals;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] central message " << central->key << " colour " << central->colour << " audio " << central->audio << (central->modified ? central->key.empty() ? " (modified, cleared)" : " (modified)" : central->team >= 0 ? " (team banner)" : "") << '\n';
        }
        for (const auto& line : bridge.take_speech_requests()) std::cout << "CHALLENGE_BRIDGE [" << frame << "] character " << line.character << " says line " << line.id << '\n';
        if (const auto dialog = bridge.take_end_dialog()) {
            ++dialogs;
            contest_answer = frame + 30;
            std::cout << "CHALLENGE_BRIDGE [" << frame << "] end dialog won=" << dialog->won << " killed=" << dialog->killed << " title=" << dialog->title << " options";
            for (const auto option : dialog->options) std::cout << ' ' << option;
            std::cout << '\n';
            if (ride && !contest_score) bridge.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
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
    bool rode = true;
    for (const auto& [who, r] : riders) {
        const bool ok = r.stood.most < 2.f && r.inside.most < 1.f && r.jump < 0.1f && r.off_ground.most < 0.5f && !r.walls && static_cast<float>(r.lines) < 10.f + 0.2f * r.metres;
        rode = rode && ok;
        std::cout << "CHALLENGE_BRIDGE rider " << who << ": " << r.metres << " m on " << r.lines << " lines, " << r.tricks << " tricks, longest " << r.stood.most << " s at a stand, " << r.inside.most << " s inside another, "
                  << r.farthest << " s the longest way over, " << (std::max)(0.f, r.jump) << " m the longest jump";
        if (world) std::cout << ", " << r.off_ground.most << " s off the ground, " << r.walls << " walls";
        if (r.put) std::cout << ", put onto a line " << r.put << " times";
        if (r.knocks) std::cout << ", into the player " << r.knocks << " times";
        std::cout << (ok ? "" : "  <-- wrong") << '\n';
    }
    if (ride && !contest_score && (riders.empty() || !rode)) return 1;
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
