#pragma once
// PhysicsGround ordinary riding for the deck viewer, ported from the Rust
// reference (read only), same arithmetic policy as riding_reference.hpp (the
// reference host stand-ins for vrefp / vrsqrtefp, std::fma exactly where the
// reference uses mul_add, operation order and hex literals kept):
//   manual::{angle, controller, state}  skate-core physics/manual (CalcManualEffect 82C047F0,
//                                        Angle::Normalize 8258DB98, reset 82C04EEC)
//   manual_entry                         skate-core riding/grounded/manual_entry.rs (82D376F4..7750,
//                                        RemoveVelIntoGroundForManual 82D37960)
//   heading                              skate-core riding/heading.rs (Toolkit_CalcHeadingTorque 82D92CF8)
//   speed_wobble                         skate-core riding/speed_wobble.rs (82C0DBE8)
//   ground_force                         skate-core riding/ground_force.rs (82D931E8, tags 4 / 5)
//   speed_model                          skate-core riding/speed_model.rs (UpdateSpeedModel 82C04F68, tag 6)
//   slide_friction                       skate-core riding/slide_friction.rs (82D92970, tag 1)
//   pump_force                           skate-core riding/pumping.rs (CalcPumpForce 82D933D0, tag 8)
//   straighten                           skate-core riding/straighten.rs (82D92B60)
//   anti_flip                            skate-core riding/anti_flip.rs (82D94190)
//   braking / linear drag / push         skate-core riding/{braking,push}.rs (82D94AE0 tag 2,
//                                        82D94A20, Toolkit_CalcPushAcceleration 82D948B8 tag 3)
//   propulsion                           skate-core riding/grounded/propulsion.rs (82D38EB4, 82D39194)
//   corrections                          skate-core riding/grounded/state/corrections.rs (anti-flip nudge
//                                        82D39338 tag 17, ManageHangUps 82D39510, halfpipe wheel catches
//                                        82D39868, ConsiderPinning 82D39A18) + ground_correction_math.rs
//   PhysicsGroundState / output          skate-core riding/grounded/state/{data,output}.rs (FillPhysOut 82D3A388)
//   board / ordinary                     skate-core riding/grounded/state/{board,ordinary}.rs
//                                        (PhysicsGround::UpdateSkateboard 82D38800)
//   motion                               skate-core riding/grounded/state/motion.rs (Ground Enter
//                                        82D37604..78A8, PredictFutureDeck 82D38630)
//   GroundSettings                       skate-game physics/ground_runtime/settings.rs (stock bindings)
// The steering prefix of 82D38800 (SteeringTilt 82D92440 -> SpeedWobble -> truck
// targets 82C040F0) is split out (`steer`) so the graph skater, which owns the
// steering state, can run it; `update_after_steering` is the remainder. The body
// services (82C07000 / 82C075B8 / the 82D389DC torque / the force queue and
// SetLinearDrag) are DeckLab APIs supplied by the caller's Services object.
#include "riding_reference.hpp"
#include "steering.hpp"
#include <optional>
#include <stdexcept>

namespace skate3::viewer::reference::ground {

// ---------------------------------------------------------------- riding/vector.rs
inline float rsqrt_estimate(float value) { return anim::input::reciprocal_square_root_estimate(value); }
// Inline NormalizeSafe (82C04F68 / 82D92CF8): estimate, two refinements, per-lane threshold.
inline V4 normalize_t(const V4& v, const V4& threshold) {
    const float squared = dot3(v, v);
    float inverse = rsqrt_estimate(squared);
    for (int i = 0; i < 2; ++i) {
        const float correction = std::fma(-squared, inverse * inverse, 1.f);
        inverse = std::fma(inverse * 0.5f, correction, inverse);
    }
    const float length = squared == 0.f ? 0.f : squared * inverse;
    V4 out{};
    for (std::size_t i = 0; i < 4; ++i) out[i] = length > threshold[i] ? v[i] * inverse : 0.f;
    return out;
}
inline float clamp_n(float value, float lower, float upper) {
    const float v = lower - value >= 0.f ? lower : value;
    return upper - v >= 0.f ? v : upper;
}
inline V4 cross4(const V4& a, const V4& b) {
    V4 o{};
    for (std::size_t i = 0; i < 3; ++i) {
        const std::size_t j = (i + 1) % 3, k = (i + 2) % 3;
        o[i] = std::fma(-a[k], b[j], a[j] * b[k]);
    }
    o[3] = std::fma(-a[3], b[3], a[3] * b[3]);
    return o;
}
inline float reciprocal_refined(float value) {
    const float estimate = anim::input::reciprocal_estimate(value);
    const float first = std::fma(estimate, std::fma(-estimate, value, 1.f), estimate);
    return std::fma(first, std::fma(-first, value, 1.f), first);
}
inline V4 map4(const V4& v, float s) { return {v[0] * s, v[1] * s, v[2] * s, v[3] * s}; }
inline constexpr std::uint32_t kNormalThresholdWord = 0x358637BDu; // 82F826F8 -> 830BD350
inline V4 normal_threshold() { const float t = bits(kNormalThresholdWord); return {t, t, t, t}; }

// ---------------------------------------------------------------- force queue (force_queue.rs)
struct Vec3f { float x{}, y{}, z{}; };
struct QueuedForce { std::uint32_t tag{}; Vec3f force_world{}, point_body{}; };
struct ForceQueue {
    std::array<QueuedForce, 21> entries{};
    std::size_t count{};
    bool append(const QueuedForce& e) {
        if (count == entries.size()) return false;
        entries[count++] = e;
        return true;
    }
};
inline QueuedForce force_record(std::uint32_t tag, const std::array<float, 8>& v) {
    return {tag, {v[0], v[1], v[2]}, {v[4], v[5], v[6]}};
}

// ---------------------------------------------------------------- PointGraph<16> / settings helpers
inline PointGraph<16> curve16(const anim::StockCollections& d, const char* c, const char* f) {
    const auto w = d.words<32>(c, "default", f);
    PointGraph<16> g;
    for (std::size_t i = 0; i < 16; ++i) { g.x[i] = bits(w[i]); g.y[i] = bits(w[16 + i]); }
    return g;
}
inline PointGraph<8> curve8k(const anim::StockCollections& d, const char* c, const char* k, const char* f) {
    const auto size = d.field(c, k, f).data.size();
    PointGraph<8> g;
    if (size == 64) {
        const auto w = d.words<16>(c, k, f);
        for (std::size_t i = 0; i < 8; ++i) { g.x[i] = bits(w[i]); g.y[i] = bits(w[8 + i]); }
    } else if (size == 80) {
        const auto w = d.words<20>(c, k, f);
        for (std::size_t i = 0; i < 8; ++i) { g.x[i] = bits(w[4 + i]); g.y[i] = bits(w[12 + i]); }
    } else {
        throw std::runtime_error(std::string("Invalid native eight-point graph ") + c + "/" + k + "/" + f);
    }
    return g;
}

// ================================================================ manual (physics/manual)
namespace manual {
// angle.rs Angle::Normalize 8258DB98. Nonfinite / overflowing input has no
// reconstructed fctiwz result: the reference aborts the tick (thrown here).
inline float normalize(float angle) {
    const float pi = bits(0x40490FDBu);
    if (angle >= -pi && angle < pi) return angle;
    const float turns = angle * bits(0x3E22F983u);
    if (!std::isfinite(turns) || turns < static_cast<float>(INT32_MIN) || static_cast<double>(turns) > static_cast<double>(INT32_MAX))
        throw std::runtime_error("Angle::Normalize: integer conversion unavailable");
    const auto whole = static_cast<std::int32_t>(turns);
    const float tau = bits(0x40C90FDBu);
    const float reduced = -std::fma(static_cast<float>(whole), tau, -angle);
    if (reduced >= pi) return reduced - tau;
    if (reduced < -pi) return reduced + tau;
    return reduced;
}
struct Gains { float proportional{}, integral{}, derivative{}; };
struct Settings {
    PointGraph<8> noise_vs_speed;
    float torque_scale_without_contact{}, torque_bleed_without_contact{}, start_torque_scale{};
    float procedural_noise_scale{}, procedural_noise_frequency{};
    Gains powerslide{}, manual{};
    float maximum_tilt_degrees{}, maximum_angle_error{}, derivative_limit{}, brake_tilt_degrees{}, animation_noise_scale{};
    static Settings load(const anim::StockCollections& d) {
        const auto f = [&](const char* n) { return d.real("physics_manual", "default", n); };
        Settings s;
        s.noise_vs_speed = curve8(d, "physics_manual", "NoiseVsSpeed");
        s.torque_scale_without_contact = f("TorqueScalarWithNoContact");
        s.torque_bleed_without_contact = f("TorqueBleedOffWithNoContact");
        s.start_torque_scale = f("StartTorqueScalar");
        s.procedural_noise_scale = f("ProceduralNoiseScalar");
        s.procedural_noise_frequency = f("ProceduralNoiseFreq");
        s.powerslide = {f("PowerScalar_P"), f("PowerScalar_I"), f("PowerScalar_D")};
        s.manual = {f("ManualScalar_P"), f("ManualScalar_I"), f("ManualScalar_D")};
        s.maximum_tilt_degrees = f("MaxTiltAngle");
        s.maximum_angle_error = f("MaxAngleDiff");
        s.derivative_limit = f("D_Scalar_Limit");
        s.brake_tilt_degrees = f("BrakeTiltAngle");
        s.animation_noise_scale = f("AnimationNoiseScalar");
        return s;
    }
};
struct Mode {
    float correction_angular_speed_threshold{}; // physics_mode Hash_84CB2F459F3FC811
    bool corrective_force_enabled{};            // physics_mode Hash_F8CBC0F5FEF2240E
    static Mode load(const anim::StockCollections& d, const char* mode) {
        return {d.real("physics_mode", mode, "Hash_84CB2F459F3FC811"), d.boolean("physics_mode", mode, "Hash_F8CBC0F5FEF2240E")};
    }
};
// Board +264..+280.
struct State {
    float filtered_angle_error{}, target_angle{}, measured_angle{}, angular_correction{}, elapsed{};
    void reset() { filtered_angle_error = 0.f; target_angle = 0.f; measured_angle = 0.f; elapsed = 0.f; angular_correction = 0.f; }
    // Ground Enter 82D376F4..7750 slice; true = RemoveVelocityIntoGround continuation.
    bool enter_ground(std::uint32_t previous_category, float powerslide_exit_scale) {
        if (previous_category == 100u) {
            angular_correction *= powerslide_exit_scale;
            filtered_angle_error *= powerslide_exit_scale;
            return false;
        }
        filtered_angle_error = 0.f; target_angle = 0.f; measured_angle = 0.f; angular_correction = 0.f; elapsed = 0.f;
        return true;
    }
};
struct Input {
    float balance{}, flipped_controls{}, procedural_noise_time{}, absolute_speed{}, animation_noise{}, timestep{};
    bool powersliding{}, braking{}, positive_balance_contact{}, negative_balance_contact{}, reversed_point_selection{};
    V4 reference_x{}, reference_z{}, deck_z{}, velocity_frame_z{}, angular_velocity_world{};
    V4 correction_point_7888{}, correction_point_7952{};
};
struct Effect {
    V4 angular_displacement{}, force_world{}, force_point_body{}, corrective_force_world{}, corrective_point_body{};
    bool correction_active{}, opposing_motion_without_correction{};
};
inline float clamp_symmetric(float value, float bound) {
    const float lower = -bound;
    const float lower_clamped = lower - value >= 0.f ? lower : value;
    return bound - lower_clamped >= 0.f ? lower_clamped : bound;
}
inline void apply_correction(Effect& effect, const Input& in, const Mode& mode, float target, float measured) {
    const V4& frame = in.velocity_frame_z;
    const V4& velocity = in.angular_velocity_world;
    const float local_z = std::fma(frame[2], velocity[2], std::fma(frame[1], velocity[1], frame[0] * velocity[0]));
    if (!in.braking || !(0.f > local_z * in.balance)) return;
    if (!mode.corrective_force_enabled) { effect.opposing_motion_without_correction = true; return; }
    if (!(std::fabs(local_z) > mode.correction_angular_speed_threshold)) return;
    const float radians_to_degrees = bits(0x42652EE1u);
    const float error_degrees = (target * radians_to_degrees) - (measured * radians_to_degrees);
    if (!(std::fabs(error_degrees) < 1.f)) return;
    const bool alternate = in.reversed_point_selection ? in.balance < 0.f : in.balance > 0.f;
    effect.corrective_point_body = alternate ? in.correction_point_7888 : in.correction_point_7952;
    for (std::size_t i = 0; i < 4; ++i) effect.corrective_force_world[i] = (velocity[i] * -1.f) * 400.f;
    effect.correction_active = true;
}
// CalcManualEffect 82C047F0. `angle_between` is the exact 8296EC98 measurement
// (collision_response.rs signed_angle, supplied by the caller).
template <class AngleBetween>
Effect calculate(State& state, const Settings& s, const Mode& mode, const Input& in, AngleBetween&& angle_between) {
    Effect effect{};
    float output_scale = 1.f;
    if (in.balance == 0.f) {
        state.reset();
    } else {
        const Gains gains = in.powersliding ? s.powerslide : s.manual;
        const float scaled_balance = in.balance * in.flipped_controls;
        const float sign = scaled_balance > 0.f ? 1.f : -1.f;
        const float signed_target = std::fma(std::fabs(scaled_balance), 0.75f, 0.25f) * sign;
        const float started = state.elapsed == 0.f ? 0.f : 1.f;
        const float degrees_to_radians = bits(0x3C8EFA35u);
        const float base_angle = normalize((s.maximum_tilt_degrees * signed_target) * degrees_to_radians);
        float target;
        if (in.braking) {
            target = normalize((s.brake_tilt_degrees * signed_target) * degrees_to_radians);
        } else {
            const float phase = (in.procedural_noise_time * s.procedural_noise_frequency) * bits(0x40C90FDBu);
            const float noise = anim::input::native_sin(phase) * s.procedural_noise_scale;
            const float speed_scale = s.noise_vs_speed.evaluate(in.absolute_speed);
            const float animated = in.animation_noise * s.animation_noise_scale;
            const float disturbance = std::fma(animated, in.flipped_controls, noise);
            const float noise_angle = normalize(speed_scale * disturbance);
            target = normalize(noise_angle + base_angle);
        }
        if (state.elapsed == 0.f) state.angular_correction = normalize(s.start_torque_scale * target);
        state.target_angle = target;
        const float measured = normalize(angle_between(in.deck_z, in.reference_z, in.reference_x));
        const float angle_change = measured - state.measured_angle;
        state.measured_angle = measured;
        const float error = clamp_symmetric(normalize(target - measured), s.maximum_angle_error);
        const float weighted_error = error * bits(0x3D4CCCCDu);
        state.filtered_angle_error = std::fma(state.filtered_angle_error, bits(0x3F733333u), weighted_error);
        const float derivative = clamp_symmetric((angle_change * started) * gains.derivative, s.derivative_limit);
        const float wheel_scale = in.positive_balance_contact != in.negative_balance_contact ? 0.5f : 1.f;
        const bool wrong_contact = (!in.positive_balance_contact && in.balance > 0.f) || (!in.negative_balance_contact && in.balance < 0.f);
        if (wrong_contact) {
            state.angular_correction = (s.torque_bleed_without_contact * state.angular_correction) * wheel_scale;
            output_scale = s.torque_scale_without_contact * wheel_scale;
        } else {
            state.angular_correction = ((state.angular_correction + derivative) + state.filtered_angle_error * gains.integral) +
                                       error * gains.proportional;
        }
        apply_correction(effect, in, mode, target, measured);
        state.elapsed = in.timestep + state.elapsed;
    }
    const float correction = state.angular_correction * output_scale;
    for (std::size_t i = 0; i < 4; ++i) effect.angular_displacement[i] = (-in.reference_x[i]) * correction;
    return effect;
}
// manual_entry.rs remove_velocity_into_ground 82D37960. `bodies` provides
// linear_velocity(part) -> V4 and set_linear_velocity(part, V4).
template <class Bodies>
void remove_velocity_into_ground(float balance, const V4& ground_normal, std::uint32_t flags_2468, std::uint32_t flags_2472, Bodies& bodies) {
    if (balance == 0.f) return;
    const auto remove = [&](std::size_t part) {
        const V4 velocity = bodies.linear_velocity(part);
        const float normal_speed = dot3(ground_normal, velocity);
        V4 remaining = velocity;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const float component = ground_normal[axis] * normal_speed;
            remaining[axis] = velocity[axis] - component;
        }
        bodies.set_linear_velocity(part, remaining);
    };
    remove(6);
    const bool reversed = (flags_2468 & (1u << 20)) != 0u;
    const bool contact26 = (flags_2472 & (1u << 26)) != 0u, contact27 = (flags_2472 & (1u << 27)) != 0u;
    const bool first_group = reversed ? contact26 : contact27, second_group = reversed ? contact27 : contact26;
    if (first_group) for (std::size_t part : {0u, 1u, 4u}) remove(part);
    if (second_group) for (std::size_t part : {2u, 3u, 5u}) remove(part);
}
} // namespace manual

// ================================================================ heading.rs 82D92CF8
struct HeadingSettings {
    float manual_wrong_wheel_scalar{}, manual_damping{}, speed_max{}, heading_strength{}, turn_strength{};
    PointGraph<8> angular_response, manual_response, inclination_response, speed_response;
    V4 normal_threshold{};
};
struct HeadingInput {
    float balance{}, manual_turn{};
    std::uint32_t flags_2472{};
    float timestep{}, signed_speed{}, manual_curve_input{}, turn_2712{}, scalar_2740{};
    V4 velocity{}, normal{}, angular_velocity{};
    Frame transform{};
};
inline V4 heading_torque(const HeadingSettings& s, const HeadingInput& in, float& previous) {
    if (in.balance != 0.f && in.manual_turn != 0.f) {
        const bool wrong = ((in.flags_2472 & 0x0800'0000u) != 0u && in.balance < 0.f) || ((in.flags_2472 & 0x0400'0000u) != 0u && in.balance > 0.f);
        const float turn = wrong ? in.manual_turn * s.manual_wrong_wheel_scalar : in.manual_turn;
        const float target = s.manual_response.evaluate(in.manual_curve_input) * bits(0x3C8EFA35u);
        previous = std::fma(1.f - s.manual_damping, previous, target * s.manual_damping);
        const float scalar = (in.timestep * previous) * turn;
        return map4(in.normal, scalar);
    }
    previous = 0.f;
    const Frame& m = in.transform;
    std::array<V4, 3> rows{};
    for (std::size_t i = 0; i < 3; ++i) rows[i] = {m[0][i], m[1][i], m[2][i], 0.f};
    const float cosine = clamp_n(rows[1][1], -1.f, 1.f);
    float angle = native_acos(cosine) * bits(0x3F22F983u);
    if (angle > 1.2f) angle = 0.f;
    V4 downhill{};
    for (std::size_t i = 0; i < 4; ++i) {
        float v = rows[0][i] * 0.f;
        v = std::fma(rows[1][i], -1.f, v);
        downhill[i] = std::fma(rows[2][i], 0.f, v);
    }
    downhill[1] = 0.f;
    const float squared = dot3(downhill, downhill);
    float inverse = rsqrt_estimate(squared);
    for (int k = 0; k < 2; ++k) {
        const float correction = std::fma(-squared, inverse * inverse, 1.f);
        inverse = std::fma(inverse * 0.5f, correction, inverse);
    }
    const float length = squared == 0.f ? 0.f : squared * inverse;
    const float inclination = s.inclination_response.evaluate(angle);
    for (std::size_t i = 0; i < 4; ++i) downhill[i] = (length > s.normal_threshold[i] ? downhill[i] * inverse : 0.f) * inclination;
    V4 velocity{};
    for (std::size_t i = 0; i < 4; ++i) {
        float v = rows[0][i] * in.velocity[0];
        v = std::fma(rows[1][i], in.velocity[1], v);
        velocity[i] = std::fma(rows[2][i], in.velocity[2], v);
    }
    velocity[1] = 0.f;
    const float cross_y = std::fma(-velocity[0], downhill[2], velocity[2] * downhill[0]);
    const float speed = clamp_n(std::fabs(in.signed_speed), 0.f, s.speed_max);
    const float heading = (cross_y * s.heading_strength) * s.speed_response.evaluate(speed / s.speed_max);
    float opposing = dot3(in.angular_velocity, in.normal) * -in.turn_2712;
    opposing = opposing >= 0.f ? opposing : 0.f;
    const float turn = ((s.angular_response.evaluate(opposing) * in.scalar_2740) * s.turn_strength) * in.turn_2712;
    const float scalar = !(heading * turn < 0.f) && !(std::fabs(turn) > std::fabs(heading)) ? heading : turn;
    return map4(in.normal, scalar);
}

// ================================================================ speed_wobble.rs 82C0DBE8
struct SpeedWobbleSettings {
    PointGraph<8> frequency_time, frequency_speed, amplitude_time, amplitude_speed;
    float tightness_threshold{}, time_range{}, speed_range{}, frequency_scale{}, amplitude_scale{}, crouch_threshold{}, height_min{}, height_max{};
};
struct SpeedWobbleState {
    std::array<std::uint32_t, 8> w{}; // +16..+44
    void reset() { for (std::size_t i : {0u, 2u, 3u, 4u, 5u, 6u}) w[i] = 0u; w[7] &= 0x00FF'FFFFu; }
    bool active() const { return (w[7] >> 24) != 0u; }
    float amplitude() const { return bits(w[5]); } // SpeedWobble+36 (turn conditioner input)
    float time() const { return bits(w[0]); }      // SpeedWobble+16 (diagnostic)
    float displacement() const { return bits(w[6]); } // SpeedWobble+40 (FillPhysOut 82C03240 -> PhysOut motion +180)
};
struct SpeedWobbleInput { float tilt{}, speed{}, center_of_mass_height{}, truck_tightness{}, activation_threshold{}, amplitude_multiplier{}; };
// 82C0DC14..DC60: the activation speed (crouch from the COM height, truck tightness, the mode's activation term).
inline float speed_wobble_threshold(const SpeedWobbleSettings& s, const SpeedWobbleInput& in) {
    const float height = (in.center_of_mass_height - s.height_min) / (s.height_max - s.height_min);
    const float crouch = unit(1.f - height);
    return std::fma(crouch, s.crouch_threshold, s.tightness_threshold * in.truck_tightness) + in.activation_threshold;
}
inline float speed_wobble(SpeedWobbleState& state, const SpeedWobbleSettings& s, const SpeedWobbleInput& in) {
    const float threshold = speed_wobble_threshold(s, in);
    if (!state.active() && in.speed > threshold) { state.reset(); state.w[7] |= 0x0100'0000u; }
    if (!state.active()) return in.tilt;
    const float time = bits(state.w[0]);
    const float time_fraction = unit(time / s.time_range);
    const float speed_fraction = unit((in.speed - threshold) / s.speed_range);
    const float frequency = (s.frequency_time.evaluate(time_fraction) * s.frequency_speed.evaluate(speed_fraction)) * s.frequency_scale;
    const float amplitude = s.amplitude_speed.evaluate(speed_fraction) * s.amplitude_time.evaluate(time_fraction);
    const float phase = std::fma(frequency, bits(0x3DD67751u), bits(state.w[4]));
    const float scale_ = (s.amplitude_scale * amplitude) * in.amplitude_multiplier;
    const float displacement = anim::input::native_sin(phase) * scale_;
    state.w[0] = std::bit_cast<std::uint32_t>(time + bits(0x3C888889u));
    state.w[4] = std::bit_cast<std::uint32_t>(phase);
    state.w[5] = std::bit_cast<std::uint32_t>(amplitude);
    state.w[6] = std::bit_cast<std::uint32_t>(displacement);
    const float result = (displacement + in.tilt) * 0.5f;
    if (in.speed < threshold) state.reset();
    return result;
}

// ================================================================ ground_force.rs 82D931E8
struct GroundForceSettings { float range_1220{}, speed_scale_1224{}, scale_1228{}; V4 normal_threshold{}; };
struct GroundForceInput {
    float argument_1{}, application_z{}, argument_3{}, argument_4{}, balance{}, surface_speed{};
    V4 axis_384{}, velocity_400{}, axis_544{};
};
inline std::array<float, 8> ground_force(const GroundForceSettings& s, const GroundForceInput& i) {
    const float fraction = clamp_n(i.argument_1 / s.range_1220, 0.f, 1.f);
    const float zero_scalar = i.argument_1 != 0.f || i.balance != 0.f ? 1.f : 0.f;
    const float speed = (i.surface_speed * 0.125f) * s.speed_scale_1224;
    const float remainder = ((1.f - fraction) * s.scale_1228) * zero_scalar;
    const float magnitude = -(std::fma(speed, fraction, remainder) * i.argument_4);
    V4 force{};
    for (std::size_t n = 0; n < 4; ++n) force[n] = std::fma(i.axis_544[n], magnitude, (-i.axis_384[n]) * i.argument_3);
    const V4 direction = normalize_t(i.velocity_400, s.normal_threshold);
    const float projected = dot3(direction, force);
    std::array<float, 8> result{};
    for (std::size_t n = 0; n < 4; ++n) result[n] = force[n] - direction[n] * projected;
    result[6] = i.application_z;
    return result;
}

// ================================================================ speed_model.rs 82C04F68
struct SpeedModelSettings {
    float negative_gain{}, maximum_gravity_acceleration{}, gravity{}, positive_gain{}, coffin_acceleration{};
    float speed_error_bound{};
    PointGraph<8> surface_friction;
    float manual_acceleration{}, negative_manual_angle_limit{}, manual_angle_limit{}, no_input_delay{};
    PointGraph<8> no_input_friction, manual_friction;
    bool override_enabled{};
    float override_speed{};
    V4 normal_threshold{}, override_direction_threshold{};
};
struct SpeedModelState { float target_speed{}; std::uint32_t flags_1360{}; };
struct SpeedModelInput {
    std::uint32_t flags_2468{}, flags_2476{};
    std::int32_t wheel_contact_count{}, frames_2580{};
    float timestep{}, signed_speed{}, angle_2652{}, surface_speed{}, turn_2672{}, balance{}, elapsed_without_input{}, manual_state_276{};
    V4 vector_160{}, vector_352{}, velocity_416{}, normal_464{}, effective_forward{};
    float mass{};
};
inline std::array<float, 8> speed_model(SpeedModelState& state, const SpeedModelSettings& s, const SpeedModelInput& in) {
    const float speed = std::fabs(in.signed_speed);
    const float dt = in.timestep;
    const float bound = s.speed_error_bound;
    float lower = speed - bound;
    lower = -lower >= 0.f ? 0.f : lower;
    float target;
    if ((state.flags_1360 & 0x8000'0000u) != 0u) {
        state.flags_1360 &= 0x7FFF'FFFFu;
        target = speed;
    } else {
        target = clamp_n(state.target_speed, lower, bound + speed);
    }
    const float coffin = (in.flags_2476 & 0x4000'0000u) != 0u ? s.coffin_acceleration * dt : 0.f;
    const float projection = dot3(in.velocity_416, in.effective_forward);
    const V4 projected = map4(in.effective_forward, projection);
    const float normal_speed = dot3(projected, in.normal_464);
    V4 rejected{};
    for (std::size_t i = 0; i < 4; ++i) rejected[i] = projected[i] - in.normal_464[i] * normal_speed;
    const V4 tangent = normalize_t(rejected, s.normal_threshold);
    const float gravity = clamp_n(-tangent[1] * s.gravity, -s.maximum_gravity_acceleration, s.maximum_gravity_acceleration) * dt;
    if (in.frames_2580 < 30) {
        const float active = in.manual_state_276 == 0.f ? 0.f : 1.f;
        float direction = in.balance > 0.f ? 1.f : -1.f;
        if (0.f > dot3(in.vector_352, tangent)) direction *= -1.f;
        const float angle = std::fabs(in.angle_2652);
        const float within = angle > s.manual_angle_limit ? 0.f : 1.f;
        const float negative_within = angle > s.negative_manual_angle_limit ? 0.f : 1.f;
        float acceleration = ((((in.turn_2672 * in.turn_2672) * s.manual_acceleration) * within) * direction) * active;
        if (acceleration < 0.f) acceleration *= negative_within;
        target = acceleration + target;
    }
    const float friction = -s.surface_friction.evaluate(in.surface_speed) * dt;
    const float surface_delta = gravity > 0.f ? friction + gravity : (friction - gravity >= 0.f ? gravity : friction);
    target = (surface_delta + coffin) + target;
    if (in.elapsed_without_input > s.no_input_delay) target = -std::fma(s.no_input_friction.evaluate(in.surface_speed), dt, -target);
    if (in.balance != 0.f) target = -std::fma(s.manual_friction.evaluate(in.surface_speed), dt, -target);
    state.target_speed = target >= 0.f ? target : 0.f;
    float error = clamp_n(state.target_speed - speed, -bound, bound);
    if (s.override_enabled && (in.flags_2476 & 0x0040'0000u) != 0u && in.normal_464[1] > 0.65f) {
        float goal = s.override_speed * bits(0x3E8E38E4u);
        const float along = dot3(in.velocity_416, in.vector_160);
        bool all = true;
        for (const float t : s.override_direction_threshold) all = all && t > along;
        if (all && 1.f > in.surface_speed) goal *= -1.f;
        error = clamp_n(goal - speed, -0.4f, 0.4f);
    }
    const bool enabled = (in.flags_2468 & 0x6201'0000u) == 0u && (in.flags_2476 & 0x0800'0000u) == 0u && in.wheel_contact_count >= 2;
    const float gain = !enabled ? 0.f : error < 0.f ? s.negative_gain : s.positive_gain;
    const float scalar = ((in.mass * gain) * error) / dt;
    const bool forward = dot3(in.effective_forward, tangent) > 0.f;
    std::array<float, 8> output{};
    for (std::size_t i = 0; i < 4; ++i) output[i] = (forward ? in.effective_forward[i] : -in.effective_forward[i]) * scalar;
    return output;
}

// ================================================================ slide_friction.rs 82D92970
struct SlideFrictionSettings {
    PointGraph<16> angle_response;
    PointGraph<8> speed_response;
    PointGraph<16> time_response;
    float scalar_516{}, heading_time_limit{}, friction{};
};
struct SlideFrictionInput { float heading_time{}; V4 normal{}, velocity{}, side_axis{}; float surface_speed{}, scalar_2764{}; };
inline std::array<float, 8> slide_friction(const SlideFrictionSettings& s, const SlideFrictionInput& i) {
    float y = -1.f > i.normal[1] ? -1.f : i.normal[1];
    y = 1.f < y ? 1.f : y;
    float angle = clamp_n(native_acos(y) * bits(0x3F22F983u), 0.f, 1.f);
    angle = 1.f - s.angle_response.evaluate(angle);
    const float speed = 1.f - s.speed_response.evaluate(i.surface_speed * 0.1f);
    const float time = s.time_response.evaluate(clamp_n(i.heading_time, 0.f, s.heading_time_limit) / s.heading_time_limit);
    const float blend = std::fma(1.f - s.scalar_516, i.scalar_2764, s.scalar_516);
    const float response = angle - speed >= 0.f ? angle : speed;
    const float scalar = -(((time * blend) * response) * s.friction);
    const float normal_speed = dot3(i.velocity, i.normal);
    V4 tangent{};
    for (std::size_t n = 0; n < 4; ++n) tangent[n] = i.velocity[n] - i.normal[n] * normal_speed;
    const float side_speed = dot3(tangent, i.side_axis);
    std::array<float, 8> output{};
    for (std::size_t n = 0; n < 4; ++n) output[n] = (i.side_axis[n] * side_speed) * scalar;
    return output;
}

// ================================================================ pumping.rs CalcPumpForce 82D933D0
struct PumpForceInput { std::uint32_t flags_2476{}; float mode_multiplier{}, pumping_scalar{}, input_scalar_2660{}, timestep{}; V4 direction_432{}, normal_threshold{}; };
inline std::array<float, 8> pump_force(const PumpForceInput& i) {
    const float pumping = (i.flags_2476 & 2u) == 0u ? i.mode_multiplier * i.pumping_scalar : i.pumping_scalar;
    const float scalar = (i.input_scalar_2660 * pumping) / i.timestep;
    const V4 direction = normalize_t(i.direction_432, i.normal_threshold);
    std::array<float, 8> result{};
    for (std::size_t n = 0; n < 4; ++n) result[n] = direction[n] * scalar;
    return result;
}

// ================================================================ straighten.rs 82D92B60
struct StraightenSettings { PointGraph<16> time_response; float opposite_turn_limit{}, time_scalar{}, heading_time_limit{}, strength{}; };
struct StraightenInput { float heading_time{}, scalar_2764{}, turn{}; V4 forward{}, velocity{}, normal{}; };
inline V4 straighten(const StraightenSettings& s, const StraightenInput& i) {
    const float limit = std::fma(1.f - s.time_scalar, i.scalar_2764, s.time_scalar) * s.heading_time_limit;
    const float strength = s.time_response.evaluate(clamp_n(i.heading_time, 0.f, limit) / limit) * s.strength;
    const V4 forward = dot3(i.forward, i.velocity) < 0.f ? V4{-i.forward[0], -i.forward[1], -i.forward[2], -i.forward[3]} : i.forward;
    const float error = dot3(cross4(forward, i.velocity), i.normal);
    V4 output = map4(i.normal, error * strength);
    if (i.turn * error < 0.f) {
        const float scale_ = 1.f - clamp_n(std::fabs(i.turn), 0.f, s.opposite_turn_limit) / s.opposite_turn_limit;
        output = map4(output, scale_);
    }
    return output;
}

// ================================================================ anti_flip.rs 82D94190
struct AntiFlipSettings { PointGraph<8> axis_96_response, axis_64_response; V4 normal_threshold{}; };
struct AntiFlipInput { std::uint32_t flags_2468{}; float balance{}; V4 axis_96{}, axis_64{}, projection_axis_544{}; };
inline V4 anti_flip(const AntiFlipSettings& s, const AntiFlipInput& i) {
    if ((i.flags_2468 & 0x2000'0000u) != 0u) return {};
    const auto project = [&](const V4& axis) {
        const float d = dot3(i.projection_axis_544, axis);
        V4 r{};
        for (std::size_t n = 0; n < 4; ++n) r[n] = axis[n] - i.projection_axis_544[n] * d;
        return normalize_t(r, s.normal_threshold);
    };
    const V4 a = project(i.axis_96), b = project(i.axis_64);
    const auto angle = [](const V4& axis, const V4& projected) {
        float d = dot3(axis, projected);
        d = 0.f > d ? 0.f : d;
        d = 1.f < d ? 1.f : d;
        return native_acos(d) * bits(0x3F22F983u);
    };
    const float sign_a = dot3(i.axis_64, cross4(i.axis_96, a)) >= 0.f ? 1.f : -1.f;
    const float sign_b = dot3(i.axis_96, cross4(i.axis_64, b)) >= 0.f ? 1.f : -1.f;
    const float b_strength = s.axis_64_response.evaluate(angle(i.axis_64, b)) * sign_b;
    const float a_strength = (s.axis_96_response.evaluate(angle(i.axis_96, a)) * sign_a) * (i.balance == 0.f ? 1.f : 0.f);
    V4 out{};
    for (std::size_t n = 0; n < 4; ++n) out[n] = std::fma(i.axis_64[n], a_strength, i.axis_96[n] * b_strength);
    return out;
}

// ================================================================ braking.rs / push.rs / propulsion.rs
struct BrakeSettings { float input_force{}, override_force{}, minimum_speed{}; };
struct BrakeInput { std::uint32_t flags_2468{}; float input_2728{}, signed_speed{}, absolute_body_speed{}, surface_factor{}; Vec3f direction{}; };
inline QueuedForce braking(const BrakeInput& in, const BrakeSettings& s) { // 82D94AE0
    float amount = (in.flags_2468 & 0x4000'0000u) != 0u ? in.input_2728 * s.input_force : 0.f;
    if ((in.flags_2468 & 0x2000'0000u) != 0u) amount = s.override_force;
    const float scaled = in.surface_factor * amount;
    const float sign = in.signed_speed < 0.f ? 1.f : -1.f;
    amount = sign * scaled;
    if (in.absolute_body_speed < s.minimum_speed) amount = 0.f;
    return {2u, {in.direction.x * amount, in.direction.y * amount, in.direction.z * amount}, {}};
}
struct LinearDragSettings { float brake_speed{}, balance_speed{}, comparison_threshold{}, balance_drag{}; };
struct LinearDragInput { std::uint32_t flags_2468{}; float absolute_body_speed{}, balance_2720{}, scalar_2724{}, comparison_scalar{}; };
inline float linear_drag(const LinearDragInput& in, const LinearDragSettings& s) { // 82D94A20
    const bool brake_override = in.absolute_body_speed < s.brake_speed * 2.f && (in.flags_2468 & 0x6000'0000u) != 0u &&
                                !(in.scalar_2724 > 0.f) && in.balance_2720 == 0.f;
    const bool balance_drag = in.balance_2720 != 0.f && in.absolute_body_speed < s.balance_speed && in.comparison_scalar > s.comparison_threshold;
    return brake_override ? 1.f : balance_drag ? s.balance_drag : 0.f;
}
struct PushInput { std::uint32_t flags_2468{}, flags_2472{}; float target_speed{}, current_speed{}, absolute_body_speed{}, scale{}, delta_seconds{}; Vec3f direction{}; };
struct PushLimitsG { float maximum_pushable_speed{}, low_speed_change{}, high_speed_change{}; };
struct PushAcceleration { Vec3f vector{}, local_point{}; bool suppressed{}; };
inline PushAcceleration push_acceleration(const PushInput& in, const PushLimitsG& l) { // 82D948B8
    if ((in.flags_2468 & 0x0200'0000u) == 0u) return {};
    if ((in.flags_2472 & 0x200u) != 0u) { PushAcceleration r{}; r.suppressed = true; return r; }
    const float gap = in.target_speed - in.current_speed;
    float speed_change = gap > 0.f ? gap : 0.f;
    const float speed_fraction = in.current_speed / l.maximum_pushable_speed;
    const float nonnegative = -speed_fraction >= 0.f ? 0.f : speed_fraction;
    const float fraction = 1.f - nonnegative >= 0.f ? nonnegative : 1.f;
    const float limit = std::fma(1.f - fraction, l.low_speed_change, fraction * l.high_speed_change);
    const bool below_lower = speed_change < -limit;
    if (speed_change > limit) speed_change = limit;
    if (below_lower) speed_change = -limit;
    if (in.absolute_body_speed + speed_change > l.maximum_pushable_speed) {
        const float remaining = l.maximum_pushable_speed - in.absolute_body_speed;
        speed_change = remaining >= 0.f ? remaining : 0.f;
    }
    const float force_magnitude = (in.scale * speed_change) / in.delta_seconds;
    PushAcceleration r{};
    r.vector = {in.direction.x * force_magnitude, in.direction.y * force_magnitude, in.direction.z * force_magnitude};
    return r;
}
struct PropulsionSettings { BrakeSettings braking{}; float maximum_pushable_speed{}; std::array<float, 2> mode_speed_changes{}; };
struct PropulsionInput {
    std::uint32_t flags_2468{}, flags_2472{};
    float target_speed{}, signed_speed{}, absolute_body_speed{}, scalar_2660{}, timestep{}, brake_input{};
    Vec3f push_direction{}, brake_direction{};
    float surface_braking_factor{};
};
struct Propulsion { QueuedForce braking{}; PushAcceleration push{}; };
inline Propulsion propulsion(const PropulsionInput& in, const PropulsionSettings& s, bool& push_suppressed) {
    Propulsion p;
    p.braking = braking({in.flags_2468, in.brake_input, in.signed_speed, in.absolute_body_speed, in.surface_braking_factor, in.brake_direction}, s.braking);
    p.push = push_acceleration({in.flags_2468, in.flags_2472, in.target_speed, in.signed_speed, in.absolute_body_speed, in.scalar_2660, in.timestep, in.push_direction},
                               {s.maximum_pushable_speed, s.mode_speed_changes[0], s.mode_speed_changes[1]});
    push_suppressed = p.push.suppressed;
    return p;
}
// 82D39194: returns {manual, queued...}.
inline void submit(const Propulsion& p, const manual::Effect& m, ForceQueue& q) {
    if (m.correction_active) {
        q.append({7u, {m.corrective_force_world[0], m.corrective_force_world[1], m.corrective_force_world[2]},
                  {m.corrective_point_body[0], m.corrective_point_body[1], m.corrective_point_body[2]}});
        return;
    }
    q.append(p.braking);
    q.append({3u, p.push.vector, p.push.local_point});
}

// ================================================================ grounded/state/data.rs PhysicsGroundState
struct PhysicsGroundState {
    V4 collision_force_2528{}, collision_point_2544{};
    std::uint32_t word_2560{}, word_2564{};
    V4 vector_2592{}, vector_2608{}, anti_flip_torque_2624{};
    float steering_push_scalar_2640{}, steering_damped_turn_2644{}, elapsed_2648{}, collision_countdown_2652{};
    float captured_position_x_2656{}, captured_position_z_2660{}, scalar_2664{}, scalar_2668{}, straighten_scale_2672{};
    V4 vector_2688{};
    float scalar_2704{};
    bool flag_2708{}, flag_2720{}, flag_2721{}, flag_2722{}, anti_flip_nudge_applied_2723{}, human_player_2724{},
        controls_latched_2725{}, captured_position_valid_2726{}, pinning_2727{}, was_pinning_2728{}, flag_2729{},
        push_suppressed_2730{}, flag_2731{}, manual_correction_2732{}, manual_opposition_2733{};
    std::int32_t hang_detection_frames_2740{}, hang_force_frames_2744{}, hung_wipeout_frames_2748{}, anti_flip_nudge_frames_2752{};
    void begin_entry() {
        word_2560 = 0; word_2564 = 0; flag_2708 = false; controls_latched_2725 = false; captured_position_valid_2726 = false;
        was_pinning_2728 = false; flag_2731 = false; manual_correction_2732 = false; manual_opposition_2733 = false;
    }
    void finish_entry(std::uint32_t previous_state) {
        straighten_scale_2672 = previous_state == 101u ? bits(0x3E23D70Au) : 1.f;
        steering_push_scalar_2640 = 1.f; steering_damped_turn_2644 = 0.f; elapsed_2648 = 0.f; collision_countdown_2652 = 0.f;
        vector_2592 = {}; vector_2608 = {}; anti_flip_torque_2624 = {};
        hang_detection_frames_2740 = 0; hang_force_frames_2744 = 0; hung_wipeout_frames_2748 = 0; anti_flip_nudge_frames_2752 = 0;
        flag_2721 = false; anti_flip_nudge_applied_2723 = false; push_suppressed_2730 = false;
    }
    // Update prefix 82D37CB4..82D37D28; returns the skeleton flag 16505 signal.
    bool begin_update_at(std::int32_t wheel_contacts, const V4& position) {
        if (!captured_position_valid_2726 && wheel_contacts > 0) {
            captured_position_x_2656 = position[0]; captured_position_z_2660 = position[2]; captured_position_valid_2726 = true;
        }
        anti_flip_torque_2624 = {}; flag_2722 = false; anti_flip_nudge_applied_2723 = false; pinning_2727 = false;
        scalar_2664 = -1.f; flag_2729 = false;
        return elapsed_2648 > bits(0x3D4CCCCDu);
    }
    void finish_update(float timestep_2604) { elapsed_2648 += timestep_2604; }
};

// ================================================================ corrections.rs / ground_correction_math.rs
// ground_correction_math.rs scale_to_magnitude (82D39498..82D394EC).
inline V4 scale_to_magnitude(const V4& v, float squared, float magnitude) {
    const float inverse = inverse_length_squared(squared, 2);
    const float length = squared == 0.f ? 0.f : squared * inverse;
    const float factor = magnitude / length;
    return map4(v, factor);
}
struct AntiFlipNudgeInput { float deck_speed_2652{}; V4 deck_axis_96{}; };
inline void update_anti_flip_nudge(PhysicsGroundState& st, const AntiFlipNudgeInput& in, ForceQueue& q) { // 82D39338
    const float anti_flip_squared = dot3(st.anti_flip_torque_2624, st.anti_flip_torque_2624);
    st.anti_flip_nudge_frames_2752 = anti_flip_squared > 0.f ? static_cast<std::int32_t>(static_cast<std::uint32_t>(st.anti_flip_nudge_frames_2752) + 1u) : 0;
    if (st.anti_flip_nudge_frames_2752 <= 12 || !(in.deck_speed_2652 < bits(0x3F8CCCCDu))) return;
    V4 direction = in.deck_axis_96;
    if (direction[1] > 0.f)
        for (float& lane : direction) lane = std::bit_cast<float>(std::bit_cast<std::uint32_t>(lane) ^ 0x8000'0000u);
    direction[1] = 0.f;
    const float squared = dot3(direction, direction);
    if (!(squared > bits(0x3A83126Fu))) return;
    const V4 force = scale_to_magnitude(direction, squared, 50.f);
    q.append({17u, {force[0], force[1], force[2]}, {}});
    st.anti_flip_nudge_applied_2723 = true;
}
struct HangUpInput { std::uint32_t flags_1516{}; float deck_speed_2652{}, scalar_84{}; bool geometry_axis_dot_positive{}; };
template <class S>
void manage_hang_ups(PhysicsGroundState& st, const HangUpInput& in, S& services) { // 82D39510
    const bool investigating = (in.flags_1516 & 0x0800'0000u) != 0u;
    if (investigating) {
        if (in.deck_speed_2652 < bits(0x3F8CCCCDu) && in.scalar_84 < bits(0x3F666666u) && in.scalar_84 > 0.f)
            st.hang_detection_frames_2740 = static_cast<std::int32_t>(static_cast<std::uint32_t>(st.hang_detection_frames_2740) + 1u);
    } else {
        st.hang_detection_frames_2740 = 0;
    }
    if (st.hang_detection_frames_2740 == 20) { st.hang_force_frames_2744 = 10; st.vector_2608 = services.build_hang_force(); }
    if (st.hang_force_frames_2744 > 0) {
        if (investigating) services.apply_hang_force(st.vector_2608);
        st.hang_force_frames_2744 = static_cast<std::int32_t>(static_cast<std::uint32_t>(st.hang_force_frames_2744) - 1u);
        if (st.hang_force_frames_2744 == 0) st.hang_detection_frames_2740 = 0;
    }
    const bool candidate = in.deck_speed_2652 < bits(0x3F8CCCCDu) && (in.flags_1516 & 0x0C00'0000u) == 0x0C00'0000u && in.geometry_axis_dot_positive;
    const bool hung = candidate ? services.detect_hung_up_geometry() : false;
    st.hung_wipeout_frames_2748 = hung ? static_cast<std::int32_t>(static_cast<std::uint32_t>(st.hung_wipeout_frames_2748) + 1u) : 0;
    if (st.hung_wipeout_frames_2748 > 20) services.request_wipeout();
}
struct HalfpipeWheelCatchInput { std::uint32_t flags_1516{}; float deck_speed_2652{}, deck_x_axis_y{}, deck_y_axis_y{}, signed_deck_distance{}; };
template <class S>
bool manage_halfpipe_wheel_catches(const HalfpipeWheelCatchInput& in, S& services) { // 82D39868
    const bool candidate = (in.flags_1516 & 0x0800'0000u) != 0u && in.deck_speed_2652 < 3.f && std::fabs(in.deck_x_axis_y) < bits(0x3F11EB85u) &&
                           std::fabs(in.deck_y_axis_y) < bits(0x3DF5C28Fu) && in.signed_deck_distance < bits(0x3DE147AEu) && in.signed_deck_distance > 0.f;
    if (!candidate) return false;
    services.apply_wheel_catch_displacement(services.wheel_catch_displacement());
    return true;
}
struct PinningInput { std::uint32_t flags_2488{}; std::int32_t frames_since_teleport_2584{}; std::uint32_t flags_2472{}; };
template <class S>
void consider_pinning(PhysicsGroundState& st, const PinningInput& in, S& services) { // 82D39A18
    // 82D39A30 lbz 0x9B8 + clrlwi 31: the low bit of Processed2488's big-endian high byte = word bit 24 (0x01000000,
    // the off-board packet bit main.cpp publishes with replace_bit(flags_2488, 24, ...)), not bit 0.
    if ((in.flags_2488 & (::skate3::viewer::reference::rust_parity::pinning_exit_bit0 ? 1u : 0x0100'0000u)) != 0u) { st.pinning_2727 = false; st.was_pinning_2728 = false; return; }
    if (st.human_player_2724 && in.frames_since_teleport_2584 < 90) {
        const bool eligible = st.was_pinning_2728 || in.frames_since_teleport_2584 < 30;
        const bool controls_seen = in.frames_since_teleport_2584 > 0 && (in.flags_2472 & 0x0080'0000u) == 0u;
        st.controls_latched_2725 = st.controls_latched_2725 || controls_seen;
        if (eligible && st.captured_position_valid_2726 && !st.controls_latched_2725) {
            services.pin_to_captured_position(st.captured_position_x_2656, st.captured_position_z_2660);
            st.pinning_2727 = true;
        }
    }
    st.was_pinning_2728 = st.pinning_2727;
}
// ground_correction_math.rs pinning_velocity (82D39B04..82D39B8C).
inline V4 pinning_velocity(const V4& position, float captured_x, float captured_z, float dt) {
    const V4 target{captured_x, position[1], captured_z, 0.f};
    const float inverse_dt = reciprocal_refined(dt);
    V4 out{};
    for (std::size_t i = 0; i < 4; ++i) out[i] = (target[i] - position[i]) * inverse_dt;
    return out;
}
// wheel_catch_displacement (82D39950..82D399FC).
inline V4 wheel_catch_displacement(const V4& deck_y, const V4& deck_z) {
    V4 signed_z = deck_z;
    if (!(deck_z[1] > 0.f))
        for (float& lane : signed_z) lane = std::bit_cast<float>(std::bit_cast<std::uint32_t>(lane) ^ 0x8000'0000u);
    V4 c{};
    c[0] = std::fma(-signed_z[2], deck_y[1], signed_z[1] * deck_y[2]);
    c[1] = std::fma(-signed_z[0], deck_y[2], signed_z[2] * deck_y[0]);
    c[2] = std::fma(-signed_z[1], deck_y[0], signed_z[0] * deck_y[1]);
    c[3] = std::fma(-signed_z[3], deck_y[3], signed_z[3] * deck_y[3]);
    return map4(c, bits(0x3BE56042u));
}
// collision_force_projection (82D38E18..82D38EA8).
inline float collision_force_projection(const V4& force, const V4& velocity) {
    const float squared = dot3(force, force);
    const float inverse = inverse_length_squared(squared, 2);
    const float length = squared == 0.f ? 0.f : squared * inverse;
    const V4 direction = length > bits(kNormalThresholdWord) ? map4(force, inverse) : V4{};
    return dot3(direction, velocity);
}

// ================================================================ grounded/state/motion.rs
inline V4 entry_angular_velocity(const V4& normal, const V4& angular) { // 82D37604..
    const float speed = dot3(normal, angular);
    return {normal[0] * speed, normal[1] * speed, normal[2] * speed, 0.f};
}
inline float entry_target_speed(const V4& velocity, const V4& normal, const V4& forward) {
    const float along_normal = dot3(velocity, normal);
    V4 tangent{};
    for (std::size_t i = 0; i < 4; ++i) tangent[i] = velocity[i] - normal[i] * along_normal;
    const float raw = std::fabs(dot3(velocity, forward));
    const float planar = std::fabs(dot3(tangent, forward));
    return raw - planar >= 0.f ? planar : raw;
}
// air/state/math.rs clamp_jump_velocity (GroundAnimation Exit 82D33DB8 / Ground Exit 82D37B20):
// the current velocity scaled down to the reference speed (lengths: vmsum3fp + vrsqrte, two refinements).
inline V4 clamp_jump_velocity(const V4& reference, const V4& current) {
    const float reference_speed = length(reference);
    const float speed = length(current);
    const float denominator = speed - 1.f >= -0.f ? speed : 1.f;
    const float scale_ = denominator > reference_speed ? reference_speed / denominator : 1.f;
    return map4(current, scale_);
}
// PredictFutureDeck 82D38630: nullopt when the source keeps both skeleton targets.
inline std::optional<V4> future_deck_displacement(const ForceQueue& q, float mass, float dt, const V4& normal, bool pushing, bool manual_correction) {
    if (pushing || manual_correction) return std::nullopt;
    V4 sum{};
    for (std::size_t n = 0; n < q.count; ++n) {
        const auto& v = q.entries[n].force_world;
        sum[0] += v.x; sum[1] += v.y; sum[2] += v.z; sum[3] += 0.f;
    }
    float r = anim::input::reciprocal_estimate(mass);
    for (int k = 0; k < 2; ++k) r = std::fma(r, std::fma(-mass, r, 1.f), r);
    const float scale_ = r * dt;
    const V4 delta = map4(sum, scale_);
    const float projection = dot3(delta, normal);
    V4 out{};
    for (std::size_t i = 0; i < 3; ++i) out[i] = (delta[i] - normal[i] * projection) * dt;
    return out;
}

// ================================================================ output.rs FillPhysOut 82D3A388 (subset read by the viewer)
struct GroundOutput {
    bool is_push_accelerating{}, is_at_pushable_speed{};
    bool wall_ride_exit{}, anti_flip_nudge_present{}, is_pinning{};
    V4 anti_flip_torque{};
    float time_to_skitch{}, skitch_spline_height{}, processed_scalar_2720{};
    bool flag_84{}, manual_correction_78{}, is_grabbing_object{}, manual_opposition_168{}, push_suppressed_596{};
};
inline GroundOutput fill_output(const PhysicsGroundState& st, float absolute_body_speed_2616, float scalar_2720, const std::array<float, 2>& pushable_terms) {
    GroundOutput o;
    o.is_push_accelerating = st.flag_2721;
    o.is_at_pushable_speed = absolute_body_speed_2616 < pushable_terms[0] + pushable_terms[1];
    o.wall_ride_exit = st.flag_2720;
    o.anti_flip_nudge_present = st.anti_flip_nudge_applied_2723;
    o.is_pinning = st.pinning_2727;
    o.anti_flip_torque = st.anti_flip_torque_2624;
    o.time_to_skitch = st.scalar_2664;
    o.skitch_spline_height = st.scalar_2668;
    o.processed_scalar_2720 = scalar_2720;
    o.flag_84 = st.flag_2731;
    o.manual_correction_78 = st.manual_correction_2732;
    o.is_grabbing_object = st.flag_2729;
    o.manual_opposition_168 = st.manual_opposition_2733;
    o.push_suppressed_596 = st.push_suppressed_2730;
    return o;
}

// ================================================================ settings.rs (stock bindings)
struct WallRideSettings {
    PointGraph<8> anti_gravity_vs_time;
    float max_dot_floor_wall{}, foot_force_time{}, auto_jump_height{}, max_time{}, velocity_time_to_consider{}, auto_jump_y_down_scalar{}, auto_jump_force{};
};
struct Settings {
    SteeringSettings steering;
    SpeedWobbleSettings wobble;
    PropulsionSettings propulsion;
    GroundForceSettings force;
    SpeedModelSettings speed;
    SlideFrictionSettings slide;
    StraightenSettings straighten_;
    HeadingSettings heading;
    AntiFlipSettings anti_flip_;
    manual::Settings manual_;
    manual::Mode manual_mode;
    LinearDragSettings drag;
    float collision_duration{}, collision_scale{}, contact_force_time{};
    std::array<std::uint32_t, 3> wheel_material{}; // static, dynamic friction, restitution words
    float foot_force_offset{}, absorption_front{}, absorption_rear{}, surface_braking_factor{};
    float wobble_activation{}, wobble_amplitude{};
    float speed_model_reset_force_squared{bits(0x37800000u)}; // live 82098D0C
    // Ground Enter (entry.rs EntrySettings) and Exit / Fill bindings.
    float deck_angular_drag{}, powerslide_exit{}, unintentional_pump_scalar{};
    std::array<float, 2> pushable_speed_terms{};
    float force_point_y_offset{}; // physicsdeck "debug" DeckForceYOffset, stock 0 (deck_force_y_offset)
    bool auto_push_enabled{};     // physics_mode AutoPushEnabled (layout +109): Easy 1, the other modes 0
    float auto_push_speed{};      // physics_push layout +0 (Hash_501D5581043D7D3C, 8 m/s): the Fill's Processed2652 bound
    // The Y offset Skateboard::ApplyForces 82C03718 adds to every queued board force's point
    // (vaddfp128 82C037EC). RECOVERED (TU3 listing; Wispp, skate2-rust-port 0.3.3 settings.rs
    // force_point_y_offset): the Skateboard constructor binds +0x554 to FindCollection(physicsdeck,
    // "debug") (82C0114C..82C01178, key 550740B00AA8D4AC), not "default"; ApplyForces reads
    // DeckForceYOffset from it (82C0373C..82C03778) and takes the shared Attrib default 830D0850
    // (0.0 in the image) when the collection or field is missing. Stock "debug" has neither the
    // field nor a parent, so every board force (pushes included) acts at the deck's centre of mass,
    // not 5 cm above it ("default" holds 0.05: reading it pitched the board on each push).
    static float deck_force_y_offset(const anim::StockCollections& d) {
        const auto& db = d.database();
        const std::uint64_t class_id = anim::numeric_name("physicsdeck"), field_id = anim::numeric_name("DeckForceYOffset");
        std::uint64_t key = anim::numeric_name("debug");
        for (std::size_t step = 0; step <= db.collections().size(); ++step) {
            const auto* item = db.find_collection(class_id, key);
            if (!item) return 0.f;
            if (item->own(field_id)) return d.real("physicsdeck", "debug", "DeckForceYOffset");
            if (item->parent == 0) return 0.f;
            key = item->parent;
        }
        return 0.f;
    }
    static Settings load(const anim::StockCollections& d, const char* mode, const char* surface) {
        const auto f = [&](const char* c, const char* n) { return d.real(c, "default", n); };
        const auto m = [&](const char* n) { return d.real("physics_mode", mode, n); };
        const auto s_ = [&](const char* n) { return d.real("physics_surfaces", surface, n); };
        const V4 threshold = normal_threshold();
        Settings s;
        s.foot_force_offset = f("physics_feet", "FootForceOffset");
        s.absorption_front = f("physics_feet", "AbsorptionFootForceScalar");
        s.absorption_rear = f("physics_feet", "AbsorptionFootForceRearScalar");
        s.surface_braking_factor = s_("BrakingScalar");
        s.steering = SteeringSettings::load(d);
        s.wobble.frequency_time = curve8(d, "physics_speed_wobble", "FrequencyVsTime");
        s.wobble.frequency_speed = curve8(d, "physics_speed_wobble", "FrequencyVsSpeed");
        s.wobble.amplitude_time = curve8(d, "physics_speed_wobble", "AmplitudeVsTime");
        s.wobble.amplitude_speed = curve8(d, "physics_speed_wobble", "AmplitudeVsSpeed");
        s.wobble.tightness_threshold = f("physics_speed_wobble", "TruckTightnessSpeedMaxAdjust");
        s.wobble.time_range = f("physics_speed_wobble", "TimeMax");
        s.wobble.speed_range = f("physics_speed_wobble", "SpeedRange");
        s.wobble.frequency_scale = f("physics_speed_wobble", "MaxFrequency");
        s.wobble.amplitude_scale = f("physics_speed_wobble", "MaxAmplitude");
        s.wobble.crouch_threshold = f("physics_speed_wobble", "CrouchStartSpeedMaxAdjust");
        s.wobble.height_min = f("physics_speed_wobble", "CrouchMin");
        s.wobble.height_max = f("physics_speed_wobble", "CrouchMax");
        s.propulsion.braking = {f("physics_brakes", "FootBrakeForce"), f("physics_brakes", "TailBrakeForce"), f("physics_brakes", "SlowSpeed")};
        s.propulsion.maximum_pushable_speed = f("physics_push", "MaxPushableSpeed");
        s.propulsion.mode_speed_changes = {m("MaxPushDVStart"), m("MaxPushDVEnd")};
        s.force = {f("physics_feet", "LandingForceTime"), f("physics_feet", "MinForce"), f("physics_feet", "MaxLandingForce"), threshold};
        auto& sp = s.speed;
        sp.negative_gain = f("physics_speed_conservation", "NegativeGeneralAmount");
        sp.maximum_gravity_acceleration = f("physics_speed_conservation", "MaxGravityAcceleration");
        sp.gravity = f("physics_speed_conservation", "Gravity");
        sp.positive_gain = f("physics_speed_conservation", "GeneralAmount");
        sp.coffin_acceleration = f("physics_speed_conservation", "CoffinAcceleration");
        sp.speed_error_bound = s_("Friction_MaxSpeedChange");
        sp.surface_friction = curve8k(d, "physics_surfaces", surface, "FrictionVsSpeedNew");
        sp.manual_acceleration = f("physics_manual", "SpinCorrectiveForce");
        sp.negative_manual_angle_limit = f("physics_manual", "MinSpeedForCorrection");
        sp.manual_angle_limit = f("physics_manual", "MaxSpeedForCorrection");
        sp.no_input_delay = f("physics_friction", "NoInputTime");
        sp.no_input_friction = curve8(d, "physics_friction", "FrictionVsSpeed_NoInput");
        sp.manual_friction = curve8(d, "physics_friction", "FrictionVsSpeed_Manual");
        sp.override_enabled = d.boolean("physics_mode", mode, "MotorEnabled");
        sp.override_speed = m("MotorTopSpeed");
        sp.normal_threshold = threshold;
        sp.override_direction_threshold = {};
        s.slide.angle_response = curve16(d, "physics_friction", "SlideVsNormal");
        s.slide.speed_response = curve8(d, "physics_friction", "SlideVsSpeed");
        s.slide.time_response = curve16(d, "physics_heading", "SideFrictionFactor");
        s.slide.scalar_516 = f("physicswheels", "SoftestWheelSideFrictionScalar");
        s.slide.heading_time_limit = s_("StraightenOut_ForceTime");
        s.slide.friction = s_("SideFriction_Scalar");
        s.straighten_.time_response = curve16(d, "physics_heading", "StraightenOutForce");
        s.straighten_.opposite_turn_limit = f("physics_heading", "StraightenMaxTurnInput");
        s.straighten_.time_scalar = f("physicswheels", "SoftestWheelStraightenOutTimeScalar");
        s.straighten_.heading_time_limit = s_("StraightenOut_ForceTime");
        s.straighten_.strength = s_("StraightenOut_Scalar");
        auto& h = s.heading;
        h.manual_wrong_wheel_scalar = f("physics_manual", "SpinNoLiftScalar");
        h.manual_damping = f("physics_manual", "ManualSpinBlendSpeed");
        h.speed_max = f("physics_heading", "HeadingAdjustMaxSpeed");
        h.heading_strength = f("physics_heading", "HeadingAdjustFactor");
        h.turn_strength = f("physics_heading", "TurnTorqueScalar");
        h.angular_response = curve8(d, "physics_heading", "TurnTorqueVsNegAngVel");
        h.manual_response = curve8(d, "physics_manual", "SpinVsSpeed");
        h.inclination_response = curve8(d, "physics_heading", "HeadingAdjustVsSlope");
        h.speed_response = curve8(d, "physics_heading", "HeadingAdjustVsSpeed");
        h.normal_threshold = threshold;
        s.anti_flip_ = {curve8(d, "physics_feet", "AntiFlipTorqueX"), curve8(d, "physics_feet", "AntiFlipTorqueZ"), threshold};
        s.manual_ = manual::Settings::load(d);
        s.manual_mode = manual::Mode::load(d, mode);
        s.drag = {f("physics_brakes", "SlowSpeed"), f("physics_brakes", "ManualSpinDragSpeed"), f("physics_brakes", "ManualSpinDragNormal"),
                  f("physics_brakes", "ManualSpinDrag")};
        s.collision_duration = f("physics_collision", "CollisionTorqueMaxTime");
        s.collision_scale = f("physics_collision", "CollisionTorqueFadeoff");
        s.contact_force_time = f("physics_feet", "MaxTimeWallRidingForFootForce");
        s.wheel_material = {std::bit_cast<std::uint32_t>(s_("WheelStaticFriction")), std::bit_cast<std::uint32_t>(s_("WheelDynamicFriction")),
                            std::bit_cast<std::uint32_t>(f("physicswheels", "WheelRestitution"))};
        s.wobble_activation = m("Hash_77AFCE78FE1206CA");
        s.wobble_amplitude = m("Hash_5B57F2CCCCEEF430");
        s.deck_angular_drag = f("physicsdeck", "DeckAngularDrag") * bits(0x426FFFFFu);
        s.powerslide_exit = f("physics_manual", "PowerslideExitScalar");
        s.unintentional_pump_scalar = m("UnintentionalPumpScalar");
        s.pushable_speed_terms = {f("physics_push", "MaxPushableSpeed_CameraDelta"), f("physics_push", "MaxPushableSpeed")};
        s.force_point_y_offset = deck_force_y_offset(d);
        s.auto_push_enabled = d.boolean("physics_mode", mode, "AutoPushEnabled");
        s.auto_push_speed = f("physics_push", "Hash_501D5581043D7D3C");
        return s;
    }
};

// ================================================================ board.rs / ordinary.rs 82D38800
struct GroundContactFrame { V4 vector_8032{}, vector_8048{}, vector_8064{}; std::uint32_t word_8080{}; bool flag_8084{}; float scalar_2752{}, scalar_2756{}; };
struct GroundContactResponse { bool active_2731{}; QueuedForce tag_16_force{16u, {}, {}}; V4 vector_2688{}; float scalar_2704{}; bool animated_board_2708{}; };
struct CollisionForceResponse { V4 force_2528{}, point_2544{}, vector_2592{}; };

// ---------------------------------------------------------------- collision response 82D944E8
// Transcribed from the TU3 listing 82D944E8..82D948B0 (RECOVERED arithmetic; the reference
// skate-core riding/collision_response.rs was read only to locate it). Callers: PhysicsGround
// UpdateSkateboard 82D38D9C, GroundAnimation 82D340A8 (non-jump branch), SlideGround 82D3AF98,
// PhysicsAir UpdateSkateboard 82D34B50 (and the grind substate / Nonspecific, not wired here).
// Settings: the caller's +32 layout read at +0 / +4 / +8 / +12 and the eight-point curve at +704 / +736;
// bound to physics_collision MaxVelDelta / ForceYOffset / CollisionForceScalar / TargetDisplacementVel /
// CollisionTorqueVsAngle by the reference's names (INFERRED binding).
struct CollisionResponseSettings {
    float max_velocity_delta{}, force_y_offset{}, force_scalar{}, target_displacement_velocity{};
    PointGraph<8> torque_vs_angle;
    static CollisionResponseSettings load(const anim::StockCollections& d) {
        const auto f = [&](const char* n) { return d.real("physics_collision", "default", n); };
        CollisionResponseSettings s;
        s.max_velocity_delta = f("MaxVelDelta");
        s.force_y_offset = f("ForceYOffset");
        s.force_scalar = f("CollisionForceScalar");
        s.target_displacement_velocity = f("TargetDisplacementVel");
        s.torque_vs_angle = curve8(d, "physics_collision", "CollisionTorqueVsAngle");
        return s;
    }
};
struct CollisionResponseInput {
    std::uint32_t flags_2472{};
    V4 displacement_736{};   // Processed736 (Skeleton16272 when SkeletonCollision+4077, else 0)
    V4 velocity_416{};       // Processed416 (deck velocity tangential to the reckoning ground normal)
    V4 forward_448{};        // Processed448 (BoardToolkit travel direction)
    V4 up_544{};             // Processed544 (Reckoning96)
    V4 ground_normal{};      // the caller's Reckoning1216
    float timestep_2604{}, mass_2660{};
};
struct CollisionResponseResult { bool applied{}; V4 force{}, point{}, angular{}, target_velocity{}; };
// nullopt: the two early returns (no Processed2472 bit 17, or the displacement within 1.5258789e-5 of the
// ground normal) that write nothing; `applied` is the native return value (false when the velocity change is
// below 0.01, which still writes a zero force, the point and the yaw displacement).
inline std::optional<CollisionResponseResult> collision_response(const CollisionResponseSettings& s, const CollisionResponseInput& in) {
    if ((in.flags_2472 & 0x0002'0000u) == 0u) return std::nullopt;            // 82D944F8..8510
    const float projection = dot3(in.displacement_736, in.ground_normal);    // 82D94548
    V4 displaced{};
    for (std::size_t i = 0; i < 4; ++i) displaced[i] = in.displacement_736[i] - in.ground_normal[i] * projection;
    const float distance = length(displaced);                                // 82D94560..9598
    if (distance < bits(0x37800000u)) return std::nullopt;                    // 82098D0C, fcmpu / blt
    const float inverse = bits(0x3F800000u) / distance;                       // fdivs 8231A844 (1.0)
    const V4 direction = map4(displaced, inverse);
    const float toward = dot3(in.velocity_416, direction);
    CollisionResponseResult r;
    V4 tangent{};
    for (std::size_t i = 0; i < 4; ++i) tangent[i] = in.velocity_416[i] - direction[i] * toward;
    for (std::size_t i = 0; i < 4; ++i) r.target_velocity[i] = std::fma(direction[i], s.target_displacement_velocity, tangent[i]);
    V4 delta{};
    // 82D94670 fcmpu / ble: only an ordered toward <= target keeps the velocity change.
    if (toward <= s.target_displacement_velocity)
        for (std::size_t i = 0; i < 4; ++i) delta[i] = (r.target_velocity[i] - in.velocity_416[i]) * s.force_scalar;
    const float magnitude = length(delta);
    const float inverse_dt = reciprocal_refined(in.timestep_2604);           // vrefp, two refinements
    for (std::size_t i = 0; i < 4; ++i) r.force[i] = inverse_dt * (delta[i] * in.mass_2660);
    // 82D94770 fcmpu / bge 820D71E8 (0.01): below it the force is zero and the result false.
    if (magnitude >= bits(0x3C23D70Au)) {
        r.applied = true;
        const float clamp = magnitude <= s.max_velocity_delta ? bits(0x3F800000u) : s.max_velocity_delta / magnitude;
        r.force = map4(r.force, clamp);
    } else {
        r.force = {};
    }
    r.point = {0.f, s.force_y_offset, 0.f, 0.f};
    // 82D94838..48A4: AngleBetweenVectors 8296EC98 (Processed448, direction, about Processed544), Angle::Normalize
    // 8258DB98, |angle| x 822F8610 (1/pi) through the curve, signed by the angle (fsel).
    const float angle = manual::normalize(signed_angle(in.forward_448, direction, in.up_544));
    const float amount = s.torque_vs_angle.evaluate(std::fabs(angle) * bits(0x3EA2F983u));
    r.angular = map4(in.up_544, angle >= -0.f ? amount : -amount);
    return r;
}
struct GroundForceFrame {
    float argument_1_2752{}, processed_2776{}, processed_2780{}, previous_state_scalar_56{};
    float ground_scalar_1216{}, ground_scalar_1232{}, ground_scalar_1236{}, ground_scalar_1240{}, balance_2720{}, surface_speed_2656{};
    V4 axis_384{}, velocity_400{}, axis_544{};
};
struct BoardInput {
    GroundContactFrame contact{};
    V4 ground_vector_1216{};
    PropulsionInput propulsion{};
    GroundForceFrame ground_force_{};
    SpeedModelInput speed_model_{};
    SlideFrictionInput slide_friction_{};
    PumpForceInput pump_force_{};
    StraightenInput straighten_{};
    HeadingInput heading{};
    AntiFlipInput anti_flip_{};
    manual::Input manual_{};
    LinearDragInput ground_drag{};
    float contact_time_2756{};
    std::uint32_t trajectory_state_1776_bits{};
    AntiFlipNudgeInput anti_flip_nudge{};
    HangUpInput hang_up{};
    HalfpipeWheelCatchInput halfpipe_wheel_catch{};
    PinningInput pinning{};
};
struct Components {
    SpeedModelState& speed_model_;
    manual::State& manual_;
    float& heading_previous;
    ForceQueue& force_queue;
};
enum class Outcome { animated, collision, ordinary };
struct BoardResult {
    Outcome outcome{Outcome::ordinary};
    bool tag_15_queued{};
    bool manual_correction{};
    std::uint32_t terminal_force_tag{};
    bool terminal_force_queued{};
    bool speed_model_reset{};
    float drag{};           // the drag applied with SetLinearDrag (ordinary path)
    manual::Effect manual_effect{};
    V4 heading_torque{};    // 82D92CF8 result applied with 82C07000 (diagnostic)
};
inline float first_balance_selector(float value) { return value <= 0.f ? (value >= -0.f ? 1.f : 2.f) : 0.f; }
inline float second_balance_selector(float value) { const float nonnegative = value <= 0.f ? 1.f : 2.f; return value >= -0.f ? nonnegative : 0.f; }
inline std::pair<std::array<float, 8>, std::array<float, 8>> ground_forces(const GroundForceSettings& s, const GroundForceFrame& fr) {
    float side_scalar = 0.f;
    if (fr.processed_2776 == 0.f || fr.processed_2780 < 0.f) {
        const float value = fr.ground_scalar_1232 * fr.previous_state_scalar_56;
        side_scalar = -value >= 0.f ? 0.f : value;
    }
    const auto common = [&](float application_z, float argument_3, float argument_4) {
        return GroundForceInput{fr.argument_1_2752, application_z, argument_3, argument_4, fr.balance_2720, fr.surface_speed_2656, fr.axis_384, fr.velocity_400, fr.axis_544};
    };
    const auto first = ground_force(s, common(fr.ground_scalar_1216, side_scalar, first_balance_selector(fr.balance_2720)));
    const auto second = ground_force(s, common(-fr.ground_scalar_1240, fr.ground_scalar_1236 * side_scalar, second_balance_selector(fr.balance_2720)));
    return {first, second};
}
// Steering prefix of 82D38800: SteeringTilt 82D92440 (push scalar 2640 / damped
// turn 2644), SpeedWobble with the COM height 82D38838, truck targets 82C040F0.
inline float steer(const Settings& s, const SteeringInput& steering, SpeedWobbleInput wobble_input, float& push_scalar_2640, float& damped_turn_2644,
                   SpeedWobbleState& wobble, TruckSteeringState& trucks, std::uint32_t flags_2468, std::uint32_t flags_2472,
                   SpeedWobbleInput* traced = nullptr) {
    const float tilt = calculate_tilt(s.steering, steering, &push_scalar_2640, &damped_turn_2644);
    wobble_input.tilt = tilt;
    wobble_input.activation_threshold = s.wobble_activation;
    wobble_input.amplitude_multiplier = s.wobble_amplitude;
    if (traced) *traced = wobble_input;
    const float wobbled = speed_wobble(wobble, s.wobble, wobble_input);
    trucks.update(wobbled, s.steering.tilt_blending, flags_2468, flags_2472);
    return wobbled;
}
// Services (Sv) the remainder calls, in native order:
//   set_contact_wheel_materials(); contact_response(frame, previous_2688) -> GroundContactResponse;
//   update_body_accumulator(); animated(vector_2688) (82C04168, Processed400, SetLinearDrag 0, the
//   wall-jump launch); collision_force(ground_vector_1216) -> optional<CollisionForceResponse>;
//   apply_vector_82c07000(V4); apply_angular_displacement_82c075b8(V4); angle_between(a, b, axis);
//   set_linear_drag(drag); hang-up services (build_hang_force, apply_hang_force, detect_hung_up_geometry,
//   request_wipeout), halfpipe (wheel_catch_displacement, apply_wheel_catch_displacement = 82C075B8),
//   pin_to_captured_position(x, z) (82C04168 with pinning_velocity).
template <class Sv>
BoardResult update_after_steering(PhysicsGroundState& st, Components c, const Settings& s, BoardInput in, Sv& sv) {
    BoardResult r;
    sv.set_contact_wheel_materials();
    const GroundContactResponse contact = sv.contact_response(in.contact, st.vector_2688);
    st.flag_2731 = contact.active_2731;
    st.vector_2688 = contact.vector_2688;
    st.scalar_2704 = contact.scalar_2704;
    st.flag_2708 = contact.animated_board_2708;
    st.flag_2720 = false;
    sv.update_body_accumulator();
    if (st.flag_2708) {
        sv.animated(st.vector_2688);
        st.flag_2720 = true;
        r.outcome = Outcome::animated;
        return r;
    }
    if (const auto collision = sv.collision_force(in.ground_vector_1216)) {
        st.collision_force_2528 = collision->force_2528;
        st.collision_point_2544 = collision->point_2544;
        st.vector_2592 = collision->vector_2592;
        st.collision_countdown_2652 = s.collision_duration;
        sv.apply_vector_82c07000(collision->vector_2592);
        c.speed_model_.flags_1360 |= 0x8000'0000u;
        r.tag_15_queued = c.force_queue.append({15u, {collision->force_2528[0], collision->force_2528[1], collision->force_2528[2]},
                                                {collision->point_2544[0], collision->point_2544[1], collision->point_2544[2]}});
        const float projection = collision_force_projection(collision->force_2528, in.ground_force_.velocity_400);
        st.flag_2722 = projection < -0.75f;
        r.outcome = Outcome::collision;
        return r;
    }
    // ---- ordinary.rs
    bool suppressed = false;
    const Propulsion prop = propulsion(in.propulsion, s.propulsion, suppressed);
    st.push_suppressed_2730 = suppressed;
    const auto [ground_a, ground_b] = ground_forces(s.force, in.ground_force_);
    in.speed_model_.manual_state_276 = c.manual_.angular_correction;
    const auto speed_force = speed_model(c.speed_model_, s.speed, in.speed_model_);
    in.slide_friction_.heading_time = st.elapsed_2648;
    const auto slide_force = slide_friction(s.slide, in.slide_friction_);
    const auto pump = pump_force(in.pump_force_);
    in.straighten_.heading_time = st.elapsed_2648;
    const V4 straight = straighten(s.straighten_, in.straighten_);
    const V4 scaled_straighten = map4(straight, st.straighten_scale_2672);
    const V4 heading = heading_torque(s.heading, in.heading, c.heading_previous);
    r.heading_torque = heading;
    const V4 flip = anti_flip(s.anti_flip_, in.anti_flip_);
    st.anti_flip_torque_2624 = flip;
    in.manual_.powersliding = false;
    const manual::Effect m = manual::calculate(c.manual_, s.manual_, s.manual_mode, in.manual_,
                                               [&](const V4& a, const V4& b, const V4& axis) { return sv.angle_between(a, b, axis); });
    r.manual_effect = m;
    st.manual_correction_2732 = m.correction_active;
    st.manual_opposition_2733 = m.opposing_motion_without_correction;
    const float drag = linear_drag(in.ground_drag, s.drag);
    if (m.correction_active) {
        const std::size_t before = c.force_queue.count;
        submit(prop, m, c.force_queue);
        r.terminal_force_queued = c.force_queue.count != before;
    } else {
        const V4 push{prop.push.vector.x, prop.push.vector.y, prop.push.vector.z, 0.f};
        const float push_squared = dot3(push, push);
        if (push_squared > 1.f) st.flag_2721 = true;
        update_anti_flip_nudge(st, in.anti_flip_nudge, c.force_queue);
        if (in.contact_time_2756 < s.contact_force_time) {
            c.force_queue.append(force_record(4u, ground_a));
            c.force_queue.append(force_record(5u, ground_b));
        }
        submit(prop, m, c.force_queue);
        // apply_body_vectors
        if (st.collision_countdown_2652 > 0.f) {
            st.collision_countdown_2652 -= in.propulsion.timestep;
            st.vector_2592 = map4(st.vector_2592, s.collision_scale);
            sv.apply_vector_82c07000(st.vector_2592);
        }
        sv.apply_vector_82c07000(scaled_straighten);
        sv.apply_vector_82c07000(heading);
        sv.apply_angular_displacement_82c075b8(flip);
        sv.apply_angular_displacement_82c075b8(m.angular_displacement);
        if ((in.trajectory_state_1776_bits & 0x8000'0000u) == 0u) c.force_queue.append(force_record(6u, speed_force));
        c.force_queue.append(force_record(1u, slide_force));
        c.force_queue.append(force_record(8u, pump));
        QueuedForce contact_force = contact.tag_16_force;
        contact_force.tag = 16u;
        r.terminal_force_queued = c.force_queue.append(contact_force);
    }
    sv.set_linear_drag(drag);
    r.drag = drag;
    // update_speed_model_reset
    const V4 combined{(prop.push.vector.x + prop.braking.force_world.x) + pump[0], (prop.push.vector.y + prop.braking.force_world.y) + pump[1],
                      (prop.push.vector.z + prop.braking.force_world.z) + pump[2], pump[3]};
    const float squared = dot3(combined, combined);
    if (squared > s.speed_model_reset_force_squared) {
        c.speed_model_.flags_1360 |= 0x8000'0000u;
        r.speed_model_reset = true;
    }
    manage_hang_ups(st, in.hang_up, sv);
    manage_halfpipe_wheel_catches(in.halfpipe_wheel_catch, sv);
    consider_pinning(st, in.pinning, sv);
    r.manual_correction = m.correction_active;
    r.terminal_force_tag = m.correction_active ? 7u : 16u;
    return r;
}

} // namespace skate3::viewer::reference::ground
