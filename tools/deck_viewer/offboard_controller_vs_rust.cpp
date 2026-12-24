// offboard_controller_vs_rust: replays the private Rust reference trace
// (research/private/offboard-ref-stage/controller: the read-only skate-core player/offboard
// Biped ground controller and its ground_* lifecycle functions, plus verbatim copies of the
// crate-private skate-game stock loaders) through tools/deck_viewer/offboard_controller.hpp
// and requires every output word to be bit-identical.
// Arguments: <trace> <db.big> <stock asset root>. Skips (exit 0) when the trace is absent;
// the S (stock settings) record is skipped when db.big or OffBoard.abin is absent.
// Every struct's field order below (fields()) is its Rust declaration order, the order the
// harness's `Put` writes; std::optional = flag word, then the value only when present.
#include "offboard_controller.hpp"
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/motion/offboard.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace {
namespace ob = skate3::viewer::reference::offboard;
namespace ref = skate3::viewer::reference;
using Words = std::vector<std::uint32_t>;
template <std::size_t N>
using Graph = skate3::anim::input::PointGraph<N>;

// ---------------------------------------------------------------- field lists (Rust order)
template <class V> void fields(V& v, ob::Vector3& t) { v(t.x); v(t.y); v(t.z); }
template <class V> void fields(V& v, ob::ContactPrefix& t) {
    v(t.position); v(t.normal); v(t.support_frame); v(t.target_position); v(t.target_normal); v(t.edge_position);
    v(t.edge_normal); v(t.scalar_160); v(t.kind_164); v(t.distance_168); v(t.distance_172); v(t.flags_176); v(t.support_180);
}
template <class V> void fields(V& v, ob::cadence::BipedPhase& t) { v(t.phase); v(t.rate); v(t.target); v(t.duration); v(t.forward_target); }
template <class V> void fields(V& v, ob::cadence::BipedCadence& t) { v(t.phase); v(t.locomotion_index); }
template <class V> void fields(V& v, ob::cadence::CadenceThresholds& t) { v(t.values); }
template <class V> void fields(V& v, ob::cadence::CadenceInput& t) {
    v(t.motion_512); v(t.motion_reference_272); v(t.reject_axis_400); v(t.reject_enabled_708); v(t.up_144); v(t.frame_rows_0_16_32);
    v(t.frame_position_48); v(t.animation_motion_224); v(t.requested_duration_288); v(t.requested_phase_296);
    v(t.suppress_adjustment_353); v(t.contact_flags_176); v(t.contact_point_96);
}
template <class V> void fields(V& v, ob::contact_correction::ContactCorrection& t) { v(t.active); v(t.direction); v(t.displacement); }
template <class V> void fields(V& v, ob::contact_correction::Input& t) { v(t.collision_displacements); v(t.projection_axis_416); v(t.up_axis_16); }
template <class V> void fields(V& v, ob::position_output::FrameOutput& t) { v(t.frame); v(t.velocity); }
template <class V> void fields(V& v, ob::position_output::PositionInput& t) {
    v(t.previous_origin_112); v(t.override_origin_592); v(t.use_override_711); v(t.projection_axis_416); v(t.contact_flags_176);
    v(t.contact_origin_0); v(t.contact_origin_96); v(t.frame_position_176); v(t.animation_position_272);
}
template <class V> void fields(V& v, ob::ground_branch::BranchInput& t) {
    v(t.movement_velocity_480); v(t.output_velocity_512); v(t.right_0); v(t.position_48); v(t.contact_point_96);
    v(t.contact_flags_176); v(t.suppressed_317);
}
template <class V> void fields(V& v, ob::slide::SpecialMode& t) { v(t.enabled_714); v(t.elapsed_788); }
template <class V> void fields(V& v, ob::slide::Sliding& t) { v(t.velocity_528); v(t.active_710); }
template <class V> void fields(V& v, ob::slide::Input& t) {
    v(t.special_mode_714); v(t.surface_normal_560); v(t.movement_velocity_480); v(t.contact_direction_400);
}
template <class V> void fields(V& v, ob::movement_intent::Settings& t) {
    v(t.sprint_speed); v(t.normal_speed); v(t.sprint_blend); v(t.sprint_time_cap); v(t.slide_steering);
}
template <class V> void fields(V& v, ob::movement_intent::State& t) {
    v(t.speed); v(t.steering); v(t.sprint_time); v(t.sprint_grace); v(t.secondary_speed); v(t.original_steering);
    v(t.obstacle_centered); v(t.edge_aligned); v(t.edge_target);
}
template <class V> void fields(V& v, ob::movement_intent::Input& t) {
    v(t.flags); v(t.suppress_minimum); v(t.magnitude); v(t.steering); v(t.sprint_pressed); v(t.edge_active); v(t.ignore_obstacle);
    v(t.direction); v(t.edge_tangent); v(t.edge_point); v(t.right); v(t.up); v(t.forward); v(t.position); v(t.obstacle);
    v(t.obstacle_normal); v(t.sliding); v(t.slide_velocity);
}
template <class V> void fields(V& v, ob::movement_velocity::Settings& t) {
    v(t.slope_speed_scalar); v(t.slope_mode_speed); v(t.turn_vs_speed); v(t.turn_delta_vs_speed);
}
template <class V> void fields(V& v, ob::movement_velocity::State& t) {
    v(t.velocity); v(t.turn); v(t.forward_delta); v(t.right_delta); v(t.speed); v(t.override_remaining);
}
template <class V> void fields(V& v, ob::movement_velocity::Input& t) {
    v(t.forward); v(t.right); v(t.plane_normal); v(t.desired_speed); v(t.steering); v(t.slope_mode); v(t.obstacle);
    v(t.obstacle_normal); v(t.override_gate); v(t.override_duration); v(t.override_velocity); v(t.flags);
}
template <class V> void fields(V& v, ob::surface_frame::State& t) {
    v(t.surface_normal); v(t.source_normal); v(t.spring_normal); v(t.spring_delta); v(t.final_up); v(t.lean);
}
template <class V> void fields(V& v, ob::surface_frame::SurfaceInput& t) { v(t.flags); v(t.normal); v(t.origin); v(t.edge_point); v(t.edge_normal); }
template <class V> void fields(V& v, ob::surface_frame::SpringInput& t) {
    v(t.velocity); v(t.up); v(t.right); v(t.forward); v(t.spring_right); v(t.spring_forward); v(t.right_delta); v(t.forward_delta);
    v(t.suppress_lean);
}
template <class V> void fields(V& v, ob::ground_motion::GroundMotionState& t) {
    v(t.frame_0); v(t.published_frame_64); v(t.previous_support_frame_192); v(t.support_velocity_256);
    v(t.predicted_support_velocity_272); v(t.previous_support_velocity_288); v(t.support_acceleration_304);
    v(t.filtered_local_acceleration_320); v(t.support_yaw_336); v(t.previous_support_yaw_340); v(t.predicted_support_yaw_344);
    v(t.support_speed_348); v(t.support_id_352); v(t.velocity_480); v(t.correction_576); v(t.target_frame_608);
    v(t.angular_velocity_688); v(t.speed_704); v(t.correction_enabled_711); v(t.support_velocity_removed_715); v(t.target_scale_784);
}
template <class V> void fields(V& v, ob::ground_motion::GroundMotionInput& t) {
    v(t.contact_position_0); v(t.contact_frame_32); v(t.contact_target_96); v(t.contact_normal_112); v(t.contact_flags_176);
    v(t.contact_id_180); v(t.animation_motion_224); v(t.animation_motion_240); v(t.requested_duration_288); v(t.mirrored_292);
    v(t.animation_directed_304); v(t.target_frame_present_352); v(t.target_frame_368); v(t.reference_frame_128);
    v(t.contact_displacement_384); v(t.velocity_addition_528); v(t.desired_up_544); v(t.correction_target_592);
    v(t.obstacle_target_672); v(t.obstacle_enabled_713);
}
template <class V> void fields(V& v, ob::controller::Settings& t) { v(t.movement_intent); v(t.movement_velocity); v(t.slide_vs_slope); v(t.slide_vs_speed); }
template <class V> void fields(V& v, ob::controller::GroundJob& t) {
    v(t.contact_position); v(t.contact_normal); v(t.support_frame); v(t.target_position); v(t.target_normal); v(t.edge_position);
    v(t.edge_normal); v(t.flags); v(t.support_id); v(t.collision_displacements); v(t.animation_motion); v(t.animation_velocity);
    v(t.desired_direction); v(t.animation_position); v(t.requested_duration); v(t.mirrored); v(t.requested_phase);
    v(t.override_duration); v(t.animation_directed); v(t.movement); v(t.steering); v(t.sprint_pressed); v(t.suppress_lean);
    v(t.suppress_minimum); v(t.target_frame_present); v(t.edge_active); v(t.target_frame); v(t.ignore_obstacle);
}
template <class V> void fields(V& v, ob::controller::ClipMetric& t) { v(t.translation_z); v(t.end_time); }
template <class V> void fields(V& v, ob::controller::State& t) {
    v(t.motion); v(t.intent); v(t.surface); v(t.contact); v(t.special); v(t.sliding); v(t.frame_output); v(t.cadence); v(t.thresholds);
    v(t.position_368); v(t.correction_target_592); v(t.forward_delta_692); v(t.right_delta_696); v(t.velocity_override_remaining_772);
    v(t.alternate_709);
}
template <class V> void fields(V& v, ob::controller::GroundResult& t) {
    v(t.physical_frame); v(t.animation_frame); v(t.surface_frame); v(t.velocity); v(t.position); v(t.angular_velocity);
    v(t.alternate); v(t.sliding);
}
template <class V> void fields(V& v, ob::controller::PlacementInput& t) {
    v(t.frame); v(t.velocity); v(t.body_position); v(t.current_state); v(t.previous_state); v(t.previous_frame);
}
template <class V> void fields(V& v, ob::ground_entry::State& t) {
    v(t.frame_80); v(t.flags_144_to_150); v(t.counter_152); v(t.counter_156); v(t.elapsed_160); v(t.distance_164); v(t.elapsed_168);
    v(t.angle_172); v(t.angular_velocity_176); v(t.duration_180);
}
template <class V> void fields(V& v, ob::ground_entry::Input& t) {
    v(t.animation_frame); v(t.processed_velocity_608); v(t.processed_flags_2484); v(t.processed_flags_2476);
    v(t.requested_angle_2936); v(t.requested_duration_2896); v(t.previous_state_2504); v(t.previous_frame_up_208);
    v(t.body_position_15872);
}
template <class V> void fields(V& v, ob::ground_entry::Placement& t) { v(t.frame); v(t.planar_velocity); v(t.body_position); }
template <class V> void fields(V& v, ob::ground_input::GroundInput& t) {
    v(t.processed_flags_2472); v(t.processed_direct_2684); v(t.processed_direct_2680); v(t.processed_stick_2692);
    v(t.processed_stick_2688); v(t.processed_scale_2912); v(t.processed_scale_2908); v(t.frame_forward_112);
}
template <class V> void fields(V& v, ob::ground_input::GroundInputOutput& t) { v(t.state_708); v(t.state_712); v(t.state_656); }
template <class V> void fields(V& v, ob::ground_query::Frame& t) { v(t.right); v(t.up); v(t.forward); v(t.position); }
template <class V> void fields(V& v, ob::ground_query::QueryContext& t) { v(t.selection_flags_2948); v(t.matching_id_2952); }
template <class V> void fields(V& v, ob::ground_query::Edge& t) { v(t.start); v(t.end); }
template <class V> void fields(V& v, ob::ground_query::EdgeSearch& t) { v(t.min); v(t.max); v(t.frame); v(t.context); v(t.narrow_forward); }
template <class V> void fields(V& v, ob::ground_query::EdgeSelection& t) { v(t.edge); v(t.closest); }
template <class V> void fields(V& v, ob::ground_query::Line& t) { v(t.start); v(t.end); v(t.radius); }
template <class V> void fields(V& v, ob::ground_query::GroundQueryPacket& t) { v(t.context); v(t.center); v(t.up); v(t.tangent); v(t.lines); }
template <class V> void fields(V& v, ob::ground_query::LineHit& t) { v(t.position); v(t.face_normal); v(t.fraction); v(t.packed_surface); }
template <class V> void fields(V& v, ob::ground_query::GroundGeometry& t) { v(t.frame); v(t.kind); v(t.flag26); v(t.flag27); v(t.flag28); }
template <class V> void fields(V& v, ob::ground_query::ConsumeInput& t) {
    v(t.frame_80); v(t.contact_position_192); v(t.contact_flags_368); v(t.reach_364); v(t.previous_input_up_416);
}
template <class V> void fields(V& v, ob::ground_query::GroundAdjustment& t) { v(t.state_752); v(t.state_753); v(t.state_754); v(t.frame_768); v(t.input_up_416); }
template <class V> void fields(V& v, ob::ground_job::ContactSnapshot& t) { v(t.readiness); v(t.prefix); }
template <class V> void fields(V& v, ob::ground_job::Input& t) {
    v(t.contact); v(t.frame); v(t.previous_state); v(t.third_line_position); v(t.frames_since_teleport); v(t.processed_position);
    v(t.processed_velocity); v(t.controls); v(t.collision_displacements); v(t.animation_motion); v(t.animation_velocity);
    v(t.requested_duration); v(t.requested_phase); v(t.override_duration); v(t.flags_2472); v(t.flags_2476); v(t.flags_2480);
    v(t.flags_2484); v(t.flags_2488);
}
template <class V> void fields(V& v, ob::ground_job::Prepared& t) { v(t.job); v(t.geometry); }
template <class V> void fields(V& v, ob::ground_sync::CompletedMotion& t) {
    v(t.contact_position_192); v(t.contact_flags_368); v(t.physical_frame_848); v(t.animation_frame_912); v(t.vector_976);
    v(t.vector_992); v(t.vector_1008); v(t.vector_1040); v(t.vector_1056); v(t.launch_1076); v(t.flag_1077);
}
template <class V> void fields(V& v, ob::ground_sync::Processed& t) {
    v(t.frame_192); v(t.position_592); v(t.flags_2476); v(t.flags_2480); v(t.flags_2484); v(t.flags_2488); v(t.elapsed_2664);
    v(t.value_2852); v(t.query_context);
}
template <class V> void fields(V& v, ob::ground_sync::BoardSettings& t) {
    v(t.extent_0); v(t.extent_16); v(t.offset_32); v(t.angle_436); v(t.angle_440); v(t.margin_444); v(t.angle_452); v(t.angle_456);
}
template <class V> void fields(V& v, ob::ground_sync::Bounds& t) { v(t.frame); v(t.extents); }
template <class V> void fields(V& v, ob::ground_sync::BoardLimits& t) { v(t.margin); v(t.angle_a); v(t.angle_b); }
template <class V> void fields(V& v, ob::ground_sync::ToolkitInput& t) { v(t.vectors); }
template <class V> void fields(V& v, ob::ground_reckoning::Input& t) {
    v(t.previous_up); v(t.requested_up); v(t.requested_forward); v(t.blend); v(t.reverse_stance); v(t.enable_body_spin_input);
    v(t.physical_body_spin_2812);
}
template <class V> void fields(V& v, ob::ground_reckoning::Output& t) {
    v(t.dynamic_up_1136); v(t.up_1152); v(t.target_1168); v(t.velocity_1184); v(t.ground_normal_1216);
}
template <class V> void fields(V& v, ref::GroundOrientationSettings& t) {
    v(t.ground_normal_smoothing); v(t.up_vector_smoothing_slow); v(t.up_vector_smoothing_fast); v(t.dynamic_up_vs_ground_y);
    v(t.ground_vector_blend); v(t.deck_angle_usage_vs_speed); v(t.up_vector_smoothing_vs_speed); v(t.up_vector_max_delta_vs_speed);
    v(t.ground_blend_max_delta); v(t.up_vector_max_acceleration); v(t.anti_wobble_damping); v(t.extra_side_damping);
    v(t.minimum_wheels_for_ground_blend);
}
template <class V> void fields(V& v, ref::ReckoningFrames& t) {
    v(t.ground); v(t.system); v(t.unflipped); v(t.inverse_system); v(t.body_flip); v(t.heading); v(t.target_lean_angle); v(t.lateral_tilt);
}
template <class V> void fields(V& v, ref::BodySpinState& t) { v(t.words); }
template <class V> void fields(V& v, ob::ground_lifecycle::CollisionSettings& t) {
    v(t.vehicle_scalar); v(t.vehicle_contact); v(t.maximum_displacement); v(t.maximum_arm_contact); v(t.maximum_body_contact);
    v(t.minimum_speed); v(t.maximum_squash); v(t.special_scalar);
}
template <class V> void fields(V& v, ref::wipeout::Requests& t) {
    v(t.reasons); v(t.values); v(t.count); v(t.cooldown); v(t.contact_frames); v(t.balance); v(t.mode);
}
template <class V> void fields(V& v, ob::ground_lifecycle::PublicationInput& t) {
    v(t.ground_flags_752_to_754); v(t.contact_flags_368); v(t.contact_position_192); v(t.query_position_816);
    v(t.processed_flags_2476); v(t.ground_kind_356); v(t.ground_scalar_360); v(t.motion_vector_1040); v(t.motion_up_864);
    v(t.hand_flags);
}
template <class V> void fields(V& v, ob::ground_lifecycle::Publication& t) {
    v(t.physics_counter_36); v(t.physics_counter_40); v(t.physics_flag_86); v(t.offboard_flag_304); v(t.offboard_kind_88);
    v(t.offboard_scalar_112); v(t.offboard_flag_329); v(t.offboard_flag_330); v(t.offboard_distance_116); v(t.offboard_flag_334);
    v(t.offboard_scalar_32); v(t.offboard_flag_328); v(t.animation_vector_144); v(t.animation_flag_164); v(t.offboard_hand_flags_306_307);
}
template <class V> void fields(V& v, ob::air_launch::Settings& t) { v(t.jump_speed_scalar); v(t.jump_height); }
// The scripted ground_sync services' candidate (Rust tuple ([u32; 2], u32)).
struct Candidate {
    std::array<std::uint32_t, 2> key{};
    std::uint32_t id{};
};
template <class V> void fields(V& v, Candidate& t) { v(t.key); v(t.id); }
// Only the wipeout::Frame fields read by 82D90148.
struct WipeoutSubset {
    ref::wipeout::Frame* f;
};
template <class V> void fields(V& v, WipeoutSubset& t) { v(t.f->flags_2480); v(t.f->regions_force); v(t.f->pose_error); v(t.f->maximum_pose_error); }

// ---------------------------------------------------------------- reader / writer
struct Reader {
    const Words& w;
    std::size_t i = 0;
    std::uint32_t u() {
        if (i >= w.size()) throw std::runtime_error("trace line too short");
        return w[i++];
    }
    float f() { return std::bit_cast<float>(u()); }
    void operator()(float& x) { x = f(); }
    void operator()(std::uint32_t& x) { x = u(); }
    void operator()(std::int32_t& x) { x = static_cast<std::int32_t>(u()); }
    void operator()(std::uint16_t& x) { x = static_cast<std::uint16_t>(u()); }
    void operator()(std::uint8_t& x) { x = static_cast<std::uint8_t>(u()); }
    void operator()(bool& x) { x = u() != 0u; }
    template <class T, std::size_t N> void operator()(std::array<T, N>& a) { for (auto& x : a) (*this)(x); }
    template <class T> void operator()(std::optional<T>& o) {
        if (u() != 0u) {
            T value{};
            (*this)(value);
            o = value;
        } else {
            o.reset();
        }
    }
    template <class T> void operator()(std::vector<T>& v) {
        v.resize(u());
        for (auto& x : v) (*this)(x);
    }
    template <std::size_t N> void operator()(Graph<N>& g) { (*this)(g.x); (*this)(g.y); }
    template <class T>
        requires requires(Reader& r, T& t) { fields(r, t); }
    void operator()(T& t) { fields(*this, t); }
    template <class T> T get() {
        T t{};
        (*this)(t);
        return t;
    }
};
struct Writer {
    Words w;
    std::vector<bool> real; // per word: written as an f32 (NaN-payload classification only)
    void word(std::uint32_t x, bool is_real = false) {
        w.push_back(x);
        real.push_back(is_real);
    }
    void append(const Writer& other) {
        w.insert(w.end(), other.w.begin(), other.w.end());
        real.insert(real.end(), other.real.begin(), other.real.end());
    }
    void operator()(const float& x) { word(std::bit_cast<std::uint32_t>(x), true); }
    void operator()(const std::uint32_t& x) { word(x); }
    void operator()(const std::int32_t& x) { word(static_cast<std::uint32_t>(x)); }
    void operator()(const std::uint16_t& x) { word(x); }
    void operator()(const std::uint8_t& x) { word(x); }
    void operator()(const bool& x) { word(x ? 1u : 0u); }
    template <class T, std::size_t N> void operator()(const std::array<T, N>& a) { for (const auto& x : a) (*this)(x); }
    template <class T> void operator()(const std::optional<T>& o) {
        if (o) {
            word(1u);
            (*this)(*o);
        } else {
            word(0u);
        }
    }
    template <class T> void operator()(const std::vector<T>& v) {
        word(static_cast<std::uint32_t>(v.size()));
        for (const auto& x : v) (*this)(x);
    }
    template <std::size_t N> void operator()(const Graph<N>& g) { (*this)(g.x); (*this)(g.y); }
    template <class T>
        requires requires(Writer& wr, T& t) { fields(wr, t); }
    void operator()(const T& t) { fields(*this, const_cast<T&>(t)); }
};
// GroundOrientation's Vector3 fields (the V4 lanes x, y, z) and ground_blend.
void put_orientation(Writer& w, const ref::GroundOrientation& o) {
    for (const auto* v : {&o.dynamic_up, &o.up, &o.target, &o.up_velocity, &o.ground_normal})
        for (std::size_t i = 0; i < 3; ++i) w((*v)[i]);
    w(o.ground_blend);
}
ob::Vector read_vector3(Reader& r) {
    const float x = r.f(), y = r.f(), z = r.f();
    return {x, y, z, 0.f};
}

// ---------------------------------------------------------------- comparison
struct Totals {
    std::size_t lines = 0, words = 0, mismatched_words = 0, mismatched_lines = 0, nan_payload_words = 0;
    std::string first;
};
// A quiet/signalling NaN word (any sign or payload).
bool is_nan_word(std::uint32_t w) { return (w & 0x7F80'0000u) == 0x7F80'0000u && (w & 0x007F'FFFFu) != 0u; }
struct Line {
    Reader& r;
    Totals& totals;
    const std::string& tag;
    std::size_t number;
    std::size_t bad = 0;
    std::size_t expected_words = 0;
    std::size_t nan_payload = 0;
    std::string first;
    // Compare the next actual.size() trace words with the replay's words.
    void expect(const Writer& actual) {
        // Debug aid: OFFBOARD_DUMP_LINE=<trace line> prints every compared word of that line.
        static const std::size_t dump = [] {
            std::size_t line = 0;
#ifdef _MSC_VER
            char* value = nullptr;
            std::size_t size = 0;
            if (_dupenv_s(&value, &size, "OFFBOARD_DUMP_LINE") == 0 && value) {
                line = static_cast<std::size_t>(std::strtoull(value, nullptr, 10));
                std::free(value);
            }
#else
            if (const char* value = std::getenv("OFFBOARD_DUMP_LINE")) line = static_cast<std::size_t>(std::strtoull(value, nullptr, 10));
#endif
            return line;
        }();
        if (dump == number) std::printf("-- expect block at word %zu (%zu words)\n", r.i, actual.w.size());
        for (std::size_t k = 0; k < actual.w.size(); ++k) {
            const std::uint32_t got = actual.w[k];
            const bool have = r.i < r.w.size();
            const std::uint32_t want = have ? r.w[r.i] : 0u;
            if (dump == number) std::printf("   [%zu] +%zu want %08X got %08X%s\n", r.i, k, want, got, want == got ? "" : "  <<");
            if (have) ++r.i;
            ++expected_words;
            // An f32 NaN whose sign/payload differs from the reference's NaN: which NaN an
            // operation returns when two NaNs meet (a commutative add/mul operand order, fmaf
            // operand priority, LLVM's fmul-by-constant folds) is chosen by each compiler, not by
            // the reference source. Counted and reported separately; never a non-NaN difference.
            if (have && want != got && k < actual.real.size() && actual.real[k] && is_nan_word(want) && is_nan_word(got)) {
                ++nan_payload;
                continue;
            }
            if (!have || want != got) {
                if (bad == 0) {
                    char text[200];
                    std::snprintf(text, sizeof text, "%s line %zu word %zu: expected %08X, got %08X", tag.c_str(), number, r.i - (have ? 1 : 0),
                                  want, got);
                    first = text;
                }
                ++bad;
            }
        }
    }
    template <class T> void expect_value(const T& value) {
        Writer w;
        w(value);
        expect(w);
    }
    void finish() {
        if (r.i != r.w.size()) {
            if (bad == 0) first = tag + " line " + std::to_string(number) + ": " + std::to_string(r.w.size() - r.i) + " trailing words";
            bad += r.w.size() - r.i;
            expected_words += r.w.size() - r.i;
        }
        ++totals.lines;
        totals.words += expected_words;
        totals.nan_payload_words += nan_payload;
        if (bad) {
            totals.mismatched_words += bad;
            ++totals.mismatched_lines;
            if (totals.first.empty()) totals.first = first;
        }
    }
};

// ---------------------------------------------------------------- scripted services
struct SyncMock {
    std::array<ob::ground_sync::Processed, 2> processed_values{};
    std::array<ob::ground_sync::BoardSettings, 2> settings{};
    std::size_t phase = 0;
    std::uint8_t flags_12836{};
    std::optional<Candidate> probe;
    bool classify{};
    ob::Vector bone{}, skeleton_point{};
    float wheelbase{};
    std::optional<std::vector<ob::ground_query::Edge>> edges;
    std::uint32_t launches = 0;
    Writer log;
    struct SceneError {};

    void read(Reader& r) {
        r(processed_values); r(settings); r(flags_12836); r(probe); r(classify); r(bone); r(skeleton_point); r(wheelbase); r(edges);
    }
    ob::ground_sync::Processed processed() const { return processed_values[phase]; }
    std::uint32_t prepare_biped_launch() {
        ++launches;
        log(1u); log(launches);
        return launches;
    }
    ob::Vector skeleton_point_10960() const { return skeleton_point; }
    void launch_air(std::uint32_t launch, const ob::Vector& point) { log(2u); log(launch); log(point); }
    void update_skeleton(const ob::Frame& frame, const ob::Vector& v) { log(3u); log(frame); log(v); }
    ob::ground_sync::BoardSettings board_settings() const { return settings[phase]; }
    std::uint8_t board_flags_12836() const { return flags_12836; }
    std::optional<Candidate> probe_board(const ob::Vector& position) {
        log(4u); log(position);
        phase = 1;
        return probe;
    }
    std::array<std::uint32_t, 2> candidate_key_188(const Candidate& c) const { return c.key; }
    ob::Vector bone_23_position() { log(6u); return bone; }
    bool classify_board(const Candidate& c, const ob::Vector& b, const ob::ground_sync::Bounds& bounds, const ob::ground_sync::BoardLimits& limits) {
        log(7u); log(c.id); log(b); log(bounds); log(limits);
        return classify;
    }
    void query_board(const ob::Vector& position, const ob::ground_sync::Bounds& bounds, const ob::ground_sync::BoardLimits& limits) {
        log(8u); log(position); log(bounds); log(limits);
    }
    void bind_board(const std::array<std::uint32_t, 2>& key) { log(9u); log(key); }
    void commit_bound_board() { log(10u); }
    void commit_free_board(const ob::Frame& frame) { log(11u); log(frame); }
    void reset_board() { log(12u); }
    void update_toolkit(const ob::ground_sync::ToolkitInput& input) { log(13u); log(input); }
    float deck_half_wheelbase() const { return wheelbase; }
    void submit_ground_query(const ob::ground_query::GroundQueryPacket& packet) { log(14u); log(packet); }
    std::vector<ob::ground_query::Edge> edge_candidates(const ob::ground_query::EdgeSearch& search) {
        log(15u); log(search);
        if (!edges) throw SceneError{};
        return *edges;
    }
};
struct ExitMock {
    bool active{};
    std::vector<std::uint32_t> log;
    void refresh_toolkit_contacts() { log.push_back(1); }
    void clear_toolkit_exit_fields() { log.push_back(2); }
    bool ground_geometry_active() const { return active; }
    void release_ground_geometry() { log.push_back(3); }
    void clear_ground_geometry_active() { log.push_back(4); active = false; }
};

ref::wipeout::Frame default_wipeout_frame() {
    ref::wipeout::Frame f{};
    f.category = 100;
    f.timestep = 1.f / 60.f;
    f.time_on_ground = 1.f;
    f.animation_up = {0.f, 1.f, 0.f, 0.f};
    f.jump_fix_frames = 1000;
    f.deck = ob::IDENTITY;
    f.input_board = ob::IDENTITY;
    f.world_to_animation = ob::IDENTITY;
    f.board_contact = true;
    f.wheel_contact = true;
    f.board_contact_normal = {0.f, 1.f, 0.f, 0.f};
    f.highest_normal = {0.f, 1.f, 0.f, 0.f};
    f.system_up_y = 1.f;
    f.grind_normal = {0.f, 1.f, 0.f, 0.f};
    return f;
}

// ---------------------------------------------------------------- stock settings words (S)
Words settings_words(const skate3::anim::StockCollections& data, const skate3::anim::AnimationMetadata& metadata) {
    const auto s = ob::settings::Settings::load(data, metadata);
    const auto collision = ob::collision_settings::load(data);
    const auto reckoning = ob::settings::ReckoningSettings::load(data);
    const auto orientation = ref::GroundOrientationSettings::load(data);
    Writer w;
    w(s.controller);
    w(s.metrics);
    w(ob::controller::State(s.metrics).thresholds);
    w(s.movement_vs_stick_angle);
    w(s.turn_vs_stick_angle);
    w(s.air_launch);
    w(s.board);
    w(collision);
    w(reckoning.ground_normal_smoothing);
    w(reckoning.tilt_vs_rotation);
    w(reckoning.tilt_vs_slope);
    w(orientation);
    return w.w;
}

// ---------------------------------------------------------------- record replays
void replay(const std::string& tag, Line& L) {
    Reader& r = L.r;
    if (tag == "CA") {
        auto c = r.get<ob::cadence::BipedCadence>();
        const auto input = r.get<ob::cadence::CadenceInput>();
        const auto thresholds = r.get<ob::cadence::CadenceThresholds>();
        const std::uint32_t ticks = r.u();
        for (std::uint32_t t = 0; t < ticks; ++t) {
            c.update(input, thresholds);
            L.expect_value(c);
        }
    } else if (tag == "PA") {
        auto p = r.get<ob::cadence::BipedPhase>();
        p.advance();
        L.expect_value(p);
    } else if (tag == "CC") {
        auto c = r.get<ob::contact_correction::ContactCorrection>();
        c.update(r.get<ob::contact_correction::Input>());
        L.expect_value(c);
    } else if (tag == "SM") {
        auto m = r.get<ob::slide::SpecialMode>();
        const float mv = r.f();
        const std::uint32_t flags = r.u();
        const float fy = r.f();
        m.update(mv, flags, fy);
        L.expect_value(m);
    } else if (tag == "SL") {
        const auto slope = r.get<Graph<8>>();
        const auto speed = r.get<Graph<8>>();
        auto sl = r.get<ob::slide::Sliding>();
        const auto input = r.get<ob::slide::Input>();
        const std::uint32_t ticks = r.u();
        for (std::uint32_t t = 0; t < ticks; ++t) {
            sl.update(input, slope, speed);
            L.expect_value(sl);
        }
    } else if (tag == "MI") {
        const auto settings = r.get<ob::movement_intent::Settings>();
        auto st = r.get<ob::movement_intent::State>();
        st.update(settings, r.get<ob::movement_intent::Input>());
        L.expect_value(st);
    } else if (tag == "MV") {
        const auto settings = r.get<ob::movement_velocity::Settings>();
        auto st = r.get<ob::movement_velocity::State>();
        const auto input = r.get<ob::movement_velocity::Input>();
        const std::uint32_t ticks = r.u();
        for (std::uint32_t t = 0; t < ticks; ++t) {
            st.update(settings, input);
            L.expect_value(st);
        }
    } else if (tag == "SF") {
        auto st = r.get<ob::surface_frame::State>();
        const std::uint32_t op = r.u();
        const auto si = r.get<ob::surface_frame::SurfaceInput>();
        const auto pi = r.get<ob::surface_frame::SpringInput>();
        if (op != 1) st.update_surface(si);
        if (op != 0) st.update_spring(pi);
        L.expect_value(st);
    } else if (tag == "FO") {
        auto fo = r.get<ob::position_output::FrameOutput>();
        const auto forward = r.get<ob::Vector>(), up = r.get<ob::Vector>(), axis = r.get<ob::Vector>(), position = r.get<ob::Vector>();
        fo.update(forward, up, axis, position);
        L.expect_value(fo);
    } else if (tag == "UP") {
        auto position = r.get<ob::Vector>();
        ob::position_output::update_position(position, r.get<ob::position_output::PositionInput>());
        L.expect_value(position);
    } else if (tag == "GB") {
        const auto bi = r.get<ob::ground_branch::BranchInput>();
        L.expect_value(ob::ground_branch::select_alternate(bi));
        auto velocity = r.get<ob::Vector>();
        float speed = r.f();
        auto position = r.get<ob::Vector>();
        auto fo = r.get<ob::position_output::FrameOutput>();
        const auto forward = r.get<ob::Vector>(), up = r.get<ob::Vector>(), axis = r.get<ob::Vector>();
        ob::ground_branch::integrate_alternate(velocity, speed, position, fo, forward, up, axis);
        Writer w;
        w(velocity); w(speed); w(position); w(fo);
        L.expect(w);
    } else if (tag == "GM") {
        auto st = r.get<ob::ground_motion::GroundMotionState>();
        ob::ground_motion::update(st, r.get<ob::ground_motion::GroundMotionInput>());
        L.expect_value(st);
    } else if (tag == "CT") {
        const auto settings = r.get<ob::controller::Settings>();
        const auto metrics = r.get<std::array<std::optional<ob::controller::ClipMetric>, 3>>();
        ob::controller::Controller c(settings, metrics);
        L.expect_value(c.state);
        const std::uint32_t count = r.u();
        for (std::uint32_t n = 0; n < count; ++n) {
            const std::uint32_t kind = r.u();
            if (kind == 0) {
                c.place(r.get<ob::controller::PlacementInput>());
            } else if (kind == 1) {
                const auto job = r.get<ob::controller::GroundJob>();
                L.expect_value(c.step_ground(job));
            } else if (kind == 2) {
                c.reset();
            } else {
                throw std::runtime_error("unknown CT op");
            }
            L.expect_value(c.state);
        }
    } else if (tag == "GE") {
        auto st = r.get<ob::ground_entry::State>();
        const auto placement = st.enter(r.get<ob::ground_entry::Input>());
        Writer w;
        w(st); w(placement);
        L.expect(w);
    } else if (tag == "GI") {
        const auto gi = r.get<ob::ground_input::GroundInput>();
        const auto a = r.get<Graph<8>>(), b = r.get<Graph<8>>();
        L.expect_value(ob::ground_input::calculate(gi, a, b));
    } else if (tag == "QH") {
        const auto packet = r.get<ob::ground_query::GroundQueryPacket>();
        const auto hits = r.get<std::array<std::optional<ob::ground_query::LineHit>, 7>>();
        L.expect_value(ob::ground_query::interpret_hits(packet, hits, true)); // the reference's line-4 test (TU3 82C20C08: line 5)
    } else if (tag == "QC") {
        const auto ci = r.get<ob::ground_query::ConsumeInput>();
        const auto geometry = r.get<std::optional<ob::ground_query::GroundGeometry>>();
        L.expect_value(ob::ground_query::consume_geometry(ci, geometry));
    } else if (tag == "QS") {
        const auto frame = r.get<ob::ground_query::Frame>();
        const auto context = r.get<ob::ground_query::QueryContext>();
        const auto vector = r.get<ob::Vector3>();
        const std::uint32_t flags = r.u();
        const auto search = ob::ground_query::edge_search(frame, context, vector, flags);
        L.expect_value(search);
        const auto candidates = r.get<std::vector<ob::ground_query::Edge>>();
        L.expect_value(ob::ground_query::select_edge(search, candidates));
    } else if (tag == "QP") {
        const auto point = r.get<ob::Vector3>();
        const auto edge = r.get<ob::ground_query::Edge>();
        L.expect_value(ob::ground_query::closest_point(point, edge));
    } else if (tag == "QK") {
        const auto frame = r.get<ob::ground_query::Frame>();
        const auto context = r.get<ob::ground_query::QueryContext>();
        const auto selection = r.get<ob::ground_query::EdgeSelection>();
        const float wheelbase = r.f();
        L.expect_value(ob::ground_query::prepare_packet(frame, context, selection, wheelbase));
    } else if (tag == "GJ") {
        auto retained = r.get<ob::ContactPrefix>();
        float timer = r.f();
        const auto input = r.get<ob::ground_job::Input>();
        const auto reply = r.get<std::optional<ob::ground_query::GroundAdjustment>>();
        std::optional<ob::ground_query::ConsumeInput> recorded;
        struct Fail {};
        std::optional<ob::ground_job::Prepared> prepared;
        try {
            prepared = ob::ground_job::prepare(retained, timer, input, [&](const ob::ground_query::ConsumeInput& i) {
                recorded = i;
                if (!reply) throw Fail{};
                return *reply;
            });
        } catch (const Fail&) {
        }
        Writer w;
        w(recorded); w(retained); w(timer);
        w(prepared.has_value());
        if (prepared) w(*prepared);
        L.expect(w);
    } else if (tag == "GF") {
        auto st = r.get<ob::ground_entry::State>();
        const auto contact = r.get<ob::ContactPrefix>();
        const auto result = r.get<ob::controller::GroundResult>();
        const auto animation = ob::ground_job::sync_frames(st, contact, result);
        Writer w;
        w(st); w(animation);
        L.expect(w);
    } else if (tag == "GW") {
        const auto st = r.get<ob::ground_entry::State>();
        const auto motion = r.get<ob::ground_sync::CompletedMotion>();
        const auto p = r.get<ob::ground_sync::Processed>();
        L.expect_value(ob::ground_sync::wants_air(st, motion, p));
    } else if (tag == "GN") {
        const auto frame = r.get<ob::Frame>();
        const auto offset = r.get<ob::Vector>(), extents = r.get<ob::Vector>();
        L.expect_value(ob::ground_sync::board_bounds(frame, offset, extents));
    } else if (tag == "GU") {
        SyncMock mock;
        mock.read(r);
        auto st = r.get<ob::ground_entry::State>();
        ob::ground_sync::update_board(st, mock);
        Writer w;
        w(st);
        w(static_cast<std::uint32_t>(mock.log.w.size()));
        w.append(mock.log);
        L.expect(w);
    } else if (tag == "GY") {
        SyncMock mock;
        mock.read(r);
        auto st = r.get<ob::ground_entry::State>();
        const auto motion = r.get<ob::ground_sync::CompletedMotion>();
        Writer w;
        try {
            const bool submitted = ob::ground_sync::sync(st, motion, mock);
            w(1u); w(submitted);
        } catch (const SyncMock::SceneError&) {
            w(0u);
        }
        w(st);
        w(static_cast<std::uint32_t>(mock.log.w.size()));
        w.append(mock.log);
        L.expect(w);
    } else if (tag == "GR") {
        const auto os = r.get<ref::GroundOrientationSettings>();
        ref::GroundOrientation orientation(os);
        ref::ReckoningFrames frames;
        r(frames.body_flip);
        r(frames.heading);
        ref::BodySpinState spin;
        ref::AirState air;
        const auto tilt_rot = r.get<Graph<8>>(), tilt_slope = r.get<Graph<8>>();
        const auto smoothing = r.get<ob::Vector>();
        const std::uint32_t ticks = r.u();
        for (std::uint32_t t = 0; t < ticks; ++t) {
            const auto input = r.get<ob::ground_reckoning::Input>();
            const auto output = ob::ground_reckoning::update(orientation, frames, spin, air,
                                                             ob::ground_reckoning::Settings{smoothing, tilt_rot, tilt_slope}, input);
            Writer w;
            w(output);
            put_orientation(w, orientation);
            w(frames); w(spin); w(air.secondary_lean_angle);
            L.expect(w);
        }
        ref::GroundOrientationInput oi;
        oi.com_to_deck = read_vector3(r);
        oi.ground_normal = read_vector3(r);
        oi.dynamic_up = read_vector3(r);
        oi.speed = r.f();
        oi.wheel_contact_count = static_cast<std::int32_t>(r.u());
        oi.animation_balance = r.f();
        oi.deck_angle_curve_input = r.f();
        oi.board_up = read_vector3(r);
        oi.board_forward = read_vector3(r);
        oi.effective_board_forward = read_vector3(r);
        oi.previous_reckoning_right = read_vector3(r);
        oi.prevent_up_behind_board = r.u() != 0u;
        orientation.update(os, oi);
        Writer w;
        put_orientation(w, orientation);
        L.expect(w);
    } else if (tag == "LC") {
        const auto settings = r.get<ob::ground_lifecycle::CollisionSettings>();
        auto frame = default_wipeout_frame();
        WipeoutSubset subset{&frame};
        r(subset);
        ob::ground_lifecycle::CollisionInput collision{frame, r.get<ob::Vector>(), r.u() != 0u, r.f()};
        auto q = r.get<ref::wipeout::Requests>();
        ob::ground_lifecycle::check_collision(q, settings, collision);
        L.expect_value(q);
    } else if (tag == "LP") {
        const auto settings = r.get<ob::ground_lifecycle::CollisionSettings>();
        auto frame = default_wipeout_frame();
        WipeoutSubset subset{&frame};
        r(subset);
        const auto velocity = r.get<ob::Vector>();
        const bool flag = r.u() != 0u;
        const float force = r.f();
        ob::ground_lifecycle::PostInput post{ob::ground_lifecycle::CollisionInput{frame, velocity, flag, force}, 0u, {}, {}, {}, 0u};
        r(post.processed_flags_2484);
        r(post.processed_velocity_608);
        r(post.skeleton_displacement_16288);
        r(post.skeleton_displacement_16304);
        r(post.ground_kind_356);
        auto st = r.get<ob::ground_entry::State>();
        auto q = r.get<ref::wipeout::Requests>();
        ob::ground_lifecycle::post_physics(st, q, settings, post);
        Writer w;
        w(st); w(q);
        L.expect(w);
    } else if (tag == "LU") {
        const auto st = r.get<ob::ground_entry::State>();
        const auto pi = r.get<ob::ground_lifecycle::PublicationInput>();
        L.expect_value(ob::ground_lifecycle::publish(st, pi));
    } else if (tag == "LX") {
        ExitMock m;
        m.active = r.u() != 0u;
        ob::ground_lifecycle::exit(m);
        Writer w;
        w(m.active); w(m.log);
        L.expect(w);
    } else {
        throw std::runtime_error("unknown record tag " + tag);
    }
}

// ---------------------------------------------------------------- hand-made cases
// Ports of the reference's unit tests (controller/tests.rs, cadence/tests.rs,
// ground_lifecycle/tests.rs): fixed inputs and their asserted values.
std::size_t unit_failures = 0;
#define UNIT_CHECK(condition)                                                                                         \
    do {                                                                                                              \
        if (!(condition)) {                                                                                           \
            ++unit_failures;                                                                                          \
            std::printf("unit check failed (line %d): %s\n", __LINE__, #condition);                                    \
        }                                                                                                             \
    } while (false)
bool close(float actual, float expected) { return std::fabs(actual - expected) < 2.0e-6f; }
bool finite(const ob::Vector& v) {
    for (const float x : v)
        if (!std::isfinite(x)) return false;
    return true;
}
bool finite(const ob::Frame& f) {
    for (const auto& v : f)
        if (!finite(v)) return false;
    return true;
}
std::size_t unit_checks() {
    using namespace ob;
    // controller/tests.rs
    const std::array<std::optional<controller::ClipMetric>, 3> metrics{controller::ClipMetric{-2.f, 1.f}, controller::ClipMetric{-4.f, 1.f},
                                                                       controller::ClipMetric{-8.f, 1.f}};
    const auto graph8 = [](float value) {
        Graph<8> g;
        for (std::size_t i = 0; i < 8; ++i) { g.x[i] = static_cast<float>(i); g.y[i] = value; }
        return g;
    };
    controller::Settings settings;
    for (std::size_t i = 0; i < 4; ++i) { settings.movement_intent.sprint_speed.x[i] = static_cast<float>(i); settings.movement_intent.sprint_speed.y[i] = 2.f; }
    for (std::size_t i = 0; i < 16; ++i) { settings.movement_intent.normal_speed.x[i] = static_cast<float>(i); settings.movement_intent.normal_speed.y[i] = 1.f; }
    settings.movement_intent.sprint_blend = graph8(0.f);
    settings.movement_intent.sprint_time_cap = 1.f;
    settings.movement_intent.slide_steering = graph8(0.f);
    settings.movement_velocity = {graph8(1.f), graph8(1.f), graph8(0.f), graph8(1.f)};
    settings.slide_vs_slope = graph8(0.f);
    settings.slide_vs_speed = graph8(0.f);
    controller::GroundJob job;
    job.contact_position = ZERO;
    job.contact_normal = UP;
    job.support_frame = IDENTITY;
    job.target_position = ZERO;
    job.target_normal = UP;
    job.edge_position = ZERO;
    job.edge_normal = UP;
    job.flags = 1;
    job.animation_motion = {0.f, 0.f, 1.f, 0.f};
    job.desired_direction = {0.f, 0.f, 1.f, 0.f};
    job.requested_duration = 1.f;
    job.requested_phase = -1.f;
    job.override_duration = 1.f;
    job.movement = 1.f;
    job.target_frame = IDENTITY;
    {
        const controller::State s(metrics);
        UNIT_CHECK((s.thresholds.values == std::array<float, 4>{0.01f, 3.f, 6.f, std::bit_cast<float>(0x501502f9u)}));
        UNIT_CHECK(s.motion.frame_0 == IDENTITY && s.surface.surface_normal == UP);
        UNIT_CHECK(s.velocity_override_remaining_772 == -1.f && s.motion.target_scale_784 == -1.f && !s.cadence.phase.duration);
    }
    {
        controller::Controller c(settings, metrics);
        c.state.motion.velocity_480 = {0.f, 1.0e-21f, 1.f, 0.f};
        c.state.motion.speed_704 = 1.f;
        const auto r = c.step_ground(job);
        UNIT_CHECK(finite(r.position) && finite(r.velocity) && finite(r.physical_frame) && finite(r.animation_frame));
        UNIT_CHECK(finite(c.state.surface.lean) && std::isfinite(c.state.cadence.phase.phase));
    }
    {
        const controller::State s({std::nullopt, std::nullopt, std::nullopt});
        UNIT_CHECK(s.thresholds.values[1] == 0.f && s.thresholds.values[2] == 0.f);
    }
    {
        controller::State s(metrics);
        s.cadence.phase.phase = 0.75f;
        s.cadence.phase.duration = 2.f;
        s.motion.correction_576 = {1.f, 1.f, 1.f, 1.f};
        s.correction_target_592 = {2.f, 2.f, 2.f, 2.f};
        s.motion.correction_enabled_711 = true;
        s.motion.velocity_480 = {3.f, 3.f, 3.f, 3.f};
        s.intent.speed = 9.f;
        s.reset();
        UNIT_CHECK(s.cadence.phase.phase == 0.75f && s.cadence.phase.duration == 2.f);
        UNIT_CHECK((s.motion.correction_576 == Vector{1.f, 1.f, 1.f, 1.f}) && (s.correction_target_592 == Vector{2.f, 2.f, 2.f, 2.f}));
        UNIT_CHECK(!s.motion.correction_enabled_711 && s.motion.velocity_480 == ZERO && s.intent.speed == 0.f);
    }
    const auto placement = [](std::uint32_t current, std::uint32_t previous) {
        return controller::PlacementInput{IDENTITY, {3.f, 0.f, 4.f, 0.f}, {1.f, 2.f, 3.f, 0.f}, current, previous, IDENTITY};
    };
    {
        controller::State s(metrics);
        s.correction_target_592 = {0.f, 0.f, 2.f, 0.f};
        s.place(placement(500, 501));
        UNIT_CHECK(s.motion.correction_enabled_711 && (s.motion.correction_576 == Vector{0.f, 0.f, -2.f, 0.f}));
        UNIT_CHECK((s.position_368 == Vector{1.f, 2.f, 3.f, 0.f}) && s.motion.speed_704 == 5.f);
    }
    {
        controller::State s(metrics);
        s.intent.sprint_time = 4.f;
        s.correction_target_592 = {1.f, 1.f, 1.f, 1.f};
        s.motion.correction_enabled_711 = true;
        s.place(placement(501, 500));
        UNIT_CHECK(s.intent.sprint_time == 4.f && s.correction_target_592 == ZERO && !s.motion.correction_enabled_711);
    }
    {
        controller::State s(metrics);
        s.motion.correction_576 = {1.f, 1.f, 1.f, 1.f};
        s.motion.correction_enabled_711 = true;
        s.place(placement(600, 500));
        UNIT_CHECK((s.motion.correction_576 == Vector{1.f, 1.f, 1.f, 1.f}) && s.motion.correction_enabled_711);
    }
    {
        controller::Controller c(settings, metrics);
        const auto r = c.step_ground(job);
        UNIT_CHECK(!r.alternate && c.state.motion.velocity_480[2] > 0.f && r.physical_frame[3][2] > 0.f);
        UNIT_CHECK(r.velocity == c.state.frame_output.velocity && r.position == c.state.position_368);
    }
    {
        controller::Controller c(settings, metrics);
        auto j = job;
        j.flags = 2;
        j.target_position = {0.f, 0.f, 1.f, 0.f};
        c.state.motion.velocity_480 = {0.f, 5.f, 0.f, 0.f};
        c.state.frame_output.velocity = {0.f, 5.f, 0.f, 0.f};
        c.state.position_368 = {9.f, 9.f, 9.f, 9.f};
        c.state.cadence.phase.phase = 0.75f;
        const auto r = c.step_ground(j);
        UNIT_CHECK(r.alternate && (c.state.position_368 == Vector{9.f, 9.f, 9.f, 9.f}) && c.state.cadence.phase.phase == 0.75f);
        UNIT_CHECK(c.state.motion.velocity_480[1] < 5.f);
    }
    {
        UNIT_CHECK(controller::build_frame(UP, UP) == IDENTITY);
        const auto f = controller::build_frame({0.f, 2.f, 0.f, 0.f}, {0.f, 0.f, 3.f, 0.f});
        for (std::size_t axis = 0; axis < 3; ++axis)
            for (std::size_t lane = 0; lane < 3; ++lane) UNIT_CHECK(std::fabs(f[axis][lane] - IDENTITY[axis][lane]) < 1e-6f);
        UNIT_CHECK(f[3] == ZERO);
    }
    // cadence/tests.rs
    cadence::CadenceInput ci;
    ci.motion_512 = {0.f, 0.f, 1.f};
    ci.reject_axis_400 = {0.f, 0.f, 1.f};
    ci.up_144 = {0.f, 1.f, 0.f};
    ci.frame_rows_0_16_32 = {{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
    ci.animation_motion_224 = {0.f, 0.f, 1.f};
    ci.requested_phase_296 = -1.f;
    ci.contact_point_96 = {0.f, 0.f, 1.2f};
    const auto thresholds = cadence::CadenceThresholds::from_clip_speeds(2.f, 4.f, 6.f);
    UNIT_CHECK((thresholds.values == std::array<float, 4>{0.01f, 3.f, 5.f, 1.0e10f}));
    {
        cadence::BipedCadence c;
        UNIT_CHECK(!c.phase.duration && c.phase.target == -1.f);
        auto i = ci;
        i.motion_512[2] = 4.f;
        i.motion_reference_272[2] = 1.f;
        i.animation_motion_224[2] = 2.f;
        c.update(i, thresholds);
        UNIT_CHECK(c.locomotion_index == 1 && close(c.phase.rate, 1.5f) && close(c.phase.phase, 0.025f));
    }
    {
        cadence::BipedCadence c;
        c.locomotion_index = 3;
        c.update(ci, cadence::CadenceThresholds{});
        UNIT_CHECK(c.locomotion_index == 3);
    }
    {
        cadence::BipedCadence c;
        auto i = ci;
        i.motion_512 = {2.f, 3.f, 0.f};
        i.frame_rows_0_16_32 = {{{0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, {-1.f, 0.f, 0.f}}};
        c.update(i, thresholds);
        UNIT_CHECK(close(c.phase.rate, std::sqrt(13.f)) && c.locomotion_index == 1);
    }
    {
        cadence::BipedCadence c;
        c.phase.phase = 0.25f;
        auto i = ci;
        i.reject_enabled_708 = true;
        c.update(i, thresholds);
        UNIT_CHECK(c.locomotion_index == 0 && c.phase.target == 0.f && c.phase.duration == 0.2f);
        UNIT_CHECK(close(c.phase.rate, 1.25f) && close(c.phase.phase, 0.25f - 1.25f / 60.f));
    }
    {
        cadence::BipedCadence c;
        c.phase.phase = 0.9f;
        auto i = ci;
        i.requested_phase_296 = 0.1f;
        i.requested_duration_288 = 0.3f;
        c.update(i, thresholds);
        const float rate = c.phase.rate;
        UNIT_CHECK(close(rate, 1.f));
        c.update(i, thresholds);
        UNIT_CHECK(c.phase.rate == rate && close(c.phase.phase, 0.9f + 2.f / 60.f));
    }
    {
        cadence::BipedPhase p;
        p.phase = 0.99f;
        p.rate = 2.f;
        p.target = 1.f;
        p.forward_target = true;
        p.advance();
        UNIT_CHECK(p.phase == 1.f);
        p.advance();
        UNIT_CHECK(p.phase == 1.f);
        p.target = -1.f;
        p.advance();
        UNIT_CHECK(close(p.phase, 2.f / 60.f));
    }
    UNIT_CHECK(cadence::detail::wrap(0.f, 1.f, 1.f) == 1.f && cadence::detail::wrap(0.f, -1.f, 1.f) == 1.f);
    UNIT_CHECK(cadence::detail::wrap(0.f, 2.f, 1.f) == 0.f && cadence::detail::wrap(-0.5f, 0.5f, 0.5f) == 0.5f);
    UNIT_CHECK(cadence::detail::wrap(-0.5f, -0.5f, 0.5f) == -0.5f);
    {
        cadence::BipedPhase p;
        p.phase = 0.01f;
        p.rate = 0.3f;
        p.target = 0.99f;
        p.advance();
        UNIT_CHECK(close(p.phase, 0.005f));
    }
    for (const auto& [phase, expected] : std::array<std::pair<float, float>, 4>{{{0.37f, 0.03f}, {0.4f, 0.5f}, {0.87f, 0.03f}, {0.88f, 0.52f}}}) {
        cadence::BipedCadence c;
        c.phase.phase = phase;
        auto i = ci;
        i.contact_flags_176 = 0x100;
        c.update(i, thresholds);
        UNIT_CHECK(close(c.phase.rate, expected) && c.phase.target == -1.f);
    }
    {
        cadence::BipedCadence c;
        auto i = ci;
        i.contact_flags_176 = 0x80;
        i.contact_point_96[2] = 0.7f;
        c.update(i, thresholds);
        UNIT_CHECK(close(c.phase.rate, 0.9f));
        i.suppress_adjustment_353 = true;
        c.update(i, thresholds);
        UNIT_CHECK(close(c.phase.rate, 1.f));
    }
    UNIT_CHECK(cadence::detail::select_rate(1.f, 2.f, 1.f, 2.f, 2.f) == 2.f && cadence::detail::select_rate(0.f, 2.f, 1.f, 2.f, 0.f) == 2.f);
    UNIT_CHECK(cadence::detail::select_rate(0.f, 4.f, 1.f, 3.f, 0.f) == 3.f && cadence::detail::select_rate(0.5f, 5.f, 1.f, 3.f, 0.f) == 1.f);
    {
        cadence::BipedCadence c;
        auto i = ci;
        i.animation_motion_224 = {0.f, 0.f, 0.f};
        c.update(i, thresholds);
        UNIT_CHECK(c.phase.rate == 0.f && c.phase.phase == 0.f && c.locomotion_index == 1);
    }
    // ground_lifecycle/tests.rs
    const ground_lifecycle::CollisionSettings cs{0.35f, 6.f, 0.3f, 20.f, 20.f, 0.f, 0.6f, 1.f};
    {
        const auto frame = default_wipeout_frame();
        ground_lifecycle::PostInput p{ground_lifecycle::CollisionInput{frame, {1.f, 0.f, 0.f, 0.f}, false, 0.f}, 0x400u, ZERO, ZERO, ZERO, 0u};
        ground_entry::State s;
        s.flags_144_to_150[6] = s.flags_144_to_150[2] = s.flags_144_to_150[1] = true;
        ref::wipeout::Requests q;
        q.request(3, 2.f);
        ground_lifecycle::post_physics(s, q, cs, p);
        UNIT_CHECK(q.count == 4 && q.reasons[31] && q.reasons[28] && q.reasons[3] && q.values[3] == 2.f && q.mode == 4);
    }
    {
        const auto frame = default_wipeout_frame();
        ground_lifecycle::PostInput p{ground_lifecycle::CollisionInput{frame, {1.f, 0.f, 0.f, 0.f}, false, 0.f}, 0u, ZERO, ZERO, {0.f, 0.5f, 0.f, 0.f}, 0u};
        ground_entry::State s;
        ref::wipeout::Requests q;
        for (int n = 0; n < 2; ++n) ground_lifecycle::post_physics(s, q, cs, p);
        UNIT_CHECK(q.count == 0);
        ground_lifecycle::post_physics(s, q, cs, p);
        UNIT_CHECK(q.reasons[32]);
        p.skeleton_displacement_16304 = ZERO;
        ground_lifecycle::post_physics(s, q, cs, p);
        UNIT_CHECK(s.elapsed_168 == 0.f);
    }
    {
        const auto frame = default_wipeout_frame();
        ground_lifecycle::PostInput p{ground_lifecycle::CollisionInput{frame, {1.f, 0.f, 0.f, 0.f}, false, 0.f}, 0x400u, {2.f, 0.f, 0.f, 0.f}, ZERO,
                                      {-0.02f, 0.f, 0.f, 0.f}, 0u};
        ground_entry::State s;
        ref::wipeout::Requests q;
        ground_lifecycle::post_physics(s, q, cs, p);
        UNIT_CHECK(q.count == 0);
        p.skeleton_displacement_16304[0] = -0.03f;
        ground_lifecycle::post_physics(s, q, cs, p);
        UNIT_CHECK(q.reasons[32]);
    }
    {
        auto frame = default_wipeout_frame();
        frame.maximum_pose_error = 0.3f;
        ref::wipeout::Requests q;
        ground_lifecycle::check_collision(q, cs, ground_lifecycle::CollisionInput{frame, {1.f, 0.f, 0.f, 0.f}, true, 0.f});
        UNIT_CHECK(q.reasons[18] && !q.reasons[7]);
    }
    // Run-outs (dark catch landings, 2026-12-22): AddRunoutAttribs' angle and the BipedGround entry's turn are two halves of one rule and
    // have to use the same axis, the effective root's world forward. The clip it asks for then leaves the skater facing the travel
    // direction at EVERY compass heading, in both stances, so a straight landing never asks for the pi/2 turn that makes it a wipeout.
    for (int heading = 0; heading < 24; ++heading)
        for (const float travel : {0.f, 1.5f, -1.5f, 3.f})
            for (const bool mirrored : {false, true}) {
                const float yaw = static_cast<float>(heading) * 0.2617994f, course = yaw + travel;
                ground_entry::Input in{};
                in.animation_frame = IDENTITY;
                in.animation_frame[0] = {std::cos(yaw), 0.f, -std::sin(yaw), 0.f};
                in.animation_frame[2] = {std::sin(yaw), 0.f, std::cos(yaw), 0.f};
                in.processed_velocity_608 = {6.f * std::sin(course), -2.f, 6.f * std::cos(course), 0.f};
                skate3::anim::motion::offboard::RunoutState runout;
                skate3::anim::motion::offboard::runout_begin(
                    runout, skate3::anim::motion::offboard::RunoutObservation{false, {}, in.processed_velocity_608, {0.f, 1.f, 0.f, 0.f},
                                                                              in.animation_frame[2], mirrored});
                in.processed_flags_2484 = 0x4000u;
                in.processed_flags_2476 = mirrored ? 4u : 0u;
                in.requested_angle_2936 = runout.angle_degrees_8 * 0.017453292f; // a clip that starts exactly at the asked angle
                in.requested_duration_2896 = 1.f;
                ground_entry::State s;
                (void)s.enter(in);
                UNIT_CHECK(std::fabs(runout.angle_degrees_8 * 0.017453292f - (mirrored ? -travel : travel)) < 1.0e-3f);
                UNIT_CHECK(std::fabs(s.angle_172) < 1.0e-3f);
            }
    {
        auto frame = default_wipeout_frame();
        frame.maximum_pose_error = 1.f;
        frame.pose_error = {1.f, 0.f, 0.f, 0.f};
        frame.regions_force.fill(100.f);
        ref::wipeout::Requests q;
        ground_lifecycle::check_collision(q, cs, ground_lifecycle::CollisionInput{frame, {1.f, 0.f, 0.f, 0.f}, false, 0.f});
        UNIT_CHECK(q.reasons[18] && !q.reasons[1] && !q.reasons[0]);
    }
    {
        ground_entry::State s;
        s.distance_164 = 0.f;
        ground_lifecycle::PublicationInput i;
        i.contact_position_192 = {3.f, 0.f, 4.f, 0.f};
        i.ground_kind_356 = 4;
        i.ground_scalar_360 = 0.7f;
        i.motion_vector_1040 = {2.f, 3.f, 4.f, 5.f};
        i.motion_up_864 = {0.f, 1.f, 0.f, 2.f};
        i.hand_flags = {{{true, false, false}, {true, true, false}}};
        auto o = ground_lifecycle::publish(s, i);
        UNIT_CHECK(o.offboard_distance_116 == 1e10f && o.offboard_flag_330);
        UNIT_CHECK((o.animation_vector_144 == Vector{2.f, 0.f, 4.f, -1.f}) && (o.offboard_hand_flags_306_307 == std::array<bool, 2>{true, false}));
        i.ground_flags_752_to_754[0] = true;
        i.contact_flags_368 = 9;
        o = ground_lifecycle::publish(s, i);
        UNIT_CHECK(o.offboard_distance_116 == 5.f && o.offboard_flag_329 && !o.offboard_flag_330);
    }
    {
        ExitMock m;
        m.active = true;
        ground_lifecycle::exit(m);
        UNIT_CHECK((m.log == std::vector<std::uint32_t>{1, 2, 3, 4}));
        m.log.clear();
        ground_lifecycle::exit(m);
        UNIT_CHECK((m.log == std::vector<std::uint32_t>{1, 2}));
    }
    return unit_failures;
}

// Fast "TAG HEX HEX ..." splitter.
bool parse_line(const std::string& line, std::string& tag, Words& words) {
    words.clear();
    std::size_t i = 0;
    while (i < line.size() && line[i] != ' ') ++i;
    tag.assign(line, 0, i);
    std::uint32_t value = 0;
    int digits = 0;
    for (; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ' ') {
            if (digits) words.push_back(value);
            value = 0;
            digits = 0;
            continue;
        }
        std::uint32_t d = 0;
        if (c >= '0' && c <= '9') d = static_cast<std::uint32_t>(c - '0');
        else if (c >= 'A' && c <= 'F') d = static_cast<std::uint32_t>(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') d = static_cast<std::uint32_t>(c - 'a' + 10);
        else if (c == '\r') continue;
        else return false;
        value = (value << 4) | d;
        ++digits;
    }
    if (digits) words.push_back(value);
    return true;
}
} // namespace

int main(int argc, char** argv) {
    // The hand-made cases need no data; they run first.
    if (const std::size_t failed = unit_checks(); failed != 0) {
        std::printf("FAIL: %zu hand-made unit checks\n", failed);
        return 1;
    }
    std::puts("hand-made unit checks passed");
    if (argc < 2) {
        std::puts("SKIP: no trace argument");
        return 0;
    }
    const std::filesystem::path trace = argv[1];
    std::ifstream in(trace, std::ios::binary);
    if (!in) {
        std::printf("SKIP: %s absent\n", trace.string().c_str());
        return 0;
    }
    const auto start = std::chrono::steady_clock::now();
    std::optional<Words> stock;
    if (argc >= 4 && std::filesystem::exists(argv[2]) &&
        std::filesystem::exists(std::filesystem::path(argv[3]) / "private/stock/data/anim/OffBoard.abin")) {
        const auto data = skate3::anim::StockCollections::load(argv[2]);
        const auto metadata = skate3::anim::AnimationBanks::load(argv[3]).metadata();
        stock = settings_words(data, metadata);
    } else {
        std::puts("settings record skipped (db.big or the stock OffBoard.abin absent)");
    }
    std::map<std::string, Totals> totals;
    std::string line, tag;
    Words words;
    std::size_t number = 0;
    try {
        while (std::getline(in, line)) {
            ++number;
            if (line.empty() || line[0] == '#') continue;
            if (!parse_line(line, tag, words)) throw std::runtime_error("malformed trace line " + std::to_string(number));
            Reader r{words};
            Line L{r, totals[tag], tag, number};
            if (tag == "S") {
                if (!stock) continue;
                Writer w;
                for (const std::uint32_t x : *stock) w.word(x);
                L.expect(w);
            } else {
                replay(tag, L);
            }
            L.finish();
        }
    } catch (const std::exception& e) {
        std::printf("FAIL: line %zu: %s\n", number, e.what());
        return 1;
    }
    std::size_t lines = 0, total_words = 0, bad_words = 0, bad_lines = 0, nan_words = 0;
    for (const auto& [name, t] : totals) {
        std::printf("%-3s records %7zu words %10zu mismatched words %6zu lines %4zu nan-payload-only %5zu%s%s\n", name.c_str(), t.lines,
                    t.words, t.mismatched_words, t.mismatched_lines, t.nan_payload_words, t.first.empty() ? "" : "  first: ",
                    t.first.c_str());
        lines += t.lines;
        total_words += t.words;
        bad_words += t.mismatched_words;
        bad_lines += t.mismatched_lines;
        nan_words += t.nan_payload_words;
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("total: records %zu words %zu mismatched words %zu (lines %zu); f32 words differing only in NaN sign/payload %zu; %.1f s\n",
                lines, total_words, bad_words, bad_lines, nan_words, seconds);
    if (lines == 0) {
        std::puts("FAIL: empty trace");
        return 1;
    }
    return bad_words == 0 ? 0 : 1;
}
