// Headless check of every character the living world draws (no window, no renderer): a viewer stand-in keeps the skin palettes
// living_world_system.hpp hands out, and nobody may stand in the bind pose (the "A-pose") on any tick, in any state:
//   riders    a challenge's opponents at their start slots, through the countdown and along their recorded lines (start_rider)
//   ambient   the ambient skaters on the same lines, spawn and re-spawn included
//   sign-up   the four marquee animation sets: idle, bumped from four sides, the photographer shooting and stopping
// Also printed: the time an AI skater costs per tick, and how far the drawn board is from the recorded line on the ground.
// Usage: skate3_living_world_actors_check ASSET_ROOT GAME_DATA_DIR TU3_IMAGE [CHALLENGE...]   (exit 0 + a line when the inputs are absent)
#define _CRT_SECURE_NO_WARNINGS
#include "living_world_system.hpp"
#include "race_routes.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/render/camera.hpp"

#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#undef far
#undef near

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace lw = skate3::viewer::living_world;
using lw::Mat4;

namespace {
int failures = 0;
void fail(const std::string& what) { ++failures; std::printf("FAIL %s\n", what.c_str()); }

struct Rig { std::vector<std::string> names; std::vector<std::int32_t> parents; std::vector<Mat4> rest, inverse; };
Rig rig_of(const lw::ClipBank& bank, const char* pose) {
    Rig r{bank.bone_names(), bank.parents(), bank.globals(bank.named_pose(pose)), {}};
    for (const auto& m : r.rest) r.inverse.push_back(lw::inverse_affine(m));
    return r;
}

// The part of DebugViewer the living world talks to. Actor `i` is skinned to rigs[i].
struct FakeViewer {
    std::vector<const Rig*> rigs;
    std::vector<std::vector<Mat4>> poses;
    skate3::render::FreeFlyCamera eye{};
    const std::vector<std::string>& extra_actor_joint_names(std::size_t i) const { return rigs.at(i)->names; }
    const std::vector<std::int32_t>& extra_actor_joint_parents(std::size_t i) const { return rigs.at(i)->parents; }
    const std::vector<Mat4>& extra_actor_inverse_bind(std::size_t i) const { return rigs.at(i)->inverse; }
    std::array<float, 6> extra_actor_bind_bounds(std::size_t) const { return {-1.f, 0.f, -1.f, 1.f, 2.f, 1.f}; }
    void set_extra_actor_poses(std::size_t i, std::vector<Mat4> pose) { poses.at(i) = std::move(pose); }
    void set_extra_actor_look(std::size_t, const std::array<float, 3>&, const std::array<float, 3>&, float) {}
    skate3::render::FreeFlyCamera camera() const { return eye; }
    void set_camera(const skate3::render::FreeFlyCamera& c) { eye = c; }
};

// The farthest any arm or leg joint is from where the bind pose, carried by the hips, would put it (0 = the bind pose).
float off_bind(const Rig& rig, const std::vector<Mat4>& palette) {
    const auto at = [](const Mat4& m, const Mat4& p) {
        return std::array<float, 3>{m[0] * p[12] + m[4] * p[13] + m[8] * p[14] + m[12], m[1] * p[12] + m[5] * p[13] + m[9] * p[14] + m[13], m[2] * p[12] + m[6] * p[13] + m[10] * p[14] + m[14]};
    };
    std::size_t hips = 0;
    for (std::size_t j = 0; j < rig.names.size(); ++j) if (lw::lower(rig.names[j]) == "hips") hips = j;
    float worst = 0.f;
    for (std::size_t j = 0; j < palette.size() && j < rig.rest.size(); ++j) {
        const auto n = lw::lower(rig.names[j]);
        if (n != "lefthand" && n != "righthand" && n != "leftfoot" && n != "rightfoot") continue;
        const auto a = at(palette[j], rig.rest[j]), b = at(palette[hips], rig.rest[j]);
        worst = std::max(worst, std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]));
    }
    return worst;
}

struct Watch { // one group of actors over a run
    std::size_t shown = 0, bind = 0;
    float least = 1e9f;
    void see(const Rig& rig, const std::vector<Mat4>& palette) {
        if (palette.empty()) return;
        const float d = off_bind(rig, palette);
        ++shown; bind += d < 0.1f; least = std::min(least, d);
    }
    void report(const std::string& who) const {
        std::printf("%-34s %7zu poses, %zu in the bind pose (nearest %.2f m from it)\n", who.c_str(), shown, bind, shown ? least : 0.f);
        if (!shown) fail(who + ": nobody was drawn");
        if (bind) fail(who + ": a character stood in the bind pose");
    }
};

float to_line(const lw::AiPaths& lines, const Mat4& board) { // the distance from the drawn board to the nearest recorded line
    float best = 1e9f;
    for (const auto& p : lines.paths)
        for (std::size_t k = 0; k + 1 < p.nodes.size(); ++k) {
            const auto &a = p.nodes[k].position, &b = p.nodes[k + 1].position;
            float dot = 0.f, len = 0.f;
            for (std::size_t c = 0; c < 3; ++c) { dot += (board[12 + c] - a[c]) * (b[c] - a[c]); len += (b[c] - a[c]) * (b[c] - a[c]); }
            const float t = len > 0.f ? std::clamp(dot / len, 0.f, 1.f) : 0.f;
            float d = 0.f;
            for (std::size_t c = 0; c < 3; ++c) { const float e = a[c] + (b[c] - a[c]) * t - board[12 + c]; d += e * e; }
            best = std::min(best, d);
        }
    return std::sqrt(best);
}
// This thread's own processor time (other programs on the PC do not count): its cycles over the clock's rate.
double cpu_ms() {
    static const double per_ms = [] {
        const auto t = std::chrono::steady_clock::now();
        const auto c = __rdtsc();
        while (std::chrono::steady_clock::now() - t < std::chrono::milliseconds(50)) {}
        return static_cast<double>(__rdtsc() - c) / std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    }();
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return static_cast<double>(cycles) / per_ms;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("usage: %s ASSET_ROOT GAME_DATA_DIR TU3_IMAGE [CHALLENGE...]\n", argv[0]); return 2; }
    const std::filesystem::path root = argv[1], data = argv[2], image = argv[3], anim = root / "private/stock/data/anim";
    if (!skate3::io::exists(anim / "OnBoard.abin") || !skate3::io::exists(data / "big/miscload.big") || !skate3::io::exists(image)) {
        std::printf("living world actors check skipped: stock banks, miscload.big or the TU3 image absent\n");
        return 0;
    }
    try {
        lw::ClipBank skaters(anim / "OnBoard.abin", "RIG_TPOSE"), peds(anim / "PedestrianSkeletonPres.abin", "PEDESTRIAN_RIG_TPOSE");
        skaters.set_lateral_x(true);
        const Rig skater_rig = rig_of(skaters, "RIG_TPOSE"), ped_rig = rig_of(peds, "PEDESTRIAN_RIG_TPOSE");
        const Rig board_rig{{"b0", "b1", "b2", "b3", "b4", "b5", "b6"}, std::vector<std::int32_t>(7, -1), {}, std::vector<Mat4>(7, lw::pose_matrix({0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f}))};
        const auto hips_joint = static_cast<std::size_t>(std::find_if(skater_rig.names.begin(), skater_rig.names.end(), [](const std::string& n) { return lw::lower(n) == "hips"; }) - skater_rig.names.begin());
        const auto db = skate3::assets::load_attrib_database(data / "big/db.big");
        const auto scorables = lw::load_scorables(image);
        std::unordered_map<int, std::string> names;
        for (const auto& [id, s] : scorables) names[id] = s.name;
        // four files that exist stand in for four character models (only their names are read)
        const std::vector<std::filesystem::path> models{anim / "OnBoard.abin", anim / "OffBoard.abin", anim / "SkaterBodyPres.abin", anim / "SkaterFacePres.abin"};
        const auto ground = [](float, float, float, float) -> std::optional<float> { return std::nullopt; };
        constexpr float dt = 1.f / 60.f;
        std::vector<std::string> challenges(argv + 4, argv + argc);
        if (challenges.empty()) {
            challenges = {"street_univ_01", "1up_univ_01", "race_univ_01"};
            if (lw::load_challenge_lines(data / "big", "vert_dwmc_01")) challenges.push_back("vert_dwmc_01"); // a DLC park's: its lines are in its pack
        }
        const auto build = [&](std::size_t riders, std::size_t ambient, bool signups, const lw::AiPaths& lines, FakeViewer& viewer) {
            lw::Policy policy;
            policy.pedestrian_cap = policy.vehicle_cap = 0;
            policy.ambient_ai = ambient;
            const std::vector<std::filesystem::path> cast(models.begin(), models.begin() + static_cast<std::ptrdiff_t>(ambient)), rivals(models.begin(), models.begin() + static_cast<std::ptrdiff_t>(riders));
            auto system = std::make_unique<lw::System>(policy, nullptr, nullptr, lw::System::ModelFor{}, cast, models[0], std::vector<std::filesystem::path>{}, std::filesystem::path{},
                                                       std::function<std::filesystem::path(const std::filesystem::path&)>{}, rivals);
            system->set_leader_graph_assets(root, data);
            system->set_leader_trick_names(names);
            if (signups) {
                int k = 0;
                for (const char* set : {"marquee", "marquee_board", "marquee_horn", "marquee_photographer"})
                    system->add_signup_character("test", set == std::string("marquee_photographer") ? "attiba_jefferson" : "rob_dyrdek", set, 1, models[0], lw::pose_matrix({0.f, 0.f, 0.f, 1.f}, {4.f * static_cast<float>(k++), 0.f, 0.f}));
            }
            system->load_animation_sets(db, peds);
            for (std::size_t i = 0; i < riders + ambient; ++i) { viewer.rigs.push_back(&skater_rig); viewer.rigs.push_back(&board_rig); }
            if (signups) for (int i = 0; i < 4; ++i) viewer.rigs.push_back(&ped_rig);
            viewer.poses.resize(viewer.rigs.size());
            system->bind(viewer, 0, &peds, &skaters, &lines);
            return system;
        };
        for (const auto& challenge : challenges) {
            auto lines = lw::load_challenge_lines(data / "big", challenge);
            if (!lines || lines->routes.empty()) { fail(challenge + ": no AI lines"); continue; }
            lw::apply_scorables(*lines, scorables);
            for (std::size_t i = 0; i < lines->lines.paths.size(); ++i) lines->lines.paths[i].alias = static_cast<std::uint32_t>(i);
            double alone = 0.;
            for (const std::size_t riders : {std::size_t{1}, std::size_t{4}}) { // ---- riders
                FakeViewer viewer;
                const auto system = build(riders, 0, false, lines->lines, viewer);
                const std::array<float, 3> far{1e4f, 0.f, 1e4f};
                lw::RaceRoutes plans(*lines, 1);
                lw::AiPath rides[3]; // a contest rider's bail (contest_ai.hpp): the line, 2 s where he fell, the line again from an earlier node
                for (std::size_t r = 0; r < riders; ++r) {
                    std::vector<const lw::AiPath*> route;
                    for (const auto i : lines->routes[r % lines->routes.size()]) route.push_back(&lines->lines.paths[i]);
                    if (challenge.rfind("race_", 0) == 0) { // the opponents of a race change path at the branches
                        const auto s = lw::sample_path(*route.front(), 0.f);
                        const auto world = lw::pose_matrix(s.skater, s.position);
                        route = plans.plan(static_cast<int>(r) + 1, s.position, {world[8], world[9], world[10]});
                    } else if (r == 1) {
                        const auto piece = [&](std::size_t from, std::size_t to) {
                            lw::AiPath p;
                            for (std::size_t k = from; k <= to; ++k) { p.nodes.push_back(route.front()->nodes[k]); p.time.push_back(route.front()->time[k] - route.front()->time[from]); }
                            return p;
                        };
                        const std::size_t last = route.front()->nodes.size() - 1, fall = last / 2;
                        rides[0] = piece(0, fall); rides[1] = piece(fall, fall); rides[2] = piece(fall / 2, last);
                        auto& n = rides[1].nodes.front();
                        n.velocity = {}; n.event = n.flags = 0; n.trick = -1;
                        rides[1].nodes.push_back(n); rides[1].time.push_back(2.f);
                        route = {&rides[0], &rides[1], &rides[2]};
                    }
                    const auto s = lw::sample_path(*route.front(), 0.f);
                    auto slot = lw::pose_matrix(s.skater, s.position);
                    slot[12] += 2.f; // beside the line, as a start slot is
                    if (!system->start_rider(static_cast<int>(r) + 1, route, slot, models[r])) fail(challenge + ": rider not placed");
                }
                Watch watch;
                double cost = 0., off = 0.;
                std::size_t fast = 0; // ticks at more than 36 m/s: one for a respawn, never a slide across the map
                std::vector<std::array<float, 3>> places(riders);
                std::size_t ticks = 0, boards = 0;
                std::string waiting;
                std::vector<Mat4> before;
                std::array<float, 3> hips{};
                float jump = 0.f; // the farthest the first rider's hips move in one tick of the first second after the start
                float alive = 0.f; // how much the first rider moves while he waits for the start
                for (int t = 0; t < 60 * 60; ++t) {
                    if (const auto& now = viewer.poses[0]; !now.empty()) {
                        const auto at = skate3::render::multiply(now[hips_joint], skater_rig.rest[hips_joint]);
                        if (t >= 90 && t < 150) jump = std::max(jump, std::hypot(at[12] - hips[0], at[13] - hips[1], at[14] - hips[2]));
                        hips = {at[12], at[13], at[14]};
                    }
                    if (t < 90 && t >= 60) {
                        const auto& now = viewer.poses[0];
                        for (std::size_t j = 0; j < now.size() && j < before.size(); ++j) for (std::size_t e = 0; e < 16; ++e) alive = std::max(alive, std::fabs(now[j][e] - before[j][e]));
                        if (t == 60) before = now;
                        waiting = system->rider_tree(1);
                    }
                    if (t == 90) for (std::size_t r = 0; r < riders; ++r) system->pin_rider(static_cast<int>(r) + 1, false);
                    const double t0 = cpu_ms();
                    system->update(dt, far, {}, {}, ground);
                    system->pose(viewer);
                    cost += cpu_ms() - t0; ++ticks;
                    for (std::size_t r = 0; r < riders; ++r) {
                        watch.see(skater_rig, viewer.poses[2 * r]);
                        if (t % 10 == 0 && t > 90 && !viewer.poses[2 * r + 1].empty()) {
                            off += to_line(lines->lines, viewer.poses[2 * r + 1][0]); ++boards;
                        }
                        if (const auto at = system->rider_position(static_cast<int>(r) + 1)) {
                            const auto was = std::exchange(places[r], *at);
                            if (t > 600 && std::hypot((*at)[0] - was[0], (*at)[1] - was[1], (*at)[2] - was[2]) > 0.6f) ++fast;
                        }
                    }
                    bool done = true;
                    for (std::size_t r = 0; r < riders; ++r) done = done && system->rider_finished(static_cast<int>(r) + 1);
                    if (done) break;
                }
                watch.report(challenge + ": " + std::to_string(riders) + " rider(s)");
                std::printf("    waiting for the start: %s; the hips move %.2f m in a tick at most in the first second of the ride\n", waiting.empty() ? "(clip)" : waiting.c_str(), jump);
                if (fast > 2) fail(challenge + ": " + std::to_string(fast) + " ticks faster than 36 m/s");
                if (alive < 1e-4f) fail(challenge + ": the riders stand still like statues until the start");
                const double each = 1000. * cost / static_cast<double>(ticks) / static_cast<double>(riders);
                if (riders == 1) alone = each;
                std::printf("    %zu ticks, %.1f us a rider and tick%s; the board %.3f m from the line (mean); %zu jump(s)\n", ticks, each,
                            riders > 1 ? (" (alone " + std::to_string(static_cast<int>(alone + 0.5)) + ")").c_str() : "", boards ? off / static_cast<double>(boards) : 0., fast);
            }
            { // ---- ambient skaters: 75 m from each line's start in turn, so they spawn and leave again
                FakeViewer viewer;
                const auto system = build(0, 3, false, lines->lines, viewer);
                Watch watch;
                double cost = 0., off = 0.;
                std::size_t skater_ticks = 0, boards = 0;
                for (int t = 0; t < 60 * 120; ++t) {
                    const auto& n = lines->lines.paths[static_cast<std::size_t>(t / 600) % lines->lines.paths.size()].nodes.front().position;
                    const std::array<float, 3> at{n[0] + 75.f, n[1], n[2]};
                    viewer.eye.position = {at[0], at[1], at[2]};
                    const double t0 = cpu_ms();
                    system->update(dt, at, {}, {}, ground);
                    system->pose(viewer);
                    const double ms = cpu_ms() - t0;
                    std::size_t out = 0;
                    for (std::size_t r = 0; r < 3; ++r) {
                        if (viewer.poses[2 * r].empty()) continue;
                        ++out;
                        watch.see(skater_rig, viewer.poses[2 * r]);
                        if (t % 10 == 0) { off += to_line(lines->lines, viewer.poses[2 * r + 1][0]); ++boards; }
                    }
                    if (out) { cost += ms; skater_ticks += out; }
                }
                watch.report(challenge + ": ambient skaters");
                std::printf("    %zu skater ticks, %.1f us each; the board %.3f m from the line (mean)\n", skater_ticks, skater_ticks ? 1000. * cost / static_cast<double>(skater_ticks) : 0., boards ? off / static_cast<double>(boards) : 0.);
            }
        }
        { // ---- sign-up characters
            FakeViewer viewer;
            const lw::AiPaths none;
            const auto system = build(0, 0, true, none, viewer);
            const std::size_t slots = system->pedestrian_slots(); // touched() counts them after the pedestrians
            std::array<Watch, 4> watch;
            const std::array<const char*, 4> sets{"marquee", "marquee_board", "marquee_horn", "marquee_photographer"};
            std::array<std::vector<Mat4>, 4> before{};
            std::array<float, 4> moved{};
            const auto run = [&](int ticks, const std::string& running, std::array<float, 3> player) {
                for (int t = 0; t < ticks; ++t) {
                    system->update_signups(dt, player, [](const std::string&) { return true; }, running, ground);
                    system->pose(viewer);
                    for (std::size_t k = 0; k < 4; ++k) watch[k].see(ped_rig, viewer.poses[k]);
                }
            };
            const auto keep = [&] { for (std::size_t k = 0; k < 4; ++k) before[k] = viewer.poses[k]; };
            const auto hand = [&](std::size_t k, const std::vector<Mat4>& p) { // how far the right hand is from `before`
                for (std::size_t j = 0; j < ped_rig.names.size(); ++j)
                    if (lw::lower(ped_rig.names[j]) == "righthand") { const auto a = skate3::render::multiply(p[j], ped_rig.rest[j]), b = skate3::render::multiply(before[k][j], ped_rig.rest[j]); return std::hypot(a[12] - b[12], a[13] - b[13], a[14] - b[14]); }
                return 0.f;
            };
            const std::array<float, 3> away{6.f, 0.f, 20.f};
            run(120, "", away);
            const auto capsules = system->skater_collision({6.f, 0.f, 0.f}, 20.f);
            if (capsules.size() != 12) fail("sign-up characters: " + std::to_string(capsules.size()) + " skater collision capsules, 12 expected (3 each)");
            for (const auto& side : {std::array<float, 2>{0.f, 1.f}, {0.f, -1.f}, {1.f, 0.f}, {-1.f, 0.f}}) { // ridden into from four sides
                keep();
                for (std::size_t k = 0; k < 4; ++k)
                    system->touched(slots + k, false, {4.f * static_cast<float>(k) - side[0], 0.f, -side[1]}, {4.f * side[0], 0.f, 4.f * side[1]});
                for (int t = 0; t < 30; ++t) { run(1, "", away); for (std::size_t k = 0; k < 4; ++k) moved[k] = std::max(moved[k], hand(k, viewer.poses[k])); }
                run(240, "", away);
            }
            for (std::size_t k = 0; k < 4; ++k) if (moved[k] < 0.1f) fail(std::string(sets[k]) + ": no reaction to a bump");
            keep();
            run(240, "test", {-8.f, 0.f, 12.f}); // his challenge runs: the photographer shoots
            if (hand(3, viewer.poses[3]) < 0.1f) fail("the photographer does not raise his camera while his challenge runs");
            keep();
            run(30, "test", {30.f, 0.f, 6.f});
            std::printf("photographer follows the skater: right hand %.2f m from one side to the other\n", hand(3, viewer.poses[3]));
            if (hand(3, viewer.poses[3]) < 0.05f) fail("the photographer's aim does not follow the skater");
            run(240, "", away);
            for (std::size_t k = 0; k < 4; ++k) watch[k].report(std::string("sign-up ") + sets[k]);
        }
    } catch (const std::exception& e) { fail(e.what()); }
    std::printf("%s\n", failures ? "living world actors check FAILED" : "living world actors check: PASS");
    return failures ? 1 : 0;
}
