// Offline replay of a retail follow-the-leader line through the leader's graph driver. No window, no renderer, no game process: it feeds the recorded nodes
// through the same controller rules as living_world_system.hpp and reports what the stock graphs did with them.
// Purpose: the leader's stance bookkeeping can be checked against the recording itself (research/follow_mission_animation/33):
//   flag-agree   node flag bit 0 (the recorded actor's board_flipped) against this actor's own board_flipped, on the ground
//   facing       the placed skeleton, un-mirrored (the effective root), against the travel direction, on the ground
//   yaw-jumps    placed skeleton turns of more than 120 degrees between two ticks (the "instant 180")
//   switches     B_SWITCH entries
//   pops         recorded pop events whose trick reached a *_G clip
// Usage: skate3_npc_line_replay ASSET_ROOT GAME_DATA_DIR TU3_IMAGE regular|goofy CHALLENGE...   (exit 0 + SKIP when the inputs are absent)
//        skate3_npc_line_replay ASSET_ROOT GAME_DATA_DIR TU3_IMAGE regular|goofy --all
//   every path of every AI line file of miscload.big; one row per recorded trick id: how often it is recorded, the intents its record
//   holds, and the trees the graph played for it. Exit 1 when an id has no record, or the graph played nothing for one of them.
#define _CRT_SECURE_NO_WARNINGS
#include "skate3/io/long_path.hpp"
#include "challenge_ai_lines.hpp"
#include "npc_graph_skater.hpp"
#include "npc_intents.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace lw = skate3::viewer::living_world;
namespace ng = skate3::viewer::npc_graph;
namespace ni = skate3::viewer::npc_intents;
namespace ai_tricks = skate3::viewer::ai_tricks;

namespace {
using Quat = std::array<float, 4>;
Quat turned(const Quat& q) { return {-q[2], q[3], q[0], -q[1]}; } // 180 degrees about local Y (living_world_system.hpp placement)
std::array<float, 2> forward(const Quat& q) { const auto m = lw::pose_matrix(q, {0.f, 0.f, 0.f}); return {m[8], m[10]}; }

struct Report {
    int ground = 0, flag_agree = 0, facing_samples = 0, facing_ok = 0, yaw_jumps = 0, switches = 0, pops = 0, pops_ok = 0;
    int short_runs = 0, mid_runs = 0, jit_ticks = 0, turn_flips = 0, push_toggles = 0, yaw_acc_n = 0, yaw_kinks = 0; float turn_delta = 0.f, yaw_acc2 = 0.f; int seam_turns = 0, slide_side_checks = 0, slide_side_agree = 0, mongo = 0, fakie_ticks = 0, ticks = 0, pushing = 0, braking = 0, grinds = 0, grinds_ok = 0, slides = 0, reverts = 0, reverts_ok = 0, early = 0;
    int bails = 0, bail_ticks = 0;
    std::vector<std::string> notes;
};

// --all: what the graph played for each recorded trick id.
struct Audit {
    struct Row { int cls = 0, events = 0, silent = 0, same = 0; // same: the graph went on with what it was playing
                  bool record = false; std::map<std::string, int> trees; };
    std::map<std::string, Row> rows;
    std::string name; // the trick being watched, the trees since its node
    std::vector<std::string> seen;
    int left = 0;
    std::string before;
    void close() {
        if (name.empty()) return;
        std::string all;
        for (const auto& t : seen) all += (all.empty() ? "" : " > ") + t;
        auto& r = rows[name];
        ++r.trees[all.empty() ? "(" + before + ")" : all];
        // Riding, pushing, standing or flying as before, with no tree of a trick's own (a grab that is out already may stay out).
        const auto plain = [](const std::string& t) {
            for (const char* p : {"BTREE_RIDING", "B_AIR_CYC", "BLEND_LAND", "B_PUSH", "B_MONGO", "B_ANTIC", "B_SWITCH", "IA_IDLE", "NB_STAND", "B_WIPEOUT"})
                if (t.rfind(p, 0) == 0) return true;
            return false;
        };
        if (plain(before) && std::all_of(seen.begin(), seen.end(), plain)) ++r.same;
        name.clear(); seen.clear();
    }
    void start(const std::string& trick, int cls, bool record, const std::string& tree) {
        close();
        auto& r = rows[trick]; r.cls = cls; ++r.events; r.record = record;
        name = trick; left = 60; before = tree;
    }
    void silent(const std::string& trick) { ++rows[trick].silent; name.clear(); seen.clear(); } // TU3 writes no intent on this node
    void tree(const std::string& t) {
        if (name.empty()) return;
        if (t != (seen.empty() ? before : seen.back()) && seen.size() < 4) seen.push_back(t);
        if (--left <= 0) close();
    }
};

Report replay(const lw::ChallengeLines& lines, const std::unordered_map<int, lw::Scorable>& scorables, ng::GraphDriver& driver, bool verbose, Audit* audit = nullptr) {
    Report r;
    const ni::AiSkaterAttributes attrs;
    const float dt = 1.f / 60.f;
    std::size_t link = 0, node = 0;
    float seconds = 0.f;
    std::array<float, 2> raw_forward{0.f, 1.f}, skel_forward{0.f, 1.f};
    bool skel_valid = false, geo_fakie = false, trick_pulse = false, trick_active = false, trick_seen_air = false, slide_pending = false, slide_trick = false, slide_pulse = false, slide_left = true;
    float held_timer = -1.f, slide_hold = 0.f, trick_height = 1.f;
    std::string gesture, grind, last_tree;
    ai_tricks::Running recorded; // the running trick, as living_world_system.hpp
    float since_air = 0.f;
    std::vector<std::pair<std::string, float>> held, pulses;
    int pop_watch = -1, revert_watch = -1, grind_watch = -1;
    const bool seam_debug = std::getenv("REPLAY_SEAMS") != nullptr, no_seam_fix = std::getenv("REPLAY_NO_SEAM_FIX") != nullptr;
    bool deck_turn = false;
    int slide_probe = 0; bool slide_probe_left = false;
    int run_len = 0; bool jit_valid = false, jit_valid2 = false, prev_push = false; float prev_turn = 0.f, prev_yaw = 0.f, prev_yaw2 = 0.f;
    const bool trace_seam = std::getenv("REPLAY_TRACE_SEAM") != nullptr, stretches = std::getenv("REPLAY_STRETCHES") != nullptr;
    // REPLAY_TRACE=link,from,to: per-tick trace of one stretch.
    int trace_link = -1; float trace_from = 0.f, trace_to = 0.f;
    if (const char* t = std::getenv("REPLAY_TRACE")) std::sscanf(t, "%d,%f,%f", &trace_link, &trace_from, &trace_to);
    int bad_ticks = 0; float bad_start = 0.f; std::size_t bad_link = 0, bad_node = 0; std::string bad_info;
    std::size_t last_link = 0; std::array<float, 2> prev_raw{0.f, 1.f}; int prev_flags = 0;
    const auto name_of = [&](int id) -> std::string { const auto i = scorables.find(id); return i == scorables.end() ? std::string() : i->second.name; };
    while (link < lines.route.size()) {
        const auto& path = lines.lines.paths[lines.route[link]];
        if (seconds >= path.seconds()) {
            seconds -= path.seconds(); ++link; node = 0;
            recorded = {}; grind.clear(); held.clear(); pulses.clear(); held_timer = -1.f; slide_pending = false; // SetPath 82468AC8
            // living_world_system.hpp next_leader_link: keep the deck continuous across a seam where the recording turns it 180 degrees.
            if (link < lines.route.size() && !no_seam_fix) {
                auto last = lw::sample_path(path, path.seconds()); if (deck_turn) last.board = turned(last.board);
                const auto a0 = forward(last.board), a1 = forward(lw::sample_path(lines.lines.paths[lines.route[link]], 0.f).board);
                if (trace_seam) std::printf("    SEAM link %zu a0(%.2f %.2f) a1(%.2f %.2f) turn %d\n", link, a0[0], a0[1], a1[0], a1[1], int(deck_turn));
                { const bool t = a0[0] * a1[0] + a0[1] * a1[1] < 0.f; r.seam_turns += t != deck_turn ? 1 : 0; deck_turn = t; }
            }
            continue;
        }
        const auto& nodes = path.nodes;
        const std::size_t i = lw::node_at(path, seconds);
        std::vector<std::size_t> events;
        for (std::size_t k = node + 1; k <= i; ++k) {
            if (k > recorded.node && nodes[k].event) events.push_back(k);
            else if (k == recorded.node && nodes[k].trick_class == 5) grind = ai_tricks::grind_of(name_of(nodes[k].trick)); // begun before its node: the rail is here
        }
        const std::size_t next_trick = ai_tricks::next_start(path, i, seconds);
        if (events.empty() && recorded.soon && next_trick) { events.push_back(next_trick); ++r.early; }
        for (const std::size_t k : events) {
            const auto& e = nodes[k];
            if (e.event == 2) { recorded.end(); if (slide_pending && slide_pulse) { slide_pending = false; held.clear(); } grind.clear(); if (!slide_pending) { held.clear(); pulses.clear(); held_timer = -1.f; } continue; }
            if (e.event != 1) continue;
            const std::string nm = name_of(e.trick);
            if (audit) audit->start(nm.empty() ? "#" + std::to_string(e.trick) : nm, e.trick_class, driver.tricks().find(nm) != nullptr, driver.tree_name());
            recorded.start(driver.tricks(), e.trick_class, nm);
            recorded.began(k);
            grind.clear();
            if (!slide_pending) { held.clear(); pulses.clear(); held_timer = -1.f; }
            if (e.trick_class == 1 || e.trick_class == 2) {
                gesture = ng::gesture_for_scorable(recorded.pop);
                if (gesture.empty()) gesture = recorded.pop; // 82470DD8: the scorable's own name
                if (gesture.empty()) { if (audit) audit->silent(nm); }
                else { trick_pulse = trick_active = true; trick_seen_air = false; trick_height = 1.f; ++r.pops; pop_watch = 14; }
            } else if (e.trick_class == 5) {
                if (k <= i) grind = ai_tricks::grind_of(nm);
                ++r.grinds; grind_watch = 20;
            } else if (e.trick_class == 9 || e.trick_class == 11) { // (every other class: the record's own intents, every tick below)
                const bool fs = nm == "fspowerslide", bs = nm == "bspowerslide", fr = nm == "fsrevert", br = nm == "bsrevert";
                if (fs || bs) { held = {{"LeftSlide", -0.42f}, {"RightSlide", 0.42f}}; slide_left = fs == driver.mirrored(); slide_hold = 1e9f; slide_pulse = true; slide_trick = false; slide_pending = true; ++r.slides; }
                else if (fr || br) { held = {{fr ? "SlideFs180" : "SlideBs180", 1.f}}; slide_hold = 0.5f; slide_pulse = false; slide_trick = true; slide_pending = true; ++r.reverts; revert_watch = 40; }
            }
        }
        node = i;
        auto sample = lw::sample_path(path, seconds);
        if (deck_turn) sample.board = turned(sample.board);
        const auto& n = nodes[i];
        const int flags = n.flags ^ (deck_turn ? 1 : 0);
        const auto plant = ai_tricks::plant_of(recorded, path, seconds);
        bool air = (flags & 4) != 0 || plant.state;
        const auto ahead = [&](unsigned frames) { std::size_t j = i; unsigned c = 0; while (j + 1 < nodes.size() && c < frames) c += nodes[++j].frames; return j; };
        const std::size_t js = ahead(30), jt = ahead(15);
        const float v = 60.f * std::hypot(n.velocity[0], n.velocity[2]), desired = 60.f * std::hypot(nodes[js].velocity[0], nodes[js].velocity[2]);
        const float eff_sign = driver.board_flipped() ? -1.f : 1.f;
        const float eff_x = raw_forward[0] * eff_sign, eff_z = raw_forward[1] * eff_sign;
        const float dir_sign = driver.riding_fakie() ? -1.f : 1.f;
        const float push_x = eff_x * dir_sign, push_z = eff_z * dir_sign;
        float err = 0.f;
        if (v > 0.5f) {
            const float tx = nodes[jt].position[0] - n.position[0], tz = nodes[jt].position[2] - n.position[2];
            // REPLAY_ERR_VEL: the earlier CE error (travel heading instead of the push direction) for comparison.
            const bool by_vel = std::getenv("REPLAY_ERR_DECK") == nullptr; // the viewer uses the travel heading (doc 33 sec. 7); REPLAY_ERR_DECK = retail deck-based error
            const float hx = by_vel ? n.velocity[0] : push_x, hz = by_vel ? n.velocity[2] : push_z;
            if (std::hypot(tx, tz) > 0.05f) { err = std::atan2(tx, tz) - std::atan2(hx, hz); while (err > 3.14159265f) err -= 6.2831853f; while (err < -3.14159265f) err += 6.2831853f; }
        }
        { const float d = std::hypot(n.velocity[0], n.velocity[2]), z = std::hypot(raw_forward[0], raw_forward[1]);
          if (d >= 0.005f && z >= 0.2f) { const float c = (n.velocity[0] * raw_forward[0] + n.velocity[1] * 0.f + n.velocity[2] * raw_forward[1]) / (d * z); if (c < -0.5f) geo_fakie = true; else if (c > 0.5f) geo_fakie = false; } }
        ng::Signals s;
        s.speed = v;
        s.fakie = geo_fakie;
        s.grind = grind;
        s.plant = plant;
        s.on_board_in = ai_tricks::back_on_board(path, i, seconds);
        s.falling = n.velocity[1] <= 0.f;
        s.offboard = (flags & 8) != 0 && driver.tree_name() != "BLEND_LAND"; // as the viewer (living_world_system.hpp): the landing first, then off the board
        if (!s.grind.empty()) air = false;
        ni::SpeedInputs si;
        si.speed = n.velocity[0] * eff_x + n.velocity[2] * eff_z < 0.f ? -v : v;
        si.desired = desired;
        { const float dx = nodes[js].position[0] - n.position[0], dz = nodes[js].position[2] - n.position[2], run = std::hypot(dx, dz); si.gradient = run > 1e-4f ? (nodes[js].position[1] - n.position[1]) / run : 0.f; }
        si.heading_error = err;
        si.moving_with_push_dir = n.velocity[0] * push_x + n.velocity[2] * push_z >= 0.f;
        si.first_node = i == 0;
        std::size_t next_event = nodes.size();
        for (std::size_t j = i + 1; j < nodes.size() && (path.time[j] - seconds) * 60.f < 60.f; ++j) if (nodes[j].event == 1) { next_event = j; break; }
        si.event_within_40 = next_event < nodes.size() && (path.time[next_event] - seconds) * 60.f < 40.f;
        if ((flags & 8) == 0) for (std::size_t j = i + 1; j < nodes.size() && (path.time[j] - seconds) * 60.f < 60.f; ++j) if (nodes[j].flags & 8) { si.offboard_within_60 = true; break; }
        s.push = ni::push_intent(si, attrs);
        s.brake = ni::brake_intent(si, attrs);
        s.push_right = driver.mirrored();
        s.new_push = s.push;
        s.turn = grind.empty() ? ni::turn_intent(err, attrs) : 0.f;
        if (air) { s.push = s.new_push = false; s.brake = 0.f; s.turn = 0.f; }
        std::vector<std::pair<std::string, float>> trick_holds;
        recorded.write(trick_holds);
        const bool hands_busy = !held.empty() || !trick_holds.empty() || recorded.state == 4 || recorded.state == 7 || recorded.state == 10 || recorded.state == 12;
        if (s.offboard || hands_busy || !grind.empty()) { s.brake = 0.f; s.push = s.new_push = false; }
        if (!trick_active && !air && !s.push && !hands_busy && grind.empty() && !s.offboard && std::fabs(err) < 0.7853982f && next_event < nodes.size() && (nodes[next_event].trick_class == 1 || nodes[next_event].trick_class == 2)) {
            const std::string nm = name_of(nodes[next_event].trick);
            if (!nm.empty()) { s.antic_mag = 1.f; s.antic_angle = (nm[0] == 'n' || nm[0] == 'N') ? 3.14159265f : 0.f; }
        }
        s.crouch = (flags & 2) != 0 && !s.push && s.antic_mag <= 0.f && !trick_active && !hands_busy && grind.empty() && !s.offboard;
        if (slide_probe > 0 && --slide_probe % 6 == 0 && std::getenv("REPLAY_SLIDES"))
            std::printf("      +%d ticks: err %.1f deg (name-rule %s, mirrored %d)\n", 30 - slide_probe, err * 57.29578f, slide_probe_left ? "Left" : "Right", int(driver.mirrored()));
        if (slide_pending && !air && slide_pulse) {
            // Retail GeneratePerFrameTrickIntents state 9: LeftSlideStart when the steering error +824 >= 0, else RightSlideStart (doc 26 sec. 5).
            const bool by_error = err >= 0.f;
            ++r.slide_side_checks; r.slide_side_agree += by_error == slide_left ? 1 : 0;
            slide_probe = 30; slide_probe_left = slide_left;
            if (std::getenv("REPLAY_SLIDES")) std::printf("    slide link %zu node %zu: name-rule %s, error-rule %s (err %.1f deg)\n", link, i, slide_left ? "Left" : "Right", by_error ? "Left" : "Right", err * 57.29578f);
        }
        if (slide_pending && !air) { slide_pending = false; held_timer = slide_hold; if (slide_pulse) { held.push_back({slide_left ? "LeftSlideStart" : "RightSlideStart", 1.f}); } if (slide_trick) { pulses = {{"Trick", 1.f}}; if (!std::getenv("REPLAY_REVERT_HOLD")) { pulses.insert(pulses.end(), held.begin(), held.end()); held.clear(); held_timer = -1.f; } } }
        if (held_timer > 0.f) { held_timer -= dt; if (held_timer <= 0.f) { held.clear(); held_timer = -1.f; } }
        if (!slide_pending) s.held = held;
        since_air = air ? 0.f : since_air + dt;
        float manual = recorded.state == 8 ? recorded.manual : 0.f;
        if (manual == 0.f && next_event < nodes.size() && nodes[next_event].trick_class == 8 && since_air < 5.f / 60.f) {
            manual = ai_tricks::manual_value(name_of(nodes[next_event].trick));
            if (air) { s.held.push_back({"BoardAdjustAngle", manual > 0.f ? -2.677f : 0.257f}); s.held.push_back({"BoardAdjustMag", std::fabs(manual)}); }
            if (manual != 0.f) s.held.push_back({"Manual", manual});
        }
        if (manual != 0.f) { s.push = s.new_push = false; s.brake = 0.f; s.antic_mag = 0.f; s.crouch = false; }
        s.held.insert(s.held.end(), trick_holds.begin(), trick_holds.end());
        s.pulses = pulses; pulses.clear();
        if (trick_active) { if (trick_pulse) { s.trick = gesture; s.trick_start = true; s.trick_height = trick_height; trick_pulse = false; } if (air) trick_seen_air = true; else if (trick_seen_air) trick_active = false; }
        if (air && !plant.state) { std::size_t j = i; while (j + 1 < nodes.size() && (nodes[j].flags & 4)) ++j; s.air = true; s.time_to_land = std::max(0.f, path.time[j] - seconds); }
        driver.tick(dt, s);
        ++recorded.frame;

        // Placement, as living_world_system.hpp (graph pose).
        const bool skater_frame = (flags & 12) != 0;
        raw_forward = forward(sample.board);
        Quat q = skater_frame ? sample.skater : sample.board;
        if (!skater_frame && driver.board_backward()) q = turned(q);
        if (skater_frame && skel_valid) { const auto f = forward(q); if (f[0] * skel_forward[0] + f[1] * skel_forward[1] < 0.f) q = turned(q); }
        const auto f = forward(q);
        if (seam_debug && link != last_link) {
            const float vx = n.velocity[0], vz = n.velocity[2], vl = std::max(1e-5f, std::hypot(vx, vz));
            std::printf("  seam -> link %zu (path %d): prev_raw(%.2f %.2f) new_raw(%.2f %.2f) raw.dot %.2f | new_vel_dir(%.2f %.2f) v %.1f vel.newraw %.2f | prev flags %d new flags %d | geo_fakie %d mirrored %d bit31 %d flipped %d\n",
                        link, int(lines.route[link]), prev_raw[0], prev_raw[1], raw_forward[0], raw_forward[1], prev_raw[0] * raw_forward[0] + prev_raw[1] * raw_forward[1], vx / vl, vz / vl, v,
                        (vx * raw_forward[0] + vz * raw_forward[1]) / vl, prev_flags, int(flags), int(geo_fakie), int(driver.mirrored()), int(driver.board_backward()), int(driver.board_flipped()));
            last_link = link;
        }
        prev_raw = raw_forward; prev_flags = flags;
        if (skel_valid) {
            const float c = (f[0] * skel_forward[0] + f[1] * skel_forward[1]) / std::max(1e-5f, std::hypot(f[0], f[1]) * std::hypot(skel_forward[0], skel_forward[1]));
            if (c < -0.5f) { ++r.yaw_jumps; if (r.notes.size() < 12) r.notes.push_back("yaw jump link " + std::to_string(link) + " node " + std::to_string(i) + " flags " + std::to_string(flags) + " tree " + driver.tree_name()); }
        }
        skel_forward = f; skel_valid = true;

        const std::string tree = driver.tree_name();
        if (audit) audit->tree(tree);
        // A bail: the recorded skater rode on, so the graph must never fall.
        const bool fell = driver.fell();
        if (fell) {
            if (last_tree.find("WIPEOUT") == std::string::npos) {
                ++r.bails;
                if (verbose) {
                    std::printf("  bail link %zu node %zu t %.3f after %s; trick state %d since %.2f s; around:", link, i, seconds, last_tree.c_str(), recorded.state, recorded.frame / 60.f);
                    for (std::size_t j = i > 4 ? i - 4 : 0; j < nodes.size() && j < i + 6; ++j) std::printf(" %.0f:%d%s", (path.time[j] - seconds) * 60.f, nodes[j].flags, nodes[j].event == 1 ? "*" : nodes[j].event == 2 ? "/" : "");
                    std::printf("\n");
                }
            }
            ++r.bail_ticks;
        }
        if ((trace_seam && ((link > 0 && seconds < 0.15f) || seconds > path.seconds() - 0.1f)) || (trace_link >= 0 && int(link) == trace_link && seconds >= trace_from && seconds <= trace_to))
            std::printf("    T link %zu t %.3f node %zu flags %d v %.1f vel(%.2f %.2f) raw(%.2f %.2f) geo_fakie %d push %d | tree %s/%s mirrored %d bit31 %d flipped %d fakie %d skel(%.2f %.2f)\n", link, seconds, i, flags, v,
                        n.velocity[0], n.velocity[2], raw_forward[0], raw_forward[1], int(geo_fakie), int(s.push), tree.c_str(), driver.state_name().c_str(), int(driver.mirrored()), int(driver.board_backward()), int(driver.board_flipped()), int(driver.riding_fakie()), f[0], f[1]);
        if (tree != last_tree) {
            if (tree == "B_SWITCH") { ++r.switches; if (r.notes.size() < 12) r.notes.push_back("B_SWITCH link " + std::to_string(link) + " node " + std::to_string(i) + " t " + std::to_string(seconds) + " flags " + std::to_string(flags)); }
            if (tree.find("MONGO") != std::string::npos && tree.find("INTO") != std::string::npos) {
                ++r.mongo;
                if (std::getenv("REPLAY_MONGO")) std::printf("    mongo link %zu node %zu t %.2f state %s from %s | mirrored %d bit31 %d flipped %d fakie %d push_right %d geo_fakie %d rec flag %d\n", link, i, seconds, driver.state_name().c_str(), last_tree.c_str(),
                                                             int(driver.mirrored()), int(driver.board_backward()), int(driver.board_flipped()), int(driver.riding_fakie()), int(s.push_right), int(geo_fakie), flags & 1);
            }
            if (verbose) std::printf("  link %zu node %3zu flags %2d %s\n", link, i, int(flags), tree.c_str());
            last_tree = tree;
        }
        if (pop_watch >= 0) { if (tree.size() > 2 && (tree.compare(tree.size() - 2, 2, "_G") == 0 || tree.compare(tree.size() - 2, 2, "_A") == 0)) { ++r.pops_ok; pop_watch = -1; } else if (--pop_watch < 0 && r.notes.size() < 12) r.notes.push_back("pop not played (" + gesture + ") tree " + tree + " node " + std::to_string(i)); }
        if (revert_watch >= 0) { if (tree.find("REVERT") != std::string::npos) { ++r.reverts_ok; revert_watch = -1; } else --revert_watch; }
        if (grind_watch >= 0) { if (tree.find("GRIND") != std::string::npos || tree.find("SLIDE") != std::string::npos || tree.rfind("G_", 0) == 0) { ++r.grinds_ok; grind_watch = -1; } else if (--grind_watch < 0 && r.notes.size() < 12) r.notes.push_back("grind not entered (" + grind + ") tree " + tree + " node " + std::to_string(i) + " flags " + std::to_string(flags)); }
        ++r.ticks; r.pushing += s.push ? 1 : 0; r.braking += s.brake > 0.f ? 1 : 0;
        // Jitter (ground riding only): turn-intent change per tick, turn sign flips, push on/off toggles, placed-body yaw acceleration.
        {
            const bool riding = !air && grind.empty() && !s.offboard && v > 2.f;
            const float yaw = std::atan2(f[0], f[1]);
            if (riding && jit_valid) {
                ++r.jit_ticks;
                r.turn_delta += std::fabs(s.turn - prev_turn);
                if (s.turn * prev_turn < 0.f && std::fabs(s.turn) > 0.1f && std::fabs(prev_turn) > 0.1f) ++r.turn_flips;
                if (s.push != prev_push) { ++r.push_toggles; if (run_len < 6) ++r.short_runs; if (run_len < 15) ++r.mid_runs; run_len = 0; }
                float d1 = yaw - prev_yaw, d0 = prev_yaw - prev_yaw2;
                for (float* d : {&d1, &d0}) { while (*d > 3.14159265f) *d -= 6.2831853f; while (*d < -3.14159265f) *d += 6.2831853f; }
                if (jit_valid2) { const float acc = (d1 - d0) * 57.29578f; r.yaw_acc2 += acc * acc; ++r.yaw_acc_n; if (std::fabs(acc) > 3.f) ++r.yaw_kinks; }
                jit_valid2 = true;
            } else jit_valid2 = false;
            ++run_len;
            jit_valid = riding; prev_turn = s.turn; prev_push = s.push; prev_yaw2 = prev_yaw; prev_yaw = yaw;
        }
        if ((flags & 12) == 0 && v > 2.f && grind.empty()) {
            ++r.ground;
            const bool agree = driver.board_flipped() == ((flags & 1) != 0);
            r.flag_agree += agree ? 1 : 0;
            const float m = driver.mirrored() ? -1.f : 1.f;
            ++r.facing_samples;
            // Riding fakie the rider faces against the travel (the effective root points backward); otherwise along it.
            const bool facing = ((n.velocity[0] * f[0] + n.velocity[2] * f[1]) * m > 0.f) != driver.riding_fakie();
            r.fakie_ticks += driver.riding_fakie() ? 1 : 0;
            r.facing_ok += facing ? 1 : 0;
            // REPLAY_STRETCHES: every run of disagreeing / wrong-facing ground ticks, with what the graph and the recording were doing.
            if (stretches) {
                if (!agree || !facing) {
                    if (bad_ticks == 0) { bad_start = seconds; bad_link = link; bad_node = i; bad_info = "rec flag " + std::to_string(flags & 1) + " ours flipped " + std::to_string(int(driver.board_flipped())) + " mirrored " + std::to_string(int(driver.mirrored())) + " geo_fakie " + std::to_string(int(geo_fakie)) + (facing ? "" : " FACING-WRONG") + " tree " + tree; }
                    ++bad_ticks;
                } else if (bad_ticks) {
                    if (bad_ticks >= 6) std::printf("    stretch link %zu node %zu..%zu t %.2f..%.2f (%d ticks) %s -> ends in %s\n", bad_link, bad_node, i, bad_start, seconds, bad_ticks, bad_info.c_str(), tree.c_str());
                    bad_ticks = 0;
                }
            }
        }
        seconds += dt;
    }
    if (audit) audit->close();
    return r;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 6) { std::printf("usage: %s ASSET_ROOT GAME_DATA_DIR TU3_IMAGE regular|goofy CHALLENGE...\n", argv[0]); return 2; }
    const std::filesystem::path root = argv[1], data = argv[2], image = argv[3];
    if (!skate3::io::exists(root / "private/stock/data/anim/OnBoard.abin") || !skate3::io::exists(data / "big/miscload.big") || !skate3::io::exists(image)) {
        std::printf("line replay skipped: stock banks, miscload.big or the TU3 image absent\n");
        return 0;
    }
    const bool regular = std::string(argv[4]) != "goofy";
    const bool verbose = std::getenv("REPLAY_VERBOSE") != nullptr;
    const auto scorables = lw::load_scorables(image);
    int failures = 0;
    if (std::string(argv[5]) == "--all") {
        std::string why;
        const auto assets = ng::GraphAssets::load(root, data, why);
        if (!assets) { std::printf("FAIL load: %s\n", why.c_str()); return 1; }
        std::vector<std::filesystem::path> bigs = skate3::assets::find_dlc_bigs(); // the DLC parks' challenges have theirs in their pack
        bigs.insert(bigs.begin(), data / "big/miscload.big");
        Audit audit;
        std::size_t files = 0, paths = 0, nodes = 0, ticks = 0, drivers = 0;
        int bails = 0, bail_ticks = 0;
        double seconds = 0.;
        const std::string prefix = "aipath_challenge_ch_";
        std::set<std::string> seen;
        int branches = 0, branch_bails = 0, branch_jumps = 0;
        for (const auto& big : bigs) {
        const skate3::assets::BigArchive archive(big);
        for (const auto& entry : archive.entries()) {
            std::string file = entry.path.substr(entry.path.find_last_of('/') + 1);
            for (auto& c : file) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (file.rfind(prefix, 0) != 0) continue;
            if (!seen.insert(file).second) continue;
            auto lines = lw::load_challenge_lines(data / "big", file.substr(prefix.size(), file.size() - prefix.size() - 4));
            if (!lines) { std::printf("%s: no lines\n", file.c_str()); ++failures; continue; }
            lw::apply_scorables(*lines, scorables);
            ++files;
            for (std::size_t i = 0; i < lines->lines.paths.size(); ++i) {
                if (lines->lines.paths[i].nodes.size() < 2) continue;
                ++paths; nodes += lines->lines.paths[i].nodes.size();
                lines->route = {i};
                auto driver = ng::GraphDriver::create(assets, why, regular, false);
                if (!driver) { std::printf("FAIL driver: %s\n", why.c_str()); return 1; }
                ++drivers;
                const auto t0 = std::chrono::steady_clock::now();
                try {
                    const auto r = replay(*lines, scorables, *driver, verbose, &audit);
                    ticks += static_cast<std::size_t>(r.ticks);
                    bails += r.bails; bail_ticks += r.bail_ticks;
                    if (r.bails && verbose) std::printf("  ^ %s path %zu\n", file.c_str(), i);
                    // Every change of path the branch tables offer (race_routes.hpp cuts the paths the same way): 5 s before, 5 s after.
                    const auto cut = [](const lw::AiPath& p, std::size_t from, std::size_t to) {
                        lw::AiPath c;
                        c.nodes.assign(p.nodes.begin() + static_cast<std::ptrdiff_t>(from), p.nodes.begin() + static_cast<std::ptrdiff_t>(to) + 1);
                        for (std::size_t n = from; n <= to; ++n) c.time.push_back(p.time[n] - p.time[from]);
                        return c;
                    };
                    for (const auto& b : lines->branches[i])
                        for (const auto& [to, at] : b.to) {
                            const auto &p = lines->lines.paths[i], &q = lines->lines.paths[to];
                            if (b.node < 1 || b.node >= p.nodes.size() || at + 1 >= q.nodes.size()) continue;
                            std::size_t from = b.node, end = at;
                            while (from > 0 && p.time[b.node] - p.time[from] < 5.f) --from;
                            while (end + 1 < q.nodes.size() && q.time[end] - q.time[at] < 5.f) ++end;
                            lw::ChallengeLines change;
                            change.lines.paths = {cut(p, from, b.node), cut(q, at, end)};
                            change.route = {0, 1};
                            auto other = ng::GraphDriver::create(assets, why, regular, false);
                            const auto c = replay(change, scorables, *other, verbose);
                            ++branches; branch_bails += c.bails; branch_jumps += c.yaw_jumps;
                        }
                }
                catch (const std::exception& e) { std::printf("FAIL %s path %zu: %s\n", file.c_str(), i, e.what()); ++failures; }
                seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            }
        }
        }
        for (const auto& [id, t] : scorables) { // the swap column against the name rule the living world uses
            const auto to = scorables.find(t.swap);
            const std::string table = to == scorables.end() ? t.name : to->second.name;
            if (table != ai_tricks::swapped(t.name)) { std::printf("FAIL swap of %s: table %s, name rule %s\n", t.name.c_str(), table.c_str(), ai_tricks::swapped(t.name).c_str()); ++failures; }
        }
        std::size_t events = 0;
        std::map<int, std::array<int, 4>> classes; // ids, events, nothing written, no change
        for (const auto& [name, r] : audit.rows) {
            auto& c = classes[r.cls];
            ++c[0]; c[1] += r.events; c[2] += r.silent; c[3] += r.same;
            // An id that never changes what the graph plays has no clip in the port.
            if (r.same && r.same == r.events - r.silent) { std::printf("FAIL %s: none of its %d events played anything\n", name.c_str(), r.events); ++failures; }
            events += static_cast<std::size_t>(r.events);
            std::string holds;
            if (const auto* rec = assets->tricks.find(name)) {
                for (const auto& h : rec->holds) { char t[96]; std::snprintf(t, sizeof t, " %s=%g[%d..%d]", h.intent, h.value, h.from, h.to); holds += t; }
                if (rec->lead) holds += " lead " + std::to_string(rec->lead);
            }
            std::printf("%-26s class %2d  events %4d %s%s\n", name.c_str(), r.cls, r.events, r.record ? "holds" : "NO RECORD", holds.c_str());
            if (r.silent) std::printf("      %4d  (nothing written: the next turn of a flip that is already running)\n", r.silent);
            if (!r.record) ++failures;
            std::vector<std::pair<int, std::string>> order;
            for (const auto& [t, n] : r.trees) order.emplace_back(n, t);
            std::sort(order.rbegin(), order.rend());
            for (std::size_t k = 0; k < order.size() && k < 4; ++k) std::printf("      %4d  %s\n", order[k].first, order[k].second.c_str());
        }
        for (const auto& [cls, c] : classes) std::printf("class %2d: %3d ids, %4d events, %3d with nothing to write, %3d changed nothing\n", cls, c[0], c[1], c[2], c[3]);
        std::printf("changes of path: %d, falls %d, half turns of the skater %d\n", branches, branch_bails, branch_jumps);
        if (branch_bails) ++failures;
        if (bails) { std::printf("FAIL: the graph fell %d times on the recorded lines, %d ticks on the ground\n", bails, bail_ticks); ++failures; }
        std::printf("line audit: %zu files, %zu paths, %zu nodes, %zu trick events, %zu trick ids, %zu ticks, %.2f us per tick\n", files, paths, nodes, events, audit.rows.size(), ticks, ticks ? 1e6 * seconds / static_cast<double>(ticks) : 0.);
        return failures ? 1 : 0;
    }
    for (int a = 5; a < argc; ++a) {
        auto lines = lw::load_challenge_lines(data / "big", argv[a]);
        if (!lines) { std::printf("%s: no lines\n", argv[a]); ++failures; continue; }
        lw::apply_scorables(*lines, scorables);
        std::string why;
        auto driver = ng::GraphDriver::load(root, data, why, regular);
        if (!driver) { std::printf("FAIL load: %s\n", why.c_str()); return 1; }
        Report r;
        try { r = replay(*lines, scorables, *driver, verbose); } catch (const std::exception& e) { std::printf("FAIL %s: %s\n", argv[a], e.what()); ++failures; continue; }
        std::printf("%-12s %-7s seam-turns %d ticks %6d | flag-agree %5.1f%% | facing %5.1f%% fakie %4.1f%% | mongo %d | yaw-jumps %3d | switches %2d | pops %d/%d | grinds %d/%d | reverts %d/%d | slides %d | push %4.1f%% brake %4.1f%%\n",
                    argv[a], regular ? "regular" : "goofy", r.seam_turns, r.ticks, r.ground ? 100.f * r.flag_agree / r.ground : 0.f, r.facing_samples ? 100.f * r.facing_ok / r.facing_samples : 0.f, r.ground ? 100.f * r.fakie_ticks / r.ground : 0.f, r.mongo,
                    r.yaw_jumps, r.switches, r.pops_ok, r.pops, r.grinds_ok, r.grinds, r.reverts_ok, r.reverts, r.slides, r.ticks ? 100.f * r.pushing / r.ticks : 0.f, r.ticks ? 100.f * r.braking / r.ticks : 0.f);
        if (r.jit_ticks) std::printf("    jitter: turn |d|/tick %.3f | turn sign flips/min %.1f | push toggles/min %.1f (runs <6 ticks %d, <15 ticks %d) | body yaw accel rms %.2f deg/tick^2, kinks>3deg %d\n",
                                     r.turn_delta / r.jit_ticks, 3600.f * r.turn_flips / r.jit_ticks, 3600.f * r.push_toggles / r.jit_ticks, r.short_runs, r.mid_runs, r.yaw_acc_n ? std::sqrt(r.yaw_acc2 / r.yaw_acc_n) : 0.f, r.yaw_kinks);
        if (!std::getenv("REPLAY_JITTER_ONLY")) for (const auto& note : r.notes) std::printf("    %s\n", note.c_str());
    }
    return failures ? 1 : 0;
}
