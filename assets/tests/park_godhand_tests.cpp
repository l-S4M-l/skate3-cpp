// SPDX-License-Identifier: GPL-3.0-only
// ==== skate.Park editor ==== GodHand (TU3 0x8288BAF0) behaviour tests. Optional arg: the user's db.big; when given, the tuning
// is loaded from it and must equal the values the research read (park-editor-cursor.md 9), and the behaviour tests run on the
// loaded tuning. Without it they run on the same values typed below as test data.
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/park_godhand.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace skate3::assets;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                                                                            \
    do {                                                                                                                       \
        if (!(cond)) {                                                                                                         \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                        \
            ++g_failures;                                                                                                      \
        }                                                                                                                      \
    } while (0)
bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
bool near3(const GodHandVec3& a, const GodHandVec3& b, float eps = 1e-4f) {
    return near(a[0], b[0], eps) && near(a[1], b[1], eps) && near(a[2], b[2], eps);
}
float len3(const GodHandVec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
GodHandVec3 sub3(const GodHandVec3& a, const GodHandVec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
constexpr float kDeg = 0.017453292f;

// The values of db.big skatercollections as the research read them (test data, checked against db.big when it is given).
GodHandTuning spec_tuning(GodHandTuningKey key) {
    GodHandTuning t;
    t.key = key;
    t.horizontal_speed = 0.5f;
    t.elevate_speed = 0.15f;
    t.zoom_cursor_speed = 0.f;
    t.zoom_moves_cursor = false;
    t.rotate_rate = 0.04f;
    t.camera_yaw_rate = 0.04f;
    t.camera_pitch_rate = 0.03f;
    t.camera_zoom_rate = 0.7f;
    t.fit_fov_degrees = 62.5f;
    t.fit_min_distance = 1.f;
    t.fit_max_distance = 40.f;
    t.speed_graph.header = {0.f, 0.2f, 1.f, 1.5f};
    t.speed_graph.x = {0.f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 1.f};
    t.speed_graph.y = {0.2f, 0.3625f, 0.525f, 0.6875f, 0.85f, 1.0125f, 1.175f, 1.5f};
    if (key == GodHandTuningKey::ObjectSpawner) {
        t.horizontal_speed = 0.35f;
        t.elevate_speed = 0.1f;
        t.speed_graph.y.fill(1.f);
    } else if (key == GodHandTuningKey::FreeCam) {
        t.horizontal_speed = 0.3f;
        t.elevate_speed = 0.1f;
        t.zoom_cursor_speed = 0.3f;
        t.zoom_moves_cursor = true;
        t.camera_pitch_rate = 0.02f;
        t.camera_zoom_rate = 1.f;
        t.speed_graph.y.fill(1.f);
    }
    t.leash_enabled = true;
    t.leash_radius = 9.f;
    t.leash_height = 7.f;
    t.pick_length = 200.f;
    t.pick_radius = 0.35f;
    t.snap_distance = 1.5f;
    t.snap_angle_degrees = 45.f;
    t.cursor_visual_free = 0.02f;
    t.cursor_visual_held = 0.02f;
    t.cursor_visual_scale = 0.4f;
    t.cursor_visual_free_b = 0.7f;
    t.camera_min_distance = 5.f;
    t.camera_max_distance = 40.f;
    t.camera_start_distance = 20.f;
    t.camera_start_pitch_degrees = -20.f;
    t.camera_smoothing = 0.7f;
    t.pitch_min_held_degrees = 5.f;
    t.pitch_min_free_degrees = -80.f;
    t.pitch_max_held_degrees = 80.f;
    t.pitch_max_free_degrees = 60.f;
    return t;
}
std::array<GodHandTuning, 4> spec_tunings() {
    return {spec_tuning(GodHandTuningKey::Default), spec_tuning(GodHandTuningKey::ObjectSpawner),
            spec_tuning(GodHandTuningKey::Manipulate), spec_tuning(GodHandTuningKey::FreeCam)};
}

void compare_tuning(const GodHandTuning& a, const GodHandTuning& b) {
    CHECK(near(a.horizontal_speed, b.horizontal_speed));
    CHECK(near(a.elevate_speed, b.elevate_speed));
    CHECK(near(a.zoom_cursor_speed, b.zoom_cursor_speed));
    CHECK(a.zoom_moves_cursor == b.zoom_moves_cursor);
    CHECK(near(a.rotate_rate, b.rotate_rate));
    CHECK(near(a.camera_yaw_rate, b.camera_yaw_rate));
    CHECK(near(a.camera_pitch_rate, b.camera_pitch_rate));
    CHECK(near(a.camera_zoom_rate, b.camera_zoom_rate));
    CHECK(near(a.fit_fov_degrees, b.fit_fov_degrees));
    CHECK(near(a.fit_min_distance, b.fit_min_distance));
    CHECK(near(a.fit_max_distance, b.fit_max_distance));
    for (std::size_t i = 0; i < 4; ++i) CHECK(near(a.speed_graph.header[i], b.speed_graph.header[i]));
    for (std::size_t i = 0; i < 8; ++i) CHECK(near(a.speed_graph.x[i], b.speed_graph.x[i]) && near(a.speed_graph.y[i], b.speed_graph.y[i]));
    CHECK(a.leash_enabled == b.leash_enabled);
    CHECK(near(a.leash_radius, b.leash_radius) && near(a.leash_height, b.leash_height));
    CHECK(near(a.pick_length, b.pick_length) && near(a.pick_radius, b.pick_radius));
    CHECK(near(a.snap_distance, b.snap_distance) && near(a.snap_angle_degrees, b.snap_angle_degrees));
    CHECK(near(a.cursor_visual_free, b.cursor_visual_free) && near(a.cursor_visual_held, b.cursor_visual_held));
    CHECK(near(a.cursor_visual_scale, b.cursor_visual_scale) && near(a.cursor_visual_free_b, b.cursor_visual_free_b));
    CHECK(near(a.camera_min_distance, b.camera_min_distance) && near(a.camera_max_distance, b.camera_max_distance));
    CHECK(near(a.camera_start_distance, b.camera_start_distance));
    CHECK(near(a.camera_start_pitch_degrees, b.camera_start_pitch_degrees));
    CHECK(near(a.camera_smoothing, b.camera_smoothing));
    CHECK(near(a.pitch_min_held_degrees, b.pitch_min_held_degrees) && near(a.pitch_max_held_degrees, b.pitch_max_held_degrees));
    CHECK(near(a.pitch_min_free_degrees, b.pitch_min_free_degrees) && near(a.pitch_max_free_degrees, b.pitch_max_free_degrees));
}

GodHandItem box_item(GodHandHandle h, int kind, GodHandVec3 pos) {
    GodHandItem it;
    it.handle = h;
    it.kind = kind;
    it.rows[3] = pos;
    it.bounds_center = {0.f, 0.5f, 0.f};
    it.bounds_size = {2.f, 1.f, 2.f};
    return it;
}

struct Log {
    int commits = 0, releases = 0, removes = 0;
    bool can_place = true;
    std::optional<float> cast_world, cast_all;
    std::array<std::optional<float>, 3> pick_distance{};
};

GodHandWorld make_world(Log& log) {
    GodHandWorld w;
    w.sphere_cast = [&log](const GodHandVec3&, const GodHandVec3&, float, int category) {
        return category == 1 ? log.cast_world : log.cast_all;
    };
    w.pick = [&log](int kind, const GodHandVec3&, const GodHandVec3&, float, float) -> std::optional<GodHandPick> {
        if (!log.pick_distance[static_cast<std::size_t>(kind)]) return std::nullopt;
        return GodHandPick{box_item(100u + static_cast<GodHandHandle>(kind), kind, {0.f, 0.f, 0.f}), *log.pick_distance[static_cast<std::size_t>(kind)]};
    };
    w.can_place = [&log](std::span<const GodHandItem>, bool) { return log.can_place; };
    w.commit = [&log](std::span<const GodHandItem>) { ++log.commits; };
    w.release = [&log](std::span<const GodHandItem>) { ++log.releases; };
    w.remove = [&log](std::span<const GodHandItem>) {
        ++log.removes;
        return true;
    };
    return w;
}

GodHandEnterParams default_enter() {
    GodHandEnterParams p;
    p.start = {0.f, 1.f, 0.f};
    return p; // eye = start + (8, 8, 0) looking at the start
}

GodHand entered(const std::array<GodHandTuning, 4>& tunings, Log& log) {
    GodHand g(tunings, make_world(log));
    g.enter(default_enter());
    g.set_mode(1);
    return g;
}

float camera_pitch(const GodHand& g) { return std::asin(-g.camera().z_axis[1]); }

void test_speed_graph(const std::array<GodHandTuning, 4>& t) {
    const auto& g = t[0].speed_graph;
    CHECK(near(g.evaluate(0.f), 0.2f));
    CHECK(near(g.evaluate(0.5f), 0.85f));
    CHECK(near(g.evaluate(1.f), 1.5f));
    CHECK(near(g.evaluate(-1.f), 0.2f) && near(g.evaluate(2.f), 1.5f));
    CHECK(near(t[3].speed_graph.evaluate(0.3f), 1.f));
}

void test_options() {
    Log log;
    GodHand g(spec_tunings(), make_world(log));
    CHECK(g.snap_enabled() && g.collision_allowed() && !g.invert_x() && !g.invert_y()); // ctor (b & 7) | 0xC0
    g.set_options(0x30, 1.0f);
    CHECK(!g.snap_enabled() && !g.collision_allowed() && g.invert_x() && g.invert_y());
    CHECK(g.cursor_speed_level() == 5);
    g.set_options(0xC0, 0.5f);
    CHECK(g.cursor_speed_level() == 0);
    g.set_options(0xC0, 1.5f);
    CHECK(g.cursor_speed_level() == 10);
    g.set_options(0xC0, 1.7f);
    CHECK(g.cursor_speed_level() == 10);
    CHECK(godhand_tuning_key_from_hash(0x2D7D2152u) == GodHandTuningKey::Default);
    CHECK(godhand_tuning_key_from_hash(0x80F987BEu) == GodHandTuningKey::ObjectSpawner);
    CHECK(godhand_tuning_key_from_hash(0xB5A9916Au) == GodHandTuningKey::Manipulate);
    CHECK(godhand_tuning_key_from_hash(0x3F2B09C8u) == GodHandTuningKey::FreeCam);
}

void test_enter_free_camera(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = entered(t, log);
    // nothing held: the camera eye is the cursor (0x82886CC8 distance 0, 0x8288BAF0 cursor = eye)
    CHECK(near3(g.cursor_position(), {8.f, 9.f, 0.f}));
    g.tick({});
    CHECK(near3(g.camera().eye, g.cursor_position()));
    CHECK(near(g.camera().flat_forward[1], 0.f) && near(len3(g.camera().flat_forward), 1.f));
}

void test_elevate_ramp(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = entered(t, log);
    GodHandInput in;
    in.elevate_up = 1.f;
    const float y0 = g.cursor_position()[1];
    const float ratio = (g.camera().distance - t[0].camera_min_distance) / (t[0].camera_max_distance - t[0].camera_min_distance);
    const float first = t[0].elevate_speed * t[0].speed_graph.evaluate(ratio) * 0.3f;
    g.tick(in);
    CHECK(near(g.cursor_position()[1] - y0, first, 1e-5f));
    CHECK(near(g.elevate_accel(), 0.45f));
    for (int i = 1; i < 17; ++i) g.tick(in);
    CHECK(near(g.elevate_accel(), 2.85f, 1e-4f)); // 17 ticks
    g.tick(in);
    CHECK(near(g.elevate_accel(), 3.0f)); // 18 ticks
    g.tick(in);
    CHECK(near(g.elevate_accel(), 3.0f));
    g.tick({});
    CHECK(near(g.elevate_accel(), 0.3f));
}

GodHand holding(const std::array<GodHandTuning, 4>& t, Log& log, GodHandVec3 pos = {0.f, 0.f, 0.f}) {
    GodHand g = entered(t, log);
    const GodHandItem it = box_item(7, 1, pos);
    CHECK(g.hold_new(std::span<const GodHandItem>(&it, 1), true));
    CHECK(g.holding());
    return g;
}

void test_stepped_move(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = holding(t, log);
    g.tick({});
    g.set_mode(3);
    const GodHandVec3 axis = g.step_forward_axis();
    CHECK(near(len3(axis), 1.f));
    const GodHandVec3 p0 = g.held_frame()[3];
    GodHandInput pulse;
    pulse.move_forward = 1.f;
    pulse.simple_move_forward = true;
    GodHandInput hold;
    hold.move_forward = 1.f; // the stick stays deflected between .repeat pulses
    g.tick(pulse);
    CHECK(g.move_step_active());
    CHECK(near(len3(sub3(g.held_frame()[3], p0)), 0.075f)); // first of 10 sub-steps of 0.1 * 0.75
    for (int i = 1; i < 10; ++i) g.tick(hold);
    CHECK(near(len3(sub3(g.held_frame()[3], p0)), 0.75f, 1e-6f)); // 10 sub-steps of 0.075 carry the 0.75
    // float32 as in TU3: 10 * 0.075f leaves 6e-8 of the total, consumed on an 11th tick (0x82888890 ends on progress == total)
    CHECK(g.move_step_active());
    g.tick(hold);
    CHECK(!g.move_step_active());
    const GodHandVec3 d1 = sub3(g.held_frame()[3], p0);
    CHECK(near(len3(d1), 0.75f, 1e-5f));
    CHECK(near3({d1[0] / 0.75f, d1[1] / 0.75f, d1[2] / 0.75f}, axis, 1e-4f));
    // pulses 2 and 3 are 0.75, the 4th (counter >= 3) is 2.25: 4.5 m in total
    for (int pulse_no = 2; pulse_no <= 4; ++pulse_no) {
        g.tick(pulse);
        for (int i = 0; i < 15; ++i) g.tick(hold);
    }
    CHECK(g.step_counter() == 4);
    CHECK(near(len3(sub3(g.held_frame()[3], p0)), 4.5f, 1e-4f));
    // releasing the stick resets the counter
    g.tick({});
    CHECK(g.step_counter() == 0);
}

void test_stepped_yaw(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = holding(t, log);
    g.tick({});
    g.set_mode(2);
    GodHandInput press;
    press.simple_rotate_right = true;
    g.tick(press);
    CHECK(g.yaw_step_input());
    int ticks = 1;
    while (g.rotation_step_active() && ticks < 30) {
        g.tick({});
        ++ticks;
    }
    const int expected = static_cast<int>(std::ceil((90.f * kDeg) / 0.15f));
    CHECK(expected == 11);
    CHECK(ticks == expected);
    const ParkRows r = g.held_frame();
    CHECK(near3(r[0], {0.f, 0.f, -1.f}, 1e-4f)); // +90 deg about +Y, right-handed
    CHECK(near3(r[1], {0.f, 1.f, 0.f}, 1e-4f));
    CHECK(near3(r[2], {1.f, 0.f, 0.f}, 1e-4f));
    // the item centre stays on the cursor
    CHECK(near3(sub3(r[3], {0.f, 0.f, 0.f}), sub3(g.cursor_position(), {0.f, 0.5f, 0.f}), 1e-4f));
}

void test_camera_zoom_and_pitch(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = holding(t, log);
    g.tick({});
    const float d0 = g.camera().distance, t0 = g.camera().target_distance;
    GodHandInput out;
    out.zoom_out = 1.f;
    g.tick(out);
    CHECK(near(g.camera().target_distance, t0 + 0.7f, 1e-4f));
    CHECK(near(g.camera().distance, d0 + (t0 + 0.7f - d0) * 0.7f, 1e-4f));
    for (int i = 0; i < 200; ++i) g.tick(out);
    CHECK(near(g.camera().target_distance, 40.f) && near(g.camera().distance, 40.f, 1e-3f));
    GodHandInput in;
    in.zoom_in = 1.f;
    for (int i = 0; i < 200; ++i) g.tick(in);
    CHECK(near(g.camera().target_distance, 5.f) && near(g.camera().distance, 5.f, 1e-3f));
    // held pitch limits [5, 80] degrees
    GodHandInput up;
    up.camera_up = 1.f;
    for (int i = 0; i < 200; ++i) g.tick(up);
    CHECK(near(camera_pitch(g), 80.f * kDeg, 1e-3f));
    GodHandInput down;
    down.camera_down = 1.f;
    for (int i = 0; i < 200; ++i) g.tick(down);
    CHECK(near(camera_pitch(g), 5.f * kDeg, 1e-3f));
    // free look limits [-80, 60] (input sign negated without a held item)
    g.cancel();
    for (int i = 0; i < 200; ++i) g.tick(up);
    CHECK(near(camera_pitch(g), -80.f * kDeg, 1e-3f));
    for (int i = 0; i < 200; ++i) g.tick(down);
    CHECK(near(camera_pitch(g), 60.f * kDeg, 1e-3f));
}

void test_camera_cast(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = holding(t, log);
    g.tick({});
    const float d = g.camera().distance;
    const float expected = d + (g.camera().target_distance - d) * 0.7f;
    log.cast_world = 0.5f; // the world cast hits half way, the category-3 cast does not
    g.tick({});
    CHECK(near(len3(sub3(g.camera().eye, g.cursor_position())), expected * 0.5f, 1e-3f));
    CHECK(near(g.camera().distance, expected * 0.5f, 1e-3f));
}

void test_pick(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = entered(t, log);
    log.pick_distance = {10.f, 5.f, std::nullopt};
    g.tick({});
    CHECK(g.hover() && g.hover()->kind == 1 && g.hover_state() == 1);
    log.pick_distance = {5.f, 5.f, 5.f}; // ties: the first provider wins (strict <)
    g.tick({});
    CHECK(g.hover() && g.hover()->kind == 0);
    g.set_provider_mask(1);
    g.tick({});
    CHECK(g.hover() && g.hover()->kind == 1);
    log.pick_distance = {};
    g.tick({});
    CHECK(!g.hover());
}

void test_place_cancel_delete(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = holding(t, log);
    log.can_place = false;
    g.tick({});
    CHECK(g.held_state() == 5);
    CHECK(!g.place() && g.holding() && log.commits == 0);
    log.can_place = true;
    g.tick({});
    CHECK(g.held_state() == 2);
    const GodHandVec3 eye = g.camera().eye;
    CHECK(g.place() && !g.holding() && log.commits == 1);
    CHECK(near3(g.cursor_position(), eye));
    // the placed rotation is reused for the next catalog item (0x828891B8)
    GodHandItem rotated = box_item(8, 0, {0.f, 0.f, 0.f});
    rotated.rows = park_rows_yaw({0.f, 0.f, 0.f}, 1.f);
    CHECK(g.hold_new(std::span<const GodHandItem>(&rotated, 1), true));
    CHECK(g.place());
    const GodHandItem fresh = box_item(9, 0, {0.f, 0.f, 0.f});
    CHECK(g.hold_new(std::span<const GodHandItem>(&fresh, 1), false));
    // provider vt+24's a5 (0x8287BD28 / 0x828827C0): the new item's bounds centre (0, 0.5, 0) is on the cursor, not its origin
    CHECK(near3(g.held_frame()[0], rotated.rows[0]));
    CHECK(near3({g.held_frame()[3][0], g.held_frame()[3][1] + 0.5f, g.held_frame()[3][2]}, g.cursor_position(), 1e-4f));
    g.cancel();
    CHECK(!g.holding() && log.releases == 1);
    // pick up the hover, then delete it
    log.pick_distance = {std::nullopt, 3.f, std::nullopt};
    g.tick({});
    CHECK(g.hover());
    CHECK(g.pick_up_hover() && g.holding() && g.picked_from_park() && !g.hover());
    CHECK(!g.pick_up_hover()); // already holding
    CHECK(g.delete_held() && !g.holding() && log.removes == 1);
    g.tick({});
    CHECK(g.delete_hover() && !g.hover() && log.removes == 2);
}

void test_volume_bounds(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g(t, make_world(log));
    GodHandEnterParams p = default_enter();
    GodHandVolume v;
    v.extent = {10.f, 10.f, 10.f};
    p.volumes.push_back(v);
    p.saved_eye = {3.f, 4.f, 5.f};
    g.enter(p);
    g.set_mode(1);
    const GodHandItem it = box_item(7, 1, {0.f, 0.f, 0.f});
    CHECK(g.hold_new(std::span<const GodHandItem>(&it, 1), true));
    GodHandInput in;
    in.move_forward = 1.f;
    in.move_left = 1.f;
    in.elevate_up = 1.f;
    for (int i = 0; i < 600; ++i) {
        g.tick(in);
        const auto c = g.cursor_position();
        CHECK(std::fabs(c[0]) <= 10.f && std::fabs(c[1]) <= 10.f && std::fabs(c[2]) <= 10.f);
    }
    const auto c = g.cursor_position();
    CHECK(near(c[1], 10.f - 0.0001f, 1e-4f)); // pushed against the top, kept 0.0001 inside
    // the held item follows the cursor: its centre is on the cursor
    CHECK(near3(sub3(g.held_frame()[3], {0.f, -0.5f, 0.f}), c, 1e-3f));
}

// The catalogue preview (825D15C8 -> 0x82888FE8, pose 0x828877A0, flag 0x8288DB00 / 0x8288BAF0): the item is held with its bounds
// centre at eye + forward * camera distance (provider vt+24 a5 = 1, 0x8287BD28), shown spinning 0.01 rad per tick about world up
// with that centre |size| / tan(pi / 8) from the eye on the eye -> centre ray = the camera's view axis (the middle of the screen);
// switching the preview off shows the base matrix again two ticks later.
void test_catalogue_preview(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g = entered(t, log);
    g.tick({});
    g.set_mode(0);
    g.set_preview(true);
    g.set_fixed_camera(true); // 825CC4F8: G+5864 = 1 in the catalogue (the camera keeps its eye and looks at the cursor)
    const GodHandVec3 eye = g.camera().eye, z = g.camera().z_axis;
    const float dist = g.camera().distance;
    const GodHandItem it = box_item(11, 1, {0.f, 0.f, 0.f}); // size (2, 1, 2): |size| = 3, centre (0, 0.5, 0)
    CHECK(g.hold_preview(it, false));
    CHECK(g.holding() && g.preview_shown() && !g.preview_unlocked());
    const GodHandVec3 cursor = g.cursor_position();
    CHECK(near3(cursor, {eye[0] + z[0] * dist, eye[1] + z[1] * dist, eye[2] + z[2] * dist}, 1e-3f));
    const float fit = 3.f / std::tan(3.14159265f / 8.f); // 7.2426
    const GodHandVec3 base_centre = cursor; // the bounds centre (0, 0.5, 0), not the origin, is on the cursor
    const GodHandVec3 to = sub3(base_centre, eye);
    const float tl = len3(to);
    const GodHandVec3 expected{eye[0] + to[0] / tl * fit, eye[1] + to[1] / tl * fit, eye[2] + to[2] / tl * fit};
    CHECK(near3(expected, {eye[0] + z[0] * fit, eye[1] + z[1] * fit, eye[2] + z[2] * fit}, 1e-3f)); // on the view axis: mid-screen
    ParkRows f = g.held_frame(); // angle 0: identity rows, centre on the ray
    CHECK(near3(f[0], {1.f, 0.f, 0.f}) && near3(f[1], {0.f, 1.f, 0.f}) && near3(f[2], {0.f, 0.f, 1.f}));
    CHECK(near3({f[3][0], f[3][1] + 0.5f, f[3][2]}, expected, 1e-3f));
    CHECK(near(g.preview_angle(), 0.f));
    g.tick({}); // pose at 0, then +0.01
    g.tick({}); // pose at 0.01
    CHECK(g.held_state() == 3); // +6049 = unlocked (false) -> 3
    CHECK(near(g.preview_angle(), 0.02f));
    f = g.held_frame();
    CHECK(near3(f[0], {std::cos(0.01f), 0.f, -std::sin(0.01f)}) && near3(f[2], {std::sin(0.01f), 0.f, std::cos(0.01f)}));
    // the centre stays on the ray at the fit distance while it turns (L * R puts it back)
    const GodHandVec3 c{f[3][0] + 0.5f * f[1][0], f[3][1] + 0.5f * f[1][1], f[3][2] + 0.5f * f[1][2]};
    CHECK(near3(c, expected, 1e-3f));
    CHECK(near3(g.camera().eye, eye, 1e-4f) && near3(g.camera().z_axis, z, 1e-4f)); // the fixed look did not move the camera
    // A (8288DB00(0), G+5864 = 0): the base matrix at the cursor shows again after the next publish
    g.set_fixed_camera(false);
    g.set_preview(false);
    g.tick({});
    g.tick({});
    f = g.held_frame();
    CHECK(!g.preview_shown());
    CHECK(near3(f[0], {1.f, 0.f, 0.f}) && near3({f[3][0], f[3][1] + 0.5f, f[3][2]}, g.cursor_position(), 1e-3f)); // held by its middle
    // the next preview replaces the held item (0x82889A98 releases it)
    g.set_preview(true);
    const GodHandItem other = box_item(12, 0, {0.f, 0.f, 0.f});
    CHECK(g.hold_preview(other, true) && log.releases == 1 && g.held_kind() == 0 && g.preview_unlocked());
    g.tick({});
    CHECK(g.held_state() == 4);
}

// 0x82888DA8: the held item's rotation becomes G.Enter's a31 frame with its bounds centre on the cursor, and that frame becomes the
// placed rotation the next catalogue item uses; G.Leave (0x82887DB8) clears the placed rotation and the preview spin.
void test_reset_held(const std::array<GodHandTuning, 4>& t) {
    Log log;
    GodHand g(t, make_world(log));
    GodHandEnterParams p = default_enter();
    p.frame = {{{0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}}}; // a heading frame (yaw +90 deg)
    g.enter(p);
    g.set_mode(1);
    GodHandItem it = box_item(7, 1, {1.f, 2.f, 3.f});
    it.rows = park_rows_yaw({1.f, 2.f, 3.f}, 0.4f);
    CHECK(g.hold_new(std::span<const GodHandItem>(&it, 1), true));
    g.tick({});
    const GodHandVec3 cursor = g.cursor_position();
    CHECK(g.reset_held());
    const ParkRows f = g.held_frame();
    CHECK(near3(f[0], p.frame[0]) && near3(f[1], p.frame[1]) && near3(f[2], p.frame[2]));
    CHECK(near3({f[3][0] + 0.5f * f[1][0], f[3][1] + 0.5f * f[1][1], f[3][2] + 0.5f * f[1][2]}, cursor, 1e-4f)); // centre on the cursor
    g.cancel();
    CHECK(!g.reset_held()); // nothing held
    const GodHandItem fresh = box_item(8, 1, {0.f, 0.f, 0.f});
    CHECK(g.hold_new(std::span<const GodHandItem>(&fresh, 1), false));
    CHECK(near3(g.held_frame()[0], p.frame[0]) && near3(g.held_frame()[2], p.frame[2])); // cursor+224..256 = the reset rows
    g.leave();
    g.enter(default_enter());
    g.set_mode(1);
    CHECK(g.hold_new(std::span<const GodHandItem>(&fresh, 1), false));
    CHECK(near3(g.held_frame()[0], {1.f, 0.f, 0.f})); // 0x82887DB8 zeroed the placed rotation: identity again
    CHECK(near(g.preview_angle(), 0.f));
}

// G.Enter 0x8288B708: a6 / f1 -> G+5866 / G+5860, the eye-height ceiling of 0x82886500 (the park editor: the world's
// DDCCAD53668817DD); a9 -> G+5864 = camera +136: the eye stays at startVec and looks at the cursor every tick (the spawner, 825C5B78).
void test_camera_ceiling_and_fixed_eye(const std::array<GodHandTuning, 4>& t) {
    Log log;
    {
        GodHand g(t, make_world(log));
        GodHandEnterParams p = default_enter(); // eye = cursor = (8, 9, 0)
        p.camera_ceiling = true;
        p.camera_ceiling_y = 5.f;
        g.enter(p);
        g.set_mode(1);
        g.tick({});
        CHECK(near(g.camera().eye[1], 5.f) && near(g.cursor_position()[1], 5.f)); // free camera: the cursor follows the clamped eye
        GodHandInput up;
        up.elevate_up = 1.f;
        for (int i = 0; i < 20; ++i) g.tick(up);
        CHECK(near(g.camera().eye[1], 5.f) && near(g.cursor_position()[1], 5.f));
    }
    {
        GodHand g(t, make_world(log));
        g.enter(default_enter()); // no ceiling (a6 = 0)
        g.set_mode(1);
        g.tick({});
        CHECK(near(g.camera().eye[1], 9.f));
    }
    {
        GodHand g(t, make_world(log));
        GodHandEnterParams p = default_enter();
        p.saved_eye = {10.f, 20.f, 30.f};
        p.fixed_camera = true;
        p.leash_anchor = GodHandVec3{0.f, 1.f, 0.f}; // the spawner's leash (no leash: 0x8288BAF0 puts a free cursor on the eye)
        g.enter(p);
        g.set_mode(1);
        CHECK(near3(g.cursor_position(), {0.f, 1.f, 0.f})); // a9: the cursor is not moved to the eye
        GodHandInput in;
        in.move_right = 1.f;
        for (int i = 0; i < 10; ++i) g.tick(in);
        CHECK(near3(g.camera().eye, {10.f, 20.f, 30.f}));
        const GodHandVec3 c = g.cursor_position(), e = g.camera().eye;
        const GodHandVec3 d{c[0] - e[0], c[1] - e[1], c[2] - e[2]};
        const float l = len3(d);
        CHECK(l > 0.f && near3(g.camera().z_axis, {d[0] / l, d[1] / l, d[2] / l}, 1e-4f));
        CHECK(!near3(c, {0.f, 1.f, 0.f})); // the cursor moved
    }
}

} // namespace

int main(int argc, char** argv) {
    std::array<GodHandTuning, 4> tunings = spec_tunings();
    if (argc > 1 && std::filesystem::is_regular_file(argv[1])) {
        try {
            const auto db = load_attrib_database(argv[1]);
            const auto loaded = load_godhand_tunings(db);
            for (std::size_t i = 0; i < 4; ++i) compare_tuning(loaded[i], tunings[i]);
            std::printf("db.big: tuning loaded (selection colours %zu, axis colours %zu)\n", loaded[0].selection_colours.size(),
                        loaded[0].axis_colours.size());
            tunings = loaded;
        } catch (const std::exception& e) {
            std::printf("FAIL db.big: %s\n", e.what());
            ++g_failures;
        }
    } else {
        std::printf("db.big not given: tuning load skipped\n");
    }
    test_speed_graph(tunings);
    test_options();
    test_enter_free_camera(tunings);
    test_elevate_ramp(tunings);
    test_stepped_move(tunings);
    test_stepped_yaw(tunings);
    test_camera_zoom_and_pitch(tunings);
    test_camera_cast(tunings);
    test_pick(tunings);
    test_place_cancel_delete(tunings);
    test_volume_bounds(tunings);
    test_catalogue_preview(tunings);
    test_reset_held(tunings);
    test_camera_ceiling_and_fixed_eye(tunings);
    if (g_failures) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("park_godhand_tests: all passed\n");
    return 0;
}
