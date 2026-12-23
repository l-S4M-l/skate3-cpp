#pragma once
// Off-board family (graph_host/motion_offboard/*.rs): AddRunoutAttribs
// (runout.rs: Begin 82BBA4A8, Update 82BBA770, state 82BBA830), MatchTwistAndLean
// (twist_lean.rs, 82BCC490; skate-core player/offboard/twist_lean.rs Begin
// 82BC0848, Update 82BC0860, read 82BC0968), ResetSkaterAnimation /
// ResetToGivenStance (reset.rs: 82F88440/82F89600), BipedCadence 82BB9E78 /
// MatchCadence 82BBA938/82BBAA00 / LocoState 82BA7B50 (cadence.rs),
// OffboardBodyTweakBlend (body_tweak.rs: ctor 82BBAB98, Begin 82BBACC0, Update
// 82BBACE0, End 82BBB418), MatchAirTime (match_air_time.rs: Begin 82BB9F48,
// Update 82BBA070), ToggleBoard (toggle_board.rs, 82BA8FD8/8FE8; skate-core
// player/offboard/toggle_board.rs retrieval 82BA9310/82BA9E20, drop 82BA9990),
// DisableDismount 82BA5368 (dismount.rs), IsPushOffEnabled 8281DD70
// (push_off.rs) and GroundSlopeType 82BA7BD8/82BA7E80 (motion_ground_slope.rs).
// RECOVERED per reference. Arithmetic follows the reference: binary32,
// std::fma exactly where it uses mul_add, native fsel forms, and the reference
// HOST rsqrt policy (exact 1/sqrt seed plus the recovered refinements).
#include "skate3/anim/motion/common.hpp"
#include "skate3/anim/motion/condition_inputs.hpp"
#include "skate3/anim/motion/outputs.hpp"
#include "skate3/anim/motion/wipeout.hpp"
#include <utility>
#include <variant>

namespace skate3::anim::motion {
class MotionHost;
}

namespace skate3::anim::motion::offboard {

// ---------------------------------------------------------------- runout
struct RunoutOperation {
    bool operator==(const RunoutOperation&) const = default;
};
// (attributes.text("name") == Some("AddRunoutAttribs")).then_some(Self)
std::optional<RunoutOperation> parse_runout(const graph::Attributes& a);
struct RunoutObservation {
    bool offboard_flag_331{};
    std::array<float, 4> offboard_velocity_128{};
    std::array<float, 4> reckoning_velocity_16{};
    std::array<float, 4> reckoning_up_96{};
    // PhysOut Skeleton +0 (82BBA620): FillPhysOut 82BE20E0..20F8 stores the Z row of GetEffectiveAnimToWorldTransform 82BE3650 there.
    // The angle from it to the travel direction picks the stumble's clip (SS_RUNOUT_GROUND: forward / +-90 / 180).
    std::array<float, 4> effective_root_forward{};
    bool animation_mirrored{};                // live ISkaterAnim virtual 28 at Begin
};
struct RunoutState {
    float angle_degrees_8{};
    std::optional<float> speed_12; // native ctor leaves +12 uninitialized
    bool operator==(const RunoutState&) const = default;
};
// Begin samples once per activation: velocity OffBoard128 when OffBoard331 is
// set, else Reckoning16; projected_angle(Skeleton0, velocity, Reckoning96),
// negated when mirrored; speed = |velocity|; angle = wrap_angle * 0x42652EE1.
// An absent observation (genuinely absent component) leaves the state.
void runout_begin(RunoutState& state, const std::optional<RunoutObservation>& observation);
// Update publishes BipedStartAngle then BipedSpeed (implemented). Null = absent animation.
void runout_update(const RunoutState& state, MotionAnimation* animation);

// ---------------------------------------------------------------- twist and lean
struct TwistLeanOperation {
    bool always{}; // update == "always" (strcmp 82AE89B0)
    bool operator==(const TwistLeanOperation&) const = default;
};
TwistLeanOperation parse_twist_lean(const graph::Attributes& a);
struct TwistLeanObservation {
    float hips_right_angle{}; // PhysOutSkeleton +496
    float hips_up_angle{};    // PhysOutSkeleton +500
    bool mirrored{};          // live ISkaterAnim virtual 28
};
struct TwistLeanState {
    float twist{}, lean{};
    bool operator==(const TwistLeanState&) const = default;
    // Instance constructor 82BA8DC0 zeroes both values; an absent original
    // component makes read 82BC0968 leave them unchanged.
    void begin(const std::optional<TwistLeanObservation>& observation);
    // The default publishes captured values; exactly update="always" rereads,
    // starting its live locals at zero before the read.
    TwistLeanState update(bool always, const std::optional<TwistLeanObservation>& observation) const;
};
// twist_lean.rs Operation::execute: Begin captures, Update publishes Twist then
// Lean (null animation = absent component), End is the 82B61BB8 no-op.
void twist_lean(const TwistLeanOperation& operation, TwistLeanState& state,
                const std::optional<TwistLeanObservation>& observation, MotionAnimation* animation, Phase phase);
// MotionHost::execute_twist_lean (motion_wipeout_execute.rs).
void execute_twist_lean(MotionHost& host, BehaviorId behavior, const TwistLeanOperation& operation, Phase phase);

// ---------------------------------------------------------------- reset
enum class ResetOperation : std::uint8_t { SkaterAnimation, GivenStance };
std::optional<ResetOperation> parse_reset(const graph::Attributes& a);

// ---------------------------------------------------------------- cadence
// 82BB9E78 -> SkaterAnim virtual 40 (82531200): Update stores phase 14652
// when both components are present (implemented).
void biped_cadence(std::optional<float> physical_phase, float* animation_phase, Phase phase);
// Per-node state from 82BBAA98: value 8 = 0, byte 12 = false (implemented).
struct MatchCadence {
    float captured_phase{};
    bool pending{};
    void begin(std::optional<float> physical_phase, bool animation_present);
    void update(MotionAnimation* animation);
    void end() {}
};
struct LocoState {
    std::uint32_t expected{}; // Stand 0, Walk 1, Run 2, Sprint 3 (82BA79E8)
    bool operator==(const LocoState&) const = default;
};
LocoState parse_loco_state(const graph::Attributes& a); // throws for an unknown spelling
bool evaluate(const LocoState& condition, std::uint32_t locomotion_state_84);

// ---------------------------------------------------------------- body tweak
struct BodyTweakSettings {
    std::string nb_cycle; // NbCycAnim, default B_OBAIR_BODYTWEAK_NB_CYC
    std::string nb_into;  // NbIntoAnim, default B_OBAIR_BODYTWEAK_NB_INTO
    std::string br_cycle; // BrCycAnim, default B_OBAIR_BODYTWEAK_BR_CYC
    std::string br_into;  // BrIntoAnim, default B_OBAIR_BODYTWEAK_BR_INTO
    bool operator==(const BodyTweakSettings&) const = default;
};
BodyTweakSettings parse_body_tweak(const graph::Attributes& a);
struct BodyTweakPhysical {
    float time_to_land{};
    float scalar_92{};
    bool board_held{};
};
// Channel name from initializer 82F87578 -> 830BE028.
inline constexpr std::string_view body_tweak_channel = "AirBodyTweak";
struct BodyTweakState {
    std::uint32_t ticks{};
    std::array<float, 2> axes{};
    bool into_started{}, cycle_started{}, released{};
    // Raw 82BBACC0: zero 8, 20, 21, 22. Axes 12/16 are only zeroed at allocation.
    void begin();
    // 82BBACE0. Throws "OffboardBodyTweakBlend requires SkaterAnim flag owner"
    // and propagates channel tree construction errors.
    void update(const BodyTweakSettings& settings, MotionAnimation& animation, wipeout::Controls& controls,
                const BodyTweakPhysical& physical);
    // (directed, centered): the 82BBAED8.. release latch and magnitude gates.
    std::pair<bool, bool> gates(std::optional<float> x, std::optional<float> y, bool request, float scalar_92);
    // Raw 82BBB290..2C8: fmuls/fmadds order and axis identity.
    void filter(float x, float y, bool centered);
    // 82BBB418 ends the channel from its last frame; MG bit 20 is not cleared.
    void end(MotionAnimation& animation);
};
void execute_body_tweak(MotionHost& host, const BodyTweakSettings& settings, BodyTweakState& state, Phase phase);

// ---------------------------------------------------------------- match air time
struct MatchAirTimeState {
    float cadence_start{};
    float duration{};
    std::array<float, 4> translation{};
    bool first_update{};
    void begin(float cadence, float duration, const std::array<float, 4>& translation);
    // Seeks the current tree (82BBA198..1CC) unless skipped, then publishes
    // CadenceStartPercent, AnimTime, AnimTransX/Y/Z (82BBA2C0..378).
    void update(MotionAnimation& animation, float remaining, float duration, const std::array<float, 4>& translation);
    // 82BBA16C skips the first update; 184 is ble (unordered falls through).
    std::optional<float> seek_fraction(float remaining, float duration) const;
};
// 82BBA218 vmsum3, two rsqrt refinements, zero selection; lengths above 0.01
// are capped at 2 and all four lanes scaled (82BBA2A0).
std::array<float, 4> bounded_translation(const std::array<float, 4>& vector);
void execute_match_air_time(MotionHost& host, MatchAirTimeState& state, Phase phase);

// ---------------------------------------------------------------- toggle board
// Completed native output, supplied by the board-possession/physical owner.
struct ToggleBoardPhysical {
    bool grabbing_object{};   // OffBoard 304
    bool holding_board{};     // OffBoard 311
    bool free_board{};        // OffBoard 312: free/hidden/returning, not merely !held 311
    bool retrieval_blocked{}; // bundle28 byte 87
    bool retrieval_active{};  // OffBoard 313
    float yaw_radians{};      // OffBoard 36
    float pitch_radians{};    // OffBoard 40
};
enum class ToggleBoardPhase : std::uint8_t { Idle, RetrieveStart, RetrieveInto, RetrieveCycle, RetrieveOut, DropStart, DropPlaying };
// skate-core toggle_board.rs Input.
struct ToggleBoardInput {
    // OffBoard 304, OffBoard 311, bundle28 byte 87, OffBoard 313.
    bool grabbing_object{};
    bool holding_board{};
    bool retrieval_blocked{};
    bool retrieval_active{};
    bool drop_requested{};
    bool throw_requested{};
    bool retrieve_requested{};
    // OffBoard 36/40 and animation component virtual 28.
    float yaw_radians{};
    float pitch_radians{};
    bool mirrored{};
};
struct ToggleBoardChannel {
    bool exists{};
    float remaining{};
    float elapsed{};
};
enum class ToggleBoardClip : std::uint8_t { Throw, Drop, FrontInto, FrontCycle, FrontOut, BackInto, BackCycle, BackOut };
// Constructor 82BA8EC8; drop deliberately selects THROW_90.
const char* clip_name(ToggleBoardClip clip);
// Commands retain the native TransitionTo (+16) versus SequenceTo (+20) distinction.
namespace toggle_command {
struct BlendTo {
    ToggleBoardClip clip{};
    bool operator==(const BlendTo&) const = default;
};
struct SequenceTo {
    ToggleBoardClip clip{};
    bool operator==(const SequenceTo&) const = default;
};
struct Stop {
    float blend_seconds{};
    bool operator==(const Stop&) const = default;
};
} // namespace toggle_command
using ToggleBoardCommand = std::variant<toggle_command::BlendTo, toggle_command::SequenceTo, toggle_command::Stop>;
struct ToggleBoardOutput {
    // Append each true flag to MG physical attributes and playback parameters.
    bool retrieving{};
    bool dropping{};
    // One-tick OB_RetrieveBoard publication on each cycle transition.
    bool retrieve{};
    // Retrieval branches publish yaw then pitch, even on the terminating tick.
    std::optional<std::array<float, 2>> yaw_pitch;
    std::optional<ToggleBoardCommand> channel;
    bool operator==(const ToggleBoardOutput&) const = default;
};
// skate-core player/offboard/toggle_board.rs State.
struct ToggleBoardState {
    ToggleBoardPhase phase{};
    float previous_yaw{}, yaw{}, pitch{};
    bool initialized_yaw{}, back{}, throwing{};
    // Begin 82BA8FD8 resets phase then tail-calls ResetYawPitch 82BA9D08.
    void begin();
    ToggleBoardOutput update(const ToggleBoardInput& input, const ToggleBoardChannel& channel);

private:
    void reset_orientation();
    void orientation(const ToggleBoardInput& input); // 82BA9E20
    void cycle(ToggleBoardOutput& out);
    void stop(ToggleBoardOutput& out);
};
// Channel name 82F87410.
inline constexpr std::string_view toggle_board_channel = "RetrieveBoard";
// graph_host motion_offboard/toggle_board.rs execute: Begin resets, End
// (82B61BB8) leaves the persistent channel. Throws "ToggleBoard requires
// completed board-possession output (...)" / "ToggleBoard requires the actual
// animation mirror state" on Update.
void toggle_board(ToggleBoardState& state, MotionAnimation& animation, const BoardControls& actions,
                  const std::optional<ToggleBoardPhysical>& physical, std::optional<bool> mirrored, Phase phase);
// MotionHost::execute_toggle_board (motion_toggle_execute.rs).
void execute_toggle_board(MotionHost& host, BehaviorId behavior, Phase phase);

// ---------------------------------------------------------------- predicates
// DisableDismount 82BA5368 (implemented): 822F8C9C literal > Ground80.Y or Skeleton598.
bool disable_dismount(const std::optional<PushBrakeInputs>& physical);
bool is_disable_dismount(const graph::Attributes& a);
// IsPushOffEnabled 8281DD70 = li r3,1; blr (implemented).
bool is_push_off_enabled(const graph::Attributes& a);

struct GroundSlopeType {
    std::uint32_t value{}; // Flat 0 .. RampDnSteep 8
    bool operator==(const GroundSlopeType&) const = default;
};
GroundSlopeType parse_ground_slope(const graph::Attributes& a); // throws for a missing/unknown slopetype
inline bool matches(const GroundSlopeType& condition, std::uint32_t physical_slope_type_88) {
    return physical_slope_type_88 == condition.value;
}

} // namespace skate3::anim::motion::offboard
