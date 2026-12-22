// Air family (motion_air_execute.rs, motion_air_leg.rs, motion_spin.rs,
// motion_air_dismounting.rs, motion_hippy_jump.rs, motion_finger_flip.rs,
// skate-core animation/air_leg_extension.rs). RECOVERED per reference; the
// arithmetic follows the reference HOST policy (std::fma exactly where the
// reference uses mul_add, binary32 throughout).
#include "skate3/anim/motion/air.hpp"
#include "skate3/anim/input/native_math.hpp"
#include "skate3/anim/motion_host.hpp"
#include "skate3/anim/stock_collections.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace skate3::anim::motion::air {

namespace {

constexpr float bits(std::uint32_t word) { return std::bit_cast<float>(word); }

// skate-core point_graph.rs PointGraph::evaluate (TU3 82481E10), via the
// already-ported evaluator in input/native_math.hpp.
template <std::size_t N>
float evaluate(const PointGraph<N>& graph, float input) {
    return input::PointGraph<N>{graph.x, graph.y}.evaluate(input);
}

// skate-core physics/native_arithmetic.rs dot3: left-to-right, unfused.
float dot3(const std::array<float, 4>& left, const std::array<float, 4>& right) {
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

// air_leg_extension.rs maximum/minimum (FSEL on the difference).
float maximum(float a, float b) { return a - b >= 0.f ? a : b; }
float minimum(float a, float b) { return b - a >= 0.f ? a : b; }

// motion_spin.rs clamp (FSEL low then high).
float spin_clamp(float v, float low, float high) {
    v = low - v >= 0.f ? low : v;
    return high - v >= 0.f ? v : high;
}

// motion_spin.rs update_influence, 82BABC68..BD9C: first clamp acceleration,
// then change, then [0,1].
void update_influence(float& value, float& delta, float target, float blend, const SpinSettings& s) {
    const float desired = std::fma(blend, target, (1.f - blend) * value) - value;
    delta = spin_clamp(desired, delta - s.maximum_acceleration, delta + s.maximum_acceleration);
    const float next = spin_clamp(value + delta, value - s.maximum_delta, value + s.maximum_delta);
    value = spin_clamp(next, 0.f, 1.f);
}

constexpr const char* spin_front = "IA_BODYSPIN_OLLIE_FS_0_N";
constexpr const char* spin_back = "IA_BODYSPIN_OLLIE_BS_0_N";

template <std::size_t N, std::size_t W>
PointGraph<N> knots(const std::array<std::uint32_t, W>& words, std::size_t x_offset, std::size_t y_offset) {
    PointGraph<N> graph;
    for (std::size_t i = 0; i < N; ++i) {
        graph.x[i] = std::bit_cast<float>(words[x_offset + i]);
        graph.y[i] = std::bit_cast<float>(words[y_offset + i]);
    }
    return graph;
}

} // namespace

void clear_trick_attribute(MotionAnimation& animation, Phase phase) {
    // End 82BB5DB0 -> IAnimatable 112 (8231E050+112) -> 82531278: erase the
    // construction-map key. Begin/Update are 82B61BB8.
    if (phase != end_phase) return;
    const auto trick = encode_name("Trick");
    std::erase_if(animation.construction_values, [&](const auto& entry) { return entry.first == trick; });
}

// ---------------------------------------------------------------- air leg

AirLegOperation parse_air_leg(const graph::Attributes& a) {
    AirLegOperation op;
    op.height = name_attribute(a, "driveDistToCom", "disttocog");
    const auto bone = a.text("bone").value_or("Skateboard_Root");
    op.bone = bone == "LeftToeBase" ? Bone::LeftToe : bone == "RightToeBase" ? Bone::RightToe : Bone::Board;
    return op;
}

std::array<float, 2> AirLegState::update(Bone bone, const AirLegPhysical& p, const AirLegSettings& settings, float dt,
                                         const std::optional<AnimationAttribute>& initial_attribute,
                                         bool prepare_to_land) {
    const bool ascending = p.com_velocity[1] > 0.f;
    switch (mode) {
    case 0:
        mode = ascending ? 1u : 2u;
        if (initial_attribute) {
            if (initial_attribute->kind == 0) {
                // The queried union is initialized to zero before GetLastAttr.
                height = std::bit_cast<float>(initial_attribute->payload[0].value_or(0u));
            }
        } else {
            const std::array<float, 4>* toe = nullptr;
            if (p.offboard_316 || bone == Bone::RightToe) toe = &p.right_toe;
            else if (bone == Bone::LeftToe) toe = &p.left_toe;
            if (toe) {
                std::array<float, 4> offset{};
                for (std::size_t i = 0; i < 4; ++i) offset[i] = p.com_position[i] - (*toe)[i];
                height = dot3(offset, p.system_up);
            } else {
                height = p.animation_height;
            }
        }
        break;
    case 1:
    case 2:
        if (mode == 1 && p.com_velocity[1] >= 0.f) {
            // 82BAFB60 is FNMSUBS, followed by FSEL against minimum 1756.
            height = maximum(std::fma(-dt, settings.going_up_speed, height), settings.minimum_height);
            break;
        }
        mode = 2;
        if (prepare_to_land) {
            mode = 3;
            preland(bone, settings, dt);
        } else {
            // 82BAFC88..FD0C: both dot products precede the fused blend.
            const float closing = -dot3(p.com_velocity, p.system_up);
            const float vertical = std::fabs(dot3(p.system_up, {0.f, 1.f, 0.f, 0.f}));
            float speed = std::fma(maximum(closing, 0.f), vertical, (1.f - vertical) * settings.going_down_speed);
            speed = minimum(speed, settings.going_down_speed);
            height = maximum(std::fma(-speed, dt, height), settings.minimum_height);
        }
        break;
    case 3: preland(bone, settings, dt); break;
    default: break;
    }
    descending_time = ascending ? 0.f : descending_time + dt;
    return {height, evaluate(settings.arm_extension, descending_time)};
}

void AirLegState::preland(Bone bone, const AirLegSettings& settings, float dt) {
    height = std::fma(dt, settings.preland_velocity, height);
    if (bone != Bone::Board) height *= settings.offboard_multiplier;
}

bool prepare_to_land(bool physical_query, const std::optional<AnimationAttribute>& full_extension,
                     const AirLegPhysical& p, const AirLegSettings& s) {
    if (!physical_query) return false;
    if (!full_extension) return true;
    // GetLastAttr's scalar output remains initialized zero for nonfloat records.
    const float extension = full_extension->kind == 0 ? std::bit_cast<float>(full_extension->payload[0].value_or(0u)) : 0.f;
    if (extension < s.preland_final_height - bits(0x3dcccccdu)) return true;
    const float required_time = (extension - p.animation_height) / s.preland_velocity;
    return p.remaining_air_time - bits(0x3d75c28fu) < required_time;
}

void execute_air_leg(MotionHost& host, const AirLegOperation& operation, AirLegState& state, const Frame& frame,
                     Phase phase) {
    // motion_air_execute.rs: ControlAirLegExtension acts on Update only.
    if (phase != update_phase) return;
    const AirLegPhysical physical = require(host.air_leg_physical, "Air leg extension requires completed physical output");
    std::optional<AnimationAttribute> initial;
    if (state.needs_initial_attribute()) initial = host.animation.last_attribute(operation.height);
    bool prepare = false;
    if (state.needs_prelanding_query(physical)) {
        const bool query = require(host.prelanding_physical, "Air leg extension requires actual prelanding output")
                               .near_landing(require(host.settings.spin, "ControlAirLegExtension requires stock BodySpin settings"));
        std::optional<AnimationAttribute> full;
        if (query) full = host.animation.last_attribute(encode_name("FullExtension"));
        prepare = prepare_to_land(query, full, physical,
                                  require(host.settings.air_leg, "ControlAirLegExtension requires stock settings"));
    }
    const auto [height, extension] =
        state.update(operation.bone, physical, require(host.settings.air_leg, "ControlAirLegExtension requires stock settings"),
                     frame.dt, initial, prepare);
    set_parameter(host.animation, operation.height, height);
    set_parameter(host.animation, encode_name("extend"), extension);
}

// ---------------------------------------------------------------- body spin

bool PrelandingPhysical::override_prelanding(const SpinSettings& s) const {
    // 825954C0 -> 82595670, original source guards and strict comparisons.
    return air_444 ||
           (air_normal_144_y <= 0.5f && std::fabs(animation_16_x) > s.override_x && com_velocity_y > s.override_velocity_y);
}

bool PrelandingPhysical::near_landing(const SpinSettings& s) const {
    if (override_prelanding(s) || com_velocity_y >= 0.f) return false;
    if (offboard_316) return offboard_time_32 < (s.final_height - s.on_deck_height) / s.height_velocity;
    if (air_437) {
        float time = (s.final_height - animation_height_72) / s.height_velocity;
        time *= evaluate(s.landing_distance, spin_clamp(air_normal_36, 0.f, 1.f));
        return air_remaining_184 < time;
    }
    return offboard_319 && offboard_time_32 < bits(0x3f99999au);
}

void SpinState::update(MotionAnimation& animation, std::uint32_t category, std::uint32_t physical_state, bool doing_trick,
                       std::array<std::uint32_t, 2> busy_hands, bool mirrored,
                       const std::optional<PrelandingPhysical>& prelanding, const SpinSettings& settings) {
    const bool biped_air = physical_state == 503;
    const bool air = category == 2 || biped_air;
    const bool active = air || doing_trick;
    const bool busy = busy_hands[0] != 0 || busy_hands[1] != 0;
    float spin = animation.motion_intent("BodySpin").value_or(0.f);
    if (mirrored) spin = -spin;
    const float mapped = evaluate(settings.map, std::fabs(spin));
    const float influence = spin >= 0.f ? mapped : -mapped;
    const bool near =
        air ? require(prelanding, "BodySpin airborne branch requires actual prelanding physical outputs").near_landing(settings)
            : false;
    std::uint32_t next = mode;
    switch (next) {
    case 0:
        if (category == 3) next = 4;
        if (active) next = busy ? 4 : 1;
        break;
    case 1:
        if (!active) next = 0;
        if (busy) next = 4;
        if (std::fabs(spin) > bits(0x3e99999au)) next = 2;
        break;
    case 2:
        if (!active) next = 0;
        if (busy) next = 4;
        if (air) next = 3;
        break;
    case 3:
        if (busy || (near && biped_air)) next = 4;
        if (!air) next = 0;
        break;
    case 4:
        if (!active && category == 1) next = 0;
        break;
    default: break;
    }
    switch (next) {
    case 0:
    case 4:
        for (const char* name : {spin_front, spin_back}) animation.channels.end_with(name, bits(0x3e4ccccdu), true); // 82BABDC0: held on its last frame
        break;
    case 1:
        front = 0.f;
        front_delta = 0.f;
        back = 0.f;
        back_delta = 0.f;
        break;
    case 2:
    case 3: {
        if (next == 2) {
            ChannelSettings channel;
            channel.priority = 0;
            channel.keep_alive = false;
            channel.mirrored = false;
            channel.speed = 1.f;
            channel.blend_in = bits(0x3e4ccccdu);
            channel.hold_during_blend_in = false;
            channel.blend_out = bits(0x3e99999au);
            channel.hold_during_blend_out = false;
            channel.use_attributes = false;
            if (spin > bits(0x3e99999au)) {
                if (!animation.channels.has(spin_front) && !near) animation.new_channel(spin_front, spin_front, channel);
                animation.channels.end_with(spin_back, bits(0x3e19999au), true);
            }
            if (spin < bits(0xbe99999au)) {
                if (!animation.channels.has(spin_back) && !near) animation.new_channel(spin_back, spin_back, channel);
                animation.channels.end_with(spin_front, bits(0x3e19999au), true);
            }
        }
        if (animation.channels.has(spin_front)) {
            const float target = spin_clamp(influence, 0.f, 1.f);
            const float blend = target < front ? settings.blend_out : settings.blend_in;
            update_influence(front, front_delta, target, blend, settings);
            animation.channels.influence(spin_front, front);
        }
        if (animation.channels.has(spin_back)) {
            const float target = -spin_clamp(influence, -1.f, 0.f);
            // The original backside branch intentionally reverses this comparison.
            const float blend = target > back ? settings.blend_out : settings.blend_in;
            update_influence(back, back_delta, target, blend, settings);
            animation.channels.influence(spin_back, back);
        }
        break;
    }
    default: break;
    }
    mode = next;
    previous_spin = spin;
}

void execute_body_spin(MotionHost& host, SpinState& state, const Frame&, Phase phase) {
    // motion_air_execute.rs BodySpin arm: Update only. Arguments are required
    // in the reference's evaluation order.
    if (phase != update_phase) return;
    const std::uint32_t category = require(host.condition_inputs.physical_state, "BodySpin requires physicalcategory").category;
    const std::uint32_t physical_state = require(host.gameplay_conditions, "BodySpin requires physicalstate").state;
    const bool doing_trick = host.flags.doing_trick;
    const auto busy_hands = host.hand_services.busy_hands;
    const bool mirrored = require(host.playback_context.is_mirrored, "BodySpin requires animstance");
    state.update(host.animation, category, physical_state, doing_trick, busy_hands, mirrored, host.prelanding_physical,
                 require(host.settings.spin, "BodySpin requires stock settings"));
}

// ---------------------------------------------------------------- air dismounting

void AirDismountState::begin(float length, float time) {
    const float value = (length - time) * 59.999996f;
    // Malformed animation timing stays diagnosable instead of converting
    // NaN/infinity to an integer. This does not repair physics.
    if (!std::isfinite(value) || value >= 2147483648.0f)
        throw std::runtime_error("AirDismounting invalid animation timing: length=" + display_f32(length) +
                                 " time=" + display_f32(time));
    // Native fsel clamps to one, then fctiwz truncates; captured once on Begin.
    frames = static_cast<std::int32_t>(std::max(value, 1.f));
}

std::optional<std::int32_t> AirDismountState::request(std::span<const AnimationAttribute> attributes) const {
    // Animator v96 collected-tree membership; payload/status do not gate it.
    const auto marker = encode_name("airdismountrevert");
    for (const auto& a : attributes)
        if (a.name == marker) return frames;
    return std::nullopt;
}

void execute_air_dismounting(MotionHost& host, AirDismountState& state, Phase phase) {
    // TU3 AirDismounting Begin 82BB93E0, Update 82BB94C0, empty End 82B61BB8.
    if (phase == begin_phase) {
        state.begin(host.animation.current_length(), host.animation.current_time());
    } else if (phase == update_phase) {
        if (const auto frames = state.request(host.animation.tree_attributes())) {
            // TU3 ISkaterAnim v84 / 82B971C0: write the count and OR request bit 20.
            require(host.animation.skater_animation_flags, "AirDismounting requires SkaterAnim flags") |= 0x00100000u;
            host.animation.air_dismount_revert_frames = *frames;
        }
    }
}

// ---------------------------------------------------------------- hippy jump
// Factory 82F8A340 registers ctor 82BCBF60; vtable 82321414 creates the private
// elapsed-time record in 82BBCB50 and dispatches Update 82BBE900.

void HippyJumpState::begin() {
    active = true;
    elapsed = 0.f;
}

void HippyJumpState::update(MotionAnimation& animation, const HippyJumpSettings& settings) {
    // debug_assert!(active) in the reference (debug builds only).
    elapsed += 1.f / 60.f;
    // Native encoding 823C3C78 folds ASCII case; this is the ctor's literal.
    set_parameter(animation, encode_name("TrickHeight"), evaluate(settings.antic_length_to_hippy_height, elapsed));
}

void HippyJumpState::end() {
    active = false;
    elapsed = 0.f;
}

void execute_hippy_jump(MotionHost& host, HippyJumpState& state, Phase phase) {
    switch (phase) {
    case begin_phase: state.begin(); break;
    case update_phase:
        state.update(host.animation, require(host.settings.hippy_jump, "HippyJumpAntic requires stock settings"));
        break;
    case end_phase: state.end(); break;
    default: throw std::logic_error("HippyJumpAntic phase is unreachable"); // reference unreachable!()
    }
}

// ---------------------------------------------------------------- finger flip
// FingerFlipOut: TU3 Begin 82BB3198, Update 82BB7C40, empty End 82B61BB8.

void FingerFlipState::begin() { elapsed = 0.f; }

float FingerFlipState::update(bool grab_present, float dt, const FingerFlipSettings& settings) {
    // 82454FD8 tests membership, including a zero-valued intent. The time
    // service supplies dt; this is not the magnitude of the grab input.
    elapsed = grab_present ? elapsed - dt : elapsed + dt;
    // f32::clamp (bounds validated finite and ordered at load).
    if (elapsed < settings.minimum) elapsed = settings.minimum;
    if (elapsed > settings.maximum) elapsed = settings.maximum;
    return evaluate(settings.curve, elapsed);
}

void execute_finger_flip(MotionHost& host, const std::string& grab_intent, FingerFlipState& state, const Frame& frame,
                         Phase phase) {
    if (phase == begin_phase) {
        state.begin();
    } else if (phase == update_phase) {
        const float value = state.update(host.animation.motion_intents.contains(grab_intent), frame.dt,
                                         require(host.settings.finger_flip, "FingerFlipOut requires stock settings"));
        set_parameter(host.animation, encode_name("Grabbing"), value);
    }
}

// ---------------------------------------------------------------- stock settings

SpinSettings load_spin_settings(const StockCollections& data) {
    // Global 304 writer 8289F9C0..F9EC: DCBADE97CA665643 = body_spin.
    const auto value = [&](std::string_view name) { return data.real("anim_motion", "body_spin", name); };
    const auto w = data.words<16>("anim_motion", "body_spin", "spin_map");
    const auto d = data.words<16>("animation", "default", "LandingDistanceScalarVsNormalY");
    SpinSettings s;
    s.map = knots<8>(w, 0, 8);
    s.blend_out = value("spin_influence_blendout");
    s.blend_in = value("spin_influence_blendin");
    s.maximum_acceleration = value("spin_clamp_influence_deltadelta");
    s.maximum_delta = value("spin_clamp_influence_delta");
    // Global 336 = anim_motion/inair_disttocog; 328 = body_tilt.
    s.final_height = data.real("anim_motion", "inair_disttocog", "preland_final_disttocom");
    s.height_velocity = data.real("anim_motion", "inair_disttocog", "preland_disttocom_vel");
    s.on_deck_height = data.real("anim_motion", "inair_disttocog", "landingondeck_disttocog");
    s.override_x = data.real("anim_motion", "body_tilt", "overide_preland_x");
    s.override_velocity_y = data.real("anim_motion", "body_tilt", "overide_preland_velY");
    s.landing_distance = knots<8>(d, 0, 8);
    return s;
}

AirLegSettings load_air_leg_settings(const StockCollections& data) {
    const auto value = [&](std::string_view name) { return data.real("anim_motion", "inair_disttocog", name); };
    // PointNegGraphData4 includes four metadata words before x/y. Update uses
    // 82481E10 on the four authored knots, not the negative-graph evaluator.
    const auto w = data.words<12>("anim_motion", "inair_disttocog", "lo_air_arm_extend");
    AirLegSettings s;
    s.going_up_speed = value("goingup_disttocog_speed");
    s.going_down_speed = value("goingdown_disttocog_speed");
    s.minimum_height = value("min_inair_disttocog");
    s.preland_velocity = value("preland_disttocom_vel");
    s.preland_final_height = value("preland_final_disttocom");
    s.offboard_multiplier = value("offboard_preland_disttocom_vel_multiplier");
    s.arm_extension = knots<4>(w, 4, 8);
    return s;
}

HippyJumpSettings load_hippy_jump_settings(const StockCollections& data) {
    const auto words = data.words<20>("anim_motion", "hippy_flip", "antic_length_to_hippy_height");
    HippyJumpSettings s;
    s.antic_length_to_hippy_height = knots<8>(words, 4, 12);
    return s;
}

FingerFlipSettings load_finger_flip_settings(const StockCollections& data) {
    // GlobalAttributeCollection 164 is selected at 8289FD10..30. The
    // anim_motion schema places this PointNegGraphData8 field at 190.
    // Preserve numeric identities because the retail vault omits names.
    const auto words = data.words<20>("anim_motion", "Hash_41DB0C4F82003A15", "Hash_E0C1407B688858AD");
    const float minimum_bound = std::bit_cast<float>(words[0]);
    const float maximum_bound = std::bit_cast<float>(words[2]);
    if (!std::isfinite(minimum_bound) || !std::isfinite(maximum_bound) || minimum_bound > maximum_bound)
        throw std::runtime_error("FingerFlipOut has invalid stock timer bounds");
    FingerFlipSettings s;
    s.minimum = minimum_bound;
    s.maximum = maximum_bound;
    s.curve = knots<8>(words, 4, 12);
    return s;
}

} // namespace skate3::anim::motion::air
