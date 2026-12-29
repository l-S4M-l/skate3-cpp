// Offline replay of a retail follow-the-leader line through the leader's graph driver. No window, no renderer, no game process: it feeds the recorded nodes
// through the same controller rules as living_world_system.hpp and reports what the stock graphs did with them.
// Purpose: the leader's stance bookkeeping can be checked against the recording itself (research/follow_mission_animation/33):
//   flag-agree   node flag bit 0 (the recorded actor's board_flipped) against this actor's own board_flipped, on the ground
//   facing       the placed skeleton, un-mirrored (the effective root), against the travel direction, on the ground
//   yaw-jumps    placed skeleton turns of more than 120 degrees between two ticks (the "instant 180")
//   switches     B_SWITCH entries
//   pops         recorded pop events whose trick reached a *_G clip
//   grabs        recorded grabs (class 4) during which a grab tree was shown
//   plants       recorded hand plants and their changes of pose (class 6) that the graph scored under the same name
//   bails        landings the graph took for a wipe-out (a tweaked grab still in hand); the skater goes on with a fresh graph
// Usage: skate3_npc_line_replay ASSET_ROOT GAME_DATA_DIR TU3_IMAGE regular|goofy CHALLENGE...   (exit 0 + SKIP when the inputs are absent)
#define _CRT_SECURE_NO_WARNINGS
#include "skate3/io/long_path.hpp"
#include "challenge_ai_lines.hpp"
#include "npc_graph_skater.hpp"
#include "npc_intents.hpp"

#include <cstdio>
#include <cmath>
#include <map>
#include <functional>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

namespace lw = skate3::viewer::living_world;
namespace ng = skate3::viewer::npc_graph;
namespace ni = skate3::viewer::npc_intents;

namespace {
using Quat = std::array<float, 4>;
Quat turned(const Quat& q) { return {-q[2], q[3], q[0], -q[1]}; } // 180 degrees about local Y (living_world_system.hpp placement)
std::array<float, 2> forward(const Quat& q) { const auto m = lw::pose_matrix(q, {0.f, 0.f, 0.f}); return {m[8], m[10]}; }

struct Report {
    int plants = 0, plants_ok = 0, grabs = 0, grabs_ok = 0, bails = 0, ground = 0, flag_agree = 0, facing_samples = 0, facing_ok = 0, yaw_jumps = 0, switches = 0, pops = 0, pops_ok = 0;
    int short_runs = 0, mid_runs = 0, jit_ticks = 0, turn_flips = 0, push_toggles = 0, yaw_acc_n = 0, yaw_kinks = 0; float turn_delta = 0.f, yaw_acc2 = 0.f; int seam_turns = 0, slide_side_checks = 0, slide_side_agree = 0, mongo = 0, fakie_ticks = 0, ticks = 0, pushing = 0, braking = 0, grinds = 0, grinds_ok = 0, slides = 0, reverts = 0, reverts_ok = 0;
    std::vector<std::string> notes;
};

Report replay(const lw::ChallengeLines& lines, const std::unordered_map<int, lw::Scorable>& scorables, ng::GraphDriver& driver, const std::function<std::unique_ptr<ng::GraphDriver>()>& fresh, bool verbose) {
    Report r;
    const ni::AiSkaterAttributes attrs;
    const float dt = 1.f / 60.f;
    std::size_t link = 0, node = 0;
    float seconds = 0.f;
    std::array<float, 2> raw_forward{0.f, 1.f}, skel_forward{0.f, 1.f};
    Quat root{};
    bool skel_valid = false, geo_fakie = false, trick_pulse = false;
    float trick_height = 1.f, since_air = 1.f;
    std::string gesture, grind, last_tree;
    ng::RunningTrick running; // as living_world_system.hpp ai_trick / start_early
    bool grab_shown = false, plant_shown = false;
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
            seconds -= path.seconds(); ++link; node = 0; running = {};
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
        const auto leave = [&] {
            if (running.cls == 4 && !grab_shown && r.notes.size() < 12) r.notes.push_back("grab not shown (" + name_of(nodes[running.node].trick) + ") link " + std::to_string(link) + " node " + std::to_string(running.node) + " tree " + driver.tree_name());
            if (running.cls == 6 && !plant_shown && r.notes.size() < 12) r.notes.push_back("hand plant not shown (" + name_of(nodes[running.node].trick) + ") link " + std::to_string(link) + " node " + std::to_string(running.node) + " tree " + driver.tree_name());
            running = {};
        };
        const auto start = [&](std::size_t k) {
            leave();
            const auto& e = nodes[k];
            const std::string nm = name_of(e.trick);
            if (e.trick_class != 1 && e.trick_class != 2) grind.clear();
            running = {e.trick_class, k};
            if (ng::holds_buttons(e.trick_class, true)) running.buttons = ng::trick_buttons(driver.collections(), nm).list;
            if (e.trick_class == 4) { ++r.grabs; grab_shown = false; }
            if (e.trick_class == 6) { ++r.plants; plant_shown = false; }
            if (e.trick_class == 1 || e.trick_class == 2) {
                if (const auto pop = lw::recorded_pop(path, k, scorables)) {
                    running.buttons = ng::trick_buttons(driver.collections(), name_of(pop->trick)).list;
                    if (pop->trick != pop->flick && pop->flick != lw::kOllie) running.becomes = name_of(pop->trick);
                    gesture = name_of(pop->flick); trick_pulse = true; trick_height = 1.f; ++r.pops; pop_watch = 14;
                }
            } else if (e.trick_class == 5) {
                grind.clear(); for (const char c : nm) grind.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c)))); ++r.grinds; grind_watch = 20;
            } else if (e.trick_class == 9 || e.trick_class == 11) {
                if (nm.ends_with("powerslide")) { running.buttons = {{"LeftSlide", -0.42f, 0, -1}, {"RightSlide", 0.42f, 0, -1}, {(nm == "fspowerslide") == driver.mirrored() ? "LeftSlideStart" : "RightSlideStart", 1.f, 0, -1}}; ++r.slides; }
                else if (nm.ends_with("revert")) { running.buttons = {{"Trick", 1.f, 0, 0}, {nm == "fsrevert" ? "SlideFs180" : "SlideBs180", 1.f, 0, 0}}; ++r.reverts; revert_watch = 40; }
            }
        };
        for (std::size_t k = (std::max)(node, running.node) + 1; k <= i; ++k) {
            if (nodes[k].event == 2) { leave(); grind.clear(); }
            else if (nodes[k].event == 1) start(k);
        }
        node = i;
        if (!running.early)
            for (std::size_t j = i + 1; j < nodes.size() && path.time[j] - seconds < 1.f; ++j) {
                if (nodes[j].event != 1) continue;
                if (nodes[j].trick_class != 5 && (path.time[j] - seconds) * 60.f < static_cast<float>(ng::trick_buttons(driver.collections(), name_of(nodes[j].trick)).lead)) { start(j); running.early = true; }
                break;
            }
        auto sample = lw::sample_path(path, seconds);
        if (deck_turn) sample.board = turned(sample.board);
        const auto& n = nodes[i];
        const int flags = n.flags ^ (deck_turn ? 1 : 0);
        bool air = (flags & 4) != 0;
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
        if (air && running.cls != 5) grind.clear();
        s.grind = grind;
        s.offboard = (flags & 8) != 0 && driver.tree_name() != "BLEND_LAND"; // as the viewer (living_world_system.hpp): the landing first, then off the board
        if ((flags & 8) == 0 && driver.tree_name().starts_with("NB_")) driver = std::move(*fresh()); // and back on it with a new graph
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
        const int trick = running.cls;
        if (s.offboard || !grind.empty() || trick == 4 || trick == 7 || trick == 9 || trick == 10 || trick == 12) { s.brake = 0.f; s.push = s.new_push = false; }
        if (!s.push && trick != 8 && std::fabs(err) < 0.7853982f && next_event < nodes.size() && (nodes[next_event].trick_class == 1 || nodes[next_event].trick_class == 2)) {
            s.antic_mag = 1.f; s.antic_angle = name_of(nodes[next_event].trick).starts_with('n') ? 3.14159265f : 0.f;
        }
        s.crouch = (flags & 2) != 0 && !s.push && s.antic_mag <= 0.f && trick == 0;
        if (slide_probe > 0 && --slide_probe % 6 == 0 && std::getenv("REPLAY_SLIDES"))
            std::printf("      +%d ticks: err %.1f deg (name-rule %s, mirrored %d)\n", 30 - slide_probe, err * 57.29578f, slide_probe_left ? "Left" : "Right", int(driver.mirrored()));
        const bool waits = air && (trick == 9 || trick == 11); // a slide or revert waits for the ground
        if (trick == 9 && !waits && running.age == 0 && !running.buttons.empty()) {
            // Retail GeneratePerFrameTrickIntents state 9: LeftSlideStart when the steering error +824 >= 0, else RightSlideStart (doc 26 sec. 5).
            const bool by_error = err >= 0.f, left = running.buttons.back().intent == std::string("LeftSlideStart");
            ++r.slide_side_checks; r.slide_side_agree += by_error == left ? 1 : 0;
            slide_probe = 30; slide_probe_left = left;
            if (std::getenv("REPLAY_SLIDES")) std::printf("    slide link %zu node %zu: name-rule %s, error-rule %s (err %.1f deg)\n", link, i, left ? "Left" : "Right", by_error ? "Left" : "Right", err * 57.29578f);
        }
        since_air = air ? 0.f : since_air + dt;
        const auto manual_value = [&](std::size_t k) { return name_of(nodes[k].trick).find("nose") != std::string::npos ? 0.5f : -0.5f; };
        float manual = running.cls == 8 ? manual_value(running.node) : 0.f;
        if (manual == 0.f && next_event < nodes.size() && nodes[next_event].trick_class == 8 && since_air < 5.f / 60.f) {
            manual = manual_value(next_event);
            if (air) { s.held.push_back({"BoardAdjustAngle", manual > 0.f ? -2.677f : 0.257f}); s.held.push_back({"BoardAdjustMag", std::fabs(manual)}); }
        }
        if (manual != 0.f) { s.held.push_back({"Manual", manual}); s.push = s.new_push = false; s.brake = 0.f; s.antic_mag = 0.f; s.crouch = false; }
        if (const std::size_t k = trick == 6 ? running.node : next_event; k < nodes.size() && nodes[k].trick_class == 6) { // (the recorded side: this tool has no body)
            const auto plant = lw::recorded_plant(path, k, seconds, scorables);
            s.plant = ng::Signals::Plant{plant.front, plant.top - seconds, seconds >= plant.start};
            s.time_to_land = (std::max)(0.f, plant.end - seconds);
            if (s.plant->off_ground) { s.push = s.new_push = false; s.brake = s.turn = 0.f; }
            if (trick == 6) running.buttons = ng::plant_buttons(plant.pose, driver.mirrored(), driver.goofy());
        }
        if (trick_pulse) { s.trick = gesture; s.trick_start = true; s.trick_height = trick_height; trick_pulse = false; }
        if (air) { std::size_t j = i; while (j + 1 < nodes.size() && (nodes[j].flags & 4)) ++j; s.air = true; s.time_to_land = std::max(0.f, path.time[j] - seconds); }
        if (!waits) running.hold(s.held);
        driver.tick(dt, s);
        running.scored(driver.scored_trick());

        // Placement, as living_world_system.hpp (graph pose).
        const bool skater_frame = (flags & 12) != 0;
        raw_forward = forward(sample.board);
        Quat q = skater_frame ? sample.skater : sample.board;
        if (!skater_frame && driver.board_backward()) q = turned(q);
        if (skater_frame && skel_valid) q = lw::going_on(q, root);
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
            float c = 0.f; // the cosine of half the turn since the last tick
            for (std::size_t j = 0; j < 4; ++j) c += q[j] * root[j];
            if (std::fabs(c) < 0.5f) { ++r.yaw_jumps; if (r.notes.size() < 12) r.notes.push_back("yaw jump link " + std::to_string(link) + " node " + std::to_string(i) + " flags " + std::to_string(flags) + " tree " + driver.tree_name()); }
        }
        skel_forward = f; root = q; skel_valid = true;

        const std::string tree = driver.tree_name();
        if (tree.starts_with("B_WIPEOUT")) {
            ++r.bails;
            if (r.notes.size() < 12) r.notes.push_back("goes down link " + std::to_string(link) + " node " + std::to_string(i));
            driver = std::move(*fresh());
            running = {};
        }
        if (running.cls == 6 && !plant_shown) {
            const std::string pose = name_of(nodes[running.node].trick);
            if ((pose.find("foot") == std::string::npos ? driver.scored_plant() : driver.scored_trick()) == skate3::anim::encode_name(pose)) { plant_shown = true; ++r.plants_ok; }
        }
        if (running.cls == 4 && !grab_shown && (tree.find("GRAB") != std::string::npos || tree.find("TWEAK") != std::string::npos)) { grab_shown = true; ++r.grabs_ok; }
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
        if (pop_watch >= 0) { if (tree.size() > 2 && (tree.starts_with("B_LATE_") || tree.compare(tree.size() - 2, 2, "_G") == 0 || tree.compare(tree.size() - 2, 2, "_A") == 0)) { ++r.pops_ok; pop_watch = -1; } else if (--pop_watch < 0 && r.notes.size() < 12) r.notes.push_back("pop not played (" + gesture + ") tree " + tree + " node " + std::to_string(i)); }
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
    for (int a = 5; a < argc; ++a) {
        auto lines = lw::load_challenge_lines(data / "big", argv[a]);
        if (!lines) { std::printf("%s: no lines\n", argv[a]); ++failures; continue; }
        lw::apply_scorables(*lines, scorables);
        if (std::getenv("REPLAY_ALL")) { // every recorded line, one after the other, instead of the route they chain to
            lines->route.resize(lines->lines.paths.size());
            std::iota(lines->route.begin(), lines->route.end(), decltype(lines->route)::value_type{});
        }
        std::string why;
        const auto fresh = [&] { return ng::GraphDriver::load(root, data, why, regular); };
        auto driver = fresh();
        if (!driver) { std::printf("FAIL load: %s\n", why.c_str()); return 1; }
        Report r;
        try { r = replay(*lines, scorables, *driver, fresh, verbose); } catch (const std::exception& e) { std::printf("FAIL %s: %s\n", argv[a], e.what()); ++failures; continue; }
        std::printf("%-12s %-7s seam-turns %d ticks %6d | flag-agree %5.1f%% | facing %5.1f%% fakie %4.1f%% | mongo %d | yaw-jumps %3d | switches %2d | pops %d/%d | grabs %d/%d | plants %d/%d | bails %d | grinds %d/%d | reverts %d/%d | slides %d | push %4.1f%% brake %4.1f%%\n",
                    argv[a], regular ? "regular" : "goofy", r.seam_turns, r.ticks, r.ground ? 100.f * r.flag_agree / r.ground : 0.f, r.facing_samples ? 100.f * r.facing_ok / r.facing_samples : 0.f, r.ground ? 100.f * r.fakie_ticks / r.ground : 0.f, r.mongo,
                    r.yaw_jumps, r.switches, r.pops_ok, r.pops, r.grabs_ok, r.grabs, r.plants_ok, r.plants, r.bails, r.grinds_ok, r.grinds, r.reverts_ok, r.reverts, r.slides, r.ticks ? 100.f * r.pushing / r.ticks : 0.f, r.ticks ? 100.f * r.braking / r.ticks : 0.f);
        if (r.jit_ticks) std::printf("    jitter: turn |d|/tick %.3f | turn sign flips/min %.1f | push toggles/min %.1f (runs <6 ticks %d, <15 ticks %d) | body yaw accel rms %.2f deg/tick^2, kinks>3deg %d\n",
                                     r.turn_delta / r.jit_ticks, 3600.f * r.turn_flips / r.jit_ticks, 3600.f * r.push_toggles / r.jit_ticks, r.short_runs, r.mid_runs, r.yaw_acc_n ? std::sqrt(r.yaw_acc2 / r.yaw_acc_n) : 0.f, r.yaw_kinks);
        if (!std::getenv("REPLAY_JITTER_ONLY")) for (const auto& note : r.notes) std::printf("    %s\n", note.c_str());
    }
    return failures ? 1 : 0;
}
