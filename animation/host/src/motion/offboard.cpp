// Off-board family (graph_host/motion_offboard/*.rs, motion_ground_slope.rs,
// motion_toggle_execute.rs, the MatchTwistAndLean arm of
// motion_wipeout_execute.rs) and the skate-core player/offboard records they
// drive (toggle_board.rs, twist_lean.rs).
#include "skate3/anim/motion/offboard.hpp"
#include "skate3/anim/core/wipeout_state.hpp"
#include "skate3/anim/input/native_math.hpp"
#include "skate3/anim/motion_host.hpp"
#include <bit>
#include <cmath>

namespace skate3::anim::motion::offboard {

namespace {
std::string debug_option(std::optional<std::string_view> value) {
    return value ? "Some(\"" + std::string(*value) + "\")" : std::string("None");
}

// SettableAttribute{encode(name), value, normalized: false, sequence_id: -1}.
void attribute(MotionAnimation& animation, std::string_view name, float value) {
    set_parameter(animation, encode_name(name), value);
}
} // namespace

// ---------------------------------------------------------------- runout
std::optional<RunoutOperation> parse_runout(const graph::Attributes& a) {
    if (a.text("name") == "AddRunoutAttribs") return RunoutOperation{};
    return std::nullopt;
}

void runout_begin(RunoutState& state, const std::optional<RunoutObservation>& observation) {
    // None is permitted only for an actually absent native physical/animation
    // component. An unavailable implementation must remain an upstream error.
    if (!observation) return;
    namespace ws = core::wipeout_state;
    const auto& velocity = observation->offboard_flag_331 ? observation->offboard_velocity_128 : observation->reckoning_velocity_16;
    float angle = ws::orientation::projected_angle(observation->effective_root_forward, velocity, observation->reckoning_up_96);
    if (observation->animation_mirrored) angle = -angle;
    state.speed_12 = ws::math::length(velocity);
    state.angle_degrees_8 = ws::math::wrap_angle(angle) * std::bit_cast<float>(0x42652EE1u);
}

void runout_update(const RunoutState& state, MotionAnimation* animation) {
    // Writes to the canonical playback queue in the original order; a
    // genuinely absent animation skips Update.
    if (!animation) return;
    const float speed = require(state.speed_12, "AddRunoutAttribs speed12 has no successful Begin observation");
    set_parameter(*animation, encode_name("BipedStartAngle"), state.angle_degrees_8);
    set_parameter(*animation, encode_name("BipedSpeed"), speed);
}

// ---------------------------------------------------------------- twist and lean
TwistLeanOperation parse_twist_lean(const graph::Attributes& a) {
    // 82BCC490 compares exact bytes through strcmp 82AE89B0.
    return TwistLeanOperation{a.text("update") == "always"};
}

namespace {
TwistLeanState read_observation(const TwistLeanObservation& observation) {
    return TwistLeanState{observation.mirrored ? -observation.hips_up_angle : observation.hips_up_angle,
                          observation.hips_right_angle};
}
} // namespace

void TwistLeanState::begin(const std::optional<TwistLeanObservation>& observation) {
    if (observation) *this = read_observation(*observation);
}

TwistLeanState TwistLeanState::update(bool always, const std::optional<TwistLeanObservation>& observation) const {
    if (always) return observation ? read_observation(*observation) : TwistLeanState{};
    return *this;
}

void twist_lean(const TwistLeanOperation& operation, TwistLeanState& state,
                const std::optional<TwistLeanObservation>& observation, MotionAnimation* animation, Phase phase) {
    if (phase == begin_phase) {
        state.begin(observation);
    } else if (phase == update_phase) {
        if (animation) {
            const TwistLeanState values = state.update(operation.always, observation);
            attribute(*animation, "Twist", values.twist);
            attribute(*animation, "Lean", values.lean);
        }
    }
}

void execute_twist_lean(MotionHost& host, BehaviorId behavior, const TwistLeanOperation& operation, Phase phase) {
    if (behavior >= host.instances.size()) throw std::runtime_error("Unallocated MatchTwistAndLean behavior");
    auto* state = std::get_if<TwistLeanState>(&host.instances[behavior]);
    if (!state) throw std::runtime_error("MatchTwistAndLean operation/instance mismatch");
    std::optional<TwistLeanObservation> observation;
    if (phase == begin_phase || (phase == update_phase && operation.always)) {
        const auto& p = require(host.wipeout_physical, "MatchTwistAndLean requires canonical physical angles");
        const std::uint32_t flags =
            require(host.animation.skater_animation_flags, "MatchTwistAndLean requires live animation stance");
        observation = TwistLeanObservation{p.hips_right_angle_496, p.hips_up_angle_500, (flags & 0x40000000u) != 0};
    }
    twist_lean(operation, *state, observation, &host.animation, phase);
}

// ---------------------------------------------------------------- reset
std::optional<ResetOperation> parse_reset(const graph::Attributes& a) {
    const auto name = operation_name(a);
    if (!name) return std::nullopt;
    if (*name == "ResetSkaterAnimation") return ResetOperation::SkaterAnimation;
    if (*name == "ResetToGivenStance") return ResetOperation::GivenStance;
    return std::nullopt;
}

// ---------------------------------------------------------------- cadence
void biped_cadence(std::optional<float> physical_phase, float* animation_phase, Phase phase) {
    // Component absence skips the write. Begin/End are 82B61BB8 no-ops.
    if (phase == update_phase && physical_phase && animation_phase) *animation_phase = *physical_phase;
}

void MatchCadence::begin(std::optional<float> physical_phase, bool animation_present) {
    // 82BBA938 requires both components; a missing one leaves the capture and byte untouched.
    if (physical_phase && animation_present) {
        pending = true;
        captured_phase = *physical_phase;
    }
}

void MatchCadence::update(MotionAnimation* animation) {
    // 82BBAA00 publishes on every Update and clears byte 12 only after writing.
    if (!animation) return;
    set_parameter(*animation, encode_name("CadenceStartPercent"), captured_phase);
    pending = false;
}

LocoState parse_loco_state(const graph::Attributes& a) {
    const auto value = a.text("locostate");
    if (value == "Stand") return {0};
    if (value == "Walk") return {1};
    if (value == "Run") return {2};
    if (value == "Sprint") return {3};
    throw std::runtime_error("Invalid stock LocoState locostate " + debug_option(value));
}

bool evaluate(const LocoState& condition, std::uint32_t locomotion_state_84) {
    return locomotion_state_84 == condition.expected; // 82BA7B50
}

// ---------------------------------------------------------------- body tweak
BodyTweakSettings parse_body_tweak(const graph::Attributes& a) {
    return {text_attribute(a, "NbCycAnim", "B_OBAIR_BODYTWEAK_NB_CYC"), text_attribute(a, "NbIntoAnim", "B_OBAIR_BODYTWEAK_NB_INTO"),
            text_attribute(a, "BrCycAnim", "B_OBAIR_BODYTWEAK_BR_CYC"), text_attribute(a, "BrIntoAnim", "B_OBAIR_BODYTWEAK_BR_INTO")};
}

namespace {
void set_flag(MotionAnimation& animation, std::uint32_t bit, bool value) {
    auto& flags = require(animation.skater_animation_flags, "OffboardBodyTweakBlend requires SkaterAnim flag owner");
    flags = (flags & ~bit) | (value ? bit : 0u);
}

void body_tweak_transition(MotionAnimation& animation, const BodyTweakSettings& settings, bool held, bool cycle) {
    const std::string& name = !held ? (!cycle ? settings.nb_into : settings.nb_cycle) : (!cycle ? settings.br_into : settings.br_cycle);
    // 82BBB164/270 call IChannelAnimatable v16 = 82D1D090. Stack 57 = false
    // resurrection, 5F = true create-if-missing, 67 = true use animation attributes.
    ChannelSettings channel;
    channel.priority = 0;
    channel.keep_alive = cycle;
    channel.mirrored = false;
    channel.speed = 1.0f;
    channel.blend_in = cycle ? 0.5f : 0.15f;
    channel.hold_during_blend_in = false;
    channel.blend_out = cycle ? 0.3f : 0.0f;
    channel.hold_during_blend_out = false;
    channel.use_attributes = true;
    TransitionSettings transition;
    transition.kind = 1;
    transition.seconds = cycle ? 0.1f : 0.15f;
    transition.under = 0;
    transition.matching = 0;
    transition.use_channels_from_weights = false;
    animation.transition_channel(std::string(body_tweak_channel), name, channel, transition, false, true);
}
} // namespace

void BodyTweakState::begin() {
    ticks = 0;
    into_started = false;
    cycle_started = false;
    released = false;
}

void BodyTweakState::update(const BodyTweakSettings& settings, MotionAnimation& animation, wipeout::Controls& controls,
                            const BodyTweakPhysical& physical) {
    const auto x = animation.motion_intent("OB_AirBodyTweakX");
    const auto y = animation.motion_intent("OB_AirBodyTweakY");
    const bool request = animation.motion_intent("OB_DoAirBodyTweak").has_value();
    const auto [directed, centered] = gates(x, y, request, physical.scalar_92);
    const bool active = directed || centered;
    // 82BBB030 is blt: unordered does not take the near-landing branch.
    if (active && !(physical.time_to_land < 0.1f)) {
        const float remaining = animation.channels.remaining(body_tweak_channel);
        if (animation.channels.has(body_tweak_channel) || into_started) {
            if (!(remaining > 0.01f) && !cycle_started) {
                body_tweak_transition(animation, settings, physical.board_held, true);
                cycle_started = true;
            }
        } else {
            body_tweak_transition(animation, settings, physical.board_held, false);
            into_started = true;
        }
        filter(x.value_or(0.0f), y.value_or(0.0f), centered);
        attribute(animation, "bodytweakx", axes[0]);
        attribute(animation, "bodytweaky", axes[1]);
        // 82BBB328 -> MG v200/8258FBF0; 82BBB33C -> ISkaterAnim v116/82B97228.
        controls.seed_from_air_tweak = true;
        set_flag(animation, 0x8000u, true);
    } else if (active && !(physical.time_to_land >= 0.1f)) {
        // 82BBB36C -> ISkaterAnim v112/82B97218: one-frame request bit 16.
        set_flag(animation, 0x10000u, true);
    } else if (animation.channels.has(body_tweak_channel)) {
        const float duration = physical.time_to_land - 0.3f >= 0.0f ? 0.3f : physical.time_to_land;
        animation.channels.end_with(body_tweak_channel, duration, true);
        controls.seed_from_air_tweak = false;
        set_flag(animation, 0x8000u, false);
    }
    ticks = ticks + 1u; // wrapping_add(1)
}

std::pair<bool, bool> BodyTweakState::gates(std::optional<float> x, std::optional<float> y, bool request, float scalar_92) {
    if (static_cast<std::int32_t>(ticks) > 80) released = true;
    // 82BBAED8..EE8 uses signed comparisons, not abs(axis).
    if (!released && x && !(*x >= 0.1f) && y && !(*y >= 0.1f)) released = true;
    const float xv = x.value_or(0.0f);
    const float yv = y.value_or(0.0f);
    const float squared = std::fma(yv, yv, xv * xv);
    // Same independent PC seed as native_arithmetic; both native refinements
    // remain (input::magnitude is this exact seed, refinement and zero selection).
    const float magnitude = input::magnitude(squared);
    const bool directed = released && magnitude >= 0.1f;
    // 82BBAFD4 is ble. This preserves its unordered path as well.
    return {directed, request || (!(scalar_92 <= 4.0f) && !directed)};
}

void BodyTweakState::filter(float x, float y, bool centered) {
    if (centered) {
        axes = {axes[0] * 0.85f, axes[1] * 0.85f};
    } else {
        axes = {std::fma(x, 0.15f, axes[0] * 0.85f), std::fma(axes[1], 0.85f, y * 0.15f)};
    }
}

void BodyTweakState::end(MotionAnimation& animation) {
    if (animation.channels.has(body_tweak_channel)) animation.channels.end_with(body_tweak_channel, 0.1f, true);
}

void execute_body_tweak(MotionHost& host, const BodyTweakSettings& settings, BodyTweakState& state, Phase phase) {
    // motion_execute_leaf.rs OffboardBodyTweakBlend arm.
    if (phase == begin_phase) {
        state.begin();
    } else if (phase == update_phase) {
        const auto& physical = require(host.gameplay_conditions, "OffboardBodyTweakBlend requires completed OffBoard output");
        const BodyTweakPhysical observation{
            physical.offboard_time_to_land, physical.offboard_air_scalar_92,
            require(host.playback_context.board_available, "OffboardBodyTweakBlend requires OffBoard311")};
        state.update(settings, host.animation, host.wipeout_controls, observation);
    } else {
        state.end(host.animation);
    }
}

// ---------------------------------------------------------------- match air time
void MatchAirTimeState::begin(float cadence, float duration_in, const std::array<float, 4>& translation_in) {
    first_update = true;
    cadence_start = cadence;
    duration = duration_in;
    translation = translation_in;
}

void MatchAirTimeState::update(MotionAnimation& animation, float remaining, float duration_in,
                               const std::array<float, 4>& translation_in) {
    if (const auto fraction = seek_fraction(remaining, duration_in)) animation.synchronize_air_time(*fraction);
    translation = bounded_translation(translation_in);
    duration = duration_in;
    // 82BBA2C0..378: r6 = 0, r7 = -1 for each v80 SetAttribute.
    attribute(animation, "CadenceStartPercent", cadence_start);
    attribute(animation, "AnimTime", duration);
    attribute(animation, "AnimTransX", translation[0]);
    attribute(animation, "AnimTransY", translation[1]);
    attribute(animation, "AnimTransZ", translation[2]);
    first_update = false;
}

std::optional<float> MatchAirTimeState::seek_fraction(float remaining, float duration_in) const {
    if (first_update || duration_in <= 0.0f) return std::nullopt;
    const float progress = 1.0f - remaining / duration_in;
    const float lower = -progress >= 0.0f ? 0.0f : progress;
    return 1.0f - lower >= 0.0f ? lower : 1.0f;
}

std::array<float, 4> bounded_translation(const std::array<float, 4>& vector) {
    // 82BBA218 vmsum3, two rsqrt refinements, zero selection. Independent PC
    // seed, not a claim of bit-exact Xenon reciprocal-square-root emulation
    // (input::magnitude is this exact seed, refinement and zero selection).
    const float squared = (vector[0] * vector[0] + vector[1] * vector[1]) + vector[2] * vector[2];
    const float length = input::magnitude(squared);
    if (length > 0.01f) {
        const float bounded = length - 2.0f >= 0.0f ? 2.0f : length;
        // 82BBA2A0 scales all four lanes. Published scalar parameters are XYZ.
        const float factor = bounded / length;
        return {vector[0] * factor, vector[1] * factor, vector[2] * factor, vector[3] * factor};
    }
    return vector;
}

void execute_match_air_time(MotionHost& host, MatchAirTimeState& state, Phase phase) {
    // motion_execute_leaf.rs StockGameplay MatchAirTime arm; End is the empty 82B61BB8.
    if (phase == end_phase) return;
    const auto& p = require(host.gameplay_conditions, "MatchAirTime requires completed OffBoard output");
    if (phase == begin_phase)
        state.begin(require(host.offboard_cadence_phase, "MatchAirTime requires completed OffBoard80"), p.offboard_air_scalar_92,
                    p.offboard_air_translation);
    else
        state.update(host.animation, p.offboard_time_to_land, p.offboard_air_scalar_92, p.offboard_air_translation);
}

// ---------------------------------------------------------------- toggle board
const char* clip_name(ToggleBoardClip clip) {
    switch (clip) {
    case ToggleBoardClip::Throw: return "OFB_THROW_0";
    case ToggleBoardClip::Drop: return "OFB_THROW_90";
    case ToggleBoardClip::FrontInto: return "OFB_RETRIEVE_HIGH_FRONT_INTO";
    case ToggleBoardClip::FrontCycle: return "OFB_RETRIEVE_HIGH_FRONT_CYC";
    case ToggleBoardClip::FrontOut: return "OFB_RETRIEVE_HIGH_FRONT_OUT";
    case ToggleBoardClip::BackInto: return "OFB_RETRIEVE_HIGH_BACK_INTO";
    case ToggleBoardClip::BackCycle: return "OFB_RETRIEVE_HIGH_BACK_CYC";
    case ToggleBoardClip::BackOut: return "OFB_RETRIEVE_HIGH_BACK_OUT";
    }
    throw std::logic_error("Invalid ToggleBoard clip");
}

void ToggleBoardState::begin() {
    phase = ToggleBoardPhase::Idle;
    reset_orientation();
}

void ToggleBoardState::reset_orientation() {
    previous_yaw = 0.0f;
    yaw = 0.0f;
    pitch = 0.0f;
    initialized_yaw = false;
    back = false;
}

void ToggleBoardState::orientation(const ToggleBoardInput& input) {
    // 82BA9E20; five degrees per update, independent of delta time.
    float value = input.yaw_radians * -57.295776f;
    if (input.mirrored) value = -value;
    if (value < -90.0f) {
        if (initialized_yaw) value = yaw >= 0.0f ? 180.0f : -90.0f;
        else value = value >= -135.0f ? -90.0f : 180.0f;
    }
    if (input.mirrored) value = -value;
    if (initialized_yaw) {
        const float difference = value - previous_yaw;
        // Preserve the original ordered fsel arithmetic, including NaNs.
        const float lower = -5.0f - difference >= 0.0f ? -5.0f : difference;
        const float step = 5.0f - lower >= 0.0f ? lower : 5.0f;
        value = step + previous_yaw;
    }
    previous_yaw = value;
    yaw = input.mirrored ? -value : value;
    pitch = input.pitch_radians * 57.295776f;
    initialized_yaw = true;
    back = std::fabs(yaw) > 90.0f;
}

void ToggleBoardState::cycle(ToggleBoardOutput& out) {
    phase = ToggleBoardPhase::RetrieveCycle;
    out.channel = toggle_command::SequenceTo{back ? ToggleBoardClip::BackCycle : ToggleBoardClip::FrontCycle};
    out.retrieve = true;
}

void ToggleBoardState::stop(ToggleBoardOutput& out) {
    phase = ToggleBoardPhase::Idle;
    out.channel = toggle_command::Stop{0.16666667f};
}

ToggleBoardOutput ToggleBoardState::update(const ToggleBoardInput& input, const ToggleBoardChannel& channel) {
    if (!input.grabbing_object && phase == ToggleBoardPhase::Idle) {
        if (input.drop_requested && input.holding_board) {
            phase = ToggleBoardPhase::DropStart;
            throwing = false;
        } else if (input.throw_requested && input.holding_board) {
            phase = ToggleBoardPhase::DropStart;
            throwing = true;
        } else if (input.retrieve_requested && !input.holding_board && !input.retrieval_blocked) {
            phase = ToggleBoardPhase::RetrieveStart;
        }
    }
    ToggleBoardOutput out;
    const ToggleBoardPhase current = phase;
    switch (current) {
    case ToggleBoardPhase::Idle:
        reset_orientation();
        break;
    case ToggleBoardPhase::DropStart:
        out.dropping = true;
        phase = ToggleBoardPhase::DropPlaying;
        out.channel = toggle_command::BlendTo{throwing ? ToggleBoardClip::Throw : ToggleBoardClip::Drop};
        break;
    case ToggleBoardPhase::DropPlaying:
        out.dropping = true;
        if (!channel.exists || channel.remaining <= 0.0f || channel.elapsed > 0.5f) stop(out);
        break;
    case ToggleBoardPhase::RetrieveStart:
    case ToggleBoardPhase::RetrieveInto:
    case ToggleBoardPhase::RetrieveCycle:
    case ToggleBoardPhase::RetrieveOut:
        out.retrieving = true;
        switch (current) {
        case ToggleBoardPhase::RetrieveStart:
            orientation(input);
            phase = ToggleBoardPhase::RetrieveInto;
            out.channel = toggle_command::BlendTo{back ? ToggleBoardClip::BackInto : ToggleBoardClip::FrontInto};
            break;
        case ToggleBoardPhase::RetrieveInto:
            orientation(input);
            if (!channel.exists || channel.remaining <= 0.0f) phase = ToggleBoardPhase::Idle;
            else if (channel.remaining <= 0.25f) cycle(out);
            break;
        case ToggleBoardPhase::RetrieveCycle:
            orientation(input);
            if (!input.retrieval_active) {
                stop(out);
            } else if (!channel.exists || channel.remaining <= 0.0f) {
                phase = ToggleBoardPhase::Idle;
            } else if (input.holding_board) {
                phase = ToggleBoardPhase::RetrieveOut;
                out.channel = toggle_command::BlendTo{back ? ToggleBoardClip::BackOut : ToggleBoardClip::FrontOut};
            } else if (channel.remaining <= 0.25f) {
                cycle(out);
            }
            break;
        default: // RetrieveOut
            if (!channel.exists || channel.remaining <= 0.0f || channel.elapsed > 0.16666667f) stop(out);
            break;
        }
        out.yaw_pitch = std::array<float, 2>{yaw, pitch};
        break;
    }
    return out;
}

namespace {
void toggle_publish(MotionAnimation& animation, std::string_view name) {
    // 82BA9434/9628: actor 1800 interface slot 16 -> 8258F6E0 appends a 24-byte
    // MG attribute; it does NOT insert a motion intention. Actor 82593760/70
    // copies that list into the actual physical input packet.
    animation.emit_packet(encode_name(name), 1.0f);
    // The second call (82BA9464/9658) separately sets the animation parameter.
    attribute(animation, name, 1.0f);
}
} // namespace

void toggle_board(ToggleBoardState& state, MotionAnimation& animation, const BoardControls& actions,
                  const std::optional<ToggleBoardPhysical>& physical, std::optional<bool> mirrored, Phase phase) {
    if (phase == begin_phase) {
        state.begin();
        return;
    }
    // End 82B61BB8 does not stop the persistent channel.
    if (phase != update_phase) return;
    if (!physical)
        throw std::runtime_error(
            "ToggleBoard requires completed board-possession output (OffBoard36/40/304/311/313 and bundle28 byte87)");
    ToggleBoardInput input;
    input.grabbing_object = physical->grabbing_object;
    input.holding_board = physical->holding_board;
    input.retrieval_blocked = physical->retrieval_blocked;
    input.retrieval_active = physical->retrieval_active;
    input.yaw_radians = physical->yaw_radians;
    input.pitch_radians = physical->pitch_radians;
    input.mirrored = require(mirrored, "ToggleBoard requires the actual animation mirror state");
    input.drop_requested = actions.drop_requested;
    input.throw_requested = actions.throw_requested;
    input.retrieve_requested = actions.retrieve_requested;
    const ToggleBoardOutput output =
        state.update(input, ToggleBoardChannel{animation.channels.has(toggle_board_channel),
                                               animation.channels.remaining(toggle_board_channel),
                                               animation.channels.elapsed(toggle_board_channel)});
    // Original appends MG physical attributes before channel operations,
    // pulse after sequencing, and animation-only yaw/pitch last.
    if (output.retrieving) toggle_publish(animation, "OB_RetrievingBoard");
    if (output.dropping) toggle_publish(animation, "OB_DroppingBoard");
    if (output.channel) {
        if (const auto* stop = std::get_if<toggle_command::Stop>(&*output.channel)) {
            animation.channels.end_with(toggle_board_channel, stop->blend_seconds, false);
        } else {
            const auto* blend = std::get_if<toggle_command::BlendTo>(&*output.channel);
            const bool sequence = blend == nullptr;
            const ToggleBoardClip clip = blend ? blend->clip : std::get<toggle_command::SequenceTo>(*output.channel).clip;
            const bool is_out = clip == ToggleBoardClip::FrontOut || clip == ToggleBoardClip::BackOut;
            const bool hold = sequence || is_out;
            ChannelSettings settings;
            settings.priority = 0;
            settings.keep_alive = false;
            settings.mirrored = false;
            settings.speed = 1.0f;
            settings.blend_in = 0.25f;
            settings.blend_out = 0.25f;
            settings.hold_during_blend_in = hold;
            settings.hold_during_blend_out = hold;
            settings.use_attributes = true;
            TransitionSettings transition;
            transition.kind = sequence ? 4u : 2u;
            transition.seconds = sequence ? 0.0f : 0.25f;
            transition.under = 0;
            transition.matching = 0;
            transition.use_channels_from_weights = false;
            // Vtable 8231E128: +16 = 82D1D090 (blend), +20 = 82D1D030
            // (sequence). Both preserve the channel owner via 82D1D0F0.
            animation.transition_channel(std::string(toggle_board_channel), clip_name(clip), settings, transition, true,
                                         !sequence && !is_out);
        }
    }
    if (output.retrieve) toggle_publish(animation, "OB_RetrieveBoard");
    if (output.yaw_pitch) {
        attribute(animation, "yaw", (*output.yaw_pitch)[0]);
        attribute(animation, "pitch", (*output.yaw_pitch)[1]);
    }
}

void execute_toggle_board(MotionHost& host, BehaviorId behavior, Phase phase) {
    if (behavior >= host.instances.size()) throw std::runtime_error("Unallocated ToggleBoard behavior");
    auto* state = std::get_if<ToggleBoardState>(&host.instances[behavior]);
    if (!state) throw std::runtime_error("ToggleBoard operation/instance mismatch");
    std::optional<bool> mirrored;
    if (host.animation.skater_animation_flags) mirrored = (*host.animation.skater_animation_flags & 0x40000000u) != 0;
    // 82BA9060/9080 reads Actor+20 virtual 16, not raw AG input. 8259176C binds
    // Actor+20 to IMotionGraph (8258F180); vtable 823006D0+16 -> 8258F330
    // returns MG+12, its authored intention map. The stock OffBoard AG state
    // controls when these requests exist.
    const auto& intents = host.animation.motion_intents;
    const BoardControls board{intents.contains("OB_DropBoard"), intents.contains("OB_ThrowBoard"),
                              intents.contains("OB_RetrieveBoard")};
    toggle_board(*state, host.animation, board, host.toggle_board_physical, mirrored, phase);
}

// ---------------------------------------------------------------- predicates
bool is_disable_dismount(const graph::Attributes& a) { return a.text("name") == "DisableDismount"; }

bool disable_dismount(const std::optional<PushBrakeInputs>& physical) {
    const auto& p = require(physical, "DisableDismount requires actual Ground80 and Skeleton598");
    // 822F8C9C; the strict comparison is false for an unordered normal.
    return std::bit_cast<float>(0x3f23d70au) > p.ground_axis_y || p.skeleton_disables_push_brake;
}

bool is_push_off_enabled(const graph::Attributes& a) { return a.text("name") == "IsPushOffEnabled"; }

GroundSlopeType parse_ground_slope(const graph::Attributes& a) {
    const auto name = a.text("slopetype");
    if (!name) throw std::runtime_error("GroundSlopeType requires slopetype");
    static constexpr std::array<std::string_view, 9> names{"Flat",          "StairUpShallow", "StairUpSteep",
                                                           "StairDnShallow", "StairDnSteep",  "RampUpShallow",
                                                           "RampUpSteep",   "RampDnShallow",  "RampDnSteep"};
    for (std::size_t i = 0; i < names.size(); ++i)
        if (*name == names[i]) return {static_cast<std::uint32_t>(i)};
    // The native constructor has no fallback assignment.
    throw std::runtime_error("Unknown GroundSlopeType slopetype " + std::string(*name));
}

} // namespace skate3::anim::motion::offboard
