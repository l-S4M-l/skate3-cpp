// Retail Low camera: profile reading and rig behaviour on scripted rides (research/CAMERA.md).
// Usage: skate3_camera_rig_tests PROFILE.s3cam [SCENARIO.txt RUST_RESULT.txt]
#include "skate3/camera_rig.hpp"
#include "skate3/camera_compass.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <utility>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace skate3::research;
namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL %s\n", what); } }
CameraSubject ride(float z, float vz, float height = 0.f) {
    CameraSubject s; s.deck_position = {0, height, z}; s.board = s.deck_position; s.velocity = {0, 0, vz};
    s.com = {0, height + 0.95f, z}; s.damped_com = s.com; s.hips = s.com; s.head = {0, height + 1.6f, z}; s.left_foot = s.right_foot = s.deck_position;
    return s;
}
}
int main(int argc, char** argv) {
    if (argc < 2) { std::puts("need PROFILE.s3cam"); return 2; }
    const CameraProfile profile = CameraProfile::read(argv[1]);
    const auto& chase = profile.shots.at("chase_flat_slow");
    check(std::fabs(chase.shot.distance - 1.8f) < 1e-5f && std::fabs(chase.shot.elevation - 7.f * 0.0174532925f) < 1e-5f, "chase_flat_slow distance and elevation");
    check(chase.shot.weights[4] == 1.f && chase.shot.weights[6] == 0.f, "chase aims at the board, not the anchor");
    check(std::fabs(chase.shot.board_offset - .9f) < 1e-5f && std::fabs(chase.shot.framing[1] - 15.f * 0.0174532925f) < 1e-5f, "board offset and framing yaw");
    check(profile.shots.at("bl_chase").type == 1 && profile.shots.at("bl_chase").children[0] == "bl_chase_down", "bl_chase blends down/flat/up");
    check(std::fabs(profile.settings.heading.accel_min - 1000.f) < 1e-3f && std::fabs(profile.settings.heading.accel_max - 300.f) < 1e-3f, "heading tracker acceleration min 1000 / max 300");
    { // ==== camera ==== the off-board look stick (research/CAMERA.md "Look stick"): camera/freecam settings, the
      // offboard_ground options, FreeCamManager 82E084A0 and the orbit compass 82DF4100 against hand-worked TU3 values.
        const CameraSettings& s = profile.settings;
        check(s.free_cam_elevation_offset == 30.f && s.free_cam_elevation_speed == 2.f && s.free_cam_heading_offset == 0.f && s.free_cam_heading_speed == 1.f,
              "camera/freecam FreeCamElevationOffset 30, ElevationSpeed 2, HeadingOffset 0, HeadingSpeed 1");
        const auto& ground = profile.shots.at("offboard_ground").shot;
        check(ground.use_free_stick && ground.compass_north == 6u, "offboard_ground: OptionUseFreeCamStick, compass 6 (orbit)");
        namespace cn = camera_native;
        const cn::FreeCamSettings p{s.free_cam_elevation_offset, s.free_cam_elevation_speed, s.free_cam_heading_offset, s.free_cam_heading_speed};
        cn::FreeCam f;
        cn::update_free_cam(f, p, 0.f, 1.f);
        check(std::fabs(f.pitch_4 - 0.01745329f) < 1e-7f && f.yaw_8 == 0.f, "full stick up: 1 deg of pitch after one tick (30 deg x 2/60)");
        for (int i = 1; i < 60; ++i) cn::update_free_cam(f, p, 0.f, 1.f);
        check(std::fabs(f.pitch_4 * 57.29578f - 30.f * (1.f - std::pow(29.f / 30.f, 60.f))) < 0.01f, "one second of full stick up: 26.08 deg");
        for (int i = 0; i < 600; ++i) cn::update_free_cam(f, p, 0.f, 3.f);
        check(std::fabs(f.pitch_4 * 57.29578f - 85.f) < 0.01f, "the pitch target is clamped to 85 deg");
        for (int i = 0; i < 600; ++i) cn::update_free_cam(f, p, 0.f, 0.f);
        check(std::fabs(f.pitch_4) < 1e-6f, "a released stick eases the pitch back to 0");
        cn::Compass c;
        const cn::V4 subject{0.f, 0.f, 0.f, 0.f}, camera{0.f, 0.f, -2.f, 0.f};
        cn::update_orbit(c, 0.f, subject, camera, 0.f, 6u); // reset: the orbit starts at the camera
        cn::update_orbit(c, 1.f / 60.f, subject, camera, 1.f, 6u);
        check(std::fabs(c.orbit_delta - (-0.7f / 60.f * 4.48798943f * 0.1f)) < 1e-7f, "full stick right: orbit delta -0.1 x 0.7 x pi/0.7 / 60");
        cn::update_orbit(c, 1.f / 60.f, subject, camera, 0.25f, 6u);
        check(std::fabs(c.orbit_delta - 0.95f * (-0.7f / 60.f * 4.48798943f * 0.1f)) < 1e-7f, "inside the 0.3 dead zone the delta decays by 0.95");
    }
    { // every retail shot is read; the shots the Low graph can pick form complete trees (children exist, 1..3 per blend)
        std::size_t blends = 0, leaves = 0, reachable = 0; bool all_ok = true;
        for (const auto& [name, d] : profile.shots) {
            (void)name;
            if (d.type == 1) ++blends; else ++leaves;
            if (!std::isfinite(d.shot.distance) || !std::isfinite(d.shot.lens_length)) all_ok = false;
        }
        std::vector<std::string> stack{"bl_chase", "bl_turning", "bl_air", "low_ollie", "air_small", "bl_manual"};
        while (!stack.empty()) {
            const std::string name = stack.back(); stack.pop_back(); ++reachable;
            const auto it = profile.shots.find(name);
            if (it == profile.shots.end()) { all_ok = false; std::cout << "missing shot " << name << std::endl; continue; }
            std::size_t kids = 0;
            for (const auto& c : it->second.children) { if (c.empty()) break; ++kids; stack.push_back(c); }
            if (it->second.type == 1 && (kids == 0 || kids > 3)) { all_ok = false; std::cout << "blend shot " << name << " has " << kids << " children" << std::endl; }
            if (it->second.shot.lens_length <= 0.f) { all_ok = false; std::cout << "shot " << name << " has lens " << it->second.shot.lens_length << std::endl; }
        }
        std::cout << "SHOTS total=" << profile.shots.size() << " blends=" << blends << " leaves=" << leaves << " reachable_from_graph=" << reachable << std::endl;
        check(all_ok && profile.shots.size() == 243, "all 243 retail camera shots read; the graph's shot trees are complete");
    }
    CameraRig rig(profile);
    float z = 0.f;
    for (int i = 0; i < 480; ++i) { z += 4.5f / 60.f; rig.update(ride(z, 4.5f), 1.f / 60.f); }
    const auto& v = rig.view();
    std::printf("%s\n", rig.describe().c_str());
    check(rig.shot() == "bl_chase", "ground riding uses bl_chase");
    const float behind = z - v.position[2];
    std::printf("behind %.3f above %.3f lateral %.3f yaw %.1f pitch %.1f roll %.2f\n", behind, v.position[1], v.position[0], v.yaw * 57.29578f, v.pitch * 57.29578f, v.roll * 57.29578f);
    check(behind > 1.4f && behind < 2.1f, "camera sits about 1.7 m behind the board");
    check(v.position[1] > 0.3f && v.position[1] < 0.8f, "camera is low");
    float apex_y = 0.f; bool saw_low = false, saw_air = false;
    for (int i = 0; i < 60; ++i) { // 0.5 s ollie to 0.6 m
        z += 4.5f / 60.f;
        const float t = i / 60.f, h = std::max(0.f, 4.f * t - 9.8f * .5f * t * t);
        CameraSubject s = ride(z, 4.5f, h); s.in_ground_physics = h == 0.f; s.trajectory_valid = i > 2 && h > 0.f;
        s.trajectory_time = std::max(0.f, t - 3.f / 60.f); s.trajectory_duration = 0.8f; s.apex_time = 0.4f;
        s.launch_position = {0, 0, z - 0.1f}; s.landing_position = {0, 0, z + 3.f}; s.apex_position = {0, 0.75f, z + 1.f};
        rig.update(s, 1.f / 60.f);
        if (rig.shot() == "low_ollie") saw_low = true; if (rig.shot() == "bl_air") saw_air = true;
        apex_y = std::max(apex_y, rig.view().position[1]);
    }
    std::printf("%s\n", rig.describe().c_str());
    check(saw_low && !saw_air, "a 0.75 m ollie selects low_ollie");

    { // ==== speed camera ==== cameragraph_low.xml OnBoard "Road" (SkaterIsOnRoad): bl_road = bl_chase below 8 m/s,
      // bl_road_fast (road_fast: 1.46 m, -1 deg, heading -155.5, framing yaw 17.85) from 15 m/s (research/CAMERA.md "Road camera").
        const auto& rf = profile.shots.at("road_fast").shot;
        check(std::fabs(rf.distance - 1.46f) < 1e-5f && std::fabs(rf.elevation + 1.f * 0.0174532925f) < 1e-6f, "road_fast distance 1.46, elevation -1");
        const auto& br = profile.shots.at("bl_road");
        check(br.blend_type == 1 && br.blend_points[0] == 8.f && br.blend_points[1] == 15.f && br.children[0] == "bl_chase" && br.children[1] == "bl_road_fast",
              "bl_road blends bl_chase (8 m/s) into bl_road_fast (15 m/s) by subject speed");
        const auto run = [&](bool on_road, float speed, float& behind, float& above) {
            CameraRig r(profile); float rz = 0.f;
            for (int i = 0; i < 600; ++i) { rz += speed / 60.f; CameraSubject s = ride(rz, speed); s.on_road = on_road; r.update(s, 1.f / 60.f); }
            behind = rz - r.view().position[2]; above = r.view().position[1];
            std::printf("ROAD on_road=%d speed=%.1f %s\n", on_road ? 1 : 0, speed, r.describe().c_str());
            return r.state() + "/" + r.shot();
        };
        float slow_b, slow_a, road_b, road_a, chase_b, chase_a;
        check(run(true, 4.5f, slow_b, slow_a) == "Road.RoadStraight/bl_road", "on a road the graph picks Road.RoadStraight / bl_road");
        check(std::fabs(slow_b - behind) < 0.02f, "below 8 m/s bl_road is the chase camera");
        check(run(true, 18.f, road_b, road_a) == "Road.RoadStraight/bl_road", "bl_road at 18 m/s");
        check(run(false, 18.f, chase_b, chase_a) == "Ground.Forwards/bl_chase", "off the road at 18 m/s: bl_chase");
        check(road_b < chase_b - 0.5f && road_a < chase_a, "at speed on a road the camera sits closer and lower than the chase (road_fast)");
    }

    { // ==== career story ==== the "KILLED IT" stamp's blow: the second shake recording takes the first one's place while it is asked for
        const std::vector<std::array<float, 8>> still(2, {0, 0, 0, 1, 0, 0, 0, 1}), sideways{{0, 0, 0, 1, -10, 0, 0, 1}, {0, 0, 0, 1, 10, 0, 0, 1}};
        CameraRig plain(profile), struck(profile);
        for (CameraRig* r : {&plain, &struck}) { r->set_shake_samples(0, still); r->set_shake_samples(1, sideways); }
        float rz = 0.f, before = 0.f, most = 0.f, after = 0.f;
        for (int i = 0; i < 600; ++i) {
            rz += 4.5f / 60.f;
            CameraSubject s = ride(rz, 4.5f);
            plain.update(s, 1.f / 60.f);
            s.killed_it_shake = i >= 480 && i < 493;
            struck.update(s, 1.f / 60.f);
            const float apart = std::fabs(struck.view().position[0] - plain.view().position[0]);
            float& part = i <= 480 ? before : i < 494 ? most : after;
            part = std::max(part, apart);
        }
        std::printf("KILLED IT blow: %.4f m before, %.3f m under it, %.4f m after\n", before, most, after);
        check(before == 0.f && most > .5f && most < 3.4f && after < .01f, "the KILLED IT stamp jolts the camera for as long as its movie says");
    }

    if (argc > 3) { // differential vs the Rust skate-core CameraMan on the shared scenarios
        std::ifstream sc(argv[2]), rs(argv[3]);
        std::string line;
        struct Scn { std::string name; std::vector<std::vector<float>> ticks; };
        std::vector<Scn> scenarios;
        while (std::getline(sc, line)) {
            std::istringstream ls(line); std::string tag; ls >> tag;
            if (tag == "SCN") { Scn s; ls >> s.name; scenarios.push_back(s); }
            else if (tag == "T") { std::vector<float> t; float value; while (ls >> value) t.push_back(value); scenarios.back().ticks.push_back(t); }
        }
        std::ofstream cpp_out(argc > 4 ? argv[4] : "private/camera-cpp.txt");
        const auto v3 = [](const std::vector<float>& t, std::size_t i) { return CamVec{t[i], t[i + 1], t[i + 2]}; };
        for (const auto& scn : scenarios) {
            std::getline(rs, line); // SCN header
            cpp_out << "SCN " << scn.name << ' ' << scn.ticks.size() << char(10);
            CameraRig diff_rig(profile);
            for (int shake_index = 0; shake_index < 2; ++shake_index) diff_rig.load_shake_file(shake_index, std::filesystem::path(argv[1]).parent_path() / "stock/data/camera" / (std::to_string(shake_index + 1) + ".shk"));
            diff_rig.set_collision([](const CamVec& a, const CamVec& b, float) -> std::optional<CameraHit> { // the harness world: floor with a ledge at z = 40, half wall at z = -43 (x <= -0.4)
                const auto lerp = [&](float f) { return CamVec{a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f}; };
                std::optional<CameraHit> best;
                const float floor_y = b[2] >= 40.f ? -4.1f : -0.1f;
                if (a[1] > floor_y && b[1] < floor_y) { const float f = (a[1] - floor_y) / (a[1] - b[1]); best = CameraHit{f, lerp(f), {0.f, 1.f, 0.f}}; }
                if ((a[2] + 43.f) * (b[2] + 43.f) < 0.f) {
                    const float f = (a[2] + 43.f) / (a[2] - b[2]);
                    const CamVec p = lerp(f);
                    if (p[0] <= -0.4f && p[1] > -1.f && (!best || f < best->fraction)) best = CameraHit{f, p, {0.f, 0.f, a[2] < -43.f ? -1.f : 1.f}};
                }
                return best;
            });
            double max_pos = 0, max_dir = 0, max_up = 0, max_fov = 0, max_avoid = 0, max_impulse = 0; std::size_t shot_mismatch = 0, first_mismatch = 0, worst_tick = 0;
            std::string first_text;
            for (std::size_t i = 0; i < scn.ticks.size(); ++i) {
                const auto& t = scn.ticks[i];
                CameraSubject s;
                s.deck_position = v3(t, 0); s.deck_x = v3(t, 3); s.deck_y = v3(t, 6); s.deck_z = v3(t, 9); s.velocity = v3(t, 12); s.angular_velocity = v3(t, 15);
                s.up = v3(t, 18); s.ground_normal = v3(t, 21); s.com = v3(t, 24); s.damped_com = v3(t, 27); s.hips = v3(t, 30); s.head = v3(t, 33);
                s.left_foot = v3(t, 36); s.right_foot = v3(t, 39); s.board = v3(t, 42); s.trajectory_valid = t[45] != 0.f;
                s.launch_position = v3(t, 46); s.launch_normal = v3(t, 49); s.landing_position = v3(t, 52); s.landing_normal = v3(t, 55); s.apex_position = v3(t, 58); s.trajectory_heading = v3(t, 61);
                s.trajectory_time = t[64]; s.trajectory_duration = t[65]; s.apex_time = t[66];
                s.in_ground_physics = t[67] != 0.f; s.wiping_out = t[68] != 0.f; s.pushing = t[69] != 0.f; s.pushable_speed = t[70] != 0.f; s.off_board = t[71] != 0.f; s.reset = t[72] != 0.f || i == 0;
                s.pumping_acceleration = t[73]; s.steering = {t[74], t[75], t[76], t[77]}; s.mirrored_stance = t[78] != 0.f; s.preparing_to_jump = t[79] != 0.f; s.manual = t[80] != 0.f;
                diff_rig.update(s, 1.f / 60.f);
                max_avoid = std::max(max_avoid, static_cast<double>(diff_rig.avoidance_weight()));
                max_impulse = std::max(max_impulse, static_cast<double>(diff_rig.shake_impulse()));
                std::getline(rs, line);
                std::istringstream rl(line); std::size_t idx; std::string shot; double r[13]; std::string state;
                rl >> idx >> shot; for (double& x : r) rl >> x; rl >> state;
                const auto& b = diff_rig.basis();
                cpp_out << i << ' ' << diff_rig.shot() << ' ' << diff_rig.view().position[0] << ' ' << diff_rig.view().position[1] << ' ' << diff_rig.view().position[2] << ' ' << b[2][0] << ' ' << b[2][1] << ' ' << b[2][2] << ' ' << b[1][0] << ' ' << b[1][1] << ' ' << b[1][2] << ' ' << diff_rig.state() << char(10);
                const double dp = std::sqrt(std::pow(diff_rig.view().position[0] - r[0], 2) + std::pow(diff_rig.view().position[1] - r[1], 2) + std::pow(diff_rig.view().position[2] - r[2], 2));
                const double dd = std::acos(std::min(1.0, b[2][0] * r[3] + b[2][1] * r[4] + b[2][2] * r[5])) * 57.29578;
                const double du = std::acos(std::min(1.0, b[1][0] * r[6] + b[1][1] * r[7] + b[1][2] * r[8])) * 57.29578;
                max_fov = std::max(max_fov, std::fabs(diff_rig.fov_degrees() - r[12]));
                if (dp > max_pos) { max_pos = dp; worst_tick = i; }
                max_dir = std::max(max_dir, dd); max_up = std::max(max_up, du);
                if (diff_rig.shot() != shot) { if (!shot_mismatch) { first_mismatch = i; first_text = "cpp " + diff_rig.shot() + " rust " + shot; } ++shot_mismatch; }
            }
            std::printf("CAMERA_DIFF %-11s ticks=%zu max_pos=%.4f m (tick %zu) max_look=%.3f deg max_up=%.3f deg max_fov=%.4f avoid_weight=%.3f landing_shake=%.3f shot_mismatch=%zu%s%s\n", scn.name.c_str(), scn.ticks.size(), max_pos, worst_tick, max_dir, max_up, max_fov,
                        max_avoid, max_impulse, shot_mismatch, shot_mismatch ? " first at " : "", shot_mismatch ? (std::to_string(first_mismatch) + " " + first_text).c_str() : "");
            if (max_pos > .01 || max_dir > .5 || max_up > .5 || shot_mismatch) ++failures;
        }
    }
    { // ==== high camera ==== Options Camera Angle High = cameragraph_high.xml (research/BUGFIX_NOV20.md section 7)
        for (const char* n : {"bl_high_chase", "bl_high_air", "high_manual", "high_grind", "high_grind_left", "high_grind_right", "stop_grind", "handplant", "fixed_in_air",
                              "bl_reentry_fs", "bl_reentry_bs", "bl_high_skitching", "highboneless", "highfootplant", "footplant", "bl_grind", "bl_grind_ledge_left",
                              "bl_grind_ledge_right", "grind_exit"})
            check(profile.shots.count(n) == 1, (std::string("the graphs' shot ") + n + " is in the retail profile").c_str());
        const auto ride_for = [&](unsigned type, int ticks, float speed, const auto& edit) {
            CameraRig r(profile); float rz = 0.f;
            for (int i = 0; i < ticks; ++i) { rz += speed / 60.f; CameraSubject s = ride(rz, speed); s.camera_type = type; edit(s, i); r.update(s, 1.f / 60.f); }
            std::printf("HIGHCAM type=%u %s\n", type, r.describe().c_str());
            return std::make_pair(r.state() + "/" + r.shot(), std::array<float, 2>{rz - r.view().position[2], r.view().position[1]});
        };
        const auto none = [](CameraSubject&, int) {};
        const auto [high_chase, high_at] = ride_for(1, 480, 4.5f, none);
        const auto [low_chase, low_at] = ride_for(0, 480, 4.5f, none);
        check(high_chase == "Ground.Forwards/bl_high_chase", "High: ground riding uses bl_high_chase");
        check(low_chase == "Ground.Forwards/bl_chase", "Low: ground riding still uses bl_chase");
        check(high_at[1] > low_at[1] + 0.3f, "the High chase sits higher than the Low chase");
        check(ride_for(1, 240, 4.5f, [](CameraSubject& s, int) { s.manual = true; }).first == "Ground.Manual/high_manual", "High: a manual uses high_manual");
        // a foot plant (the no-comply family) in the air: High checks FootPlant before Air, Low checks Air first
        const auto footplant_air = [](CameraSubject& s, int i) {
            if (i < 200) return;
            const float t = (i - 200) / 60.f;
            s.graph_branches = true; s.footplant = true; s.in_ground_physics = false; s.trajectory_valid = true;
            s.trajectory_time = t; s.trajectory_duration = 0.8f; s.apex_time = 0.4f; s.deck_position[1] = std::max(0.f, 3.f * t - 4.9f * t * t);
            s.launch_position = {0, 0, 0}; s.landing_position = {0, 0, 3.f}; s.apex_position = {0, 0.45f, 1.f};
        };
        check(ride_for(1, 220, 4.5f, footplant_air).first == "FootPlant/highfootplant", "High: a foot plant in the air keeps highfootplant");
        check(ride_for(0, 220, 4.5f, footplant_air).first != "FootPlant/highfootplant", "Low: Air comes before FootPlant");
        // grinds (PhysOut Grinds +316 -> the rig's height mode 2): default, ledge sides from 82DF8E80, stop below 2 m/s on a flat rail
        const auto grind = [](bool ledge, float side_x) {
            return [=](CameraSubject& s, int i) {
                if (i < 120) return;
                s.graph_branches = true; s.grinding = true; s.in_ground_physics = false; s.grind_direction = {0, 0, 1};
                s.grind_ledge = ledge; s.grind_high_side = {side_x, 0, 0};
            };
        };
        check(ride_for(1, 240, 4.5f, grind(false, 0.f)).first == "Grinding.GrindingDefault/high_grind", "High: a rail grind uses high_grind");
        check(ride_for(0, 240, 4.5f, grind(false, 0.f)).first == "Grinding.GrindingDefault/bl_grind", "Low: a rail grind uses bl_grind");
        // moving +z: (0,0,1) x up = (-1,0,0), so a high side at +x is on the left (dot < 0), at -x on the right
        check(ride_for(1, 240, 4.5f, grind(true, 1.f)).first == "Grinding.GrindingLedgeLeft/high_grind_left", "High: ledge with its high side to the left");
        check(ride_for(1, 240, 4.5f, grind(true, -1.f)).first == "Grinding.GrindingLedgeRight/high_grind_right", "High: ledge with its high side to the right");
        check(ride_for(0, 240, 4.5f, grind(true, 1.f)).first == "Grinding.GrindingLedgeLeft/bl_grind_ledge_left", "Low: ledge left uses bl_grind_ledge_left");
        check(ride_for(1, 240, 1.f, grind(false, 0.f)).first == "Grinding.GrindingStop/stop_grind", "High: a slow grind on a flat rail is stop_grind");
        check(ride_for(1, 240, 4.5f, [](CameraSubject& s, int i) { if (i >= 120) { s.graph_branches = true; s.handplant = true; } }).first == "HandPlant/handplant",
              "High: one hand plant shot (Low has handplant_fs / _bs)");
    }
    { // a teleport (reset flag) snaps the camera next to the rider at once instead of letting it travel there
        CameraRig tele(profile);
        float tz = 0.f;
        for (int i = 0; i < 200; ++i) { tz += 5.f / 60.f; tele.update(ride(tz, 5.f), 1.f / 60.f); }
        CameraSubject far_rider = ride(tz + 80.f, 5.f); far_rider.reset = true;
        tele.update(far_rider, 1.f / 60.f);
        const float off = std::sqrt(std::pow(tele.view().position[0] - far_rider.deck_position[0], 2.f) + std::pow(tele.view().position[2] - far_rider.deck_position[2], 2.f));
        std::cout << "TELEPORT camera is " << off << " m from the rider on the reset tick" << std::endl;
        check(off < 2.5f, "a reset tick puts the camera at the rider (no slow travel)");
    }
    { // positioner collision: a wall 1 m behind the rider holds the camera in front of it (plane z = rider - 1)
        CameraRig walled(profile);
        float wz = 0.f;
        walled.set_collision([&wz](const CamVec& a, const CamVec& b, float radius) -> std::optional<CameraHit> {
            const float floor_y = -0.1f; /* flat floor so the drop predictor sees ground */
            if ((a[1] - floor_y) * (b[1] - floor_y) < 0.f) { const float t = (a[1] - floor_y) / (a[1] - b[1]); return CameraHit{t, {a[0] + (b[0] - a[0]) * t, floor_y, a[2] + (b[2] - a[2]) * t}, {0.f, 1.f, 0.f}}; }
            const float wall = wz - 1.f;
            if ((a[2] - wall) * (b[2] - wall) >= 0.f) return std::nullopt;
            const float len = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
            const float f = std::max(0.f, (a[2] - wall) / (a[2] - b[2]) - radius / len);
            return CameraHit{f, {a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f}, {0.f, 0.f, 1.f}};
        });
        float rz = 0.f;
        for (int i = 0; i < 240; ++i) { rz += 0.f; wz = rz; walled.update(ride(rz, 0.f), 1.f / 60.f); }
        const float behind_wall = rz - walled.view().position[2];
        std::printf("WALL camera %.3f m behind the rider (free camera would be 1.7 m)\n", behind_wall);
        check(behind_wall < 1.05f && behind_wall > 0.5f, "a wall 1 m behind the rider pulls the camera in front of it");
    }
    { // ==== camera parity ==== manual sharp turns (research/CAMERA.md "Manual sharp turns", TU3 addresses there).
        // Shot loader 82CA478C..47A8: runtime +0x44 (the heading smoothing BindShot squares at 82DFF7F0..F804) = SmoothingDirection.
        const auto& close = profile.shots.at("close_manual").shot;
        const auto& close_left = profile.shots.at("close_manual_left").shot;
        check(std::fabs(close.smoothing[0] - .8f) < 1e-6f && std::fabs(close_left.smoothing[0] - .6f) < 1e-6f && std::fabs(close_left.smoothing[2] - .3f) < 1e-6f,
              "close_manual direction smoothing 0.8, close_manual_left 0.6 (yaw 0.3 is the pan's)");
        check(std::fabs(close.distance - 1.1f) < 1e-6f && std::fabs(close_left.heading - 3.14159265f) < 1e-5f, "close_manual 1.1 m; the turn leaf sits straight behind (180 deg)");
        const auto& bm = profile.shots.at("bl_manual");
        check(bm.blend_type == 1 && bm.blend_points[0] == 5.f && bm.blend_points[1] == 12.f && bm.children[0] == "bl_manual_close" &&
              profile.shots.at("bl_manual_close").blend_type == 13, "bl_manual: close / far by speed (5..12 m/s), each by turn (type 13)");
        const CameraSettings& cs = profile.settings;
        check(cs.heading.speed == 800.f && cs.heading.accel_min == 1000.f && cs.heading.accel_max == 300.f && cs.heading.penumbra == 30.f,
              "camera_tracker/heading: SpeedClamp 800, AccelerationClampMin 1000 / Max 300, DeltaPenumbra 30 (ReadAttribs 8252F2C8..F2F0)");
        // Angle tracker 82E08B18: the velocity is integrated unsmoothed and only the position step is scaled by (1 - smoothing).
        TrackerLimits p; const float deg = 0.0174532925f;
        p.speed = 800.f * deg; p.accel_min = 1000.f * deg; p.accel_max = 300.f * deg; p.penumbra = 30.f * deg; p.smooth_min = p.smooth_max = .8f;
        p.overshoot_zeroes_velocity = false;
        ScalarTracker t;
        t.update_angle(1.f / 60.f, 60.f * deg, p);
        check(std::fabs(t.velocity - 1000.f * deg / 60.f) < 1e-6f && std::fabs(t.position - 1000.f * deg / 3600.f * .2f) < 1e-7f,
              "82E08B18 one step to a 60 deg target: velocity 1000 deg/s^2 x dt, position 20% of the velocity step");

        // A 180 deg/s turn held for 0.8 s at 4 m/s, as the video in research/CAMERA.md. Subject: deck and velocity turn together.
        const auto turn_ride = [&](bool manual, float start, float& peak, float& settled, std::string& during) {
            CameraRig r(profile);
            float th = 0.f, x = 0.f, z = 0.f; peak = 0.f; settled = 0.f;
            for (int i = 0; i < 60 * 9; ++i) {
                const float time = i / 60.f;
                const bool turning = time >= start && time < start + .8f;
                if (turning) th += 3.f * deg;
                const float fx = std::sin(th), fz = std::cos(th);
                x += fx * 4.f / 60.f; z += fz * 4.f / 60.f;
                CameraSubject s; s.deck_position = {x, 0, z}; s.board = s.deck_position; s.velocity = {fx * 4.f, 0, fz * 4.f};
                s.deck_z = {fx, 0, fz}; s.deck_x = {fz, 0, -fx};
                s.com = {x, .95f, z}; s.damped_com = s.com; s.hips = s.com; s.head = {x, 1.6f, z}; s.left_foot = s.right_foot = s.deck_position;
                const float st = turning ? 1.f : 0.f; s.steering = {st, st, st, 0.f};
                s.manual = manual;
                r.update(s, 1.f / 60.f);
                const auto& v = r.view();
                float e = th / deg - std::atan2(x - v.position[0], z - v.position[2]) / deg; // board heading - camera-to-board bearing
                while (e > 180.f) e -= 360.f; while (e < -180.f) e += 360.f;
                if (turning || (time >= start + .8f && time < start + 1.f)) peak = std::max(peak, std::fabs(e));
                if (time >= start + 2.3f && time < start + 2.32f) settled = std::fabs(e);
                if (turning && i % 12 == 0) during += r.state() + ";";
            }
        };
        float peak = 0.f, settled = 0.f; std::string states;
        turn_ride(true, 4.f, peak, settled, states);
        std::printf("MANUAL TURN peak %.1f deg settled %.1f deg states %s\n", peak, settled, states.c_str());
        check(states.find("Turning") == std::string::npos && states.find("Ground.Manual") != std::string::npos,
              "IsInManual comes before Turning: full steering in a manual keeps Ground.Manual (no re-transition)");
        check(peak > 85.f && peak < 120.f, "TU3 heading dynamics: a 0.8 s 180 deg/s manual turn trails by 85..120 deg around its end (measured 110)");
        check(settled < 22.f, "1.5 s after the turn the camera is back behind (the 15..20 deg framing / shot offset remains)");
        std::string chase_states;
        turn_ride(false, 4.f, peak, settled, chase_states);
        check(chase_states.find("Ground.Turning") != std::string::npos, "without IsInManual full steering selects Ground.Turning (bl_turning)");
    }
    std::puts(failures ? "FAILED" : "All camera rig checks passed");
    return failures ? 1 : 0;
}
