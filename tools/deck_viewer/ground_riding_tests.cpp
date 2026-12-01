// ground_riding_vs_rust: replays the private Rust reference trace
// (research/private/ground-riding-ref-stage, built from the read-only skate-core
// physics/manual, riding/*, riding/grounded/*, physics/force_queue.rs and
// physics/deck_angular_correction.rs) through tools/deck_viewer/ground_riding.hpp and the
// DeckLab free functions (apply_point_forces, apply_limited_displacement,
// apply_angular_displacement, apply_ground_body_torque, total_body_mass) and requires every
// output word to be bit-identical. Compositions run the Rust board.rs update (ordinary.rs
// through it) against ground::steer + ground::update_after_steering with equivalent recording
// mocks. NaN results are treated as equal to any NaN (payload bits are not part of the claim).
// Skips (exit 0) when the trace is absent.
// Usage: skate3_ground_riding_tests TRACE.txt
//        skate3_ground_riding_tests --stock DB.BIG   (Settings::load on the stock db.big)
//        skate3_ground_riding_tests --tu3-wobble DB.BIG STRETCHES.txt   (SpeedWobble 82C0DBE8 against TU3 recordings)
#include "ground_riding.hpp"
#include "skate3/deck_lab.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace {
namespace ref = skate3::viewer::reference;
namespace gr = ref::ground;
using ref::V4;
using skate3::research::BodyWords;
using Queued = skate3::research::DeckLab::QueuedPointForce;

std::uint32_t wd(float v) { return std::bit_cast<std::uint32_t>(v); }
bool nan_word(std::uint32_t w) { return (w & 0x7F800000u) == 0x7F800000u && (w & 0x007FFFFFu) != 0u; }

// ------------------------------------------------------------------ word reader
struct Reader {
    const char* p{};
    const char* e{};
    bool bad{};
    std::uint32_t u() {
        while (p < e && *p == ' ') ++p;
        std::uint32_t v = 0;
        int n = 0;
        while (p < e && n < 8) {
            const char c = *p;
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) break;
            v = (v << 4) | static_cast<std::uint32_t>(d);
            ++p;
            ++n;
        }
        if (n != 8) bad = true;
        return v;
    }
    float f() { return std::bit_cast<float>(u()); }
    std::int32_t i() { return static_cast<std::int32_t>(u()); }
    bool b() { return u() != 0u; }
    V4 v4() {
        V4 o{};
        for (auto& x : o) x = f();
        return o;
    }
    gr::Vec3f vec3f() {
        gr::Vec3f v;
        v.x = f();
        v.y = f();
        v.z = f();
        return v;
    }
    gr::QueuedForce queued() {
        gr::QueuedForce q;
        q.tag = u();
        q.force_world = vec3f();
        q.point_body = vec3f();
        return q;
    }
    template <std::size_t N>
    ref::PointGraph<N> graph() {
        ref::PointGraph<N> g;
        for (auto& x : g.x) x = f();
        for (auto& y : g.y) y = f();
        return g;
    }
    bool done() {
        while (p < e && *p == ' ') ++p;
        return p == e;
    }
};

// ------------------------------------------------------------------ coverage (branch hit counts over the trace inputs / Rust-matching outputs)
std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> g_cov; // name -> {hits, samples}
void cov(const char* name, bool hit) {
    auto& e = g_cov[name];
    ++e.second;
    if (hit) ++e.first;
}
void cov_events(const std::vector<std::uint32_t>& log, const char* prefix) {
    static const char* names[22] = {"", "set_contact_wheel_materials", "contact_response", "update_body_accumulator", "animated", "", "", "", "", "", "",
                                    "collision_force", "apply_vector_82c07000", "apply_angular_displacement_82c075b8", "angle_between", "build_hang_force",
                                    "apply_hang_force", "detect_hung_up_geometry", "request_wipeout", "wheel_catch_displacement",
                                    "apply_wheel_catch_displacement", "pin_to_captured_position"};
    std::uint32_t seen = 0;
    for (std::size_t i = 0; i + 1 < log.size(); i += 2 + log[i + 1]) {
        if (log[i] < 22) seen |= 1u << log[i];
    }
    for (std::uint32_t id = 1; id < 22; ++id) {
        if (names[id][0] == 0) continue;
        cov((std::string(prefix) + " event " + names[id]).c_str(), (seen >> id) & 1u);
    }
}

// ------------------------------------------------------------------ comparison
struct Stat {
    std::string name;
    std::uint64_t cases{}, words{}, mismatches{}, nans{};
};
std::uint64_t g_printed = 0;
struct Check {
    Stat* stat{};
    std::uint64_t case_id{};
    int tick{-1};
    void word(const char* what, long index, std::uint32_t expected, std::uint32_t actual) {
        ++stat->words;
        if (expected == actual) return;
        if (nan_word(expected) && nan_word(actual)) {
            ++stat->nans;
            return;
        }
        ++stat->mismatches;
        if (g_printed++ < 20) {
            std::printf("MISMATCH %s case %llu tick %d %s[%ld]: rust %08X cpp %08X\n", stat->name.c_str(), static_cast<unsigned long long>(case_id),
                        tick, what, index, expected, actual);
        }
    }
    void f(const char* what, Reader& r, float actual) { word(what, -1, r.u(), wd(actual)); }
    void u(const char* what, Reader& r, std::uint32_t actual) { word(what, -1, r.u(), actual); }
    void b(const char* what, Reader& r, bool actual) { word(what, -1, r.u(), actual ? 1u : 0u); }
    void v4(const char* what, Reader& r, const V4& actual) {
        for (long i = 0; i < 4; ++i) word(what, i, r.u(), wd(actual[static_cast<std::size_t>(i)]));
    }
    void v3(const char* what, Reader& r, const V4& actual) {
        for (long i = 0; i < 3; ++i) word(what, i, r.u(), wd(actual[static_cast<std::size_t>(i)]));
    }
    void vec3f(const char* what, Reader& r, const gr::Vec3f& a) {
        word(what, 0, r.u(), wd(a.x));
        word(what, 1, r.u(), wd(a.y));
        word(what, 2, r.u(), wd(a.z));
    }
    void queued(const char* what, Reader& r, const gr::QueuedForce& q) {
        word(what, -2, r.u(), q.tag);
        vec3f(what, r, q.force_world);
        vec3f(what, r, q.point_body);
    }
    void words(const char* what, Reader& r, const std::vector<std::uint32_t>& actual, bool with_length) {
        std::size_t n = actual.size();
        if (with_length) {
            n = r.u();
            word("length", -1, static_cast<std::uint32_t>(n), static_cast<std::uint32_t>(actual.size()));
        }
        for (std::size_t i = 0; i < n; ++i) word(what, static_cast<long>(i), r.u(), i < actual.size() ? actual[i] : 0xDEADBEEFu);
    }
    void queue(Reader& r, const gr::ForceQueue& q) {
        const std::uint32_t n = r.u();
        word("queue count", -1, n, static_cast<std::uint32_t>(q.count));
        for (std::uint32_t i = 0; i < n; ++i) {
            const gr::QueuedForce e = r.queued();
            const gr::QueuedForce& a = i < q.count ? q.entries[i] : gr::QueuedForce{0xDEADBEEFu, {}, {}};
            word("queue tag", i, e.tag, a.tag);
            word("queue force x", i, wd(e.force_world.x), wd(a.force_world.x));
            word("queue force y", i, wd(e.force_world.y), wd(a.force_world.y));
            word("queue force z", i, wd(e.force_world.z), wd(a.force_world.z));
            word("queue point x", i, wd(e.point_body.x), wd(a.point_body.x));
            word("queue point y", i, wd(e.point_body.y), wd(a.point_body.y));
            word("queue point z", i, wd(e.point_body.z), wd(a.point_body.z));
        }
    }
};
gr::ForceQueue read_queue(Reader& r) {
    gr::ForceQueue q;
    const std::uint32_t n = r.u();
    for (std::uint32_t i = 0; i < n && !r.bad && i < 64; ++i) q.append(r.queued());
    return q;
}

// ------------------------------------------------------------------ field visitors
struct Cmp {
    Check& c;
    Reader& r;
    void vec(const char* n, const V4& x) { c.v4(n, r, x); }
    void flt(const char* n, float x) { c.word(n, -1, r.u(), wd(x)); }
    void word(const char* n, std::uint32_t x) { c.word(n, -1, r.u(), x); }
    void flag(const char* n, bool x) { c.word(n, -1, r.u(), x ? 1u : 0u); }
    void i32(const char* n, std::int32_t x) { c.word(n, -1, r.u(), static_cast<std::uint32_t>(x)); }
};
struct Read {
    Reader& r;
    void vec(const char*, V4& x) { x = r.v4(); }
    void flt(const char*, float& x) { x = r.f(); }
    void word(const char*, std::uint32_t& x) { x = r.u(); }
    void flag(const char*, bool& x) { x = r.b(); }
    void i32(const char*, std::int32_t& x) { x = r.i(); }
};
template <class V, class S>
void visit_ground_state(V& v, S& s) {
    v.vec("collision_force_2528", s.collision_force_2528);
    v.vec("collision_point_2544", s.collision_point_2544);
    v.word("word_2560", s.word_2560);
    v.word("word_2564", s.word_2564);
    v.vec("vector_2592", s.vector_2592);
    v.vec("vector_2608", s.vector_2608);
    v.vec("anti_flip_torque_2624", s.anti_flip_torque_2624);
    v.flt("steering_push_scalar_2640", s.steering_push_scalar_2640);
    v.flt("steering_damped_turn_2644", s.steering_damped_turn_2644);
    v.flt("elapsed_2648", s.elapsed_2648);
    v.flt("collision_countdown_2652", s.collision_countdown_2652);
    v.flt("captured_position_x_2656", s.captured_position_x_2656);
    v.flt("captured_position_z_2660", s.captured_position_z_2660);
    v.flt("scalar_2664", s.scalar_2664);
    v.flt("scalar_2668", s.scalar_2668);
    v.flt("straighten_scale_2672", s.straighten_scale_2672);
    v.vec("vector_2688", s.vector_2688);
    v.flt("scalar_2704", s.scalar_2704);
    v.flag("flag_2708", s.flag_2708);
    v.flag("flag_2720", s.flag_2720);
    v.flag("flag_2721", s.flag_2721);
    v.flag("flag_2722", s.flag_2722);
    v.flag("anti_flip_nudge_applied_2723", s.anti_flip_nudge_applied_2723);
    v.flag("human_player_2724", s.human_player_2724);
    v.flag("controls_latched_2725", s.controls_latched_2725);
    v.flag("captured_position_valid_2726", s.captured_position_valid_2726);
    v.flag("pinning_2727", s.pinning_2727);
    v.flag("was_pinning_2728", s.was_pinning_2728);
    v.flag("flag_2729", s.flag_2729);
    v.flag("push_suppressed_2730", s.push_suppressed_2730);
    v.flag("flag_2731", s.flag_2731);
    v.flag("manual_correction_2732", s.manual_correction_2732);
    v.flag("manual_opposition_2733", s.manual_opposition_2733);
    v.i32("hang_detection_frames_2740", s.hang_detection_frames_2740);
    v.i32("hang_force_frames_2744", s.hang_force_frames_2744);
    v.i32("hung_wipeout_frames_2748", s.hung_wipeout_frames_2748);
    v.i32("anti_flip_nudge_frames_2752", s.anti_flip_nudge_frames_2752);
}
template <class V, class S>
void visit_manual_state(V& v, S& s) {
    v.flt("filtered_angle_error", s.filtered_angle_error);
    v.flt("target_angle", s.target_angle);
    v.flt("measured_angle", s.measured_angle);
    v.flt("angular_correction", s.angular_correction);
    v.flt("elapsed", s.elapsed);
}
template <class V, class S>
void visit_speed_state(V& v, S& s) {
    v.flt("target_speed", s.target_speed);
    v.word("flags_1360", s.flags_1360);
}
template <class V, class S>
void visit_truck(V& v, S& s) {
    v.flt("deck_tilt", s.deck_tilt);
    v.flt("targets[0]", s.targets[0]);
    v.flt("targets[1]", s.targets[1]);
    v.flt("activation_time[0]", s.activation_time[0]);
    v.flt("activation_time[1]", s.activation_time[1]);
}
template <class V, class S>
void visit_wobble(V& v, S& s) {
    for (std::size_t i = 0; i < 8; ++i) v.word("wobble.w", s.w[i]);
}
template <class V, class S>
void visit_effect(V& v, S& e) {
    v.vec("angular_displacement", e.angular_displacement);
    v.vec("force_world", e.force_world);
    v.vec("force_point_body", e.force_point_body);
    v.vec("corrective_force_world", e.corrective_force_world);
    v.vec("corrective_point_body", e.corrective_point_body);
    v.flag("correction_active", e.correction_active);
    v.flag("opposing_motion_without_correction", e.opposing_motion_without_correction);
}
gr::PhysicsGroundState read_ground_state(Reader& r) {
    gr::PhysicsGroundState s;
    Read v{r};
    visit_ground_state(v, s);
    return s;
}
void cmp_ground_state(Check& c, Reader& r, const gr::PhysicsGroundState& s) {
    Cmp v{c, r};
    visit_ground_state(v, s);
}
gr::manual::State read_manual_state(Reader& r) {
    gr::manual::State s;
    Read v{r};
    visit_manual_state(v, s);
    return s;
}
void cmp_manual_state(Check& c, Reader& r, const gr::manual::State& s) {
    Cmp v{c, r};
    visit_manual_state(v, s);
}
gr::SpeedModelState read_speed_state(Reader& r) {
    gr::SpeedModelState s;
    Read v{r};
    visit_speed_state(v, s);
    return s;
}
void cmp_speed_state(Check& c, Reader& r, const gr::SpeedModelState& s) {
    Cmp v{c, r};
    visit_speed_state(v, s);
}
ref::TruckSteeringState read_truck(Reader& r) {
    ref::TruckSteeringState s;
    Read v{r};
    visit_truck(v, s);
    return s;
}
void cmp_truck(Check& c, Reader& r, const ref::TruckSteeringState& s) {
    Cmp v{c, r};
    visit_truck(v, s);
}
gr::SpeedWobbleState read_wobble(Reader& r) {
    gr::SpeedWobbleState s;
    Read v{r};
    visit_wobble(v, s);
    return s;
}
void cmp_wobble(Check& c, Reader& r, const gr::SpeedWobbleState& s) {
    Cmp v{c, r};
    visit_wobble(v, s);
}

// ------------------------------------------------------------------ settings / input readers
gr::manual::Settings read_manual_settings(Reader& r) {
    gr::manual::Settings s;
    s.noise_vs_speed = r.graph<8>();
    s.torque_scale_without_contact = r.f();
    s.torque_bleed_without_contact = r.f();
    s.start_torque_scale = r.f();
    s.procedural_noise_scale = r.f();
    s.procedural_noise_frequency = r.f();
    s.powerslide.proportional = r.f();
    s.powerslide.integral = r.f();
    s.powerslide.derivative = r.f();
    s.manual.proportional = r.f();
    s.manual.integral = r.f();
    s.manual.derivative = r.f();
    s.maximum_tilt_degrees = r.f();
    s.maximum_angle_error = r.f();
    s.derivative_limit = r.f();
    s.brake_tilt_degrees = r.f();
    s.animation_noise_scale = r.f();
    return s;
}
gr::manual::Mode read_mode(Reader& r) {
    gr::manual::Mode m;
    m.correction_angular_speed_threshold = r.f();
    m.corrective_force_enabled = r.b();
    return m;
}
gr::manual::Input read_manual_input(Reader& r) {
    gr::manual::Input in;
    in.balance = r.f();
    in.flipped_controls = r.f();
    in.procedural_noise_time = r.f();
    in.absolute_speed = r.f();
    in.animation_noise = r.f();
    in.timestep = r.f();
    in.powersliding = r.b();
    in.braking = r.b();
    in.positive_balance_contact = r.b();
    in.negative_balance_contact = r.b();
    in.reversed_point_selection = r.b();
    in.reference_x = r.v4();
    in.reference_z = r.v4();
    in.deck_z = r.v4();
    in.velocity_frame_z = r.v4();
    in.angular_velocity_world = r.v4();
    in.correction_point_7888 = r.v4();
    in.correction_point_7952 = r.v4();
    return in;
}
gr::HeadingSettings read_heading_settings(Reader& r) {
    gr::HeadingSettings s;
    s.manual_wrong_wheel_scalar = r.f();
    s.manual_damping = r.f();
    s.speed_max = r.f();
    s.heading_strength = r.f();
    s.turn_strength = r.f();
    s.angular_response = r.graph<8>();
    s.manual_response = r.graph<8>();
    s.inclination_response = r.graph<8>();
    s.speed_response = r.graph<8>();
    s.normal_threshold = r.v4();
    return s;
}
gr::HeadingInput read_heading_input(Reader& r) {
    gr::HeadingInput in;
    in.balance = r.f();
    in.manual_turn = r.f();
    in.flags_2472 = r.u();
    in.timestep = r.f();
    in.signed_speed = r.f();
    in.manual_curve_input = r.f();
    in.turn_2712 = r.f();
    in.scalar_2740 = r.f();
    in.velocity = r.v4();
    in.normal = r.v4();
    in.angular_velocity = r.v4();
    for (auto& column : in.transform) column = r.v4();
    return in;
}
gr::SpeedWobbleSettings read_wobble_settings(Reader& r) {
    gr::SpeedWobbleSettings s;
    s.frequency_time = r.graph<8>();
    s.frequency_speed = r.graph<8>();
    s.amplitude_time = r.graph<8>();
    s.amplitude_speed = r.graph<8>();
    s.tightness_threshold = r.f();
    s.time_range = r.f();
    s.speed_range = r.f();
    s.frequency_scale = r.f();
    s.amplitude_scale = r.f();
    s.crouch_threshold = r.f();
    s.height_min = r.f();
    s.height_max = r.f();
    return s;
}
gr::SpeedWobbleInput read_wobble_input(Reader& r) {
    gr::SpeedWobbleInput in;
    in.tilt = r.f();
    in.speed = r.f();
    in.center_of_mass_height = r.f();
    in.truck_tightness = r.f();
    in.activation_threshold = r.f();
    in.amplitude_multiplier = r.f();
    return in;
}
gr::GroundForceSettings read_force_settings(Reader& r) {
    gr::GroundForceSettings s;
    s.range_1220 = r.f();
    s.speed_scale_1224 = r.f();
    s.scale_1228 = r.f();
    s.normal_threshold = r.v4();
    return s;
}
gr::GroundForceInput read_force_input(Reader& r) {
    gr::GroundForceInput in;
    in.argument_1 = r.f();
    in.application_z = r.f();
    in.argument_3 = r.f();
    in.argument_4 = r.f();
    in.balance = r.f();
    in.surface_speed = r.f();
    in.axis_384 = r.v4();
    in.velocity_400 = r.v4();
    in.axis_544 = r.v4();
    return in;
}
gr::SpeedModelSettings read_speed_settings(Reader& r) {
    gr::SpeedModelSettings s;
    s.negative_gain = r.f();
    s.maximum_gravity_acceleration = r.f();
    s.gravity = r.f();
    s.positive_gain = r.f();
    s.coffin_acceleration = r.f();
    s.speed_error_bound = r.f();
    s.surface_friction = r.graph<8>();
    s.manual_acceleration = r.f();
    s.negative_manual_angle_limit = r.f();
    s.manual_angle_limit = r.f();
    s.no_input_delay = r.f();
    s.no_input_friction = r.graph<8>();
    s.manual_friction = r.graph<8>();
    s.override_enabled = r.b();
    s.override_speed = r.f();
    s.normal_threshold = r.v4();
    s.override_direction_threshold = r.v4();
    return s;
}
gr::SpeedModelInput read_speed_input(Reader& r) {
    gr::SpeedModelInput in;
    in.flags_2468 = r.u();
    in.flags_2476 = r.u();
    in.wheel_contact_count = r.i();
    in.frames_2580 = r.i();
    in.timestep = r.f();
    in.signed_speed = r.f();
    in.angle_2652 = r.f();
    in.surface_speed = r.f();
    in.turn_2672 = r.f();
    in.balance = r.f();
    in.elapsed_without_input = r.f();
    in.manual_state_276 = r.f();
    in.vector_160 = r.v4();
    in.vector_352 = r.v4();
    in.velocity_416 = r.v4();
    in.normal_464 = r.v4();
    in.effective_forward = r.v4();
    in.mass = r.f();
    return in;
}
gr::SlideFrictionSettings read_slide_settings(Reader& r) {
    gr::SlideFrictionSettings s;
    s.angle_response = r.graph<16>();
    s.speed_response = r.graph<8>();
    s.time_response = r.graph<16>();
    s.scalar_516 = r.f();
    s.heading_time_limit = r.f();
    s.friction = r.f();
    return s;
}
gr::SlideFrictionInput read_slide_input(Reader& r) {
    gr::SlideFrictionInput in;
    in.heading_time = r.f();
    in.normal = r.v4();
    in.velocity = r.v4();
    in.side_axis = r.v4();
    in.surface_speed = r.f();
    in.scalar_2764 = r.f();
    return in;
}
gr::PumpForceInput read_pump_input(Reader& r) {
    gr::PumpForceInput in;
    in.flags_2476 = r.u();
    in.mode_multiplier = r.f();
    in.pumping_scalar = r.f();
    in.input_scalar_2660 = r.f();
    in.timestep = r.f();
    in.direction_432 = r.v4();
    in.normal_threshold = r.v4();
    return in;
}
gr::StraightenSettings read_straighten_settings(Reader& r) {
    gr::StraightenSettings s;
    s.time_response = r.graph<16>();
    s.opposite_turn_limit = r.f();
    s.time_scalar = r.f();
    s.heading_time_limit = r.f();
    s.strength = r.f();
    return s;
}
gr::StraightenInput read_straighten_input(Reader& r) {
    gr::StraightenInput in;
    in.heading_time = r.f();
    in.scalar_2764 = r.f();
    in.turn = r.f();
    in.forward = r.v4();
    in.velocity = r.v4();
    in.normal = r.v4();
    return in;
}
gr::AntiFlipSettings read_anti_flip_settings(Reader& r) {
    gr::AntiFlipSettings s;
    s.axis_96_response = r.graph<8>();
    s.axis_64_response = r.graph<8>();
    s.normal_threshold = r.v4();
    return s;
}
gr::AntiFlipInput read_anti_flip_input(Reader& r) {
    gr::AntiFlipInput in;
    in.flags_2468 = r.u();
    in.balance = r.f();
    in.axis_96 = r.v4();
    in.axis_64 = r.v4();
    in.projection_axis_544 = r.v4();
    return in;
}
gr::BrakeSettings read_brake_settings(Reader& r) {
    gr::BrakeSettings s;
    s.input_force = r.f();
    s.override_force = r.f();
    s.minimum_speed = r.f();
    return s;
}
gr::BrakeInput read_brake_input(Reader& r) {
    gr::BrakeInput in;
    in.flags_2468 = r.u();
    in.input_2728 = r.f();
    in.signed_speed = r.f();
    in.absolute_body_speed = r.f();
    in.surface_factor = r.f();
    in.direction = r.vec3f();
    return in;
}
gr::LinearDragSettings read_drag_settings(Reader& r) {
    gr::LinearDragSettings s;
    s.brake_speed = r.f();
    s.balance_speed = r.f();
    s.comparison_threshold = r.f();
    s.balance_drag = r.f();
    return s;
}
gr::LinearDragInput read_drag_input(Reader& r) {
    gr::LinearDragInput in;
    in.flags_2468 = r.u();
    in.absolute_body_speed = r.f();
    in.balance_2720 = r.f();
    in.scalar_2724 = r.f();
    in.comparison_scalar = r.f();
    return in;
}
gr::PushLimitsG read_push_limits(Reader& r) {
    gr::PushLimitsG l;
    l.maximum_pushable_speed = r.f();
    l.low_speed_change = r.f();
    l.high_speed_change = r.f();
    return l;
}
gr::PushInput read_push_input(Reader& r) {
    gr::PushInput in;
    in.flags_2468 = r.u();
    in.flags_2472 = r.u();
    in.target_speed = r.f();
    in.current_speed = r.f();
    in.absolute_body_speed = r.f();
    in.scale = r.f();
    in.delta_seconds = r.f();
    in.direction = r.vec3f();
    return in;
}
void cmp_push_accel(Check& c, Reader& r, const gr::PushAcceleration& a) {
    c.vec3f("push.vector", r, a.vector);
    c.vec3f("push.local_point", r, a.local_point);
    c.b("push.suppressed", r, a.suppressed);
}
gr::PropulsionSettings read_propulsion_settings(Reader& r) {
    gr::PropulsionSettings s;
    s.braking = read_brake_settings(r);
    s.maximum_pushable_speed = r.f();
    s.mode_speed_changes[0] = r.f();
    s.mode_speed_changes[1] = r.f();
    return s;
}
gr::PropulsionInput read_propulsion_input(Reader& r) {
    gr::PropulsionInput in;
    in.flags_2468 = r.u();
    in.flags_2472 = r.u();
    in.target_speed = r.f();
    in.signed_speed = r.f();
    in.absolute_body_speed = r.f();
    in.scalar_2660 = r.f();
    in.timestep = r.f();
    in.brake_input = r.f();
    in.push_direction = r.vec3f();
    in.brake_direction = r.vec3f();
    in.surface_braking_factor = r.f();
    return in;
}
ref::SteeringSettings read_steering_settings(Reader& r) {
    ref::SteeringSettings s;
    s.hard_turn_increase = r.f();
    s.damping = r.f();
    s.speed_graph_max_speed = r.f();
    s.push_scalar_increment = r.f();
    s.push_scalar_decrement = r.f();
    s.push_scalar_min = r.f();
    s.manual_scalar = r.f();
    s.general_scalar = r.f();
    s.tight_trucks_scalar = r.f();
    s.speed_graph = r.graph<8>();
    s.input_graph = r.graph<8>();
    s.tilt_blending = r.f();
    return s;
}
ref::SteeringInput read_steering_input(Reader& r) {
    ref::SteeringInput in;
    in.turn = r.f();
    in.hard_turn = r.f();
    in.absolute_body_speed = r.f();
    in.flipped_controls_scalar = r.f();
    in.balance = r.f();
    in.truck_tightness = r.f();
    in.pushing = r.b();
    return in;
}
gr::AntiFlipNudgeInput read_nudge_input(Reader& r) {
    gr::AntiFlipNudgeInput in;
    in.deck_speed_2652 = r.f();
    in.deck_axis_96 = r.v4();
    return in;
}
gr::HangUpInput read_hang_input(Reader& r) {
    gr::HangUpInput in;
    in.flags_1516 = r.u();
    in.deck_speed_2652 = r.f();
    in.scalar_84 = r.f();
    in.geometry_axis_dot_positive = r.b();
    return in;
}
gr::HalfpipeWheelCatchInput read_halfpipe_input(Reader& r) {
    gr::HalfpipeWheelCatchInput in;
    in.flags_1516 = r.u();
    in.deck_speed_2652 = r.f();
    in.deck_x_axis_y = r.f();
    in.deck_y_axis_y = r.f();
    in.signed_deck_distance = r.f();
    return in;
}
gr::PinningInput read_pinning_input(Reader& r) {
    gr::PinningInput in;
    in.flags_2488 = r.u();
    in.frames_since_teleport_2584 = r.i();
    in.flags_2472 = r.u();
    return in;
}
gr::GroundContactFrame read_contact_frame(Reader& r) {
    gr::GroundContactFrame f;
    f.vector_8032 = r.v4();
    f.vector_8048 = r.v4();
    f.vector_8064 = r.v4();
    f.word_8080 = r.u();
    f.flag_8084 = r.b();
    f.scalar_2752 = r.f();
    f.scalar_2756 = r.f();
    return f;
}
gr::GroundForceFrame read_force_frame(Reader& r) {
    gr::GroundForceFrame f;
    f.argument_1_2752 = r.f();
    f.processed_2776 = r.f();
    f.processed_2780 = r.f();
    f.previous_state_scalar_56 = r.f();
    f.ground_scalar_1216 = r.f();
    f.ground_scalar_1232 = r.f();
    f.ground_scalar_1236 = r.f();
    f.ground_scalar_1240 = r.f();
    f.balance_2720 = r.f();
    f.surface_speed_2656 = r.f();
    f.axis_384 = r.v4();
    f.velocity_400 = r.v4();
    f.axis_544 = r.v4();
    return f;
}

// ------------------------------------------------------------------ recording mock (the C++ twin of mock.rs)
struct Mock {
    std::vector<std::uint32_t> log;
    float com{};
    gr::GroundContactResponse contact;
    std::optional<gr::CollisionForceResponse> collision;
    V4 hang_force{}, wheel_catch{};
    bool hung{};
    float drag_coefficient{};
    void ev(std::uint32_t id, std::initializer_list<std::uint32_t> args) {
        log.push_back(id);
        log.push_back(static_cast<std::uint32_t>(args.size()));
        log.insert(log.end(), args.begin(), args.end());
    }
    static void push4(std::vector<std::uint32_t>& out, const V4& v) {
        for (float x : v) out.push_back(wd(x));
    }
    void ev_vec(std::uint32_t id, const V4& v) { ev(id, {wd(v[0]), wd(v[1]), wd(v[2]), wd(v[3])}); }
    // ---- services named as in the update_after_steering comment
    void set_contact_wheel_materials() { ev(1, {}); }
    gr::GroundContactResponse contact_response(const gr::GroundContactFrame& f, const V4& previous) {
        std::vector<std::uint32_t> args;
        push4(args, f.vector_8032);
        push4(args, f.vector_8048);
        push4(args, f.vector_8064);
        args.push_back(f.word_8080);
        args.push_back(f.flag_8084 ? 1u : 0u);
        args.push_back(wd(f.scalar_2752));
        args.push_back(wd(f.scalar_2756));
        push4(args, previous);
        log.push_back(2);
        log.push_back(static_cast<std::uint32_t>(args.size()));
        log.insert(log.end(), args.begin(), args.end());
        return contact;
    }
    void update_body_accumulator() { ev(3, {}); }
    void animated(const V4& v) {
        ev_vec(4, v);
        drag_coefficient = 0.f * ref::bits(0x426FFFFFu); // inertias.set_linear_drag(0) in the Rust animated branch
    }
    std::optional<gr::CollisionForceResponse> collision_force(const V4& v) {
        ev_vec(11, v);
        return collision;
    }
    void apply_vector_82c07000(const V4& v) { ev_vec(12, v); }
    void apply_angular_displacement_82c075b8(const V4& v) { ev_vec(13, v); }
    float angle_between(const V4& a, const V4& b, const V4& axis) {
        const float result = ref::signed_angle(a, b, axis);
        std::vector<std::uint32_t> args;
        push4(args, a);
        push4(args, b);
        push4(args, axis);
        args.push_back(wd(result));
        log.push_back(14);
        log.push_back(static_cast<std::uint32_t>(args.size()));
        log.insert(log.end(), args.begin(), args.end());
        return result;
    }
    void set_linear_drag(float drag) { drag_coefficient = drag * ref::bits(0x426FFFFFu); }
    V4 build_hang_force() {
        ev(15, {});
        return hang_force;
    }
    void apply_hang_force(const V4& v) { ev_vec(16, v); }
    bool detect_hung_up_geometry() {
        ev(17, {hung ? 1u : 0u});
        return hung;
    }
    void request_wipeout() { ev(18, {}); }
    V4 wheel_catch_displacement() {
        ev(19, {});
        return wheel_catch;
    }
    void apply_wheel_catch_displacement(const V4& v) { ev_vec(20, v); }
    void pin_to_captured_position(float x, float z) { ev(21, {wd(x), wd(z)}); }
};

// ------------------------------------------------------------------ sweep handlers
using Handler = void (*)(Check&, Reader&);

void h_norm(Check& c, Reader& r) {
    const float x = r.f();
    const std::uint32_t status = r.u();
    std::uint32_t actual_status = 0, actual_value = 0;
    try {
        actual_value = wd(gr::manual::normalize(x));
    } catch (const std::runtime_error&) {
        actual_status = 1;
    }
    c.word("status", -1, status, actual_status);
    c.u("value", r, actual_value);
    cov("NORM error (nonfinite / out of int range)", status != 0);
    cov("NORM wrapped (|x| outside [-pi, pi))", status == 0 && !(x >= -3.14159274f && x < 3.14159274f));
}
void h_mc(Check& c, Reader& r) {
    const auto s = read_manual_settings(r);
    const auto mode = read_mode(r);
    auto st = read_manual_state(r);
    for (int t = 0; t < 6; ++t) {
        c.tick = t;
        const auto in = read_manual_input(r);
        gr::manual::Effect e;
        try {
            e = gr::manual::calculate(st, s, mode, in, [](const V4& a, const V4& b, const V4& axis) { return ref::signed_angle(a, b, axis); });
        } catch (const std::runtime_error&) {
            c.word("exception", -1, 0, 1);
        }
        Cmp v{c, r};
        visit_effect(v, e);
        visit_manual_state(v, st);
        cov("MC balance == 0 (state reset)", in.balance == 0.f);
        cov("MC braking", in.braking);
        cov("MC powersliding", in.powersliding);
        cov("MC corrective_force_enabled", mode.corrective_force_enabled);
        cov("MC correction_active", e.correction_active);
        cov("MC opposing_motion_without_correction", e.opposing_motion_without_correction);
        cov("MC wrong contact output scale", in.balance != 0.f && ((!in.positive_balance_contact && in.balance > 0.f) || (!in.negative_balance_contact && in.balance < 0.f)));
        cov("MC first tick of controller (elapsed == dt after the call)", in.balance != 0.f && st.elapsed == in.timestep);
    }
}
void h_me(Check& c, Reader& r) {
    auto st = read_manual_state(r);
    const std::uint32_t prev = r.u();
    const float scale = r.f();
    const bool cont = st.enter_ground(prev, scale);
    cmp_manual_state(c, r, st);
    c.b("continuation", r, cont);
    cov("ME previous category 100 (keep, scale)", !cont);
}
struct CppBodies {
    std::array<V4, 7> v{};
    V4 linear_velocity(std::size_t part) { return v[part]; }
    void set_linear_velocity(std::size_t part, const V4& x) { v[part] = x; }
};
void h_rv(Check& c, Reader& r) {
    const float balance = r.f();
    const V4 normal = r.v4();
    const std::uint32_t f2468 = r.u(), f2472 = r.u();
    CppBodies bodies;
    for (auto& b : bodies.v) b = r.v4();
    gr::manual::remove_velocity_into_ground(balance, normal, f2468, f2472, bodies);
    for (const auto& b : bodies.v) c.v4("body velocity", r, b);
    cov("RV balance != 0", balance != 0.f);
    cov("RV contact groups both set", (f2472 & (3u << 26)) == (3u << 26));
}
void h_hd(Check& c, Reader& r) {
    const auto s = read_heading_settings(r);
    float previous = r.f();
    for (int t = 0; t < 4; ++t) {
        c.tick = t;
        const auto in = read_heading_input(r);
        const V4 out = gr::heading_torque(s, in, previous);
        c.v4("torque", r, out);
        c.f("previous", r, previous);
        cov("HD manual branch", in.balance != 0.f && in.manual_turn != 0.f);
        cov("HD non-manual torque nonzero", !(in.balance != 0.f && in.manual_turn != 0.f) && (out[0] != 0.f || out[1] != 0.f || out[2] != 0.f));
    }
}
void h_sw(Check& c, Reader& r) {
    const auto s = read_wobble_settings(r);
    auto st = read_wobble(r);
    for (int t = 0; t < 10; ++t) {
        c.tick = t;
        const auto in = read_wobble_input(r);
        const bool was_active = st.active();
        const float out = gr::speed_wobble(st, s, in);
        c.f("result", r, out);
        cmp_wobble(c, r, st);
        cov("SW active before the call", was_active);
        cov("SW active after the call", st.active());
        cov("SW activated this call", !was_active && st.active());
        cov("SW deactivated this call", was_active && !st.active());
    }
}
void h_gf(Check& c, Reader& r) {
    const auto s = read_force_settings(r);
    const auto in = read_force_input(r);
    const auto out = gr::ground_force(s, in);
    for (std::size_t i = 0; i < 8; ++i) c.word("force", static_cast<long>(i), r.u(), wd(out[i]));
}
void h_sm(Check& c, Reader& r) {
    const auto s = read_speed_settings(r);
    auto st = read_speed_state(r);
    for (int t = 0; t < 8; ++t) {
        c.tick = t;
        const auto in = read_speed_input(r);
        cov("SM reset flag (bit31) set on entry", (st.flags_1360 & 0x80000000u) != 0u);
        cov("SM frames_2580 < 30 (manual acceleration)", in.frames_2580 < 30);
        cov("SM override path", s.override_enabled && (in.flags_2476 & 0x00400000u) != 0u && in.normal_464[1] > 0.65f);
        cov("SM force enabled", (in.flags_2468 & 0x62010000u) == 0u && (in.flags_2476 & 0x08000000u) == 0u && in.wheel_contact_count >= 2);
        cov("SM coffin (flags_2476 bit 30)", (in.flags_2476 & 0x40000000u) != 0u);
        cov("SM no-input friction", in.elapsed_without_input > s.no_input_delay);
        const auto out = gr::speed_model(st, s, in);
        for (std::size_t i = 0; i < 8; ++i) c.word("force", static_cast<long>(i), r.u(), wd(out[i]));
        cmp_speed_state(c, r, st);
    }
}
void h_sf(Check& c, Reader& r) {
    const auto s = read_slide_settings(r);
    const auto in = read_slide_input(r);
    const auto out = gr::slide_friction(s, in);
    for (std::size_t i = 0; i < 8; ++i) c.word("force", static_cast<long>(i), r.u(), wd(out[i]));
}
void h_pf(Check& c, Reader& r) {
    const auto in = read_pump_input(r);
    const auto out = gr::pump_force(in);
    for (std::size_t i = 0; i < 8; ++i) c.word("force", static_cast<long>(i), r.u(), wd(out[i]));
}
void h_sg(Check& c, Reader& r) {
    const auto s = read_straighten_settings(r);
    const auto in = read_straighten_input(r);
    c.v4("torque", r, gr::straighten(s, in));
}
void h_af(Check& c, Reader& r) {
    const auto s = read_anti_flip_settings(r);
    const auto in = read_anti_flip_input(r);
    c.v4("torque", r, gr::anti_flip(s, in));
}
void h_br(Check& c, Reader& r) {
    const auto s = read_brake_settings(r);
    const auto in = read_brake_input(r);
    c.queued("braking", r, gr::braking(in, s));
}
void h_ld(Check& c, Reader& r) {
    const auto s = read_drag_settings(r);
    const auto in = read_drag_input(r);
    c.f("drag", r, gr::linear_drag(in, s));
}
void h_pu(Check& c, Reader& r) {
    const auto l = read_push_limits(r);
    const auto in = read_push_input(r);
    cmp_push_accel(c, r, gr::push_acceleration(in, l));
}
void h_pr(Check& c, Reader& r) {
    const auto s = read_propulsion_settings(r);
    const auto in = read_propulsion_input(r);
    (void)r.u(); // the previous suppressed byte is overwritten by the calculation
    gr::manual::Effect effect;
    effect.correction_active = r.b();
    effect.corrective_force_world = r.v4();
    effect.corrective_point_body = r.v4();
    gr::ForceQueue queue = read_queue(r);
    bool suppressed = false;
    const gr::Propulsion p = gr::propulsion(in, s, suppressed);
    c.queued("braking", r, p.braking);
    cmp_push_accel(c, r, p.push);
    c.u("suppressed", r, suppressed ? 1u : 0u);
    const std::size_t before = queue.count;
    gr::submit(p, effect, queue);
    c.queue(r, queue);
    cov("PR manual correction submission", effect.correction_active);
    cov("PR braking + push submission", !effect.correction_active);
    cov("PR push suppressed", suppressed);
    cov("PR push requested (flags_2468 bit 25)", (in.flags_2468 & 0x02000000u) != 0u);
    cov("PR submission dropped by a full queue", queue.count == before);
    cov("PR queue ends full", queue.count == 21);
}
void h_an(Check& c, Reader& r) {
    auto st = read_ground_state(r);
    const auto in = read_nudge_input(r);
    gr::ForceQueue queue = read_queue(r);
    const std::size_t before = queue.count;
    gr::update_anti_flip_nudge(st, in, queue);
    cmp_ground_state(c, r, st);
    c.queue(r, queue);
    cov("AN nudge applied flag", st.anti_flip_nudge_applied_2723);
    cov("AN force appended", queue.count != before);
    cov("AN applied but queue full", st.anti_flip_nudge_applied_2723 && queue.count == before);
}
void h_hu(Check& c, Reader& r) {
    auto st = read_ground_state(r);
    for (int t = 0; t < 6; ++t) {
        c.tick = t;
        const auto in = read_hang_input(r);
        Mock mock;
        mock.hang_force = r.v4();
        mock.hung = r.b();
        gr::manage_hang_ups(st, in, mock);
        cmp_ground_state(c, r, st);
        c.words("event", r, mock.log, true);
        cov_events(mock.log, "HU");
        cov("HU hang_force_frames > 0 after the call", st.hang_force_frames_2744 > 0);
    }
}
void h_hw(Check& c, Reader& r) {
    const auto in = read_halfpipe_input(r);
    Mock mock;
    mock.wheel_catch = r.v4();
    const bool applied = gr::manage_halfpipe_wheel_catches(in, mock);
    c.b("applied", r, applied);
    c.words("event", r, mock.log, true);
    cov("HW wheel catch applied", applied);
}
void h_pn(Check& c, Reader& r) {
    auto st = read_ground_state(r);
    for (int t = 0; t < 4; ++t) {
        c.tick = t;
        const auto in = read_pinning_input(r);
        Mock mock;
        gr::consider_pinning(st, in, mock);
        cmp_ground_state(c, r, st);
        c.words("event", r, mock.log, true);
        cov_events(mock.log, "PN");
        cov("PN pinning flag after", st.pinning_2727);
    }
}
void h_gm(Check& c, Reader& r) {
    {
        const V4 position = r.v4();
        const float cx = r.f(), cz = r.f(), dt = r.f();
        c.v4("pinning_velocity", r, gr::pinning_velocity(position, cx, cz, dt));
    }
    {
        const V4 dy = r.v4(), dz = r.v4();
        c.v4("wheel_catch_displacement", r, gr::wheel_catch_displacement(dy, dz));
    }
    {
        const V4 force = r.v4(), velocity = r.v4();
        c.f("collision_force_projection", r, gr::collision_force_projection(force, velocity));
    }
    {
        const V4 v = r.v4();
        const float squared = r.f(), magnitude = r.f();
        c.v4("scale_to_magnitude", r, gr::scale_to_magnitude(v, squared, magnitude));
    }
}
void h_mo(Check& c, Reader& r) {
    {
        const V4 normal = r.v4(), angular = r.v4();
        c.v3("entry_angular_velocity", r, gr::entry_angular_velocity(normal, angular));
    }
    {
        const V4 velocity = r.v4(), normal = r.v4(), forward = r.v4();
        c.f("entry_target_speed", r, gr::entry_target_speed(velocity, normal, forward));
    }
    {
        const gr::ForceQueue queue = read_queue(r);
        const float mass = r.f(), dt = r.f();
        const V4 normal = r.v4();
        const bool pushing = r.b(), manual = r.b();
        const auto out = gr::future_deck_displacement(queue, mass, dt, normal, pushing, manual);
        cov("MO future displacement present", out.has_value());
        cov("MO future queue full", queue.count == 21);
        c.b("future.has_value", r, out.has_value());
        c.v3("future.displacement", r, out ? *out : V4{});
    }
}
void h_da(Check& c, Reader& r) {
    auto s = read_ground_state(r);
    const gr::PhysicsGroundState original = s;
    s.begin_entry();
    cmp_ground_state(c, r, s);
    s.finish_entry(r.u());
    cmp_ground_state(c, r, s);
    const std::int32_t contacts = r.i();
    const V4 position = r.v4();
    const bool signal = s.begin_update_at(contacts, position);
    c.b("skeleton flag 16505", r, signal);
    cmp_ground_state(c, r, s);
    s.finish_update(r.f());
    cmp_ground_state(c, r, s);
    {
        gr::PhysicsGroundState s2 = original;
        const std::int32_t contacts2 = r.i();
        const V4 position2 = r.v4();
        const bool signal2 = s2.begin_update_at(contacts2, position2);
        c.b("skeleton flag 16505 (untouched state)", r, signal2);
        cov("DA skeleton flag 16505 (untouched state)", signal2);
        cmp_ground_state(c, r, s2);
    }
}
void h_fo(Check& c, Reader& r) {
    const auto st = read_ground_state(r);
    const float speed = r.f(), scalar = r.f();
    std::array<float, 2> terms{};
    terms[0] = r.f();
    terms[1] = r.f();
    const gr::GroundOutput o = gr::fill_output(st, speed, scalar, terms);
    c.b("is_push_accelerating", r, o.is_push_accelerating);
    c.b("is_at_pushable_speed", r, o.is_at_pushable_speed);
    c.b("wall_ride_exit", r, o.wall_ride_exit);
    c.b("anti_flip_nudge_present", r, o.anti_flip_nudge_present);
    c.b("is_pinning", r, o.is_pinning);
    c.v4("anti_flip_torque", r, o.anti_flip_torque);
    c.f("time_to_skitch", r, o.time_to_skitch);
    c.f("skitch_spline_height", r, o.skitch_spline_height);
    c.f("processed_scalar_2720", r, o.processed_scalar_2720);
    c.b("flag_84", r, o.flag_84);
    c.b("manual_correction_78 value", r, o.manual_correction_78);
    c.b("manual_correction_78 present", r, o.manual_correction_78);
    c.b("is_grabbing_object", r, o.is_grabbing_object);
    c.b("manual_opposition_168", r, o.manual_opposition_168);
    c.b("push_suppressed_596", r, o.push_suppressed_596);
}
void h_ct(Check& c, Reader& r) {
    const auto s = read_steering_settings(r);
    const auto in = read_steering_input(r);
    float push = r.f(), damped = r.f();
    const std::uint32_t which = r.u();
    const float tilt = ref::calculate_tilt(s, in, (which & 1u) != 0u ? &push : nullptr, (which & 2u) != 0u ? &damped : nullptr);
    c.f("tilt", r, tilt);
    c.f("push_scalar", r, push);
    c.f("damped_turn", r, damped);
}
void h_tu(Check& c, Reader& r) {
    auto t = read_truck(r);
    for (int k = 0; k < 6; ++k) {
        c.tick = k;
        const float target = r.f(), blend = r.f();
        const std::uint32_t f2468 = r.u(), f2472 = r.u();
        t.update(target, blend, f2468, f2472);
        cmp_truck(c, r, t);
    }
}
void h_sr(Check& c, Reader& r) {
    gr::Settings s;
    s.steering = read_steering_settings(r);
    s.wobble = read_wobble_settings(r);
    s.wobble_activation = r.f();
    s.wobble_amplitude = r.f();
    float push = r.f(), damped = r.f();
    auto wobble = read_wobble(r);
    auto trucks = read_truck(r);
    for (int k = 0; k < 6; ++k) {
        c.tick = k;
        const auto steering = read_steering_input(r);
        const auto wobble_in = read_wobble_input(r);
        const std::uint32_t f2468 = r.u(), f2472 = r.u();
        const float wobbled = gr::steer(s, steering, wobble_in, push, damped, wobble, trucks, f2468, f2472);
        cov("SR wobble active after steer", wobble.active());
        c.f("wobbled tilt", r, wobbled);
        c.f("push_scalar_2640", r, push);
        c.f("damped_turn_2644", r, damped);
        cmp_wobble(c, r, wobble);
        cmp_truck(c, r, trucks);
    }
}

// ---- deck lab free functions
BodyWords read_body(Reader& r) {
    BodyWords w{};
    for (auto& x : w) x = r.u();
    return w;
}
void cmp_body(Check& c, Reader& r, const BodyWords& w) {
    for (std::size_t i = 0; i < w.size(); ++i) c.word("body word", static_cast<long>(i), r.u(), w[i]);
}
skate3::Vec3 read_vec3(Reader& r) {
    skate3::Vec3 v;
    v.x = r.f();
    v.y = r.f();
    v.z = r.f();
    return v;
}
void h_la(Check& c, Reader& r) {
    BodyWords body = read_body(r);
    skate3::research::apply_limited_displacement(body, read_vec3(r));
    cmp_body(c, r, body);
}
void h_ad(Check& c, Reader& r) {
    BodyWords body = read_body(r);
    skate3::research::apply_angular_displacement(body, read_vec3(r));
    cmp_body(c, r, body);
}
void h_gt(Check& c, Reader& r) {
    BodyWords body = read_body(r);
    skate3::research::apply_ground_body_torque(body);
    cmp_body(c, r, body);
}
void h_fq(Check& c, Reader& r) {
    BodyWords body = read_body(r);
    const float y_offset = r.f();
    const std::uint32_t n = r.u();
    std::vector<Queued> records;
    for (std::uint32_t i = 0; i < n && !r.bad && i < 64; ++i) {
        Queued q;
        q.tag = r.u();
        q.force_world = read_vec3(r);
        q.point_body = read_vec3(r);
        records.push_back(q);
    }
    skate3::research::apply_point_forces(body, std::bit_cast<float>(body[31]), records, y_offset);
    cmp_body(c, r, body);
}
void h_tm(Check& c, Reader& r) {
    const std::uint32_t n = r.u();
    std::vector<float> inverse;
    for (std::uint32_t i = 0; i < n && !r.bad && i < 64; ++i) inverse.push_back(r.f());
    c.f("total_body_mass", r, skate3::research::total_body_mass(inverse));
}

// ---- composition
gr::Settings g_bundle;
void h_cs(Check&, Reader& r) {
    gr::Settings s;
    s.steering = read_steering_settings(r);
    s.wobble = read_wobble_settings(r);
    s.propulsion = read_propulsion_settings(r);
    s.force = read_force_settings(r);
    s.speed = read_speed_settings(r);
    s.slide = read_slide_settings(r);
    s.straighten_ = read_straighten_settings(r);
    s.heading = read_heading_settings(r);
    s.anti_flip_ = read_anti_flip_settings(r);
    s.manual_ = read_manual_settings(r);
    s.manual_mode = read_mode(r);
    s.drag = read_drag_settings(r);
    s.collision_duration = r.f();
    s.collision_scale = r.f();
    s.contact_force_time = r.f();
    s.speed_model_reset_force_squared = r.f();
    s.wobble_activation = r.f();
    s.wobble_amplitude = r.f();
    g_bundle = s;
}
void h_cb(Check& c, Reader& r) {
    const gr::Settings& s = g_bundle;
    gr::PhysicsGroundState st = read_ground_state(r);
    gr::manual::State manual = read_manual_state(r);
    gr::SpeedModelState speed_state = read_speed_state(r);
    gr::SpeedWobbleState wobble = read_wobble(r);
    ref::TruckSteeringState trucks = read_truck(r);
    float heading_previous = r.f();
    for (int t = 0; t < 4; ++t) {
        c.tick = t;
        Mock mock;
        mock.com = r.f();
        mock.contact.active_2731 = r.b();
        mock.contact.tag_16_force = r.queued();
        mock.contact.vector_2688 = r.v4();
        mock.contact.scalar_2704 = r.f();
        mock.contact.animated_board_2708 = r.b();
        {
            const bool present = r.b();
            gr::CollisionForceResponse resp;
            resp.force_2528 = r.v4();
            resp.point_2544 = r.v4();
            resp.vector_2592 = r.v4();
            if (present) mock.collision = resp;
        }
        mock.hang_force = r.v4();
        mock.hung = r.b();
        mock.wheel_catch = r.v4();
        mock.drag_coefficient = r.f();
        gr::ForceQueue queue = read_queue(r);
        const std::uint32_t f2468 = r.u(), f2472 = r.u();
        const ref::SteeringInput steering = read_steering_input(r);
        gr::SpeedWobbleInput wobble_in;
        wobble_in.speed = r.f();
        wobble_in.truck_tightness = r.f();
        wobble_in.center_of_mass_height = mock.com;
        gr::BoardInput in;
        in.contact = read_contact_frame(r);
        in.ground_vector_1216 = r.v4();
        in.propulsion = read_propulsion_input(r);
        in.ground_force_ = read_force_frame(r);
        in.speed_model_ = read_speed_input(r);
        in.slide_friction_ = read_slide_input(r);
        in.pump_force_ = read_pump_input(r);
        in.straighten_ = read_straighten_input(r);
        in.heading = read_heading_input(r);
        in.anti_flip_ = read_anti_flip_input(r);
        in.manual_ = read_manual_input(r);
        in.ground_drag = read_drag_input(r);
        in.contact_time_2756 = r.f();
        in.trajectory_state_1776_bits = r.u();
        in.anti_flip_nudge = read_nudge_input(r);
        in.hang_up = read_hang_input(r);
        in.halfpipe_wheel_catch = read_halfpipe_input(r);
        in.pinning = read_pinning_input(r);

        gr::BoardResult res;
        try {
            gr::steer(s, steering, wobble_in, st.steering_push_scalar_2640, st.steering_damped_turn_2644, wobble, trucks, f2468, f2472);
            gr::Components comps{speed_state, manual, heading_previous, queue};
            res = gr::update_after_steering(st, comps, s, in, mock);
        } catch (const std::runtime_error&) {
            c.word("exception", -1, 0, 1);
        }

        cov("CB outcome animated", res.outcome == gr::Outcome::animated);
        cov("CB outcome collision", res.outcome == gr::Outcome::collision);
        cov("CB outcome ordinary", res.outcome == gr::Outcome::ordinary);
        cov("CB collision tag 15 dropped (full queue)", res.outcome == gr::Outcome::collision && !res.tag_15_queued);
        cov("CB collision flag_2722 (projection < -0.75)", res.outcome == gr::Outcome::collision && st.flag_2722);
        cov("CB ordinary manual correction (tag 7)", res.outcome == gr::Outcome::ordinary && res.manual_correction);
        cov("CB ordinary terminal force dropped (full queue)", res.outcome == gr::Outcome::ordinary && !res.terminal_force_queued);
        cov("CB ordinary speed model reset", res.outcome == gr::Outcome::ordinary && res.speed_model_reset);
        cov("CB ordinary push suppressed", res.outcome == gr::Outcome::ordinary && st.push_suppressed_2730);
        cov("CB ordinary push accelerating (flag_2721)", res.outcome == gr::Outcome::ordinary && st.flag_2721);
        cov("CB ordinary nudge applied", res.outcome == gr::Outcome::ordinary && st.anti_flip_nudge_applied_2723);
        cov("CB ordinary pinning", res.outcome == gr::Outcome::ordinary && st.pinning_2727);
        cov("CB ordinary manual opposition", res.outcome == gr::Outcome::ordinary && st.manual_opposition_2733);
        cov("CB ordinary collision countdown running", res.outcome == gr::Outcome::ordinary && st.collision_countdown_2652 > 0.f);
        cov("CB ordinary drag nonzero", res.outcome == gr::Outcome::ordinary && res.drag != 0.f);
        cov("CB speed model flags_1360 bit31 after", (speed_state.flags_1360 & 0x80000000u) != 0u);
        cov("CB wobble active after", wobble.active());
        cov_events(mock.log, "CB");
        c.u("outcome", r, static_cast<std::uint32_t>(res.outcome));
        c.b("tag_15_queued", r, res.tag_15_queued);
        c.b("manual_correction", r, res.manual_correction);
        c.u("terminal_force_tag", r, res.terminal_force_tag);
        c.b("terminal_force_queued", r, res.terminal_force_queued);
        c.b("speed_model_reset", r, res.speed_model_reset);
        for (int part = 0; part < 7; ++part) c.f("part linear drag", r, mock.drag_coefficient);
        c.words("event", r, mock.log, true);
        c.queue(r, queue);
        cmp_ground_state(c, r, st);
        cmp_manual_state(c, r, manual);
        cmp_speed_state(c, r, speed_state);
        cmp_wobble(c, r, wobble);
        cmp_truck(c, r, trucks);
        c.f("heading_previous", r, heading_previous);
    }
}

struct Entry {
    const char* tag;
    const char* what;
    Handler handler;
};
const Entry kEntries[] = {
    {"NORM", "manual angle normalize", h_norm},
    {"MC", "manual controller calculate (6-tick sequences)", h_mc},
    {"ME", "manual state enter_ground", h_me},
    {"RV", "manual_entry remove_velocity_into_ground", h_rv},
    {"HD", "heading calculate", h_hd},
    {"SW", "speed wobble calculate", h_sw},
    {"GF", "ground force calculate", h_gf},
    {"SM", "speed model update", h_sm},
    {"SF", "slide friction", h_sf},
    {"PF", "pump force", h_pf},
    {"SG", "straighten", h_sg},
    {"AF", "anti flip", h_af},
    {"BR", "calculate_braking", h_br},
    {"LD", "calculate_linear_drag", h_ld},
    {"PU", "push calculate_acceleration", h_pu},
    {"PR", "propulsion calculate + submit", h_pr},
    {"AN", "update_anti_flip_nudge", h_an},
    {"HU", "manage_hang_ups", h_hu},
    {"HW", "manage_halfpipe_wheel_catches", h_hw},
    {"PN", "consider_pinning", h_pn},
    {"GM", "ground_correction_math (pinning/wheel catch/projection/scale)", h_gm},
    {"MO", "motion entry/future deck", h_mo},
    {"DA", "PhysicsGroundState begin/finish", h_da},
    {"FO", "fill_physics_output", h_fo},
    {"CT", "steering calculate_tilt", h_ct},
    {"TU", "TruckSteeringState::update", h_tu},
    {"SR", "steer (tilt -> wobble -> trucks)", h_sr},
    {"LA", "apply_limited_displacement", h_la},
    {"AD", "apply_angular_displacement", h_ad},
    {"GT", "apply_ground_body_torque", h_gt},
    {"FQ", "force queue apply_to_deck", h_fq},
    {"TM", "total_body_mass", h_tm},
    {"CS", "composition settings", h_cs},
    {"CB", "composition board.rs update (4-tick sequences)", h_cb},
};

const char* const kNonFinite[] = {"HD", "SW", "GF", "SM", "SF", "PF", "SG", "AF", "BR", "LD", "PU", "PR", "AN",
                                  "HW", "GM", "MO", "FO", "CT", "TU", "SR", "LA", "AD", "GT", "FQ", "TM"};

int run_stock(const char* db) {
    if (!std::filesystem::exists(db)) {
        std::printf("skip ground_riding_stock_settings: no %s\n", db);
        return 0;
    }
    try {
        const auto data = skate3::anim::StockCollections::load(db);
        const auto s = gr::Settings::load(data, "easy", "smooth");
        std::printf("ground::Settings::load(easy, smooth) ok (steering tilt_blending %08X, speed_error_bound %08X)\n", wd(s.steering.tilt_blending),
                    wd(s.speed.speed_error_bound));
        // CalcManualEffect 82C047F0 reads physics_manual at +160 / +164 / +172 / +184 / +188 / +200..208 / +216 / +224 /
        // +232..240 / +244 / +248 / +252 (layout dump: tools/physics_attrib_dump physics_manual default).
        const auto& m = s.manual_;
        std::printf("manual settings: +160 %g +164 %g +172 %g +184 %g +188 %g power %g %g %g +216 %g +224 %g manual %g %g %g +244 %g +248 %g +252 %g\n",
                    m.torque_scale_without_contact, m.torque_bleed_without_contact, m.start_torque_scale, m.procedural_noise_scale,
                    m.procedural_noise_frequency, m.powerslide.proportional, m.powerslide.integral, m.powerslide.derivative,
                    m.maximum_tilt_degrees, m.maximum_angle_error, m.manual.proportional, m.manual.integral, m.manual.derivative,
                    m.derivative_limit, m.brake_tilt_degrees, m.animation_noise_scale);
        // Toolkit_AntiFlipTorque 82D94190: settings +1816 (the deck-Z / pitch response, scaling Processed64) is
        // physics_feet +160 AntiFlipTorqueX and +1896 (the deck-X / roll response, scaling Processed96) is +80
        // AntiFlipTorqueZ (the copies at 82D95364 / 82D95380); the inputs are angle x 2/pi.
        for (const auto& [name, g] : {std::pair{"AntiFlipTorqueX (+1816)", &s.anti_flip_.axis_96_response},
                                      std::pair{"AntiFlipTorqueZ (+1896)", &s.anti_flip_.axis_64_response}}) {
            std::printf("anti-flip %s:", name);
            for (std::size_t i = 0; i < 8; ++i) std::printf(" (%g, %g)", g->x[i], g->y[i]);
            std::printf("\n");
        }
        // Collision response 82D944E8 (ground::collision_response) on the stock physics_collision settings and
        // hand-checked cases: no bit 17 / a displacement along the ground normal write nothing; a 1 m/s target
        // reached from 2 m/s along the push is a late false (zero force, target and yaw written); from -20 m/s the
        // change clamps to MaxVelDelta: force = mass x 8 / dt.
        auto cs = gr::CollisionResponseSettings::load(data);
        std::printf("collision response settings: MaxVelDelta %g ForceYOffset %g CollisionForceScalar %g TargetDisplacementVel %g\n",
                    cs.max_velocity_delta, cs.force_y_offset, cs.force_scalar, cs.target_displacement_velocity);
        cs.max_velocity_delta = 8.f; cs.force_y_offset = -0.05f; cs.force_scalar = 1.f; cs.target_displacement_velocity = 1.f;
        for (std::size_t i = 0; i < 8; ++i) { cs.torque_vs_angle.x[i] = static_cast<float>(i); cs.torque_vs_angle.y[i] = 0.03f; }
        gr::CollisionResponseInput in;
        in.flags_2472 = 0x20000u; in.displacement_736 = {1.f, 0.f, 0.f, 0.f}; in.velocity_416 = {2.f, 0.f, 4.f, 0.f};
        in.forward_448 = {0.f, 0.f, 1.f, 0.f}; in.up_544 = {0.f, 1.f, 0.f, 0.f}; in.ground_normal = {0.f, 1.f, 0.f, 0.f};
        in.timestep_2604 = 1.f / 60.f; in.mass_2660 = 8.f;
        int failures = 0;
        const auto check = [&](bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL collision response: %s\n", what); } };
        const auto late = gr::collision_response(cs, in);
        check(late && !late->applied && late->force == ref::V4{} && late->target_velocity == ref::V4{1.f, 0.f, 4.f, 0.f} && late->angular[1] > 0.f,
              "late false still writes the target and the yaw");
        in.velocity_416 = {-20.f, 0.f, 4.f, 0.f};
        const auto clamped = gr::collision_response(cs, in);
        check(clamped && clamped->applied && std::fabs(clamped->force[0] - 3840.f) < 0.01f && clamped->point == ref::V4{0.f, -0.05f, 0.f, 0.f},
              "the clamp to MaxVelDelta (force 3840, point (0, -0.05, 0))");
        in.displacement_736 = in.ground_normal;
        check(!gr::collision_response(cs, in), "a displacement along the ground normal writes nothing");
        in.displacement_736 = {1.f, 0.f, 0.f, 0.f}; in.flags_2472 = 0u;
        check(!gr::collision_response(cs, in), "no Processed2472 bit 17 writes nothing");
        std::printf("collision response cases: %s\n", failures == 0 ? "ok" : "FAILED");
        return failures == 0 ? 0 : 1;
    } catch (const std::exception& e) {
        std::printf("FAIL ground::Settings::load: %s\n", e.what());
        return 1;
    }
}

// speed_wobble_tu3: SpeedWobble 82C0DBE8 (ground::speed_wobble) with the stock settings against TU3's own deck roll
// (research/SPEED_WOBBLE.md). 1) The values UpdateSpeedWobble 82C03638 / 82C0DBE8 read: physics_mode Hash_77AFCE78FE1206CA /
// Hash_5B57F2CCCCEEF430 per mode and physics_speed_wobble/default +256..+284. 2) TU3 recordings (ReXGlue recomp + TU3Trace,
// Easy, the recording save's truck tightness 0.30 = Processed2760; research/private/speed-wobble/tu3-wobble-stretches.txt):
// driving speed_wobble with the trace's speed and COM height must predict the recorded deck roll (correlation of the
// displacement +40 with the roll a few ticks later). Skips (exit 0) without db.big or the stretches.
int run_tu3_wobble(const char* db, const char* stretches) {
    if (!std::filesystem::exists(db) || !std::filesystem::exists(stretches)) {
        std::printf("skip speed_wobble_tu3: no %s or %s\n", db, stretches);
        return 0;
    }
    int failures = 0;
    const auto check = [&](bool ok, const std::string& what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
        if (!ok) ++failures;
    };
    const auto data = skate3::anim::StockCollections::load(db);
    // 82C03638: the selected physics_mode's activation term (f5) and amplitude multiplier (f6).
    for (const auto& [mode, activation, amplitude] : {std::tuple{"easy", 0x41B00000u, 0x3E800000u}, std::tuple{"normal", 0x41700000u, 0x3F000000u},
                                                      std::tuple{"hardcore", 0x41400000u, 0x3F800000u}}) {
        const auto m = gr::Settings::load(data, mode, "smooth");
        check(wd(m.wobble_activation) == activation && wd(m.wobble_amplitude) == amplitude,
              std::string("physics_mode ") + mode + " wobble activation " + std::to_string(m.wobble_activation) + " m/s, amplitude x" +
                  std::to_string(m.wobble_amplitude));
    }
    const auto s = gr::Settings::load(data, "easy", "smooth");
    const auto& w = s.wobble;
    // physics_speed_wobble/default layout +256..+284 (physics_attrib_dump), read at 82C0DC20..82C0DD5C.
    check(wd(w.tightness_threshold) == 0x40A00000u && wd(w.time_range) == 0x41A00000u && wd(w.speed_range) == 0x41900000u &&
              wd(w.frequency_scale) == 0x40C00000u && wd(w.amplitude_scale) == 0x3E99999Au && wd(w.crouch_threshold) == 0x40400000u &&
              wd(w.height_min) == 0x3F000000u && wd(w.height_max) == 0x3F666666u,
          "physics_speed_wobble +256..+284 = 5, 20, 18, 6, 0.3, 3, 0.5, 0.9");
    check(w.amplitude_speed.x[0] > 0.f && w.frequency_time.x[0] == 0.f, "AmplitudeVsSpeed (+192) is the curve whose first x is 0.00114");

    struct Row { char stretch{}; int tick{}; float speed{}, roll{}, com{}; };
    std::vector<Row> rows;
    {
        std::ifstream in(stretches);
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            Row r;
            int phys = 0;
            float yaw = 0.f;
            std::string flags;
            std::istringstream fields(line); // stretch tick phys speed roll_deg yaw_deg com_dy proc_2468
            if (fields >> r.stretch >> r.tick >> phys >> r.speed >> r.roll >> yaw >> r.com >> flags) rows.push_back(r);
        }
    }
    // The fit: the displacement the port's speed_wobble returns at +40 for each recorded tick (tilt 0, no stick) against
    // the recorded roll (mean removed) 0..4 ticks later: the best correlation, its lag and the roll per unit of tilt.
    struct Fit { double correlation{}, gain{}; int lag{}; bool active_throughout{true}; };
    const auto fit = [&](char stretch, int first, int last, float tightness) {
        gr::SpeedWobbleState state;
        std::vector<double> d, roll;
        Fit result;
        for (const auto& r : rows) {
            if (r.stretch != stretch || r.tick < first || r.tick > last) continue;
            gr::SpeedWobbleInput in;
            in.speed = r.speed; // Processed2612: rolling straight, forward along the effective Z (2468 bit 20 matches the travel)
            in.center_of_mass_height = r.com; // INFERRED stand-in for |Skeleton11008|: the recorded physical COM above the deck
            in.truck_tightness = tightness;
            in.activation_threshold = s.wobble_activation;
            in.amplitude_multiplier = s.wobble_amplitude;
            (void)gr::speed_wobble(state, w, in);
            result.active_throughout = result.active_throughout && state.active();
            d.push_back(state.displacement());
            roll.push_back(r.roll);
        }
        double mean = 0.0;
        for (const double x : roll) mean += x;
        mean /= static_cast<double>(roll.empty() ? 1 : roll.size());
        for (double& x : roll) x -= mean;
        result.correlation = -2.0;
        for (int lag = 0; lag <= 4; ++lag) {
            double num = 0.0, dd = 0.0, rr = 0.0;
            for (std::size_t i = 0; i + static_cast<std::size_t>(lag) < d.size(); ++i) {
                num += d[i] * roll[i + static_cast<std::size_t>(lag)];
                dd += d[i] * d[i];
                rr += roll[i + static_cast<std::size_t>(lag)] * roll[i + static_cast<std::size_t>(lag)];
            }
            const double c = dd > 0.0 && rr > 0.0 ? -num / std::sqrt(dd * rr) : 0.0;
            if (c > result.correlation) result = Fit{c, dd > 0.0 ? -num / dd : 0.0, lag, result.active_throughout};
        }
        return result;
    };
    const auto report = [&](const char* what, const Fit& f) {
        char text[256];
        std::snprintf(text, sizeof text, "%s: correlation %.3f at lag %d ticks, %.1f deg roll per unit tilt%s", what, f.correlation, f.lag, f.gain,
                      f.active_throughout ? "" : " (not active throughout)");
        return std::string(text);
    };
    // A: tu3-20261031-143423 1470..1537, ~40 m/s, from the tick Processed2468 bit 20 flips (before it the board rolls backwards
    // along its effective Z, 2612 < 0, so 82C0DC68 never activates) - the wobble's whole 0.84 s AmplitudeVsTime ramp.
    const auto a = fit('A', 1470, 1537, 0.3f);
    check(a.correlation >= 0.95 && a.gain > 11.0 && a.gain < 18.0 && a.active_throughout, report("TU3 40 m/s, trucks 0.30", a));
    // B: tu3-20261101-193629 1300..1422, 29.7 -> 27.2 m/s from Ground Enter (82D376D0 resets the wobble): small amplitude just
    // above the activation speed (23.5 + 3 x crouch), where the FrequencyVsSpeed curve shortens the period from ~15 to ~10 ticks.
    const auto b = fit('B', 1300, 1422, 0.3f);
    check(b.correlation >= 0.8 && b.gain > 9.0 && b.gain < 18.0 && b.active_throughout, report("TU3 29 m/s, trucks 0.30", b));
    // The same stretch with 0.7 trucks (a fresh record's tightness) activates 2 m/s later: TU3's roll no longer follows it.
    const auto b7 = fit('B', 1300, 1422, 0.7f);
    check(b7.correlation < 0.3, report("TU3 29 m/s with 0.70 trucks instead (must not fit)", b7));
    return failures == 0 ? 0 : 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: skate3_ground_riding_tests TRACE.txt | --stock DB.BIG | --tu3-wobble DB.BIG STRETCHES.txt\n");
        return 2;
    }
    if (std::strcmp(argv[1], "--stock") == 0) return argc >= 3 ? run_stock(argv[2]) : 2;
    if (std::strcmp(argv[1], "--tu3-wobble") == 0) return argc >= 4 ? run_tu3_wobble(argv[2], argv[3]) : 2;
    std::ifstream file(argv[1], std::ios::binary);
    if (!file) {
        std::printf("skipped: no reference trace %s\n", argv[1]);
        return 0;
    }
    static char buffer[1 << 20];
    file.rdbuf()->pubsetbuf(buffer, sizeof buffer);
    // ==== bug-scan ==== TU3 ConsiderPinning 82D39A30 (lbz 0x9B8 + clrlwi 31) exits on Processed2488 bit 24, not bit 0.
    std::uint64_t tu3_failures = 0;
    for (const auto [flags, pins] : {std::pair<std::uint32_t, bool>{0x0100'0000u, false}, {1u, true}}) {
        gr::PhysicsGroundState st;
        st.human_player_2724 = true;
        st.captured_position_valid_2726 = true;
        Mock mock;
        gr::consider_pinning(st, gr::PinningInput{flags, 10, 0x0080'0000u}, mock);
        if (st.pinning_2727 != pins) {
            std::printf("FAIL TU3 82D39A30: flags_2488 %08x pinning %d\n", flags, static_cast<int>(st.pinning_2727));
            ++tu3_failures;
        }
    }
    ref::rust_parity::pinning_exit_bit0 = true; // the recording below predates the bit-24 reading
    std::vector<Stat> stats;
    std::map<std::string, std::size_t> index;
    std::map<std::string, Handler> handlers;
    for (const auto& e : kEntries) {
        index[e.tag] = stats.size();
        stats.push_back({std::string(e.tag) + " (" + e.what + ")", 0, 0, 0, 0});
        handlers[e.tag] = e.handler;
    }
    // The same sweeps replayed with NaN / infinity / extreme / subnormal inputs mixed in (tag + "N").
    for (const char* base : kNonFinite) {
        for (const auto& e : kEntries) {
            if (std::strcmp(e.tag, base) != 0) continue;
            const std::string tag = std::string(base) + "N";
            index[tag] = stats.size();
            stats.push_back({tag + " (" + e.what + ", non-finite inputs)", 0, 0, 0, 0});
            handlers[tag] = e.handler;
        }
    }
    std::uint64_t protocol_errors = 0, lines = 0;
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        const std::size_t sp = line.find(' ');
        const std::string tag = line.substr(0, sp);
        const auto it = handlers.find(tag);
        if (it == handlers.end()) {
            if (++protocol_errors <= 5) std::printf("PROTOCOL unknown tag %s\n", tag.c_str());
            continue;
        }
        Stat& stat = stats[index[tag]];
        Reader r;
        r.p = line.data() + sp + 1;
        r.e = line.data() + line.size();
        char* end = nullptr;
        const unsigned long long case_id = std::strtoull(r.p, &end, 10);
        r.p = end;
        Check check;
        check.stat = &stat;
        check.case_id = case_id;
        ++lines;
        if (tag != "CS") ++stat.cases;
        it->second(check, r);
        if (r.bad || !r.done()) {
            if (++protocol_errors <= 5) std::printf("PROTOCOL %s case %llu: word stream %s\n", tag.c_str(), case_id, r.bad ? "ran short or malformed" : "has unread words");
        }
    }
    std::uint64_t words = 0, mismatches = 0, cases = 0, nans = 0;
    for (const auto& s : stats) {
        if (s.cases == 0 && s.words == 0) continue;
        std::printf("  %-66s %7llu cases %12llu words %llu mismatches\n", s.name.c_str(), static_cast<unsigned long long>(s.cases),
                    static_cast<unsigned long long>(s.words), static_cast<unsigned long long>(s.mismatches));
        words += s.words;
        mismatches += s.mismatches;
        cases += s.cases;
        nans += s.nans;
    }
    std::printf("coverage (hits / samples of the trace inputs and Rust-matching outputs):\n");
    for (const auto& [name, e] : g_cov) std::printf("  %-58s %9llu / %9llu\n", name.c_str(), static_cast<unsigned long long>(e.first), static_cast<unsigned long long>(e.second));
    std::printf("ground_riding vs Rust: %llu cases, %llu words, %llu mismatches (%llu NaN-equal), %llu protocol errors\n", static_cast<unsigned long long>(cases),
                static_cast<unsigned long long>(words), static_cast<unsigned long long>(mismatches), static_cast<unsigned long long>(nans),
                static_cast<unsigned long long>(protocol_errors));
    return mismatches == 0 && protocol_errors == 0 && lines > 0 && tu3_failures == 0 ? 0 : 1;
}
