// Graph-driven skater for the deck viewer. See graph_skater.hpp and the
// observation table in tools/deck_viewer/README.md.
//
// Every per-tick field skate-game physics/animation_phase.rs publishes is
// written below, in the reference's order, with one of two provenances:
//   REF  the reference producer formula applied to completed lab output;
//   HOST an explicit stand-in for a native producer the lab does not have
//        (labelled at each assignment; the README table names the producer).
// No field is left unpublished: the families throw on absent producers.
// Physics state is only read (const DeckLab&).
#include "graph_skater.hpp"
#include "skate3/io/long_path.hpp"
#include "air_reckoning.hpp"
#include "known_air.hpp"
#include "anim_parts.hpp"
#include "riding_reference.hpp"
#include "steering.hpp"
#include "ground_riding.hpp"
#include "slide_revert.hpp" // ==== slide/revert ====
#include "offboard_controller.hpp" // ==== offboard ==== ground_reckoning (82D8E3E0 Biped caller), physics_reckoning settings
#include "surfaces.hpp" // ==== surfaces ==== the FilteredState stairs counter
#include "grind_trick.hpp" // ==== grind trick ==== rotate_heading (82D33884..38E4)
#include "skate3/anim/input/turning.hpp"
#include "skate3/anim/action/conditions.hpp"
#include "skate3/anim/core/landing_quality.hpp"
#include "skate3/anim/core/wipeout_state.hpp"
#include "skate3/anim/input/listener.hpp"
#include "skate3/anim/skater_animation.hpp"
#include "skate3/anim/hand_animation.hpp" // ==== hands ====
#include "skate3/skater_body.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <iostream>
#include <sstream>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <limits>
#include <map>
#include <stdexcept>

namespace skate3::viewer::graph_skater {
using namespace skate3::anim;
namespace ref = skate3::viewer::reference;
namespace {

using research::PoseWords;
using research::VectorWords;
using V4 = std::array<float, 4>;

float f(std::uint32_t w) { return std::bit_cast<float>(w); }
V4 v4(const research::BodyWords& b, unsigned word) { return {f(b[word]), f(b[word + 1]), f(b[word + 2]), 0.f}; }
float dot3(const V4& a, const V4& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V4 sub(const V4& a, const V4& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2], 0.f}; }
V4 scale(const V4& a, float s) { return {a[0] * s, a[1] * s, a[2] * s, 0.f}; }
V4 neg(const V4& a) { return {-a[0], -a[1], -a[2], 0.f}; }
V4 cross(const V4& a, const V4& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0], 0.f};
}
float length(const V4& a) { return std::sqrt(dot3(a, a)); }
V4 normalized(const V4& a) {
    const float l = length(a);
    return l > 0.f ? scale(a, 1.f / l) : a;
}
[[maybe_unused]] V4 translation(const PoseWords& p) { return {f(p[12]), f(p[13]), f(p[14]), 0.f}; }

// Native five-word base-38 attribute text (823C3C78), decoded for logging only
// (inverse of encode_name; reference animation_grind.rs name_text weights).
std::string attribute_text(const AttributeName& name) {
    std::string text;
    for (std::uint32_t word : name.words)
        for (const std::uint32_t weight : {79235168u, 2085136u, 54872u, 1444u, 38u, 1u}) {
            const std::uint32_t digit = word / weight;
            word %= weight;
            if (digit == 0) continue;
            text.push_back(digit <= 10 ? static_cast<char>('0' + digit - 1)
                           : digit <= 36 ? static_cast<char>('A' + digit - 11)
                                         : '_');
        }
    return text;
}

// ---- skate-core physics/filtered_state.rs FilteredState::update 82DE5BA0 (REF) ----
// Wall rides, off-board and teleports have no owner here (their states never
// occur). Grinds: states 400..405 cache the published GrindState (Grinds
// output, grind_state.hpp filtered_grind); KnownAir reads targeting grind 213.
struct FilteredState {
    struct Grind {
        std::int32_t kind{-1}, scorable_id{-1};
        AttributeName name = encode_name("");
        float crouch{};
    };
    std::uint32_t category{}, previous_category{};
    std::int32_t previous_physics_state{}, air_count{}, frames_since_ground_stairs{};
    bool must_change{true};
    Grind cached_grind{};
    bool grinding() const { return category == 3; }
    Grind grind() const { return grinding() ? cached_grind : Grind{}; }
    static std::int32_t count(std::int32_t previous, bool active) { return active ? previous + 1 : 0; }
    void update(std::int32_t physics_category, std::int32_t physics_state, bool anything_in_contact, bool targeting_grind = false,
                const Grind& grind = {}, bool wall_ride_exit = false, bool offboard_has_landed = false, bool offboard_on_deck = false,
                std::optional<std::int32_t> physics_surface_type = std::nullopt) { // ==== surfaces ==== Collision+16
        const std::uint32_t old = category;
        previous_category = old;
        must_change = old == 4 || old == 0 || (previous_physics_state == 702 && physics_state != 702);
        air_count = count(air_count, physics_category == 200);
        // !(category == 100 && surface == 8). ==== surfaces ==== REF Collision+16 (surfaces.hpp
        // frames_since_ground_stairs); without it (--host-surfaces) HOST surface 0, never stairs, so the
        // counter always advances.
        frames_since_ground_stairs = physics_surface_type
                                         ? ref::surfaces::frames_since_ground_stairs(frames_since_ground_stairs, physics_category, *physics_surface_type)
                                         : count(frames_since_ground_stairs, true);
        switch (physics_state) {
        case 100: category = wall_ride_exit ? 2u : 1u; break; // ==== wallride ==== Ground316 (HOST false: --host-wallride)
        case 101: case 102: case 103: case 104: case 105: case 602: category = 1; break;
        case 201: // targeting_grind: Air+443, the selector's 9653 of the completed tick (publication; false without one)
            category = anything_in_contact && !targeting_grind && air_count > 5 ? 1u : 2u;
            break;
        case 400: case 401: case 402: case 403: case 404: case 405:
            cached_grind = grind;
            category = 3;
            break;
        case 300: category = 4; break; // ==== wipeout: WipeoutGround -> FilteredCategory Wipeout ====
        case 702: category = 5; break; // ==== wipeout: Teleporting (the wipeout recovery) -> FilteredCategory Teleport ====
        case 600: case 601: category = 2; break; // ==== plants: HandPlant / FootPlant -> FilteredCategory Air ====
        case 202: category = 2; break; // ==== grind trick: GrindTrick -> FilteredCategory Air (82DE5F58..5F60 -> 82DE5DDC, RECOVERED) ====
        // ==== offboard: 82DE6078..60C0 (OffBoard 320 / 315 of the completed tick) ====
        case 500: case 502: category = 6; break;                     // Offboard
        case 501: category = offboard_has_landed ? 6u : 7u; break;   // Offboard / OffboardAir
        case 503: category = offboard_on_deck ? 1u : 6u; break;      // Ground / Offboard
        case 200: {
            const bool air_delay_passed = air_count > 3;
            if (old == 2) category = (air_delay_passed && anything_in_contact) || must_change ? 1u : 2u;
            else {
                const bool may_enter_air = air_delay_passed && (old != 1 || frames_since_ground_stairs > 9);
                category = may_enter_air || must_change ? 2u : old;
            }
            break;
        }
        default: break; // 701 and the states the viewer does not run keep the prior category
        }
        previous_physics_state = physics_state;
    }
};

// ---- skate-core riding/speed_and_slope.rs CalculateHeadingAdjustFactor 82DB5E10 (REF) ----
struct SpeedAndSlope {
    input::PointGraph<8> speed, slope;
    float maximum_speed{};
    static input::PointGraph<8> graph(const StockCollections& data, const char* field) {
        const auto w = data.words<16>("physics_heading", "default", field);
        input::PointGraph<8> g;
        for (std::size_t i = 0; i < 8; ++i) {
            g.x[i] = f(w[i]);
            g.y[i] = f(w[8 + i]);
        }
        return g;
    }
    float calculate(float ground_normal_y, float forward_speed) const {
        const float normal_y = std::fmin(1.f, std::fmax(-1.f, ground_normal_y));
        const float half_pi = f(0x3FC90FDBu);
        float inverse = input::reciprocal_estimate(half_pi);
        for (int i = 0; i < 2; ++i) inverse = std::fma(inverse, std::fma(-inverse, half_pi, 1.f), inverse);
        // trigonometry.rs acos: half pi minus the native inverse-sine polynomial.
        float slope_fraction = inverse * (f(0x40490FDBu) * 0.5f - action::native_asin(normal_y));
        if (slope_fraction > f(0x3F99999Au)) slope_fraction = 0.f;
        const float absolute = std::fabs(forward_speed);
        const float nonnegative = -absolute >= -0.f ? 0.f : absolute;
        const float bounded = maximum_speed - nonnegative >= -0.f ? nonnegative : maximum_speed;
        return speed.evaluate(bounded / maximum_speed) * slope.evaluate(slope_fraction);
    }
};

// skate-game physics/animation_feedback_settings.rs: PhysOutConditioner_Animation
// turn settings (physics_animation/default, TU3 global 204).
input::turn_conditioner::Settings load_turn_settings(const StockCollections& d) {
    const char* c = "physics_animation";
    input::turn_conditioner::Settings s;
    for (const auto& [i, name] : {std::pair{0, "AnimationTurnLeanFilterSlow"}, std::pair{1, "AnimationTurnLeanFilter"},
                                  std::pair{2, "AnimationTurnDirFilter"}})
        s.filter_coefficients[static_cast<std::size_t>(i)] = ref::floats<4>(d, c, "default", name);
    s.input_curve = ref::graph16(d, c, "AnimationTurnSpeedGraph");
    s.quickness_curve = ref::graph16(d, c, "QuicknessVsQuickness");
    const auto speed = ref::floats<20>(d, c, "default", "ScaleQuicknessAtSpeed");
    const auto smoothing = ref::floats<12>(d, c, "default", "SpeedWobbleTurnBlend");
    for (std::size_t i = 0; i < 8; ++i) { s.speed_curve.x[i] = speed[4 + i]; s.speed_curve.y[i] = speed[12 + i]; }
    for (std::size_t i = 0; i < 4; ++i) { s.smoothing_curve.x[i] = smoothing[4 + i]; s.smoothing_curve.y[i] = smoothing[8 + i]; }
    const char* names[13] = {"QuicknessMaxDelta", "InputQuicknessMax", "InputQuicknessBlendVal", "HoldingMinVal",
                             "HoldingMaxAcceleration", "HoldingIntegralBlend", "HoldingBlendUp", "HoldingBlendDown",
                             "AnimationTurnWobbleScalar", "AnimationTurnPhysicsWeight", "AnimationTurnMaxLean",
                             "AnimationTurnGraphX", "AnimationTurnDirMax"};
    for (std::size_t i = 0; i < 13; ++i) s.parameters[i] = d.real(c, "default", names[i]);
    return s;
}

// Reference AnimationProfile (animation_phase_packet.rs) values used per tick.
struct Profile {
    float maximum_ground_angle_degrees{}; // anim_motion/pushing disable_push_brake_at_slope
    float skitch_transition_time{};       // anim_skitching/default LongSkitchIntoReachTime
    std::array<float, 3> handplant_thresholds{}; // anim_handplant/default out, into, antic
    float magnitude_threshold{};          // inputlistener/default StickMagnitudeMinToCountHeld
    // ==== moving object ==== inputlistener/default object-pushing curves read by TU3 8259C4B0 (OB_ObjectMvZ / X / Rot)
    input::ObjectMoveCurves object_move{};
};

} // namespace

struct GraphSkater::Impl {
    bool force_brake = false; // ==== Party Play ==== set_force_brake
    std::optional<input::IntentMap> intent_override; // ==== career story ==== an AI controller's Action-graph intents for the next tick (set_intent_override)
    std::shared_ptr<const StockCollections> collections;
    std::shared_ptr<const StockAnimation> source;
    StockGraphs graphs;
    std::unique_ptr<SkaterAnimation> skater;
    research::AnimationPartMap part_map;
    research::SkaterComWeights weights;
    input::InputListener listener;
    input::PadInput pad;
    std::map<std::string, std::vector<input::GesturePattern>> patterns;
    SpeedAndSlope speed_and_slope;
    core::landing_quality::Settings landing_settings;
    // ==== score parity ==== the scoring module's landing grade (set_landing_grade_next_tick: by default taken on the first ground
    // tick after touchdown); touchdown = the touchdown tick's own grade, kept for a landing that bounces straight back off the ground
    core::landing_quality::Output score_landing, score_touchdown;
    bool landing_grade_next_tick = true, score_landing_pending = false;
    int score_landing_wait = 0;
    float score_landing_spin = 0.f;
    Profile profile;
    research::TrickHeightSettings jump_settings;
    std::optional<std::array<bool, 5>> height_override_by_mode; // ==== play mode ==== the deck's physics_mode +76 byte per mode (set_physics_mode)
    // ProcessAnimAttributes JumpAttributeState (Skeleton16496/16511).
    std::optional<float> height_override;
    // HOST trackers (see README): filtered state, contact normals, takeoff plane.
    FilteredState filtered;
    V4 wheel_normal{0.f, 1.f, 0.f, 0.f}, overall_normal{0.f, 1.f, 0.f, 0.f};
    float takeoff_plane_y{};
    bool plane_valid{};
    // Reference producers (riding_reference.hpp) over read-only lab output.
    ref::GroundOrientationSettings orientation_settings;
    std::optional<ref::GroundOrientation> reckoning;
    ref::ReckoningFrames frames;
    input::PointGraph<8> tilt_vs_rotation, tilt_vs_slope;
    // Air reckoning (air_reckoning.hpp) on the same GroundOrientation / frames.
    ref::AirReckoningSettings air_settings;
    ref::AirPhaseSettings air_phase_settings;
    V4 flip_axis_adjustment{}; // physics_reckoning FlipAxisAdjustment (BeginBodyFlip 82D8EAB0)
    // REF ground truck steering (steering.hpp): PhysicsGround 2640/2644 (constructed
    // 0) and the SkateboardBody truck targets 7680/7684.
    ref::SteeringSettings steering_settings;
    ref::TruckSteeringState truck_steering;
    float steering_push_scalar{}, steering_damped_turn{};
    PhysicalPhase steering_phase{PhysicalPhase::ground}; // the state the truck steering last ran for
    struct SteeringInputs { // of this tick, kept for steer_selected_state
        V4 deck_z{}, deck_velocity{};
        float com_height{};
        std::array<bool, 4> wheel{};
        bool switched{};
    } steering_in;
    struct HeldSteering { // before this tick's steering, likewise
        ref::TruckSteeringState trucks;
        float push{}, damped{}, slide_push{}, slide_damped{};
        ref::ground::SpeedWobbleState wobble;
    };
    std::optional<HeldSteering> steering_before;
    void enter_steering(PhysicalPhase phase);
    void steer(TickOutput& out, PhysicalPhase phase);
    // Processed2760: the player's truck tightness (PlayersBackEnd entry +144 -> AnimOut +10788 at 82593988 -> ProcessDataAnimOut
    // 82DB5CC0); 0.7 is TU3's default entry (sub_824FA9A0) and AI skaters' constant (0x821161AC)
    float truck_tightness_2760 = std::bit_cast<float>(0x3F333333u);
    // ==== Create-A-Skater ==== the D-pad gestures {Up, Down, Left, Right} (record +8220..+8232 -> SkaterAnim +15228, read by
    // CharacterGesture::Update 0x82BAA320 through ISkaterAnim +56); GestureSet::Reset 0x824FA730 gives {0, 1, 2, 3}
    std::array<std::uint32_t, 4> gesture_selections{0u, 1u, 2u, 3u};
    std::size_t physics_mode = 1; // AnimationProfile physics_mode index (Paths::physics_mode)
    // PhysicsGround UpdateSkateboard's steering prefix (ground_riding.hpp steer): SpeedWobble
    // 82C0DBE8 between the tilt and the truck targets, its stock settings (physics_speed_wobble,
    // the selected physics_mode) and the board-at-Y history of publish_adjusted_board (skeleton_motion.rs).
    ref::ground::Settings ground_settings;
    ref::ground::SpeedWobbleState wobble;
    // ==== speed wobble ==== HOST tuning (set_speed_wobble_tuning): the mode's stock activation / amplitude multiplier and the
    // strength on SpeedWobble+36 for the turn conditioner. 1 / 0 = TU3.
    float wobble_stock_activation{}, wobble_stock_amplitude{}, wobble_strength{1.f};
    float previous_board_at_y{};
    float heading_adjust_factor{}; // Processed2740 (82DB5E10)
    // ==== slide/revert ==== SlideGround's own SteeringTilt pair (SlideState steering_push / damped_turn;
    // Enter 82D3A700 and Exit 82D3A828 set 1 / 0).
    float slide_steering_push{1.f}, slide_damped_turn{};
    ref::BodySpinState body_spin; // Reckoning BodySpin (ground caller history, air update)
    ref::AirState air_state;      // Reckoning 1568..1597
    // PhysicsAir time_in_state (enter 82D34388 zeroes it, advance adds Processed2604
    // after the reckoning). It is also the Processed2664 state timer there:
    // SetPhysicsState 82DB8540 zeroes it on the 100 -> 200 change and 82DB6120
    // adds Processed2604 after each state update, so the two are equal in the air.
    float air_time{};
    V4 last_com_to_deck{}; // ==== nate pop ==== this graph tick's Processed752 (the in-update KnownAir reckoning reads it)
    ref::DynamicNormalSettings dynamic_normal_settings;
    ref::BoardDynamicNormal dynamic_normal;
    std::array<V4, 7> previous_velocities{}; // CollisionInfo 82C082B8 history
    std::array<float, 4> deck_impact_ring{};
    std::size_t deck_impact_at{};
    float previous_ground_speed{};            // Processed2656
    ref::BumpSettings bump_settings;
    input::turn_conditioner::Settings turn_settings;
    input::turn_conditioner::State turn_state;
    ref::PumpingSettings pumping_settings;
    ref::PumpingMode pumping_mode;
    ref::PumpingState pumping;
    // ==== pulldowns ==== the PrepareJump control cache Skeleton16488 / 16492 (zeroed once by the skeleton constructor,
    // 82BD7A54..7A98; never reset afterwards) and physics_jump AdjustOnPrepare (the global 208 layout byte 452).
    std::array<float, 2> prepared_jump_controls{};
    bool adjust_on_prepare = true;
    ref::CentreOfMassFilter com_filter;
    ref::PushLimits push_limits;
    V4 previous_lateral_tilt{}; // AnimationFeedback 82DEFB6C..FB7C
    std::optional<ref::Frame> skeleton_root; // previous physics tick's animation_to_world (set_skeleton_root)
    std::uint32_t previous_offboard_2484{};  // ==== shove ==== the preceding tick's 2484 attribute subset (Shoving 0x80000, ShoveDirection 0x40000)
    std::optional<GraphSkater::ShoveHit> shove_hit; // ==== shove ==== a strike this tick (take_shove_hit)
    std::optional<bool> manual_on_board;     // ==== skate3-phys ==== set_manual_board_target
    bool pose_trace{};                       // ==== mount-stance DIAGNOSTIC ==== set_pose_trace (--board-offset-trace)
    // ProcessAnimAttributes scalar/flag subset of the previous animation tick.
    struct Processed {
        float turn{}, balance{}, hard_turn{};
        bool push_contact{}; // Processed2468 bit 27: an active push_contact event (contact_events.rs)
        float spin{}, brake{}, raw_turn{}; // Processed2672 -Spin, 2728 Brake, 2712 -RawTurn
        std::uint32_t flags_2468{}, flags_2472{}, flags_2476{}; // ground flag subset (TickOutput::GroundInputs)
        float body_spin{};          // Processed2640: -BodySpin (82BDB084)
        float physical_body_spin{}; // Processed2812: PhysBodySpin (82BDB970)
        bool carving{}, player_controlled_pump{}, coffin{};
    } processed;
    // Previous evaluated pose (animation record com_to_deck_world).
    std::optional<std::array<research::PoseWords, 24>> previous_parts;
    research::VectorWords previous_com{};
    PhysicalPhase previous_phase{PhysicalPhase::ground};
    std::uint32_t trajectory_bone{}; // ContactEventPose: hierarchy index 0
    std::optional<FootIkObservation> foot_ik; // set_foot_ik (foot IK owner of the completed tick)
    std::optional<BoardGroundObservation> board_ground; // ==== wallride ==== set_board_ground (BoardGround 82C07D20 of the completed tick)
    std::optional<std::array<std::array<float, 3>, 3>> camera_basis; // set_camera_basis: the completed presentation camera frame
    bool pinned{}; // set_pinned: Actor+0x770 bit 0x04000000 (cMsgPinPlayer)
    // ==== plants: the HandPlant Update's plant reckoning call (set_plant_reckoning), consumed once ====
    std::optional<std::pair<V4, V4>> plant_reckoning;
    // ==== nocomply-speed ==== the reckoning before this tick's ground update (restored on a 601 / 602 entry)
    struct HeldReckoning {
        ref::GroundOrientation reckoning;
        ref::ReckoningFrames frames;
        ref::BodySpinState body_spin;
    };
    std::optional<HeldReckoning> before_ground_update;
    bool physics_air_applied{}; // apply_physics_air_reckoning ran inside the state's Update
    bool pumping_in_update{};   // update_pumping / reset_pumping are called: the graph tick leaves the pump alone
    bool host_reckoning_order{};
    bool host_reckoning_attributes{}; // ==== nate pop ==== the ground reckoning on the previous tick's animation attributes (the old order)
    // ==== nate pop ==== this graph tick's ground reckoning input (every phase), for a landing selected after the graph tick
    struct EntryGround {
        ref::GroundOrientationInput in;
        V4 deck_z{};
        bool flipped{};
    };
    std::optional<EntryGround> entry_ground;
    // ==== grind trick: the GrindTrick Update's motion trajectory rotation (set_grind_trick_reckoning), consumed once ====
    std::optional<std::array<V4, 3>> grind_trick_rotation;
    // ==== offboard: physics_reckoning GroundNormalSmoothing / TiltVsRotGround / TiltVsSlopeGround
    // (offboard skeleton_ground/state.rs) for the Biped reckoning call ====
    reference::offboard::settings::ReckoningSettings offboard_reckoning;
    std::uint32_t previous_offboard_2480{}; // the preceding tick's off-board 2480 attribute subset (Processed2480 at the animation phase)
    // ==== hands ==== DispatchHandsFaceAnim 82593318's hand path (hand_animation.hpp); nullopt without the hand banks.
    std::optional<HandAnimation> hands;

    Impl(std::shared_ptr<const StockAnimation> s, StockGraphs g, std::optional<input::GestureInput> gestures)
        : source(std::move(s)), graphs(std::move(g)), listener(std::move(gestures)) {}
};

GraphSkater::GraphSkater(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
GraphSkater::~GraphSkater() = default;

std::unique_ptr<GraphSkater> GraphSkater::load(const Paths& paths, const research::SkaterProfile& skater_profile,
                                               const research::DeckProfile& deck, std::string& why) {
#if !defined(SKATE3_HAS_SKATER_SPAWN)
    (void)paths; (void)skater_profile; (void)deck;
    why = "the physics-frame mapping needs the regenerated skater spawn transcriptions (src/generated)";
    return nullptr;
#else
    const auto stock = paths.asset_root / "private" / "stock" / "data";
    for (const auto& required : {stock / "anim" / "OnBoard.abin", stock / "state" / "ActionGraph_OnBoard.stategraph",
                                 stock / "state" / "MotionGraph_OnBoard.stategraph", stock / "joystick" / "skater.pat",
                                 paths.db_big})
        if (!skate3::io::exists(required)) {
            why = "missing " + required.string();
            return nullptr;
        }
    try {
        // ==== loading times ==== where the load goes (GRAPH_SKATER load_ms)
        auto mark = std::chrono::steady_clock::now();
        std::ostringstream steps;
        const auto step = [&](const char* name) {
            const auto now = std::chrono::steady_clock::now();
            steps << ' ' << name << '=' << std::chrono::duration<double, std::milli>(now - mark).count();
            mark = now;
        };
        auto shared_collections = std::make_shared<const StockCollections>(StockCollections::load(paths.db_big));
        step("collections");
        const StockCollections& collections = *shared_collections;
        // ==== performance ==== one set of banks per process (the AI skaters' GraphAssets share it), every clip prepared on a worker
        auto source = StockAnimation::shared(paths.asset_root);
        source->start_warming();
        step("animation");
        auto graphs = StockGraphs::load(paths.asset_root);
        step("graphs");
        const auto misses = input::retail_recognizer_maximum_misses;
        auto impl = std::make_unique<Impl>(source, std::move(graphs),
                                           input::GestureInput::load(stock / "joystick", {misses, misses}));
        step("gestures");
        impl->collections = shared_collections;
        impl->skater = std::make_unique<SkaterAnimation>(
            source, impl->graphs, collections, motion::load_motion_settings(collections, source->metadata()), "");
        impl->skater->evaluate_initial_pose();
        step("skater");
        // ==== hands ==== Simulation::InitAnimation 82858810 loads both hand banks with the body's.
        if (skate3::io::exists(stock / "anim" / "SkaterLeftHand.abin") && skate3::io::exists(stock / "anim" / "SkaterRightHand.abin"))
            impl->hands = HandAnimation::load(paths.asset_root);
        impl->part_map = research::AnimationPartMap::build(skater_profile, source->frames().bone_names,
                                                           research::reference_skater_spawn_candidate());
        impl->weights = research::skater_com_weights(
            research::build_skater_body(skater_profile, research::reference_query_candidate()),
            research::reference_query_candidate());
        for (const auto& [stick, file] : input::stock_gesture_files) {
            (void)stick;
            impl->patterns.emplace(std::string(file), input::load_gesture_patterns(stock / "joystick" / file));
        }
        impl->speed_and_slope = {SpeedAndSlope::graph(collections, "TurnTorqueVsSpeed"),
                                 SpeedAndSlope::graph(collections, "TurnTorqueVsSlope"),
                                 collections.real("physics_heading", "default", "HeadingAdjustMaxSpeed")};
        impl->landing_settings = core::landing_quality::load_settings(collections);
        impl->orientation_settings = ref::GroundOrientationSettings::load(collections);
        impl->reckoning.emplace(impl->orientation_settings);
        impl->tilt_vs_rotation = ref::graph16(collections, "physics_reckoning", "TiltVsRotGround");
        impl->tilt_vs_slope = ref::graph16(collections, "physics_reckoning", "TiltVsSlopeGround");
        impl->air_settings = ref::AirReckoningSettings::load(collections);
        impl->air_phase_settings = ref::AirPhaseSettings::load(collections);
        impl->offboard_reckoning = reference::offboard::settings::ReckoningSettings::load(collections); // ==== offboard ====
        impl->flip_axis_adjustment = ref::floats<4>(collections, "physics_reckoning", "default", "FlipAxisAdjustment");
        impl->steering_settings = ref::SteeringSettings::load(collections);
        // AnimationProfile physics_mode. ==== surfaces ==== The surface key does not matter here: the steering
        // prefix (ground::steer: SteeringTilt, SpeedWobble, truck targets) reads only physics_steering /
        // physics_speed_wobble / physics_mode bindings; main.cpp selects the Processed2540 profile for the rest.
        impl->ground_settings = ref::ground::Settings::load(collections, physics_mode_key(paths.physics_mode), "smooth");
        impl->wobble_stock_activation = impl->ground_settings.wobble_activation;
        impl->wobble_stock_amplitude = impl->ground_settings.wobble_amplitude;
        impl->dynamic_normal_settings = ref::DynamicNormalSettings::load(collections);
        impl->bump_settings = {collections.real("anim_motion", "bumps", "scale_x_acc"),
                               collections.real("anim_motion", "bumps", "min_bump_mag")};
        impl->turn_settings = load_turn_settings(collections);
        impl->pumping_settings = ref::PumpingSettings::load(collections);
        impl->physics_mode = paths.physics_mode; // AnimationProfile physics_mode (Processed2528)
        impl->pumping_mode = ref::PumpingMode::load(collections, physics_mode_key(paths.physics_mode));
        impl->push_limits = ref::PushLimits::load(collections, physics_mode_key(paths.physics_mode));
        impl->profile.maximum_ground_angle_degrees = collections.real("anim_motion", "pushing", "disable_push_brake_at_slope");
        impl->profile.skitch_transition_time = collections.real("anim_skitching", "default", "LongSkitchIntoReachTime");
        impl->profile.handplant_thresholds = {collections.real("anim_handplant", "default", "Hash_B9012B86EB5258FE"),
                                              collections.real("anim_handplant", "default", "Hash_512342FB1D4A7D57"),
                                              collections.real("anim_handplant", "default", "Hash_673F3B1BD056C39E")};
        impl->profile.magnitude_threshold = collections.real("inputlistener", "default", "StickMagnitudeMinToCountHeld");
        // ==== moving object ==== 8259C4B0's curves (PointGraph 16 / 8 / 8: 4 header words, x, y). A missing key keeps TU3's
        // zeroed default instance (830D0850): every curve evaluates to 0.
        {
            const auto curve = [&]<std::size_t N>(input::PointGraph<N>& out, const char* key) {
                try {
                    const auto w = collections.words<4 + 2 * N>("inputlistener", "default", key);
                    for (std::size_t i = 0; i < N; ++i) { out.x[i] = std::bit_cast<float>(w[4 + i]); out.y[i] = std::bit_cast<float>(w[4 + N + i]); }
                } catch (const std::exception&) { out = {}; }
            };
            curve(impl->profile.object_move.rotate, "0x9ADFC2E222938C1E");
            curve(impl->profile.object_move.x, "0x1A1A7AC37A72DF87");
            curve(impl->profile.object_move.z, "0x05BA8B52C23B3481");
        }
        impl->adjust_on_prepare = collections.boolean("physics_jump", "default", "AdjustOnPrepare"); // ==== pulldowns ==== 82BDC5B0 byte 452
        // Same slot-292 (INFERRED anim_motion/jumping) and physics_mode +76
        // inputs the old ollie path used, from the S3DECK03/04 profile (the
        // viewer only launches when the profile carries them).
        if (deck.jump) {
            if (deck.jump->anim_motion_jumping) impl->jump_settings = research::trick_height_settings(*deck.jump->anim_motion_jumping);
            impl->height_override_by_mode.emplace();
            for (std::size_t m = 0; m < 5; ++m) (*impl->height_override_by_mode)[m] = ((deck.jump->modes[m][76 / 4] >> 24) & 0xFFu) != 0;
            impl->jump_settings.allow_height_override = (*impl->height_override_by_mode)[paths.physics_mode];
        }
        step("rest");
        std::cout << "GRAPH_SKATER load_ms" << steps.str() << '\n';
        return std::unique_ptr<GraphSkater>(new GraphSkater(std::move(impl)));
    } catch (const std::exception& error) {
        why = error.what();
        return nullptr;
    }
#endif
}

void GraphSkater::reset_host_trackers() {
    impl_->filtered = {};
    impl_->wheel_normal = impl_->overall_normal = {0.f, 1.f, 0.f, 0.f};
    impl_->plane_valid = false;
    impl_->height_override.reset();
    // Board reset 82C0D680: previous velocities cleared; reckoning reset 82D8C3A8
    // keeps filter history; the conditioner reset 82DEFAA0 clears its histories.
    impl_->previous_velocities = {};
    if (impl_->reckoning) {
        auto& r = *impl_->reckoning;
        r.dynamic_up = r.up = r.target = r.ground_normal = ref::kUp;
        r.up_velocity = {};
        r.ground_blend = 0.f;
    }
    impl_->turn_state.reset_history();
    impl_->previous_lateral_tilt = {};
    impl_->pumping = {};
    impl_->com_filter = {};
    // reset_board_state 82C06048/60/64: deck tilt and truck targets cleared;
    // activation timers 8364/8368 are not written.
    impl_->truck_steering.deck_tilt = 0.f;
    impl_->truck_steering.targets = {};
    // The reset continuation re-enters PhysicsGround (82D37538): wobble reset 82D376D0,
    // push scalar 2640 = 1 and damped turn 2644 = 0 (finish_entry).
    impl_->wobble.reset();
    impl_->steering_push_scalar = 1.f;
    impl_->steering_damped_turn = 0.f;
    impl_->steering_before.reset();
}

// TU3 runs the ground reckoning in the state's Update on the previous tick's PhysOut; the viewer runs it after the step, so
// its update on tick t is TU3's on t+1. The last ground / slide / revert tick's heading step is then TU3's first
// GroundAnimation 103 tick, which keeps the heading: undo it (measured: Driifty's revert into a dark catch, TU3's frozen
// root is the deck heading a tick older, 5.7 deg). --host-reckoning-order keeps it.
std::optional<std::array<std::array<float, 4>, 4>> GraphSkater::undo_takeoff_heading_step() {
    auto& I = *impl_;
    if (I.host_reckoning_order || !I.before_ground_update || !I.reckoning) return std::nullopt;
    const auto& r = *I.reckoning;
    I.frames.heading = I.before_ground_update->frames.heading;
    I.frames.calculate_transform(r.up, r.ground_normal);
    I.frames.calculate_dynamic_lean(r.up, r.dynamic_up);
    I.frames.calculate_tilt(I.skater->packet.board_flipped, I.tilt_vs_rotation, I.tilt_vs_slope);
    return I.frames.system;
}

// TU3 runs the ground reckoning in the state's Update on the previous tick's PhysOut; the viewer runs it after the step, so
// its update on tick t is TU3's on t+1. The last ground / slide / revert tick's heading step is then TU3's first
// GroundAnimation 103 tick, which keeps the heading: undo it (measured: Driifty's revert into a dark catch, TU3's frozen
// root is the deck heading a tick older, 5.7 deg). --host-reckoning-order keeps it.
std::optional<std::array<std::array<float, 4>, 4>> GraphSkater::undo_takeoff_heading_step() {
    auto& I = *impl_;
    if (I.host_reckoning_order || !I.before_ground_update || !I.reckoning) return std::nullopt;
    const auto& r = *I.reckoning;
    I.frames.heading = I.before_ground_update->frames.heading;
    I.frames.calculate_transform(r.up, r.ground_normal);
    I.frames.calculate_dynamic_lean(r.up, r.dynamic_up);
    I.frames.calculate_tilt(I.skater->packet.board_flipped, I.tilt_vs_rotation, I.tilt_vs_slope);
    return I.frames.system;
}

// ==== teleport-respawn ==== (graph_skater.hpp) ResetSystems 82DB92D0: Reckoning::Reset 82D8C3A8, heading = the board's Z (82DB9348),
// dynamic up = J (82DB9344), then UpdateGroundStatesFixedHeading 82D8C8F0 (82DB9350). RECOVERED: the Reset words, the re-seed and the order.
// PROVISIONAL (HOST): 82D8C8F0's GroundOrientation step on 82D8E5C0's Processed inputs is not run here (those are the completed
// tick's values; from the reset up = J the step moves the up vector by at most one UpVectorMaxDeltaVsSpeed / MaxAcceleration
// step); its CalculateTransform / dynamic lean on the reset vectors are.
std::array<std::array<float, 4>, 4> GraphSkater::reset_reckoning(const std::array<float, 4>& board_forward) {
    auto& I = *impl_;
    V4 up = ref::kUp, ground = ref::kUp, dynamic_up = ref::kUp;
    if (I.reckoning) {
        auto& r = *I.reckoning;
        r.dynamic_up = r.up = r.target = r.ground_normal = ref::kUp;
        r.up_velocity = {};
        r.ground_blend = 0.f;
        up = r.up;
        ground = r.ground_normal;
        dynamic_up = r.dynamic_up;
    }
    I.air_state.reset_spin();
    I.before_ground_update.reset(); // the held pre-ground-update frames belong to the old place
    I.frames.heading = V4{board_forward[0], board_forward[1], board_forward[2], 0.f};
    I.frames.calculate_transform(up, ground);
    I.frames.calculate_dynamic_lean(up, dynamic_up);
    return I.frames.system;
}

// ==== wipeout: WipeoutGround Enter 82D3B5E8 writes ground.steering.targets = 0 ====
void GraphSkater::zero_truck_steering() { impl_->truck_steering.targets = {}; }
// ==== plants ====
void GraphSkater::set_plant_reckoning(const std::array<float, 4>& up, const std::array<float, 4>& heading) {
    impl_->plant_reckoning = std::pair<V4, V4>{up, heading};
}
// ==== grind trick ====
void GraphSkater::set_grind_trick_reckoning(const std::array<std::array<float, 4>, 3>& trajectory_rotation) {
    impl_->grind_trick_rotation = trajectory_rotation;
}
// ==== respawn ==== skater_animation.rs checkpoint_stance / request_checkpoint_stance.
void GraphSkater::set_natural_stance(bool regular) { impl_->skater->set_natural_stance(regular ? 0u : 1u); }
// ==== Create-A-Skater ==== the custom skater's record at spawn (ApplyPlayerAttributes 0x827D8450 -> GetCACSettings 0x82590B50 ->
// SkaterAnim::Initialize 0x82B97E38): NaturalStance 0 regular / 1 goofy; style 1 Loose, 2 Gonzo, 3 and above Aggressive, and
// style 0 (a null name) makes no style call, so the default stays.
void GraphSkater::set_customisation(bool regular, int style) {
    if (style <= 0) impl_->skater->set_natural_stance(regular ? 0u : 1u);
    else impl_->skater->set_customisation(regular ? 0u : 1u, static_cast<std::uint32_t>(std::min(style, 3)));
}
void GraphSkater::set_posture(int posture) { impl_->skater->set_posture(static_cast<std::uint32_t>(posture < 0 ? 0 : posture)); }
void GraphSkater::set_truck_tightness(float tightness) { impl_->truck_tightness_2760 = tightness; }
void GraphSkater::set_speed_wobble_tuning(float strength, float start_offset) { // ==== speed wobble ==== HOST (config.ini [dev])
    impl_->wobble_strength = strength;
    impl_->ground_settings.wobble_amplitude = impl_->wobble_stock_amplitude * strength;
    impl_->ground_settings.wobble_activation = impl_->wobble_stock_activation + start_offset;
}
void GraphSkater::set_physics_mode(std::size_t mode) { // ==== play mode ==== (load's mode-keyed lines, again)
    auto& I = *impl_;
    const auto& c = *I.collections;
    const char* key = physics_mode_key(mode);
    I.physics_mode = mode;
    I.ground_settings = ref::ground::Settings::load(c, key, "smooth");
    I.wobble_stock_activation = I.ground_settings.wobble_activation;
    I.wobble_stock_amplitude = I.ground_settings.wobble_amplitude;
    I.pumping_mode = ref::PumpingMode::load(c, key);
    I.push_limits = ref::PushLimits::load(c, key);
    if (I.height_override_by_mode) I.jump_settings.allow_height_override = (*I.height_override_by_mode)[mode];
}
void GraphSkater::set_gesture_selections(const std::array<std::uint32_t, 4>& up_down_left_right) { impl_->gesture_selections = up_down_left_right; }
std::uint32_t GraphSkater::checkpoint_stance() const { return impl_->skater ? impl_->skater->checkpoint_stance() : 0u; } // a stopped graph has no skater
std::uint32_t GraphSkater::natural_checkpoint_stance() const { return impl_->skater ? impl_->skater->natural_checkpoint_stance() : 1u; }
void GraphSkater::request_checkpoint_stance(std::uint32_t foot) { if (impl_->skater) impl_->skater->request_checkpoint_stance(foot); }
// ==== end respawn ====

const StockCollections& GraphSkater::collections() const { return *impl_->collections; }
// ==== hands ====
bool GraphSkater::has_hands() const { return impl_->hands.has_value(); }
void GraphSkater::set_force_brake(bool on) { impl_->force_brake = on; }
void GraphSkater::set_landing_grade_next_tick(bool on) { impl_->landing_grade_next_tick = on; } // ==== score parity ====
const std::vector<std::string>& GraphSkater::hand_bone_names(std::size_t side) const {
    return (side == 0 ? impl_->hands->left() : impl_->hands->right()).bone_names;
}
const std::vector<std::int32_t>& GraphSkater::hand_bone_parents(std::size_t side) const {
    return (side == 0 ? impl_->hands->left() : impl_->hands->right()).parents;
}
std::vector<std::array<std::array<float, 4>, 4>> GraphSkater::hand_rest_locals(std::size_t side) const {
    std::vector<std::array<std::array<float, 4>, 4>> locals;
    for (const auto& s : (side == 0 ? impl_->hands->left() : impl_->hands->right()).rig_tpose) locals.push_back(sqt_to_matrix(s));
    return locals;
}
const AnimationMetadata& GraphSkater::metadata() const { return impl_->source->metadata(); } // ==== offboard ====
const std::vector<std::string>& GraphSkater::bone_names() const { return impl_->source->frames().bone_names; }
std::vector<std::int32_t> GraphSkater::bone_parents() const {
    const auto p = impl_->source->parents();
    return {p.begin(), p.end()};
}
std::vector<std::array<std::array<float, 4>, 4>> GraphSkater::rest_globals() const {
    PoseCommand command;
    command.kind = PoseCommand::Kind::Pose;
    command.name = "RIG_TPOSE";
    const auto& evaluator = impl_->skater->evaluator;
    return evaluator.hierarchy(evaluator.evaluate(std::span<const PoseCommand>(&command, 1)));
}
std::array<std::size_t, 24> GraphSkater::part_bones() const { return impl_->part_map.bone_indices; }
std::array<research::PoseWords, 24> GraphSkater::part_physics_frames() const { return impl_->part_map.physics_frames; }

void GraphSkater::set_skeleton_root(const std::array<std::array<float, 4>, 4>& animation_to_world) {
    impl_->skeleton_root = animation_to_world;
}
std::optional<GraphSkater::ShoveHit> GraphSkater::take_shove_hit() { return std::exchange(impl_->shove_hit, std::nullopt); }
void GraphSkater::set_foot_ik(std::optional<FootIkObservation> observation) { impl_->foot_ik = observation; }
void GraphSkater::set_manual_board_target(std::optional<bool> on_board) { impl_->manual_on_board = on_board; }
void GraphSkater::set_pose_trace(bool on) { impl_->pose_trace = on; }
void GraphSkater::set_intent_override(std::optional<anim::input::IntentMap> intents) { impl_->intent_override = std::move(intents); }
const std::vector<anim::Sqt>& GraphSkater::pose_sqt() const { return impl_->skater->pose; }
// ==== wallride ====
void GraphSkater::set_board_ground(std::optional<BoardGroundObservation> observation) { impl_->board_ground = observation; }
// ==== nate pop ==== SKATE3_RECKONING_TRACE=1: one line per ground reckoning update (HOST diagnostic).
static bool reckoning_trace() {
    static const bool on = [] {
        char* e = nullptr; std::size_t n = 0;
        const bool v = _dupenv_s(&e, &n, "SKATE3_RECKONING_TRACE") == 0 && e && *e == '1';
        std::free(e);
        return v;
    }();
    return on;
}
static void trace_ground_reckoning(const char* kind, const ref::GroundOrientationSettings& s, const ref::GroundOrientationInput& in,
                                   const V4& before, const ref::GroundOrientation& r) {
    if (!reckoning_trace()) return;
    std::printf("RECKON %s wheels %d balance %g usage %g | deck up %g %g %g fwd %g %g %g | up %g %g %g -> %g %g %g | target %g %g %g\n", kind,
                in.wheel_contact_count, in.animation_balance, s.deck_angle_usage_vs_speed.evaluate(in.deck_angle_curve_input), in.board_up[0], in.board_up[1],
                in.board_up[2], in.board_forward[0], in.board_forward[1], in.board_forward[2], before[0], before[1], before[2], r.up[0], r.up[1], r.up[2],
                r.target[0], r.target[1], r.target[2]);
}
void GraphSkater::set_host_reckoning_order(bool host) { impl_->host_reckoning_order = host; } // ==== nocomply-speed ====
void GraphSkater::set_host_reckoning_attributes(bool host) { impl_->host_reckoning_attributes = host; } // ==== nate pop ====
// ==== nate pop ==== the landing tick's ground reckoning (graph_skater.hpp): KnownAir Exit's resets, the ground Enter's spin
// reset, then one ground update on this graph tick's input, exactly as the ground branch of tick() runs it.
KnownAirReckoningFrames GraphSkater::apply_ground_entry_reckoning(const KnownAirReckoning* exit_call, bool* applied) {
    auto& I = *impl_;
    auto& reckoning = *I.reckoning;
    if (applied) *applied = false;
    if (I.entry_ground) {
        if (exit_call) run_known_air_resets(I, *exit_call); // Exit 82D35920: ResetFlipping, the spin clear
        I.air_state.reset_spin();                          // Ground Enter 82D37538 (82D375C8 / CC)
        auto in = I.entry_ground->in;
        in.previous_reckoning_right = I.frames.system[0];
        I.frames.heading = I.entry_ground->deck_z;         // PhysicsGround: the heading follows the deck
        const V4 up_before_entry = reckoning.up;
        ref::body_spin_update_ground(I.body_spin, I.processed.physical_body_spin);
        reckoning.update(I.orientation_settings, in);
        trace_ground_reckoning("entry", I.orientation_settings, in, up_before_entry, reckoning);
        I.frames.calculate_transform(reckoning.up, reckoning.ground_normal);
        I.frames.calculate_dynamic_lean(reckoning.up, reckoning.dynamic_up);
        I.frames.calculate_tilt(I.entry_ground->flipped, I.tilt_vs_rotation, I.tilt_vs_slope);
        I.entry_ground.reset(); // one entry update per graph tick
        if (applied) *applied = true;
    }
    return reckoning_frames(I);
}
void GraphSkater::set_camera_basis(std::optional<std::array<std::array<float, 3>, 3>> basis) { impl_->camera_basis = basis; }
void GraphSkater::set_pinned(bool pinned) { impl_->pinned = pinned; }

std::optional<std::vector<std::array<float, 2>>> GraphSkater::pattern(const std::string& file, const std::string& name) const {
    const auto it = impl_->patterns.find(file);
    if (it == impl_->patterns.end()) return std::nullopt;
    for (const auto& p : it->second)
        if (p.name == name) {
            std::vector<std::array<float, 2>> out;
            for (const auto& point : p.points) out.push_back({point[0], -point[1]}); // controller y = -pattern y
            return out;
        }
    return std::nullopt;
}

// ==== skate3-phys ==== REF UpdateGrindStates 82D8E3E0 (skate-core grind_forces/reckoning.rs) on the ground
// reckoning's filters and frames: the graph tick (deferred call) or apply_grind_reckoning (in the grind Update, G6).
void GraphSkater::run_grind_reckoning(Impl& I, const GrindReckoningCall* grind) {
    auto& reckoning = *I.reckoning;
    const V4 old_up = ref::lanes3(reckoning.up);
    reckoning.dynamic_up = reckoning.up;
    reckoning.up_velocity = {};
    I.frames.target_lean_angle = 0.f;
    I.air_state.secondary_lean_angle = 0.f;
    reckoning.ground_blend = 0.f;
    const V4 ground = reckoning.ground_filter.update(I.orientation_settings.ground_normal_smoothing, grind->normal);
    reckoning.ground_normal = ref::lanes3(ground);
    I.frames.heading = grind->heading;
    V4 candidate{};
    for (std::size_t i = 0; i < 4; ++i) candidate[i] = std::fma(old_up[i], grind->smoothing, grind->normal[i] * (1.f - grind->smoothing));
    // NormalizeSafe with 830BD350 (1e-6): short candidates retain the preceding up.
    V4 up_vector = old_up;
    if (ref::length(candidate) > std::bit_cast<float>(0x358637BDu)) {
        const float inverse = ref::inverse_length_squared(dot3(candidate, candidate), 2);
        for (std::size_t i = 0; i < 4; ++i) up_vector[i] = candidate[i] * inverse;
    }
    reckoning.up = ref::lanes3(up_vector);
    reckoning.target = reckoning.up;
    (void)reckoning.slow_filter.filter(up_vector);
    (void)reckoning.fast_filter.filter(up_vector);
    reckoning.slow_filter.publish_current(up_vector);
    reckoning.fast_filter.publish_current(up_vector);
    I.frames.calculate_transform(up_vector, ground);
    I.frames.calculate_tilt(grind->reverse_stance, I.tilt_vs_rotation, I.tilt_vs_slope);
    // The grind caller passes updateBodySpin = false: the ground branch with 0.
    ref::body_spin_update_ground(I.body_spin, 0.f);
}

GrindReckoningFrames GraphSkater::apply_grind_reckoning(const GrindReckoningCall& call) { // ==== skate3-phys ==== G6
    auto& I = *impl_;
    run_grind_reckoning(I, &call);
    GrindReckoningFrames out;
    const auto& r = *I.reckoning;
    out.system = I.frames.system;
    out.ground = I.frames.ground;
    out.up = {r.up[0], r.up[1], r.up[2]};
    out.ground_normal = {r.ground_normal[0], r.ground_normal[1], r.ground_normal[2]};
    return out;
}

// ==== nate pop ==== KnownAir Update 82D35C58's Reckoning writes (known_air.hpp computes the call): BeginBodyFlip 82D8EAB0
// when CalculateBodyFlipSpeed starts a flip (82D35C9C), then UpdateAirStates 82D8DBD8 (82D35E20) with the selection's
// landing normal, the alignment weight 1 / frames-to-landing, CalculateBodySpinSpeed's target (0 unless manual or the
// landing-heading auto-alignment, so BodySpin's proportional path drives held spins) and the flip speed. TU3 makes both
// calls inside the state's Update, before the trajectory follow 82D36460 and Skeleton::UpdateKnownAir (82D35E28 / 82D35E38):
// apply_known_air_reckoning. The graph tick's deferred call (one tick later) is the older order.
void GraphSkater::run_known_air_reckoning(Impl& I, const KnownAirReckoning& call, bool flipped, float body_spin_2640,
                                          float physical_body_spin_2812, const std::array<float, 4>& com_to_deck, float dt) {
    auto& reckoning = *I.reckoning;
    if (call.begin_flip && !I.air_state.flip_active) {
        I.frames.body_flip = ref::kIdentity;
        I.air_state.flip_speed = 0.f;
        I.air_state.flip_angle = 0.f;
        ref::Frame basis = I.frames.system;
        if (flipped) { // BoardToolkit control sign < 0 (Processed2468 bit 20)
            for (std::size_t i = 0; i < 4; ++i) { basis[0][i] = basis[0][i] * -1.f; basis[2][i] = basis[2][i] * -1.f; }
        }
        const float v = body_spin_2640 * 4.f; // Processed2640
        const float lower = -v >= 0.f ? 0.f : v;
        const float blend = 1.f - lower >= 0.f ? lower : 1.f;
        V4 adjustment{};
        for (std::size_t i = 0; i < 4; ++i) adjustment[i] = I.flip_axis_adjustment[i] * blend;
        V4 axis{};
        for (std::size_t i = 0; i < 4; ++i)
            axis[i] = std::fma(basis[2][i], adjustment[2], std::fma(basis[1][i], adjustment[1], basis[0][i]));
        V4 unit = ref::known_air::math::normalized(axis).first;
        if (*call.begin_flip)
            for (float& lane : unit) lane = lane * -1.f;
        I.air_state.flip_axis = unit;
        I.air_state.flip_side = *call.begin_flip;
        I.air_state.flip_active = true;
    }
    ref::AirReckoningInput in;
    in.landing_normal = call.landing_normal;
    in.normal_blend = call.alignment_weight;
    in.target_spin = call.body_spin_speed;
    in.flip_request = call.body_flip_speed;
    in.com_to_deck = com_to_deck;                 // Processed752
    in.timestep = dt;                             // Processed2604
    in.physical_body_spin = physical_body_spin_2812; // Processed2812, PhysBodySpin of the animation tick
    // Processed2484 bit 15 (with 2644, Skeleton 82BDD008's grind adjustment): no reference producer sets the bit (the
    // 82BF9EF0 reset clears it); Processed2472 bit 28 is packet byte 10689, published 0 (animation_phase_packet.rs).
    // Stance: Processed2468 bit 20.
    in.grind_adjusted_body_spin = 0.f;
    in.additive_spin = false;
    in.direct_spin = false;
    in.reverse_stance = flipped;
    in.easy_body_spins = I.air_settings.modes[I.physics_mode].easy_body_spins; // the selected physics_mode
    in.perfect_body_flips = I.air_settings.modes[I.physics_mode].perfect_body_flips;
    ref::air_reckoning_update(reckoning, I.frames, I.body_spin, I.air_state, I.air_settings, in);
    I.air_time += dt;
}

// KnownAir's other Reckoning writes, in its order (skate-game known_air/flip.rs, lifecycle.rs): ResetBodyFlip 82D8E9E0 on
// Enter / Exit and the Exit spin clear (82D35920); BeginBodyFlip 82D8EAB0 runs after them, before UpdateAirStates.
void GraphSkater::run_known_air_resets(Impl& I, const KnownAirReckoning& call) {
    auto& reckoning = *I.reckoning;
    if (call.reset_flip) {
        const auto rotate = [](const ref::Frame& m, const V4& v) {
            V4 out{};
            for (std::size_t i = 0; i < 4; ++i) out[i] = std::fma(m[2][i], v[2], std::fma(m[1][i], v[1], m[0][i] * v[0]));
            return out;
        };
        const V4 flipped_up = rotate(I.frames.body_flip, ref::lanes3(reckoning.up));
        reckoning.up = ref::lanes3(flipped_up);
        I.frames.heading = rotate(I.frames.body_flip, I.frames.heading);
        I.frames.body_flip = ref::kIdentity;
        I.air_state.flip_active = false;
        I.air_state.flip_speed = 0.f;
        I.air_state.flip_side = false;
        I.air_state.flip_angle = 0.f;
    }
    if (call.clear_spin) I.air_state.reset_spin(); // Exit 82D35920
}

KnownAirReckoningFrames GraphSkater::reckoning_frames(const Impl& I) {
    KnownAirReckoningFrames out;
    const auto& r = *I.reckoning;
    out.system = I.frames.system;
    out.up = {r.up[0], r.up[1], r.up[2]};
    out.heading = I.frames.heading;
    out.spin_angle = I.air_state.spin_angle;
    out.spin_speed = I.air_state.spin_speed;
    out.flip_requested_speed = I.air_state.flip_requested_speed;
    out.body_flipping = I.air_state.flip_active;
    return out;
}

// PhysicsAir 82D346C0's UpdateAirStates call: from its Update (apply_physics_air_reckoning), or the graph tick's one tick late.
void GraphSkater::run_physics_air_reckoning(Impl& I, const std::optional<std::array<float, 4>>& suggested_normal, float state_timer, bool flipped,
                                            float body_spin_2640, float physical_body_spin_2812, const std::array<float, 4>& com_to_deck, float dt) {
    ref::AirReckoningInput in;
    // PhysicsAir 82D346C0: landing normal = the trajectory selector's suggestion
    // else Reckoning1152, the blend gate and the spin target from Processed2640,
    // flip request 0.
    const auto air = ref::air_phase_reckoning_inputs(I.air_phase_settings, ref::lanes3(I.reckoning->up), suggested_normal,
                                                     state_timer /* Processed2664 */, body_spin_2640,
                                                     state_timer /* time_in_state */);
    in.landing_normal = air.landing_normal;
    in.normal_blend = air.normal_blend;
    in.target_spin = air.target_spin;
    in.flip_request = 0.f;                       // PhysicsAir passes 0
    in.com_to_deck = com_to_deck;                // Processed752
    in.timestep = dt;                            // Processed2604
    in.physical_body_spin = physical_body_spin_2812;
    // Processed2484 bit 15 (with 2644, Skeleton 82BDD008's grind adjustment): no
    // reference producer sets the bit (the 82BF9EF0 reset clears it); Processed2472
    // bit 28 is packet byte 10689, published 0 (animation_phase_packet.rs).
    // Stance: Processed2468 bit 20.
    in.grind_adjusted_body_spin = 0.f;
    in.additive_spin = false;
    in.direct_spin = false;
    in.reverse_stance = flipped;
    in.easy_body_spins = I.air_settings.modes[I.physics_mode].easy_body_spins; // the selected physics_mode
    in.perfect_body_flips = I.air_settings.modes[I.physics_mode].perfect_body_flips;
    ref::air_reckoning_update(*I.reckoning, I.frames, I.body_spin, I.air_state, I.air_settings, in);
    I.air_time += dt;
}

// PhysicsGround 100 Enter 82D37538 / Exit 82D37B20: Enter resets the wobble (82D376D0) and sets 2640 = 1 / 2644 = 0 (finish_entry);
// Exit sets 2644 = 0 / 2640 = 1. Slide Enter 82D3A700 / Exit 82D3A828 (SlideState::exit) set the Slide pair to 1 / 0.
void GraphSkater::Impl::enter_steering(PhysicalPhase phase) {
    if ((phase == PhysicalPhase::ground) != (steering_phase == PhysicalPhase::ground)) {
        if (phase == PhysicalPhase::ground) wobble.reset();
        steering_push_scalar = 1.f;
        steering_damped_turn = 0.f;
    }
    if ((phase == PhysicalPhase::slide) != (steering_phase == PhysicalPhase::slide)) {
        slide_steering_push = 1.f;
        slide_damped_turn = 0.f;
    }
    steering_phase = phase;
}

void GraphSkater::Impl::steer(TickOutput& out, PhysicalPhase phase) {
    const auto& in = steering_in;
    const V4& deck_z = in.deck_z;
    const V4& deck_velocity = in.deck_velocity;
    const bool switched = in.switched;
    const auto& wheel = in.wheel;
    const std::uint32_t truck_flags_2468 = switched ? 1u << 20 : 0u;
    const std::uint32_t truck_flags_2472 = ref::wheel_contact_bits_2472(wheel, switched);
    if (phase == PhysicalPhase::ground) {
        const V4 forward = switched ? neg(deck_z) : deck_z;            // BoardToolkit effective Z
        const float speed_2612 = dot3(deck_velocity, forward);           // SkateboardMotion168
        const float absolute = speed_2612 * (speed_2612 > 0.f ? 1.f : -1.f);
        // UpdateSkateboard 82D38800 prefix (ground_riding.hpp steer): SteeringTilt 82D92440, then
        // SpeedWobble 82C0DBE8 with the COM height 82D38838 (length of Skeleton11008, the
        // com_to_deck vector) and the signed speed 2612, then the truck targets 82C040F0.
        ref::ground::SpeedWobbleInput wobble_input{};
        wobble_input.speed = speed_2612;
        wobble_input.center_of_mass_height = in.com_height;
        wobble_input.truck_tightness = truck_tightness_2760; // Processed2760 (equipment 82593988)
        ref::ground::SpeedWobbleInput traced{};
        out.ground.wobble_tilt = ref::ground::steer(
            ground_settings,
            {processed.turn, processed.hard_turn, absolute, switched ? -1.f : 1.f, processed.balance,
             truck_tightness_2760 /* Processed2760: equipment truck tightness 82593988 */,
             processed.push_contact},
            wobble_input, steering_push_scalar, steering_damped_turn, wobble, truck_steering, truck_flags_2468,
            truck_flags_2472, &traced);
        out.ground.wobble_active = wobble.active();
        out.ground.wobble_tilt_in = traced.tilt;
        out.ground.wobble_speed = traced.speed;
        out.ground.wobble_com_height = traced.center_of_mass_height;
        out.ground.wobble_threshold = ref::ground::speed_wobble_threshold(ground_settings.wobble, traced);
        out.ground.wobble_time = wobble.time();
        out.ground.wobble_amplitude = wobble.amplitude();
        out.ground.wobble_displacement = wobble.displacement();
    }
    // ==== slide/revert ====
    else if (phase == PhysicalPhase::slide) {
        // REF UpdateSkateboard 82D3A900 prefix: SteeringTilt 82D92440 on the Slide state's own
        // pair (no SpeedWobble), then the truck targets 82C040F0.
        const V4 forward = switched ? neg(deck_z) : deck_z;
        const float speed_2612 = dot3(deck_velocity, forward);
        const float absolute = speed_2612 * (speed_2612 > 0.f ? 1.f : -1.f);
        const float tilt = ref::calculate_tilt(
            ground_settings.steering,
            {processed.turn, processed.hard_turn, absolute, switched ? -1.f : 1.f, processed.balance,
             truck_tightness_2760 /* Processed2760: equipment truck tightness 82593988 */,
             processed.push_contact},
            &slide_steering_push, &slide_damped_turn);
        truck_steering.update(tilt, ground_settings.steering.tilt_blending, truck_flags_2468, truck_flags_2472);
    }
    // ==== end slide/revert ====
    else { // a revert too: 82D43768 passes 0, so the trucks relax through it (MEASURED: 0.8 a tick, research/PHYSICS_PARITY.md)
        truck_steering.update(0.f, steering_settings.tilt_blending, truck_flags_2468, truck_flags_2472);
    }
    out.truck_targets = truck_steering.targets;
    out.truck_tilt = truck_steering.deck_tilt;
}

void GraphSkater::steer_selected_state(TickOutput& out, PhysicalPhase phase) {
    auto& I = *impl_;
    const auto same = [&](PhysicalPhase p) { return (phase == p) == (I.steering_phase == p); };
    if (!I.steering_before || (same(PhysicalPhase::ground) && same(PhysicalPhase::slide))) return;
    const auto& b = *I.steering_before;
    I.truck_steering = b.trucks;
    I.steering_push_scalar = b.push, I.steering_damped_turn = b.damped;
    I.slide_steering_push = b.slide_push, I.slide_damped_turn = b.slide_damped;
    I.wobble = b.wobble;
    I.enter_steering(phase);
    I.steer(out, phase);
}

KnownAirReckoningFrames GraphSkater::undo_ground_reckoning() {
    auto& I = *impl_;
    if (I.before_ground_update) {
        *I.reckoning = I.before_ground_update->reckoning;
        I.frames = I.before_ground_update->frames;
        I.body_spin = I.before_ground_update->body_spin;
    }
    return reckoning_frames(I);
}

void GraphSkater::reset_pumping() {
    impl_->pumping = {};
    impl_->pumping_in_update = true;
}

void GraphSkater::update_pumping(TickOutput& out, const std::array<float, 4>& deck_position, const std::array<float, 4>& deck_z,
                                 const std::array<float, 4>& animated_board_z, bool revert, float dt) {
    auto& I = *impl_;
    I.pumping_in_update = true;
    if (revert) {
        // The timestep 2604, the deck angle |(|angle(deck Z, Reckoning up)|) - pi/2| (0 with a Balance), Processed2472 bit 16.
        I.pumping.update(I.pumping_settings, I.pumping_mode,
                         {deck_position, I.reckoning->ground_normal, I.last_com_to_deck,
                          ref::slide_revert::revert_pumping_deck_angle(I.processed.balance, deck_z, I.reckoning->up),
                          static_cast<std::uint8_t>((I.processed.flags_2472 >> 16) & 1u)},
                         dt);
    } else {
        // 82D37D34..7E54: a deck pitched further than the animated board (a nose manual, or its drop) crouches the skater by the difference.
        float deck_angle = 0.f;
        if (std::fabs(dot3(deck_z, out.update_up)) > std::fabs(dot3(animated_board_z, out.update_up))) {
            const auto pitch = [&](const V4& z) { return ref::wrap_fraction(ref::signed_angle(z, out.update_up, out.update_ground[0] /* Reckoning752 */)); };
            deck_angle = std::fabs(pitch(deck_z) - pitch(animated_board_z));
        }
        I.pumping.update(I.pumping_settings, I.pumping_mode,
                         {deck_position, out.update_ground_normal, I.last_com_to_deck, deck_angle,
                          static_cast<std::uint8_t>(I.processed.player_controlled_pump ? 1 : 0)});
    }
    out.pump_acceleration = out.ground.pump_acceleration = I.pumping.pump_acceleration;
    out.ground.pumping_absorption_56 = I.pumping.absorption;
}

KnownAirReckoningFrames GraphSkater::apply_physics_air_reckoning(const KnownAirReckoning* exit_call,
                                                                 const std::optional<std::array<float, 4>>& suggested_normal, float state_timer, float dt) {
    auto& I = *impl_;
    if (exit_call) run_known_air_resets(I, *exit_call); // KnownAir Exit 82D35920
    run_physics_air_reckoning(I, suggested_normal, state_timer, I.skater->packet.board_flipped, I.processed.body_spin,
                              I.processed.physical_body_spin, I.last_com_to_deck, dt);
    I.physics_air_applied = true;
    return reckoning_frames(I);
}

KnownAirReckoningFrames GraphSkater::apply_known_air_reckoning(const KnownAirReckoning& call, float dt) { // ==== nate pop ====
    auto& I = *impl_;
    run_known_air_resets(I, call); // an Enter's ResetBodyFlip of this tick comes first, as in the deferred order
    // The same operands the deferred call read at the next graph tick: this tick's processed attributes (Processed2640 /
    // 2812) and stance bit; Processed752 is the one this graph tick published (the physics has not stepped since).
    run_known_air_reckoning(I, call, I.skater->packet.board_flipped, I.processed.body_spin, I.processed.physical_body_spin,
                            I.last_com_to_deck, dt);
    return reckoning_frames(I);
}

TickOutput GraphSkater::tick(const research::DeckLab& lab, PhysicalPhase phase, const Pads& pads, std::size_t device,
                             std::optional<std::array<float, 4>> air_suggested_normal,
                             const PhysicalPublication* publication, const KnownAirReckoning* known_air,
                             const GrindReckoningCall* grind, const BipedReckoningCall* biped) {
    auto& I = *impl_;
    auto& skater = *I.skater;
    auto& m = skater.motion;
    const float dt = lab.timestep();
    // PhysicsGround 100 (ground and animated takeoff); the grind states run
    // their own reckoning (UpdateGrindStates) on the same filters and frames.
    const bool on_ground = phase == PhysicalPhase::ground || phase == PhysicalPhase::takeoff;
    const bool grinding_phase = phase == PhysicalPhase::grind;
    const bool wipeout_phase = phase == PhysicalPhase::wipeout; // ==== wipeout: WipeoutGround 300 runs no reckoning ====
    const bool plant_phase = phase == PhysicalPhase::plant;     // ==== plants: 602 / 601 hold the frames, 600 runs 82D8E1C0 ====
    const bool biped_phase = phase == PhysicalPhase::biped;     // ==== offboard: BipedGround 500 / 502 (the skeleton's reckoning call) ====
    const bool was_ground = I.previous_phase == PhysicalPhase::ground || I.previous_phase == PhysicalPhase::takeoff;
    // ==== slide/revert ==== SlideGround 101 / RevertGround 102: the ground reckoning (deck heading).
    const bool slide_phase = phase == PhysicalPhase::slide, revert_phase = phase == PhysicalPhase::revert;
    const bool ground_reckoning = on_ground || slide_phase || revert_phase;
    const bool grind_trick_phase = phase == PhysicalPhase::grind_trick; // ==== grind trick: 202 (GroundAnimation's reckoning, turned heading) ====

    // ------------------------------------------------ completed lab output (read only)
    const auto& deck = lab.body();
    const V4 deck_position = v4(deck, 4), deck_velocity = v4(deck, 8);
    const V4 deck_x = v4(deck, 16), deck_y = v4(deck, 20), deck_z = v4(deck, 24);
    const V4 gravity = v4(deck, 36); // simulation gravity vector copied into every body
    const ref::Frame deck_frame{deck_x, deck_y, deck_z, deck_position}; // PhysOutDeck0..48 (part 6)
    bool wheel_contact = false, anything_in_contact = false, trucks_or_deck = false;
    std::array<bool, 7> part_contact{};
    V4 wheel_sum{}, overall_sum{};
    for (const auto& c : lab.last_contacts()) {
        anything_in_contact = true;
        const std::size_t part = c.body_a;
        if (part < 7) {
            part_contact[part] = true;
            overall_sum = {overall_sum[0] + c.normal.x, overall_sum[1] + c.normal.y, overall_sum[2] + c.normal.z, 0.f};
        }
        const bool wheel = lab.full_board() && part < 4;
        if (wheel && c.normal.y > .5f) {
            wheel_contact = true;
            wheel_sum = {wheel_sum[0] + c.normal.x, wheel_sum[1] + c.normal.y, wheel_sum[2] + c.normal.z, 0.f};
        }
        if (lab.full_board() ? (part >= 4 && part < 7) : part == 0) trucks_or_deck = true;
    }
    // REF with the riding outputs: Collision 3296..3299 / 3472 / 3475 / 3477 are BoardGround's per-part
    // in_contact (FillPhysOut 82C02A80, board_input_output.rs); the lab list above (which also holds unloaded
    // speculative contacts and the skater's) is the HOST stand-in. The normal sums stay as the HOST means.
    if (I.board_ground && I.board_ground->part_contact) {
        part_contact = *I.board_ground->part_contact;
        wheel_contact = part_contact[0] || part_contact[1] || part_contact[2] || part_contact[3];
        trucks_or_deck = part_contact[4] || part_contact[5] || part_contact[6];
        anything_in_contact = wheel_contact || trucks_or_deck; // Collision 3477
    }
    std::int32_t wheel_count = 0;
    if (lab.full_board())
        for (std::size_t i = 0; i < 4; ++i) wheel_count += part_contact[i] ? 1 : 0;
    // HOST (--host-wallride): BoardGround wheel normal (Ground96 / 80, wheel line queries 82C07788)
    // and overall normal (Collision+32): normalised mean lab contact normals,
    // held while nothing touches.
    if (wheel_contact) I.wheel_normal = normalized(wheel_sum);
    if (dot3(overall_sum, overall_sum) > 0.f) I.overall_normal = normalized(overall_sum);
    // ==== wallride ==== REF with the riding outputs: BoardGround 82C07D20 of the completed tick (wheel
    // normal Ground96 / 80 -> Processed464, overall normal Collision+32); the HOST means above otherwise.
    if (I.board_ground) {
        I.wheel_normal = I.board_ground->wheel_normal;
        I.overall_normal = I.board_ground->overall_normal;
    }
    // REF BoardGround::sample_accelerations (PostPhysics 82C082B8..8444).
    std::array<V4, 7> accelerations{};
    {
        const float inverse_dt = 1.f / dt;
        const auto bodies = lab.bodies();
        for (std::size_t i = 0; i < bodies.size() && i < 7; ++i) {
            const V4 v = v4(bodies[i], 8);
            accelerations[i] = scale(sub(v, I.previous_velocities[i]), inverse_dt);
            I.previous_velocities[i] = v;
        }
    }
    // Contacts +668 is the clamped deck acceleration projected onto its
    // contact normal, with a four-frame max. Keep the source ring semantics.
    const bool deck_contact = lab.full_board() && I.board_ground && !I.board_ground->unridden && I.board_ground->part_contact
        && (*I.board_ground->part_contact)[6];
    float deck_impact_sample = 0.f;
    if (deck_contact) {
        const auto& normal = I.board_ground->deck_contact_normal;
        const float projected = std::abs(accelerations[6][0] * normal[0] +
                                         accelerations[6][1] * normal[1] +
                                         accelerations[6][2] * normal[2]);
        deck_impact_sample = std::clamp(projected * std::bit_cast<float>(0x3AA3D70Au), 0.f, 1.f);
    }
    I.deck_impact_ring[I.deck_impact_at++ % I.deck_impact_ring.size()] = deck_impact_sample;
    const V4 deck_acceleration = accelerations[lab.full_board() ? 6 : 0];
    // Processed2468 bit20 is the previous tick's AnimOut stance byte (board flipped).
    const bool flipped = skater.packet.board_flipped;
    // REF board_motion_output.rs GetEffectiveTransform 82C01BF8: X/Z negated when flipped.
    const V4 effective_x = flipped ? neg(deck_x) : deck_x, effective_z = flipped ? neg(deck_z) : deck_z;
    // REF GetEffectiveRoot 82BE3650 on the previous physics tick's skeleton root
    // (set_skeleton_root): X/Z negated while Processed2476 bit 2, the packet's
    // mirrored stance (flag 10370), is set. HOST before the first root: effective deck.
    V4 root_x = effective_x, root_z = effective_z;
    if (I.skeleton_root) {
        root_x = skater.packet.mirrored ? neg((*I.skeleton_root)[0]) : (*I.skeleton_root)[0];
        root_z = skater.packet.mirrored ? neg((*I.skeleton_root)[2]) : (*I.skeleton_root)[2];
    }
    // Physics state (PhysOut State16 / category State12): REF with a publication
    // (CalcSuggestedState 82D8ADE8 + SetPhysicsState 82DB8540 in the viewer,
    // state_selector.hpp); HOST without one (--host-air-owner: 100 / 200).
    const std::uint32_t state_16 = publication ? publication->state_16 : phase == PhysicalPhase::air ? 200u : 100u;
    const std::uint32_t category_12 = state_16 / 100u * 100u;
    // ==== skate3-phys ==== State75 (82DB7678 / 7694 category == 500), or the manual return's target on its reset ticks
    const bool graph_offboard = I.manual_on_board ? !*I.manual_on_board : category_12 == 500u;
    {
        FilteredState::Grind published_grind; // Runtime::filtered_output of the Grinds block (400..405 only)
        if (publication && state_16 >= 400u && state_16 <= 405u) {
            published_grind.kind = static_cast<std::int32_t>(publication->grind_family_136);
            published_grind.scorable_id = publication->grind_scorable_152;
            published_grind.name.words = publication->grind_name_156;
            published_grind.crouch = publication->grind_crouch_132;
        }
        I.filtered.update(static_cast<std::int32_t>(category_12), static_cast<std::int32_t>(state_16), anything_in_contact,
                          // 82DE5BA0 (82DE5F30 lbz Air+443): ProcessOutput 82DB6EC0 copies selector 9653 there every tick
                          publication && state_16 == 201u && publication->air_443, published_grind,
                          publication && publication->ground_wall_ride_exit_316, // ==== wallride ==== Ground316
                          publication && publication->offboard.flag_320, publication && publication->offboard.flag_315, // ==== offboard ====
                          publication && publication->surfaces // ==== surfaces ==== Collision+16 of the completed tick
                              ? std::optional<std::int32_t>{static_cast<std::int32_t>(publication->collision_surface_16)}
                              : std::nullopt);
    }
    const std::uint32_t category = I.filtered.category;
    // Skeleton COM (Skeleton+16144 -> Reckoning64) and velocity (+16176 -> Reckoning16).
    V4 com = deck_position, com_velocity = deck_velocity;
    std::optional<float> hips_up_y;
    V4 left_foot = deck_position, right_foot = deck_position, left_toe = deck_position, right_toe = deck_position;
    bool physical_com = false;
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if (const auto* actor = lab.skater()) {
        const auto& p = actor->com;
        com = {f(p.centre_of_mass[0]), f(p.centre_of_mass[1]), f(p.centre_of_mass[2]), 0.f};
        com_velocity = {f(p.velocity[0]), f(p.velocity[1]), f(p.velocity[2]), 0.f};
        physical_com = true;
        hips_up_y = f(actor->record.pose[23][5]);
        left_foot = translation(actor->record.pose[15]);
        right_foot = translation(actor->record.pose[19]);
        left_toe = translation(actor->record.pose[16]);
        right_toe = translation(actor->record.pose[20]);
        if (I.foot_ik) { // REF Skeleton Fill 82BE1D98 toe transform (foot_ik.rs physical_toe_positions)
            right_toe = I.foot_ik->toes[0];
            left_toe = I.foot_ik->toes[1];
        }
    }
#endif
    // ProcessAnimAttributes subset (previous animation tick): Processed2676 Turn,
    // 2720 Balance, 2468 bit31 Carving, 2476 bit1 PlayerControlledPump, bit30 coffin.
    const auto pa = I.processed;
    // REF animation record 82BEBF88 com_to_deck_world (Skeleton11008): the
    // previous pose's COM minus its board part, rotated by the animation-to-world
    // frame; the HOST carrier places board part 0 on the physical deck, so that
    // rotation is deck basis x board-part basis^T.
    V4 com_to_deck{};
    if (I.previous_parts) {
        const auto& b = (*I.previous_parts)[0];
        const V4 local{f(I.previous_com[0]) - f(b[12]), f(I.previous_com[1]) - f(b[13]), f(I.previous_com[2]) - f(b[14]), 0.f};
        const V4 in_part{local[0] * f(b[0]) + local[1] * f(b[1]) + local[2] * f(b[2]),
                         local[0] * f(b[4]) + local[1] * f(b[5]) + local[2] * f(b[6]),
                         local[0] * f(b[8]) + local[1] * f(b[9]) + local[2] * f(b[10]), 0.f};
        com_to_deck = ref::add(ref::add(scale(deck_x, in_part[0]), scale(deck_y, in_part[1])), scale(deck_z, in_part[2]));
        // Board-only mode: the animation COM placed on the deck by the same carrier (HOST).
        if (!physical_com) com = ref::add(deck_position, com_to_deck);
    }
    // REF BoardMotionOutput speeds (82C02A80).
    const float speed_160 = length(deck_velocity);
    const float forward_speed = dot3(deck_velocity, effective_z);
    // ---- REF Reckoning on one set of filters and frames: PhysicsGround (82D4E250:
    // BodySpin ground caller, GroundOrientation 82D8C8F0, CalculateTransform /
    // DynamicLean / Tilt; the animated takeoff included) and PhysicsAir
    // (advance 82D346C0 -> Reckoning::UpdateAirStates 82D8DBD8, air_reckoning.hpp).
    if (!I.pumping_in_update && on_ground != was_ground) I.pumping = {}; // Ground Enter 82D378DC / Exit 82D37B58
    I.enter_steering(phase);
    // ==== slide/revert ==== Slide Enter clears the spin pair (Reckoning 1568 / 1572), and so does Ground Enter 82D37538 after a
    // slide or a revert.
    if (slide_phase && I.previous_phase != PhysicalPhase::slide) I.air_state.reset_spin();
    if (phase == PhysicalPhase::ground && (I.previous_phase == PhysicalPhase::slide || I.previous_phase == PhysicalPhase::revert))
        I.air_state.reset_spin();
    // ==== end slide/revert ====
    // PhysicsAir exit 82D346A0 and Ground Enter 82D37538 reset the spin pair;
    // PhysicsAir enter 82D34388 (and SetPhysicsState) zero the air time.
    // The grind Update keeps it (UpdateGrindStates has no ResetSpin); Ground
    // Enter after a grind resets it, Nonspecific Enter 82D42D80 resets it.
    if ((on_ground || grinding_phase || wipeout_phase) && I.previous_phase == PhysicalPhase::air) I.air_state.reset_spin();
    I.last_com_to_deck = com_to_deck; // ==== nate pop ====
    if (on_ground && I.previous_phase == PhysicalPhase::grind) I.air_state.reset_spin();
    if (grind && grind->reset_spin) I.air_state.reset_spin();
    // PhysicsAir time_in_state / Processed2664 for the PhysicsAir inputs. HOST: a
    // KnownAir <-> PhysicsAir change inside one air phase keeps it running (the
    // game zeroes the state timer on every change).
    if (phase == PhysicalPhase::air && I.previous_phase != PhysicalPhase::air) I.air_time = 0.f;
    auto& reckoning = *I.reckoning;
    // KnownAir's Reckoning writes of the completed tick, in its order (skate-game
    // known_air/flip.rs, lifecycle.rs): ResetBodyFlip 82D8E9E0 on Enter / Exit and
    // the Exit spin clear; BeginBodyFlip 82D8EAB0 runs below, before UpdateAirStates.
    if (known_air) run_known_air_resets(I, *known_air);
    // ==== nate pop ==== the ground reckoning update's input and the state before it (see the redo after the graph tick)
    std::optional<ref::GroundOrientationInput> ground_in;
    std::optional<std::pair<ref::GroundOrientation, ref::ReckoningFrames>> ground_before;
    bool ground_reckoning_redone = false;
    { // ==== nate pop ==== the ground update's input of this tick, whatever the phase (apply_ground_entry_reckoning)
        ref::GroundOrientationInput e;
        e.com_to_deck = com_to_deck;
        e.ground_normal = I.wheel_normal;
        e.dynamic_up = I.dynamic_normal.normal;
        e.speed = speed_160;
        e.wheel_contact_count = wheel_count;
        e.animation_balance = pa.balance;
        e.deck_angle_curve_input = std::fabs(forward_speed);
        e.board_up = deck_y;
        e.board_forward = deck_z;
        e.effective_board_forward = effective_z;
        e.prevent_up_behind_board = pa.coffin;
        I.entry_ground = Impl::EntryGround{e, deck_z, flipped};
    }
    if (grinding_phase) {
        // ---- REF UpdateGrindStates 82D8E3E0, called by the grind Update 82D3F4E8 / Nonspecific 82D42DF0 with its support
        // normal, deck heading and smoothing; ==== skate3-phys ==== normally already run inside that Update (G6).
        if (!grind) throw std::runtime_error("The grind phase requires the grind states' reckoning call");
        if (!grind->applied) run_grind_reckoning(I, grind);
    } else if (ground_reckoning || grind_trick_phase) { // ==== slide/revert: Slide / Revert run 82D8C8F0 too (riding_outputs.rs update_slide_reckoning) ====
        if (!grind_trick_phase) { // ==== nocomply-speed ====
            if (phase == PhysicalPhase::takeoff && (I.previous_phase == PhysicalPhase::ground ||
                                                    I.previous_phase == PhysicalPhase::slide || I.previous_phase == PhysicalPhase::revert))
                (void)undo_takeoff_heading_step(); // the viewer already did it at the selection; a second call changes nothing
            using Held = std::remove_cvref_t<decltype(I.before_ground_update)>::value_type;
            if (I.previous_parts) I.before_ground_update = Held{reckoning, I.frames, I.body_spin}; // the first tick has nothing before it
        }
        const V4 previous_right = I.frames.system[0];
        if (phase == PhysicalPhase::ground || slide_phase || revert_phase) I.frames.heading = deck_z; // the animated takeoff retains its heading
        // ==== grind trick ==== GrindTrick Update 82D33884..38E4: Reckoning1200 = normalize(Skeleton12048 rotation x
        // Reckoning1200) before 82D8E5C0 / 82D8C8F0 (grind_trick.hpp rotate_heading). HOST: the viewer runs this
        // reckoning before its animation update, so the rotation is the preceding tick's trajectory (one tick late,
        // as the KnownAir call); its Reckoning1136 = Processed528 write is the one 82D8C8F0 repeats.
        if (grind_trick_phase && I.grind_trick_rotation) {
            const auto& r = *I.grind_trick_rotation;
            I.frames.heading = ref::grind_trick::rotate_heading(ref::Frame{r[0], r[1], r[2], V4{}}, I.frames.heading);
        }
        // BodySpin history (Processed2812): on this tick's attribute, after the graph below; 701's call here is a tick late as a whole.
        if (grind_trick_phase || I.host_reckoning_attributes) ref::body_spin_update_ground(I.body_spin, pa.physical_body_spin);
        ref::GroundOrientationInput in;
        in.com_to_deck = com_to_deck;
        in.ground_normal = I.wheel_normal;          // Processed464 <- Ground96 (REF BoardGround; HOST --host-wallride)
        in.dynamic_up = I.dynamic_normal.normal;     // Processed528 <- Ground64 (REF, previous publication)
        in.speed = speed_160;                        // Processed2652 <- SkateboardMotion160
        in.wheel_contact_count = wheel_count;        // Processed2556
        in.animation_balance = pa.balance;           // Processed2720
        in.deck_angle_curve_input = std::fabs(forward_speed); // Processed2616 toolkit absolute speed
        in.board_up = deck_y;
        in.board_forward = deck_z;
        in.effective_board_forward = effective_z;
        in.previous_reckoning_right = previous_right;
        in.prevent_up_behind_board = pa.coffin;      // Processed2476 bit30
        if (!grind_trick_phase) { // ==== nate pop ==== kept for the redo on this tick's attributes (below, after the graph)
            ground_in = in;
            ground_before.emplace(reckoning, I.frames);
        }
        const V4 up_before_update = reckoning.up;
        reckoning.update(I.orientation_settings, in);
        trace_ground_reckoning("tick", I.orientation_settings, in, up_before_update, reckoning);
        I.frames.calculate_transform(reckoning.up, reckoning.ground_normal);
        I.frames.calculate_dynamic_lean(reckoning.up, reckoning.dynamic_up);
        I.frames.calculate_tilt(flipped, I.tilt_vs_rotation, I.tilt_vs_slope);
    } else if (plant_phase) {
        // ==== plants: HandPlant Update 82D4C3D8 -> AirReckoning::update_plant (Reckoning 82D8E1C0) with the
        // plant frame's up / heading of the completed tick (stance Processed2468 bit 20); Boneless 82D4C9B8 and
        // FootPlant 82D70E40 call no reckoning, so the frames hold.
        // ==== nocomply-speed ==== TU3 runs the ground reckoning inside the physics state's Update, before the
        // physics step, on the previous tick's PhysOut (Processed2556 wheel count / 464 / deck frame); the viewer
        // runs it here after the step on this tick's contacts, so its update on tick t is TU3's update on tick t+1,
        // gated by the state of tick t. At the GroundAnimation 103 -> Boneless 602 / FootPlant 601 boundary that
        // is one update TU3 never runs (its tick T is already 602, whose Update 82D4C9B8 calls no reckoning), and
        // that update decays the DeckAngleUsageVsSpeed tilt the launch needs (CalcBonelessJump 82D4CC18 reads
        // Processed544 <- Reckoning96). So the held frames are the ones from before the last ground update.
        if (!I.host_reckoning_order && !I.plant_reckoning && I.before_ground_update &&
            (I.previous_phase == PhysicalPhase::ground || I.previous_phase == PhysicalPhase::takeoff ||
             I.previous_phase == PhysicalPhase::slide || I.previous_phase == PhysicalPhase::revert)) {
            reckoning = I.before_ground_update->reckoning;
            I.frames = I.before_ground_update->frames;
            I.body_spin = I.before_ground_update->body_spin;
        }
        I.before_ground_update.reset();
        // ==== end nocomply-speed ====
        if (I.plant_reckoning)
            ref::air_reckoning_plant(reckoning, I.frames, I.body_spin, I.air_state, I.air_settings, I.plant_reckoning->first,
                                     I.plant_reckoning->second, flipped);
        // ==== end plants ====
    } else if (biped_phase) {
        // ==== offboard: the Biped skeleton update 82BDE060's terminal call 82D8E3E0 (82BDE2CC passes
        // r7 = 1, physical body spin 2812) of the completed physics tick: ground_reckoning::update on the
        // shared reckoning owners (offboard skeleton_ground/state.rs finish_reckoning). ====
        if (biped) {
            const auto& up_before = reckoning.up;
            reference::offboard::ground_reckoning::Input in;
            in.previous_up = {up_before[0], up_before[1], up_before[2], 0.f};
            in.requested_up = biped->up;
            in.requested_forward = biped->forward;
            in.blend = biped->blend;
            in.reverse_stance = biped->reverse_stance;
            in.enable_body_spin_input = true;
            in.physical_body_spin_2812 = biped->physical_body_spin;
            (void)reference::offboard::ground_reckoning::update(reckoning, I.frames, I.body_spin, I.air_state, I.offboard_reckoning.view(), in);
        }
    } else if (!wipeout_phase) { // ==== wipeout: Wipeout300 Update 82D3B9C8 calls no reckoning; the frames hold ====
        if (known_air && known_air->update) {
            // KnownAir Update 82D35C58 (known_air.hpp, computed by the viewer's state update). ==== nate pop ==== normally
            // already run inside that update (apply_known_air_reckoning, TU3's order); the deferred call only with
            // --host-air-reckoning-order.
            if (!known_air->applied) run_known_air_reckoning(I, *known_air, flipped, pa.body_spin, pa.physical_body_spin, com_to_deck, dt);
        } else if (!std::exchange(I.physics_air_applied, false)) {
            run_physics_air_reckoning(I, air_suggested_normal, I.air_time, flipped, pa.body_spin, pa.physical_body_spin, com_to_deck, dt);
        }
    }
    // The state Update's view of it (graph_skater.hpp update_ground): before this tick's ground update.
    const bool update_held = ground_before && I.previous_parts; // the first tick has nothing before it
    const V4 update_normal = update_held ? ground_before->first.ground_normal : reckoning.ground_normal;
    const V4 update_up = update_held ? ground_before->first.up : reckoning.up;
    const auto update_ground = update_held ? ground_before->second.ground : I.frames.ground;
    const V4 up = reckoning.up; // Reckoning1152 -> PhysOutSystemReckoning96
    // REF BoardDynamicNormal 82C02388 after physics (Ground64 for the next reckoning).
    I.dynamic_normal.update(wheel_count, {part_contact[0], part_contact[1], part_contact[2]},
                            {accelerations[0], accelerations[1], accelerations[2]}, gravity, I.previous_ground_speed,
                            I.dynamic_normal_settings);
    // REF ground speed: velocity rejected against the Reckoning ground normal.
    const float normal_speed = dot3(deck_velocity, reckoning.ground_normal);
    const float ground_speed = length(sub(deck_velocity, scale(reckoning.ground_normal, normal_speed)));
    I.previous_ground_speed = ground_speed;
    // REF Pumping 82D8F228 without update_pumping (the NPC skaters). HOST deck angle 0.
    if (I.pumping_in_update) {
    } else if (on_ground)
        I.pumping.update(I.pumping_settings, I.pumping_mode,
                         {deck_position, update_normal, com_to_deck, 0.f,
                          static_cast<std::uint8_t>(pa.player_controlled_pump ? 1 : 0)});
    // ==== slide/revert ==== REF Revert Update 82D435FC..36A0 (pumping.rs update_revert): controller
    // Update with the processed timestep 2604, the deck angle |(|angle(deck Z, Reckoning up)|) - pi/2|
    // (0 with a Balance) and Processed2472 bit 16 as the intentional byte (no reference producer sets
    // that bit). SlideGround runs no pumping update.
    else if (revert_phase)
        I.pumping.update(I.pumping_settings, I.pumping_mode,
                         {deck_position, reckoning.ground_normal, com_to_deck,
                          ref::slide_revert::revert_pumping_deck_angle(pa.balance /* Processed2720 */, deck_z, reckoning.up),
                          static_cast<std::uint8_t>((pa.flags_2472 >> 16) & 1u)},
                         dt);
    // REF physical_feedback.rs 82DB7A38..7A54: dot(system position - board position, system up).
    const float animation_height = dot3(sub(com, deck_position), up);
    // REF turn conditioner 82DEFF38 (input module port, physics_animation settings).
    const std::uint32_t flags_2468 = (flipped ? 0x0010'0000u : 0u) | (pa.carving ? 0x8000'0000u : 0u);
    const float lean = (flags_2468 & 0x0010'0000u) ? I.frames.target_lean_angle : -I.frames.target_lean_angle;
    const auto conditioned = input::turn_conditioner::update(
        I.turn_state,
        {speed_160, I.wobble.amplitude() * I.wobble_strength /* REF SpeedWobble+36 of the completed physics tick (HOST x [dev] strength, 1 = TU3) */, lean, pa.turn,
         static_cast<std::uint8_t>((flags_2468 >> 31) & 1u), static_cast<std::uint8_t>(skater.packet.mirrored ? 1 : 0)},
        I.turn_settings);
    // REF ground acceleration 82DF0508 / IsBumped 82BA7310 (anim_motion/bumps).
    const V4 ground_acceleration = ref::condition_acceleration(deck_frame, I.frames.ground, deck_acceleration);
    const bool bumped = ref::is_bumped(ground_acceleration, I.bump_settings);
    // REF AnimationFeedback: publish the preceding lateral tilt, retain the current one.
    const V4 published_previous_lateral_tilt = I.previous_lateral_tilt;
    I.previous_lateral_tilt = I.frames.lateral_tilt;
    // REF CentreOfMassFilter 82DE56B0 (Reckoning64/16 -> Reckoning0).
    const V4 external_velocity = I.com_filter.update(com, com_velocity);
    // HOST time-to-land stand-in: ballistic deck trajectory against the plane of
    // the last grounded deck height (valid only in the air). Published only
    // without a publication (--host-air-owner); always returned as a diagnostic.
    if (ground_reckoning) { // ==== slide/revert: the ground states ====
        I.takeoff_plane_y = deck_position[1];
        I.plane_valid = true;
    }
    float ballistic_time = 0.f;
    bool ballistic_valid = false;
    if (!ground_reckoning && I.plane_valid) {
        const float g = gravity[1];
        const float vy = deck_velocity[1], dy = deck_position[1] - I.takeoff_plane_y;
        const float disc = vy * vy - 2.f * g * dy;
        if (g < 0.f && disc >= 0.f) {
            ballistic_time = std::max(0.f, (-vy - std::sqrt(disc)) / g);
            ballistic_valid = true;
        }
    }
    // Air 184 / 437 / 144 / 32: REF with a publication (PhysicsAir Fill 82D34E90:
    // 4.0 while the all-missed latch holds else the reset 0, landing normal 144;
    // KnownAir Fill 82D36880: collision time - time in state, valid, landing
    // normal 32 = 144; ground states: the ProcessOutput reset). HOST without one:
    // the ballistic time and the overall contact normal.
    const float time_to_land = publication ? publication->air_184 : ballistic_time;
    const bool time_to_land_valid = publication ? publication->air_437 : ballistic_valid;
    const float air_normal_144_y = publication ? publication->air_144[1] : I.overall_normal[1];
    const float air_normal_36 = publication ? publication->air_32[1] : I.overall_normal[1];
    // REF Skeleton Fill 82BE1AE8: deck yaw/pitch of the animation record's board
    // part forward column (previous animation pose), flipped with the packet.
    std::array<float, 2> deck_yaw_pitch{};
    if (I.previous_parts) {
        const auto& b = (*I.previous_parts)[0];
        V4 forward{f(b[8]), f(b[9]), f(b[10]), 0.f};
        if (flipped) forward = neg(forward);
        const float x = forward[0], z = forward[2];
        const float reciprocal = input::reciprocal_estimate(z);
        const float refined = std::fma(reciprocal, std::fma(-reciprocal, z, 1.f), reciprocal);
        const float basic = input::native_atan(std::fma(x, refined, 0.f));
        const std::uint32_t sign = std::bit_cast<std::uint32_t>(x) & 0x8000'0000u;
        const float pi = std::bit_cast<float>(0x40490FDBu | sign), half_pi = std::bit_cast<float>(0x3FC90FDBu | sign);
        const float angle = 0.f > z ? pi + basic : basic;
        deck_yaw_pitch = {z == 0.f ? half_pi : angle, forward[0] * 0.f + forward[1] * 1.f + forward[2] * 0.f};
    }
    // REF Skeleton Fill 82BE2148..2268 twist: physical record parts 10 - 6 against
    // Processed352 (effective deck forward) about the reckoning up.
    float twist = 0.f;
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if (const auto* actor = lab.skater()) {
        const V4 across = sub(translation(actor->record.pose[10]), translation(actor->record.pose[6]));
        const float squared = dot3(across, across);
        const float inverse = ref::inverse_length_squared(squared, 2);
        const float len = squared == 0.f ? 0.f : squared * inverse;
        const V4 direction = len > 0.f ? scale(across, inverse) : V4{};
        const float angle = core::wipeout_state::orientation::projected_angle(effective_z, direction, up);
        const float turns = angle * std::bit_cast<float>(0x3E22F983u);
        const float fraction = turns - std::floor(turns);
        twist = (fraction - (fraction > 0.5f ? 1.f : 0.f)) * std::bit_cast<float>(0x40C90FDBu);
    }
#endif
    I.previous_phase = phase;
    I.plant_reckoning.reset(); // ==== plants: one call per completed tick ====
    I.grind_trick_rotation.reset(); // ==== grind trick: one call per completed tick ====
    const auto [fakie, mirrored] = skater.stance();

    // ------------------------------------------------ pad -> input module -> AG intents
    std::array<std::optional<input::XboxState>, input::device_slots> states{};
    std::array<bool, input::device_slots> subtype{};
    for (std::size_t s = 0; s < input::device_slots; ++s)
        if (pads[s]) {
            const auto& p = *pads[s];
            states[s] = input::XboxState{p.buttons, {p.left_trigger, p.right_trigger}, {p.left_x, p.left_y}, {p.right_x, p.right_y}};
            subtype[s] = p.subtype_7;
        }
    auto actions = I.pad.tick(states, subtype, device).value_or(input::GameplayActions{});
    // Processed2636 (82DB4330 -> 825903C8, clamped to [-1, 1] with the native fsel pair).
    float transition_action = 0.f;
    {
        const float value = actions.value(65);
        const float lower = -1.f - value >= -0.f ? -1.f : value;
        transition_action = 1.f - lower >= -0.f ? lower : 1.f;
    }
    // ==== offboard: the completed tick's off-board PhysOut (all zero: the reset, without the owner) ====
    const OffboardPublication offboard = publication ? publication->offboard : OffboardPublication{};
    input::ListenerContext context;
    context.timestep = dt;
    context.magnitude_held = {I.profile.magnitude_threshold, 0.f};
    context.state_502 = false; // REF PlayerControls: bumper arbitration states never set
    context.state_104 = false;
    context.actor_flags = 0;   // REF PlayerControls actor_flags (free skate)
    // PhysOut+52 byte 58 (Ground Fill auto push) and PhysOut_Animation+156 (AnimOut 0x2882, the mirrored stance: right foot)
    context.preferences = {publication && publication->auto_push_58, mirrored};
    // REF ConditionerCapabilityContext (no FE, HoM or challenge): 0x1C0.
    context.physical_capabilities_204 = 0x1C0u;
    // REF PhysOut Air 452: the ProcessOutput reset (82DB6EE8 -> 82DE53F0) clears it
    // every tick; KnownAir Fill 82D36880 sets it only under Processed2468 bit 3
    // (no producer in the viewer) and the wipeout output is not run.
    context.air_reckoning_active = false;
    // REF produce_analog runs every frame with the effective skeleton root Z;
    // REF biped correction absent (biped contact inactive on board).
    // ==== offboard: REF the Biped contact correction (OffBoard 288 iff 333) of the completed tick ====
    context.offboard_observation = input::OffboardAnalogObservation{root_z, publication ? publication->offboard.biped_correction : std::nullopt};
    context.gesture_difficulty = static_cast<std::uint32_t>(I.physics_mode); // REF AnimationProfile physics_mode index
    context.physical_state = state_16;
    context.reverse_wipeout_control_x = false; // TU3 native (the reference's PC bail convention is off)
    context.object_move = I.profile.object_move; // ==== moving object ==== TU3 8259C4B0 (the Rust reference has no producer)
    // PlayerUI 82898D20 off-board remap (skate-game physics/controls.rs update_for_physics): with the
    // completed tick in category 500, not grabbing an object (OffBoard 304) and not LandingOnDeck 503, the
    // left stick (actions 64 / 65) becomes the camera-relative world X / Z the off-board intents publish as
    // OB_BipedWorldX / Z (82898D98..8FAC: [-LR, 0, UD] through the presentation camera basis).
    // ==== bails ==== 82898B80..8BE0: with State75 clear the remap runs on State+83 instead (the Wipeout300 Fill,
    // 82D3EF84, and the FootPlant Fill's 626 || 627, 82D7112C), so the bail's WipeoutControlX / Y (Processed2824 /
    // 2828, read as world X / Z by 82D3C3F8 / 82D3CB50 / 82D3DD40 / 82D3E678) are camera-relative too.
    const bool remap = graph_offboard ? !offboard.flag_304 && state_16 != 503u : publication && publication->state_83;
    std::optional<std::array<float, 2>> offboard_axes;
    if (remap && I.camera_basis)
        offboard_axes = input::offboard_camera_axes({actions.value(64), actions.value(65)}, *I.camera_basis);
    input::OffboardActionMap remapped(actions, offboard_axes);
    // Actor::GenerateActionGraphIntents 82594310 (RECOVERED): the intents are cleared, the pad is filled only when the actor is
    // not pinned (Actor+0x770 bit 0x04000000; or when its PhysOut byte +0x4B is clear: not identified, PROVISIONAL treated as
    // set), and a pinned actor gets Skater::ForceBrakeIntent (830BE1C8) = 1. The ActionGraph's ForceBrake state brakes the board.
    auto intents = I.pinned ? input::TickIntents{} : I.listener.tick(remapped, context);
    if (I.pinned) {
        intents.action_intents.insert("ForceBrake", 1.f);
        intents.published.push_back({"ForceBrake", 1.f});
    }

    // ------------------------------------------------ animation_phase.rs observations
    m.score_packet = {};
    // REF Animation168: PhysicsGround Fill 82D3A388 publishes the manual controller's opposing-motion
    // byte (ground_riding.hpp, main.cpp ground update); HOST false with --host-air-owner.
    m.manual_exit = publication ? publication->manual_opposition_168 : false;
    m.deck_yaw_pitch = deck_yaw_pitch;            // REF Skeleton 536/540 (82BE1AE8)
    // ==== offboard: REF OffBoard 80 / 84 (ProcessOutput 82DB7218..7258 from the shared Biped 720 / 716,
    // every state) and 88 / 330 (BipedGround Fill 82D32D38) of the completed tick; the resets (0)
    // without a publication or the off-board owner (--host-offboard: HOST) ====
    m.offboard_cadence_phase = offboard.cadence_phase_80;
    m.offboard_locomotion_state = offboard.locomotion_state_84;
    m.ground_slope_type = offboard.kind_88;
    m.biped_ground_thin = offboard.flag_330;
    // REF Grinds 324 (tipslide drop-in byte, grind Fill; reset false). HOST false without a publication.
    skater.action.dropping_in = publication && publication->grind_dropping_in_324;
    // Board possession 82D76D20: the skateboard controller is stopped outside
    // states 500..502 (state_448 = 0), so REF held/free/returning are false.
    // ==== offboard: SkateboardController FillPhysOut 82D76D20 (every state) / BipedGround Fill of the completed tick ====
    m.toggle_board_physical = motion::offboard::ToggleBoardPhysical{
        offboard.flag_304,            // REF grabbing_object: OffBoard 304 (BipedGround Fill; no grab objects in the viewer)
        offboard.flag_311,            // REF holding_board: state_448 == 1
        offboard.free_board_312,      // REF free_board: state_448 in 2..4
        offboard.state_87,            // REF retrieval_blocked: state flag 87 (Processed2484 bit 10)
        offboard.returning_board_313, // REF retrieval_active: state_448 == 4
        offboard.angle_36,            // REF yaw: OffBoard 36 (bone 11 against the possession frame)
        offboard.angle_40};           // REF pitch: Fill writes 0.0
    m.runout_physical = motion::offboard::RunoutObservation{
        offboard.trajectory_valid_331, // REF OffBoard 331 (82DB6E18: the off-board selector's launch) ==== offboard ====
        offboard.vector_128,           // REF OffBoard 128 (its trajectory's velocity) ==== offboard ====
        com_velocity,         // REF Reckoning16 = Skeleton+16176 (HOST deck velocity without a skater)
        up,                   // REF Reckoning96 = reckoning up
        root_z,               // REF PhysOutSkeleton 0: the effective skeleton root Z, the way the skater faces (82BBA60C..620)
        mirrored};            // REF animation stance
    // ==== wipeout: Wipeout300 Fill 82D3EEE8 of the completed tick (wipeout_owner.hpp); without a
    // publication (--host-air-owner) or outside state 300 the ProcessOutput resets ====
    m.wipeout_physical = motion::wipeout::Physical{
        publication && publication->wipeout_over_599,                                            // Skeleton599
        publication ? publication->wipeout_collision_time_144 : std::numeric_limits<float>::max(), // Animation144
        publication ? publication->wipeout_no_support_time_548 : 0.f,                            // Skeleton548
        publication ? publication->wipeout_profile_148 : 0u,                                     // Animation148
        publication && publication->wipeout_below_surface_82,                                    // State82
        hips_up_y ? hips_up_y : std::optional<float>(deck_y[1]), // REF record.pose[23] Y.y (HOST deck Y.y without skater)
        publication ? publication->wipeout_hips_right_angle_496 : 0.f,                           // Skeleton496
        publication ? publication->wipeout_hips_up_angle_500 : 0.f};                             // Skeleton500
    // ==== end wipeout ====
    // REF CalcLandingQuality 82DE61D0, reset every tick (publish_feedback).
    core::landing_quality::Output landing{};
    landing.update({I.filtered.previous_category, category, I.overall_normal /* REF Collision+32 (HOST --host-wallride) */, deck_velocity,
                    flipped, deck_z, I.air_state.spin_speed /* REF Reckoning1572 (Ground Enter clears it first) */},
                   I.landing_settings);
    { // ==== score parity ==== the scoring copy of the grade (research/SCORE_PARITY_CLIPS.md "Round 3".."Round 10")
        const bool entry = I.filtered.previous_category != 1u && category == 1u;
        if (!I.landing_grade_next_tick) {
            I.score_landing = landing;
            I.score_landing_pending = false;
        } else {
            // Graded once, on the first ground tick after touchdown (Round 3: the port's deck velocity needs about one tick
            // more than TU3's to turn onto the board; the retail recording's first-ground-tick values sit in the port's
            // next-tick range; held grabs and dark-catch flick-outs land CLEAN as in the user's RPCS3 clips), with that
            // tick's deck motion and contact normal and the touchdown's air spin. INFERRED, not traced in TU3. The scorer's
            // air reward fires two ticks after the touchdown, so the grade is in time. Like `landing` (reset every tick),
            // the grade is published only on the tick it is taken. (Ported from Skate 3 Community Edition, 2026-12-05; there
            // the second-tick regrade of Rounds 5-7 was removed on 2026-12-04: it gave a landing that missed CLEAN a second
            // try a tick later, with no TU3 evidence.)
            I.score_landing.landing_data_167 = false;
            if (I.score_landing_pending) {
                if (category != 1u) { // bounced straight back off the ground: the touchdown tick's grade
                    I.score_landing = I.score_touchdown;
                    I.score_landing_pending = false;
                } else {
                    I.score_landing = core::landing_quality::Output{};
                    I.score_landing.update({2u, 1u, I.overall_normal, deck_velocity, flipped, deck_z, I.score_landing_spin}, I.landing_settings);
                    if (--I.score_landing_wait == 0 || I.score_landing.landing_type_96 == 0u) I.score_landing_pending = false;
                }
            }
            if (entry) {
                I.score_landing_pending = true;
                I.score_landing_wait = 1; // one grade, before the air reward (TU3's two ticks), so CLEAN reaches the HUD
                                          // before the combo banks and the label is the grade the points take
                I.score_landing_spin = I.air_state.spin_speed;
                I.score_touchdown = landing;
            }
        }
    }
    m.landing_physical = motion::landing::Physical{animation_height, landing.spin_92, landing.landing_type_96,
                                                   m.riding.last_good_landing_velocity};
    m.prelanding_physical = motion::air::PrelandingPhysical{
        publication && publication->air_444, // ==== wallride ==== REF Air 444 (selection wall ride; HOST false: --host-wallride)
        air_normal_144_y,                    // REF Air 144 landing normal Y (HOST overall normal: --host-air-owner)
        published_previous_lateral_tilt[0],  // REF Animation16 previous lateral tilt
        com_velocity[1],                     // REF Reckoning16.Y
        offboard.flag_316, offboard.flag_319, offboard.scalar_32, // REF OffBoard 316, 319, 32 ==== offboard ====
        time_to_land_valid,                  // REF Air 437 (HOST ballistic: --host-air-owner)
        air_normal_36,                       // REF Air 32 landing normal Y (HOST overall normal: --host-air-owner)
        time_to_land,                        // REF Air 184 (HOST ballistic: --host-air-owner)
        animation_height};                   // REF
    m.air_leg_physical = motion::air::AirLegPhysical{com_velocity, com, up, right_toe, left_toe, animation_height,
                                                     offboard.flag_316 /* REF OffBoard 316 ==== offboard ==== */, time_to_land /* Air 184 */};
    skater.action.physical_conditions = action::PhysicalConditions{offboard.state_77 /* REF flag 77 ==== offboard ==== */, state_16};
    motion::stock::GameplayConditions gameplay{};
    gameplay.state = state_16;
    // ==== wipeout: State 78 / 59 / 63 || 65 of the completed tick (wipeout_owner.hpp; the resets without a publication) ====
    gameplay.wants_runout = publication && publication->state_78;     // IsRunout 82DB9188
    gameplay.physics_wiping = publication && publication->state_59;   // Processed2468 bit 18
    gameplay.body_flipping = I.air_state.flip_active; // REF Air 441 (82DB70D0; BeginBodyFlip 82D8EAB0 is KnownAir's)
    gameplay.bumped = bumped;            // REF IsBumped 82BA7310
    gameplay.wants_wipeout = publication && (publication->state_63 || publication->state_65); // 82BA4400 (63: HOST false)
    // ==== end wipeout ====
    // ==== offboard: REF OffBoard 304 / 323 / 322 / 328 / 317 of the completed tick ====
    gameplay.grabbing_object = offboard.flag_304;
    gameplay.retrieving_board = offboard.retrieving_board_323;
    gameplay.dropping_board = offboard.dropping_board_322;
    gameplay.in_biped_air = offboard.flag_328;
    gameplay.hippy_hurdling = offboard.hippy_hurdling_317;
    // ==== plants: REF HandPlantManager Air 324 / 320 and FootPlantManager Air 448 / 212 / 208 of the completed
    // tick (plants.hpp); HOST zeros with --host-plants or without a publication ====
    const bool plants = publication && publication->plants;
    gameplay.handplant_flags = plants ? publication->handplant_flags_324 : 0u;
    gameplay.handplant_time = plants ? publication->handplant_time_320 : 0.f;
    gameplay.handplant_thresholds = I.profile.handplant_thresholds; // REF
    gameplay.footplant_active = plants && publication->footplant_448;
    gameplay.footplant_duration = plants ? publication->footplant_duration_212 : 0.f;
    gameplay.footplant_contact_time = plants ? publication->footplant_contact_time_208 : 0.f;
    // ==== end plants ====
    gameplay.time_to_skitch = -1.f;      // REF ground update: no skitch target writes -1
    gameplay.skitch_transition_time = I.profile.skitch_transition_time; // REF
    gameplay.time_to_land = time_to_land;             // REF Air 184 (HOST ballistic: --host-air-owner)
    gameplay.time_to_land_valid = time_to_land_valid; // REF Air 437 (HOST ballistic: --host-air-owner)
    gameplay.offboard_trajectory_time = offboard.trajectory_time_120;      // REF OffBoard 120 ==== offboard ====
    gameplay.offboard_trajectory_valid = offboard.trajectory_valid_331;    // REF OffBoard 331
    gameplay.trucks_or_deck_contact = trucks_or_deck; // REF Collision 3472/3475 (lab truck/deck part contacts)
    // ==== offboard: REF OffBoard 32 / 92 / 96 / 192 / 329 / 112 / 116 of the completed tick ====
    gameplay.offboard_time_to_land = offboard.scalar_32;
    gameplay.offboard_air_scalar_92 = offboard.scalar_92;
    gameplay.offboard_air_translation = offboard.vector_96;
    gameplay.offboard_landing_normal = offboard.vector_192;
    gameplay.offboard_committed_to_motion = offboard.flag_329;
    gameplay.offboard_obstacle_distance = offboard.scalar_112;
    gameplay.offboard_edge_distance = offboard.distance_116;
    gameplay.reached_apex = com_velocity[1] < 0.f;    // REF 82BA5C78 Reckoning16.Y < 0
    gameplay.can_land_on_board = offboard.flag_316;   // REF OffBoard 316 ==== offboard ====
    gameplay.landing_turning = offboard.flag_318;     // REF OffBoard 318
    gameplay.grind_contact = publication && publication->grind_contact_318_322; // REF Grinds 318 || 322 (322: reset 0)
    gameplay.wheel_contact = wheel_contact;           // REF any Collision 3296..3299 (lab wheel contacts)
    gameplay.tricks_blocked_on_stairs = false;        // REF constant
    gameplay.moving_object = state_16 == 502;         // REF
    gameplay.moving_object_record = {offboard.anim_obj_mov_z_0, offboard.anim_obj_mov_x_4, offboard.anim_obj_force_z_8,
                                     offboard.anim_obj_force_x_12, offboard.anim_crouch_28}; // TU3 OffBoard +0..+1C
    m.gameplay_conditions = gameplay;
    skater.action.gameplay_conditions = m.gameplay_conditions;
    // REF 82DB70A0..70FC: Reckoning752 ground frame (Z at 32) and system up.
    m.native_physical = motion::native::Physical{com_velocity, up, I.frames.ground[2], I.frames.ground};
    m.bump_acceleration = ground_acceleration; // REF PhysOutAnimation 112 (82DF0508)
    m.gesture_physical = motion::native::GesturePhysical{
        offboard.owner && (I.previous_offboard_2480 & 0x1000u) != 0u, // REF 82DB74D8 Processed2480 bit 12 (HippyJumping; HOST false with --host-offboard) ==== offboard ====
        graph_offboard,                              // REF category_12 == 500 (skate3-phys: or the manual target) ==== offboard ====
        I.gesture_selections,                        // REF AnimationProfile gesture selections (the record's)
        false,                                       // REF suppress_up: a HUD claiming D-pad Up (sub_82B988B8; none shown)
        true};                                       // REF force_brake_bypass: !FE state 55 / 27 on the stack (sub_82594AA8), true in play
    motion::hand::ShovePhysical shove{
        false,          // interaction trigger (Processed probe 1792 found && GrabWorld), below
        {},             // REF zero without a trigger
        category_12 == 500u, // REF category_12 == 500 ==== offboard ====
        offboard.flag_311,   // REF OffBoard 311
        animation_height};
    // ==== shove ==== (research bugfix-nov20b-rbhit.md; the Skate 2 Rust port's shove_probe.rs / animation_phase.rs:228-283 on the same
    // TU3 addresses) 82D7A440 runs while state flag 86 holds (RB, no grabbable prop): 82D7A670's query point is the system position
    // + the effective Z axis x 0.8 (kOBLT_TrajEndLength), the first pedestrian in reach (the host's shove_query); 82D7A770's zones in the
    // skater frame: anticipated |x| < 1, 0 < z < 1 for the target + 0.2 s of relative velocity, hit |x| < 0.8, 0 < z < 0.9 now. ProcessOutput
    // 82DB7E38 (categories 100 / 500): the interaction trigger = found && Processed2476 bit 22 (GrabWorld); Ground240 = the target point
    // (or its look-ahead before the ShoveDirection attribute) in animation space; a hit inside the clip's Shoving window (Processed2484
    // bit 19) gives the game the strike with 82DB7FC0's velocity: 7 m/s along system -> target + (board - target velocity).
    // HOST: the system position is the previous tick's skeleton root (Reckoning 64 not kept here); on board flag 86 is not published.
    // SKATE3_TRACE_SHOVE prints the zone test per tick (Shove clip ~20 ticks after the trigger; strike = hit && Shoving).
    I.shove_hit.reset();
    static const bool shove_trace = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_TRACE_SHOVE") == 0 && v; std::free(v); return on; }();
    if (offboard.state_86 && (category_12 == 500u || category_12 == 100u) && shove_query && I.skeleton_root) {
        const auto& root = *I.skeleton_root;
        const V4 sys{root[3][0], root[3][1], root[3][2], 0.f};
        const std::array<float, 3> point{sys[0] + root_z[0] * 0.8f, sys[1] + root_z[1] * 0.8f, sys[2] + root_z[2] * 0.8f};
        if (const auto target = shove_query(point)) {
            const V4 a{target->position[0], target->position[1], target->position[2], 0.f}, b{target->velocity[0], target->velocity[1], target->velocity[2], 0.f};
            V4 d{}, e{}, ahead{};
            for (int k = 0; k < 3; ++k) {
                d[k] = a[k] - sys[k];
                e[k] = (b[k] - com_velocity[k]) * 0.2f + d[k];
                ahead[k] = (b[k] - com_velocity[k]) * 0.2f + a[k];
            }
            const float ex = dot3(e, root_x), ez = dot3(e, root_z), dx = dot3(d, root_x), dz = dot3(d, root_z);
            const bool anticipated = std::abs(ex) < 1.f && ez < 1.f && ez > 0.f;
            const bool hit = std::abs(dx) < .8f && dz < .9f && dz > 0.f;
            if (shove_trace) std::cout << "SHOVE_PROBE target " << target->id << " local now " << dx << ',' << dz << " ahead " << ex << ',' << ez
                                       << " -> anticipated " << anticipated << " hit " << hit << " Shoving " << ((I.previous_offboard_2484 & 0x80000u) != 0u) << '\n';
            if (anticipated || hit) {
                const bool trigger = (pa.flags_2476 & 0x0040'0000u) != 0u;
                const bool strike = hit && (I.previous_offboard_2484 & 0x80000u) != 0u;
                if (trigger || strike) { // world_to_animation of the target (the skeleton root is a rigid frame): R^T (p - origin)
                    const V4& p = strike || (I.previous_offboard_2484 & 0x40000u) != 0u ? a : ahead;
                    const V4 rel{p[0] - root[3][0], p[1] - root[3][1], p[2] - root[3][2], 0.f};
                    shove.direction = {dot3(rel, root[0]), dot3(rel, root[1]), dot3(rel, root[2]), 1.f};
                    shove.interaction_trigger = trigger;
                }
                if (strike) {
                    const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    const float s = length > 1e-6f ? 7.f / length : 0.f;
                    I.shove_hit = ShoveHit{target->id, {d[0] * s + deck_velocity[0] - b[0], d[1] * s + deck_velocity[1] - b[1], d[2] * s + deck_velocity[2] - b[2]}};
                }
            }
        }
    }
    m.shove_physical = shove;
    // animation_grind.rs publish: the FilteredState grind (82DE5BA0 caches the
    // Grinds block in 400..405) and the Grinds / Air 443 conditions of the
    // completed tick. Without a publication (--host-air-owner): the resets.
    const auto filtered_grind = I.filtered.grind();
    const bool grinding = I.filtered.grinding();
    m.grind_physical = motion::grind::Physical{grinding, filtered_grind.name, {deck_velocity[0], deck_velocity[1], deck_velocity[2]},
                                               {effective_z[0], effective_z[1], effective_z[2]}, flipped, mirrored,
                                               animation_height, filtered_grind.crouch,
                                               twist /* REF Skeleton 504 (HOST 0 without a skater) */};
    m.grind_conditions = motion::grind::conditions::Physical{
        grinding,
        publication ? publication->grind_family_136 : 0xFFFFFFFFu,  // Grinds 136 (reset u32::MAX)
        publication ? publication->grind_approach_268 : 0u,          // animation chromosome 268[0]
        publication ? publication->grind_trick_out_240 : 0u,         // Grinds 240
        publication && publication->air_443,                         // Air 443 = selector 9653
        time_to_land /* air_time_184 */,
        publication && publication->grind_dropping_in_324,           // Grinds 324
        publication && publication->grind_tipslide_325};             // Grinds 325 (IsDropInWithoutTransition)
    motion::ConditionInputs conditions;
    // Processed464.y (Ground96 wheel normal) for the slope factor: ==== wallride ==== REF BoardGround 82C07D20
    // (HOST mean lab wheel contact normal with --host-wallride).
    I.heading_adjust_factor = I.speed_and_slope.calculate(I.wheel_normal[1], forward_speed); // Processed2740 (82DB5E10)
    conditions.speeds = motion::SpeedInputs{ground_speed, forward_speed, I.heading_adjust_factor};
    conditions.physical_state = motion::PhysicalStateInputs{category, grinding, grinding ? attribute_text(filtered_grind.name) : ""};
    conditions.time_since_last_input = 0.f; // HOST Processed2748 (bit 2472.23 has no producer; reference value 0)
    conditions.mirrored = mirrored;
    conditions.riding_fakie = fakie;
    conditions.push_brake = motion::PushBrakeInputs{I.wheel_normal[1] /* REF Ground80 (BoardGround; HOST --host-wallride) */,
                                                    I.foot_ik && I.foot_ik->support_failed_this_update /* REF SkeletonIK3185; HOST false with --host-foot-ik */,
                                                    I.profile.maximum_ground_angle_degrees};
    m.riding_conditions = motion::riding::RidingConditionInputs{com_velocity, root_x, root_z /* REF effective root */, deck_y[1],
                                                                I.wheel_normal[1] /* REF Ground80 (BoardGround; HOST --host-wallride) */};
    AnimationPhysical physical;
    physical.conditions = conditions;
    // REF physical_feedback.rs 82DB6EC0: conditioned turn, BoardMotion, Pumping.
    physical.feedback.turning = {conditioned[0], conditioned[1], conditioned[5], conditioned[6], conditioned[7], forward_speed};
    physical.feedback.crouching = {deck_velocity[1], ground_speed, I.pumping.pumping, I.pumping.absorption,
                                   I.pumping.ground_normal_absorption, I.pumping.minimum_crouch,
                                   I.pumping.deck_angle_absorption, animation_height};
    physical.feedback.pumping_acceleration = I.pumping.pump_acceleration; // REF Pumping 268
    physical.body_tilt = {I.frames.lateral_tilt[0], I.air_state.spin_speed /* REF Reckoning1572 */, category};
    physical.fakie = {category, state_16, m.flags.doing_trick, root_z /* REF effective root Z */, deck_velocity,
                      external_velocity, ground_speed};
    physical.physical_stance = {skater.packet.regular_stance, skater.packet.riding_switch};
    physical.foot_frame = motion::push::PushFootFrame{left_foot, right_foot, deck_position, deck_y, deck_z, flipped};
    physical.board_present = offboard.flag_311;          // REF OffBoard 311 ==== offboard ====
    physical.physical_28_byte75 = graph_offboard;        // REF category_12 == 500 (skate3-phys: or the manual target)
    physical.time_since_teleport = m.riding.time_since_teleport;

    // ------------------------------------------------ advance
    AdditionalResetFields reset{};
    // skate-game animation_phase_packet.rs: the reset's requested physics mode is the profile's
    // physics_mode (the selected difficulty), published as packet state variant 10928.
    reset.requested_physics_mode = static_cast<std::uint32_t>(I.physics_mode);
    // ==== career story ==== an AI controller's intents replace the pad's for this tick (set_intent_override)
    const auto& action_intents_in = I.intent_override ? *I.intent_override : intents.action_intents;
    if (I.force_brake) { // ==== Party Play ==== the pinned player's ForceBrake action intent (set_force_brake)
        auto action_intents = action_intents_in;
        action_intents.insert("ForceBrake", 1.0f);
        skater.advance(I.graphs, dt, action_intents, physical, reset);
    } else skater.advance(I.graphs, dt, action_intents_in, physical, reset);
    I.intent_override.reset(); // one tick

    // ------------------------------------------------ outputs
    TickOutput out;
    out.parts = I.part_map.map(skater.hierarchy);
    out.pose_globals.assign(skater.hierarchy.begin(), skater.hierarchy.end()); // foot IK originals / targets
    out.pose_locals.reserve(skater.pose.size());
    for (const auto& s : skater.pose) out.pose_locals.push_back(sqt_to_matrix(s));
    // ==== mount-stance DIAGNOSTIC (set_pose_trace, --board-offset-trace) ==== this tick's pose commands and the bones the off-board
    // hand adjust reads (the board's record bone, both hands, both Hand_Reparented targets), for the blended pose and,
    // when the list ends in a transition blend, for its two operands alone (the last Blend's weight forced to 0 / 1).
    {
        if (I.pose_trace) {
            const auto& names = I.source->frames().bone_names;
            const auto parents = I.source->parents();
            const auto find = [&](std::string_view want) -> std::size_t {
                for (std::size_t i = 0; i < names.size(); ++i) {
                    if (names[i].size() != want.size()) continue;
                    bool same = true;
                    for (std::size_t k = 0; k < want.size() && same; ++k)
                        same = std::tolower(static_cast<unsigned char>(names[i][k])) == std::tolower(static_cast<unsigned char>(want[k]));
                    if (same) return i;
                }
                return names.size();
            };
            const std::size_t board = I.part_map.bone_indices[0], lh = I.part_map.bone_indices[3], rh = I.part_map.bone_indices[7];
            const std::size_t lhr = find("LeftHand_Reparented"), rhr = find("RightHand_Reparented");
            static bool once = false;
            if (!once) {
                once = true;
                const auto chain = [&](std::size_t b) {
                    std::string s;
                    for (std::int32_t i = static_cast<std::int32_t>(b), n = 0; i >= 0 && static_cast<std::size_t>(i) < names.size() && n < 12; i = parents[static_cast<std::size_t>(i)], ++n)
                        s += (s.empty() ? "" : " < ") + names[static_cast<std::size_t>(i)] + "#" + std::to_string(i);
                    return s;
                };
                std::cout << "POSE_SKELETON board " << chain(board) << " | left hand " << chain(lh) << " | right hand " << chain(rh)
                          << " | left target " << chain(lhr) << " | right target " << chain(rhr) << '\n';
            }
            const auto show = [&](const char* tag, const std::vector<Matrix>& g) {
                const auto bone = [&](const char* label, std::size_t b) {
                    if (b >= g.size()) return;
                    const auto& m = g[b];
                    std::cout << " | " << label << ' ' << m[3][0] << ',' << m[3][1] << ',' << m[3][2] << " z " << m[2][0] << ',' << m[2][1] << ',' << m[2][2]
                              << " y " << m[1][0] << ',' << m[1][1] << ',' << m[1][2];
                };
                std::cout << tag << " tick " << lab.ticks();
                bone("board", board); bone("lh", lh); bone("lhr", lhr); bone("rh", rh); bone("rhr", rhr);
                std::cout << '\n';
            };
            std::cout << "POSE_CMDS tick " << lab.ticks() << ':';
            for (const auto& c : skater.pose_commands) {
                switch (c.kind) {
                case PoseCommand::Kind::Clip: std::cout << " [clip " << c.name << " t " << c.time << " prev " << c.previous_time << " loops " << c.loops << ']'; break;
                case PoseCommand::Kind::Blend: std::cout << " [blend " << c.weight << ']'; break;
                case PoseCommand::Kind::ChannelBlend: std::cout << " [channelblend " << c.weight << (c.flag ? " from-weights" : "") << ']'; break;
                case PoseCommand::Kind::WeightedBlend: std::cout << " [weighted"; for (const float w : c.weights) std::cout << ' ' << w; std::cout << ']'; break;
                case PoseCommand::Kind::Pose: std::cout << " [pose " << c.name << ']'; break;
                case PoseCommand::Kind::Add: std::cout << " [add" << (c.flag ? " motion-a" : "") << ']'; break;
                case PoseCommand::Kind::Mirror: std::cout << " [mirror " << c.trajectory_mode << ']'; break;
                }
            }
            std::cout << '\n';
            show("POSE_BONES", skater.hierarchy);
            std::size_t last = skater.pose_commands.size();
            // The FIRST Blend is the base tree's transition while a clip blends in (later ones belong to channel subtrees).
            for (std::size_t i = 0; i < skater.pose_commands.size(); ++i)
                if (skater.pose_commands[i].kind == PoseCommand::Kind::Blend) { last = i; break; }
            const auto variant = [&](const std::string& tag, const std::vector<PoseCommand>& commands) {
                try {
                    show(tag.c_str(), skater.evaluator.hierarchy(skater.evaluator.evaluate(commands)));
                } catch (const std::exception& e) { std::cout << "POSE_TRACE error " << tag << ' ' << e.what() << '\n'; }
            };
            if (last < skater.pose_commands.size()) {
                for (int side = 0; side < 2; ++side) {
                    auto commands = skater.pose_commands;
                    commands[last].weight = side == 0 ? 0.f : 1.f;
                    variant(side == 0 ? "POSE_FROM" : "POSE_TO", commands);
                }
            }
            // Each channel switched off (its ChannelBlend weight forced to 0), in list order.
            std::size_t channel = 0;
            for (std::size_t i = 0; i < skater.pose_commands.size(); ++i) {
                if (skater.pose_commands[i].kind != PoseCommand::Kind::ChannelBlend) continue;
                auto commands = skater.pose_commands;
                commands[i].weight = 0.f;
                variant("POSE_CH" + std::to_string(channel++) + "_OFF", commands);
            }
            if (channel > 1) { // every channel off: the base tree alone
                auto commands = skater.pose_commands;
                for (auto& c : commands) if (c.kind == PoseCommand::Kind::ChannelBlend) c.weight = 0.f;
                variant("POSE_BASE", commands);
            }
            // The other foot's mount clip (BR_LF_AIR_INTO_MOUNT_* <-> BR_RF_AIR_INTO_MOUNT_*), same times and weights.
            {
                auto commands = skater.pose_commands;
                bool swapped = false;
                for (auto& c : commands) {
                    if (c.kind != PoseCommand::Kind::Clip || c.name.find("AIR_INTO_MOUNT") == std::string::npos) continue;
                    const auto lf = c.name.find("_LF_"), rf = c.name.find("_RF_");
                    if (lf != std::string::npos) { c.name.replace(lf, 4, "_RF_"); swapped = true; }
                    else if (rf != std::string::npos) { c.name.replace(rf, 4, "_LF_"); swapped = true; }
                }
                if (swapped) variant("POSE_SWAP", commands);
            }
        }
    }
    // ==== hands ==== SkaterManager::UpdateAnimation3 82596DB8 runs DispatchHandsFaceAnim after the
    // body's evaluation: the same tree state writes the blend-pose buffer, then each hand's stream runs.
    if (I.hands) {
        I.hands->dispatch(skater.motion.animation, *skater.source);
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& hand = side == 0 ? I.hands->left() : I.hands->right();
            out.hands[side].locals = hand.locals;
            out.hands[side].poses = hand.poses;
            out.hands[side].failed = hand.failed;
            const int stream = I.hands->buffer().stream_index(hand.stream);
            out.hands[side].stream_words = stream < 0 ? 0u : static_cast<std::uint32_t>(I.hands->buffer().commands(static_cast<std::size_t>(stream)).size());
        }
        out.hands_mirrored = I.hands->buffer().mirrored();
    }
    for (unsigned k = 0; k < 3; ++k) { // export order: fma over parts with the fractional weights
        float sum = 0.f;
        for (unsigned i = 0; i < 24; ++i) sum = std::fma(f(out.parts[i][12 + k]), f(I.weights.fractional[i]), sum);
        out.com[k] = std::bit_cast<std::uint32_t>(sum);
    }
    out.com_weights = I.weights.fractional;
    I.previous_parts = out.parts;
    I.previous_com = out.com;
    // ProcessAnimAttributes 82BDA0D0 subset for the next tick's physical
    // publication (scalar handlers 82BDACF0.., kind-3 contact events 82BDAAA0..).
    I.processed = {};
    float push_speed = 0.f;
    bool push_requested = false;
    const auto named = [](std::string_view text) { return encode_name(text); };
    static const AttributeName kTurn = named("Turn"), kBalance = named("Balance"), kCarving = named("Carving"),
                               kPump = named("PlayerControlledPump"), kEntering = named("EnteringCoffin"),
                               kIn = named("InCoffin"), kLeaving = named("LeavingCoffin"), kPush = named("push_contact"),
                               kBodySpin = named("BodySpin"), kPhysBodySpin = named("PhysBodySpin"),
                               kHardTurn = named("HardTurn");
    // scalar_attributes.rs handlers the ground update reads (Spin, Brake, RawTurn, ManualBrake, NoInput,
    // GrabWorld, PlayingLanding, coffin flags) and contact_events.rs brake_contact.
    static const AttributeName kSpin = named("Spin"), kBrake = named("Brake"), kRawTurn = named("RawTurn"),
                               kManualBrake = named("ManualBrake"), kNoInput = named("NoInput"), kGrabWorld = named("GrabWorld"),
                               kPlayingLanding = named("PlayingLanding"), kBrakeContact = named("brake_contact");
    // extended_attributes.rs flag handlers the state selection / PostInput latches
    // read (kind-0 attributes only, like dispatch_attribute). Wipeout, off-board,
    // plant, hippy-jump and boneless flags stay 0: their states have no viewer owner.
    static const AttributeName kDangerZone = named("DangerZone"), kLateTrick = named("LateTrick"),
                               kNoDangerZone = named("NoDangerZone"), kChristAir = named("ChristAir"),
                               kFootJump = named("FootJump"), kFrontFlip = named("FrontFlip"), kBackFlip = named("BackFlip"),
                               kGrabbing = named("Grabbing"), kWantsLeft = named("WantsLeftAirGrab"),
                               kWantsRight = named("WantsRightAirGrab"), kOneFootIntent = named("OneFootIntent");
    // Foot IK inputs: DisableFeetTargetIK (2480 bit 27) and the contact events'
    // 2468 / 2472 bits (contact_events.rs).
    static const AttributeName kDisableFeetTargetIK = named("DisableFeetTargetIK"), // kBrakeContact: declared above
                               kRightHandGrab = named("right_hand_grab"), kLeftHandGrab = named("left_hand_grab"),
                               kRightHandBone = named("righthand");
    // Grind subset (scalar_attributes.rs / extended_attributes.rs dispatch, kind 0).
    // ==== wipeout attribute subset (extended_attributes.rs / scalar_attributes.rs, kind 0) ====
    static const AttributeName kWipeout = named("Wipeout"), kControlledWipeout = named("ControlledWipeout"),
                               kWipeOutRecover = named("WipeOutRecover"), kStrongLegs = named("StrongWipeoutLegs"),
                               kStrongArms = named("StrongWipeoutArms"), kPushOffImpulse = named("IsWipeoutPushOffImpulse"),
                               kPushOff = named("IsWipeoutPushOff"), kStumbling = named("IsStumbling"),
                               kWipeoutControlX = named("WipeoutControlX"), kWipeoutControlY = named("WipeoutControlY"),
                               kWipeoutGestureX = named("WipeoutGestureStickX"), kWipeoutGestureY = named("WipeoutGestureStickY");
    // ==== end wipeout ====
    // ==== slide/revert (scalar_attributes.rs Slide; attribute_finalization.rs Revert / RevertDir, kind 0) ====
    static const AttributeName kSlide = named("Slide"), kRevert = named("Revert"), kRevertDir = named("RevertDir");
    bool revert_attribute = false;
    float revert_direction = 1.f; // the accumulator's default direction (Accumulator::new)
    // ==== end slide/revert ====
    // ==== plants: extended_attributes.rs flag / scalar subset (kind 0) ====
    static const AttributeName kAnimSkateboard = named("AnimSkateboard"), kOneFootAir = named("OneFootAir"),
                               kFootPlanting = named("FootPlanting"), kNewHandPlant = named("NewHandPlant"),
                               kAnimCommittedHandPlant = named("AnimCommittedHandPlant"), kBodyAdjustX = named("BodyAdjustX"),
                               kBodyAdjustZ = named("BodyAdjustZ");
    // ==== end plants ====
    // ==== offboard attribute subset (scalar_attributes.rs / extended_attributes.rs dispatch, kind 0) ====
    struct OffboardName { AttributeName name; int id; };
    static const std::array<OffboardName, 66> kOffboard{{
        {named("OB_Traj"), 0}, {named("OB_Air"), 1}, {named("OB_Jump"), 2}, {named("OB_StandingJump"), 3},
        {named("OB_HoldBoard"), 4}, {named("OB_ReleaseBoard"), 5}, {named("OB_ThrowBoard"), 6}, {named("OB_RetrieveBoard"), 7},
        {named("OB_RetrievingBoard"), 8}, {named("OB_DroppingBoard"), 9}, {named("OB_Sprint"), 10}, {named("BipedBoardOnGround"), 11},
        {named("IsGroundMount"), 12}, {named("OB_DropIn"), 13}, {named("OB_Mounting"), 14}, {named("OB_Unmounting"), 15},
        {named("OB_Dismount"), 16}, {named("AnimSkateboard"), 17}, {named("HippyJumping"), 18}, {named("PushTricking"), 19},
        {named("KickoutDismount"), 20}, {named("RunoutDismount"), 21}, {named("FixLeftFoot"), 22}, {named("FixRightFoot"), 23},
        {named("DoLandOnBoard"), 24}, {named("TransitioningOnOffBoard"), 25}, {named("OneFootAir"), 26},
        {named("JumpAboutToTakeOff"), 27}, {named("JumpInProgress"), 28}, {named("SkaterOffBoard"), 29}, {named("Shoving"), 30},
        {named("ShoveDirection"), 31}, {named("BipedStartAngle"), 32}, {named("BipedSpinAngle"), 33}, {named("BipedAnimTime"), 34},
        {named("InManualZone"), 35}, {named("OB_Toggle"), 36}, {named("TrickFromManual"), 37}, {named("OB_Turn"), 38},
        {named("OB_Mag"), 39}, {named("OB_BipedWorldX"), 40}, {named("OB_BipedWorldZ"), 41}, {named("OB_LookAtX"), 42},
        {named("OB_LookAtY"), 43}, {named("OB_JumpX"), 44}, {named("OB_JumpZ"), 45}, {named("TurnScale"), 46}, {named("MagScale"), 47},
        {named("AnimEndCOMX"), 48}, {named("AnimEndCOMY"), 49}, {named("AnimEndCOMZ"), 50}, {named("AnimTransX"), 51},
        {named("AnimTransY"), 52}, {named("AnimTransZ"), 53}, {named("AnimTime"), 54}, {named("AnimPhysBlendSec"), 55},
        {named("CadenceEndPercent"), 56}, {named("IsAnimInterpToEdge"), 57}, {named("IsStumbling"), 58},
        {named("OB_ObjectMvZ"), 59}, {named("OB_ObjectMvX"), 60}, {named("OB_ObjectMvRot"), 61},
        {named("IsMuteRFoot"), 62}, {named("IsMuteLFoot"), 63}, {named("IsForceDownRFoot"), 64}, {named("IsForceDownLFoot"), 65}}};
    // ==== end offboard ====
    static const AttributeName kExitGrind = named("ExitGrind"), kIsDark = named("IsDark"),
                               kGrindTrick = named("GrindTrick"), kGrindTranslation = named("PhysGrindTranslation"),
                               kGrindNudge = named("PhysGrindStabilityNudge"), kGrindUpDown = named("PhysGrindUpDown"),
                               kGrindGrabMin = named("PhysGrindGrabMinHeight");
    out.score_trick = m.score_packet.trick_names.first;
    if (out.score_trick) out.score_trick_name = attribute_text(*out.score_trick);
    if (m.score_packet.grab) out.score_grab = m.score_packet.grab->first;
    if (m.score_packet.handplant) out.score_handplant = m.score_packet.handplant->first;
    out.score_flags = m.score_packet.flags;
    // ==== scoring ==== (score_feed.hpp)
    if (out.score_grab) out.score_grab_name = attribute_text(*out.score_grab);
    if (out.score_handplant) out.score_handplant_name = attribute_text(*out.score_handplant);
    // ==== score parity ==== the scoring grade (the animation keeps `landing`); read only by score_feed.hpp
    out.landing_analyzed = I.score_landing.landing_data_167;
    out.landing_type = I.score_landing.landing_type_96;
    out.landing_side_speed = I.score_landing.sideways_speed_84;
    out.landing_spin = I.score_landing.spin_92;
    out.com_velocity = {com_velocity[0], com_velocity[1], com_velocity[2]};
    out.damped_com_velocity = {external_velocity[0], external_velocity[1], external_velocity[2]}; // ==== stationary take-off ====
    out.deck_impact =*std::max_element(I.deck_impact_ring.begin(), I.deck_impact_ring.end());
    out.deck_audio_surface = I.board_ground && !I.board_ground->unridden ? I.board_ground->deck_audio_surface : 0u;
    for (const auto& a : skater.attributes.entries()) {
        // ==== plants: process_attributes.rs sends every non-contact attribute (kind != 3) to the
        // extended_attributes.rs dispatch; the stock plant flags are not all kind 0 ====
        if (a.kind != 3) {
            if(a.name==named("AudibleFootStepStrength")&&a.payload[0])
                out.audible_footstep_strength=std::bit_cast<float>(*a.payload[0]);
            if (a.name == kAnimSkateboard) out.plant_flags_2480 |= 0x4000u;
            else if (a.name == kOneFootAir) out.plant_flags_2480 |= 0x0400'0000u;
            else if (a.name == kFootPlanting) out.plant_flags_2480 |= 0x0080'0000u;
            else if (a.name == kNewHandPlant) out.plant_flags_2480 |= 0x2000'0000u;
            else if (a.name == kAnimCommittedHandPlant) out.plant_flags_2480 |= 0x1000'0000u;
            else if (a.name == kBodyAdjustX) out.body_adjust[0] = std::bit_cast<float>(a.payload[0].value_or(0u));
            else if (a.name == kBodyAdjustZ) out.body_adjust[1] = std::bit_cast<float>(a.payload[0].value_or(0u));
        }
        // ==== end plants ====
        if (a.kind == 0) {
            const float value = std::bit_cast<float>(a.payload[0].value_or(0u));
            if (a.name == kExitGrind) out.attribute_flags_2476 |= 0x20000000u;
            else if (a.name == kGrabWorld) out.attribute_flags_2476 |= 0x00400000u;
            else if (a.name == kEntering || a.name == kIn || a.name == kLeaving) out.attribute_flags_2476 |= 0x40000000u;
            else if (a.name == kIsDark) out.attribute_flags_2484 |= 0x00200000u;
            else if (a.name == kGrindTrick) out.attribute_flags_2484 |= 0x00100000u;
            else if (a.name == kGrindTranslation) out.grind_translation_2796 = value;
            else if (a.name == kGrindNudge) out.grind_stability_nudge_2800 = value;
            else if (a.name == kGrindUpDown) out.grind_up_down_2804 = value;
            else if (a.name == kGrindGrabMin) out.grind_grab_min_height_2808 = value;
            // ==== wipeout attribute subset ====
            if (a.name == kWipeout) out.wipeout_flags_2468 |= 0x0004'0000u;
            else if (a.name == kControlledWipeout) out.wipeout_flags_2472 |= 0x0008'0000u;
            else if (a.name == kWipeOutRecover) out.wipeout_flags_2472 |= 0x0010'0000u;
            else if (a.name == kStrongLegs) out.wipeout_flags_2484 |= 0x10u;
            else if (a.name == kStrongArms) out.wipeout_flags_2484 |= 0x20u;
            else if (a.name == kPushOffImpulse) out.wipeout_flags_2484 |= 0x100u;
            else if (a.name == kPushOff) out.wipeout_flags_2484 |= 0x200u;
            else if (a.name == kStumbling) out.wipeout_flags_2484 |= 0x400u;
            else if (a.name == kWipeoutControlX) out.wipeout_control_2824[0] = value;
            else if (a.name == kWipeoutControlY) out.wipeout_control_2824[1] = value;
            else if (a.name == kWipeoutGestureX) out.wipeout_gesture_2916[0] = value;
            else if (a.name == kWipeoutGestureY) out.wipeout_gesture_2916[1] = value;
            // ==== end wipeout ====
            // ==== slide/revert ==== Slide (scalar handler: Processed2732 = -Slide); Revert / RevertDir
            // (the ProcessAnimAttributes accumulator, finished after the scan).
            if (a.name == kSlide) out.slide_2732 = -value;
            else if (a.name == kRevert) revert_attribute = true;
            else if (a.name == kRevertDir) { revert_direction = value; out.revert_flags_2472 |= 0x0020'0000u; }
            // ==== end slide/revert ====
            // ==== offboard attribute subset (dispatch order: OB_ReleaseBoard clears 0x3000 first) ====
            for (const auto& o : kOffboard) {
                if (a.name != o.name) continue;
                auto& ob = out.offboard;
                switch (o.id) {
                case 0: ob.flags_2476 |= 1u << 15; break;   // OB_Traj
                case 1: ob.flags_2476 |= 1u << 7; break;    // OB_Air
                case 2: ob.flags_2476 |= 0x80000u; break;   // OB_Jump
                case 3: ob.flags_2476 |= 0x40000u; break;   // OB_StandingJump
                case 4: ob.flags_2476 |= 0x4000u; break;    // OB_HoldBoard
                case 5: ob.flags_2476 = (ob.flags_2476 & ~0x3000u) | 0x2000u; break; // OB_ReleaseBoard
                case 6: ob.flags_2476 |= 0x3000u; break;    // OB_ThrowBoard
                case 7: ob.flags_2476 |= 0x800u; break;     // OB_RetrieveBoard
                case 8: ob.flags_2476 |= 0x400u; break;     // OB_RetrievingBoard
                case 9: ob.flags_2476 |= 0x200u; break;     // OB_DroppingBoard
                case 10: ob.flags_2484 |= 0x20000u; break;  // OB_Sprint
                case 11: ob.flags_2484 |= 1u; break;        // BipedBoardOnGround
                case 12: ob.flags_2488 |= 0x80000000u; break; // IsGroundMount
                case 13: ob.flags_2488 |= 0x10000000u; break; // OB_DropIn
                case 14: ob.flags_2480 |= 0x80000u; break;  // OB_Mounting
                case 15: ob.flags_2480 |= 0x40000u; break;  // OB_Unmounting
                case 16: ob.flags_2480 |= 0x20000u; break;  // OB_Dismount
                case 17: ob.flags_2480 |= 0x4000u; break;   // AnimSkateboard
                case 18: ob.flags_2480 |= 0x1000u; break;   // HippyJumping
                case 19: ob.flags_2480 |= 0x800u; break;    // PushTricking
                case 20: ob.flags_2480 |= 0x100u; break;    // KickoutDismount
                case 21: ob.flags_2480 |= 0x80u; break;     // RunoutDismount
                case 22: ob.flags_2480 |= 0x40u; break;     // FixLeftFoot
                case 23: ob.flags_2480 |= 0x20u; break;     // FixRightFoot
                case 24: ob.flags_2480 |= 0x10u; break;     // DoLandOnBoard
                case 25: ob.flags_2480 |= 4u; break;        // TransitioningOnOffBoard
                case 26: ob.flags_2480 |= 0x04000000u; break; // OneFootAir
                case 27: ob.flags_2484 |= 0x40000000u; break; // JumpAboutToTakeOff
                case 28: ob.flags_2484 |= 0x20000000u; break; // JumpInProgress
                case 29: ob.flags_2484 |= 0x08000000u; break; // SkaterOffBoard
                case 30: ob.flags_2484 |= 0x80000u; break;  // Shoving
                case 31: ob.flags_2484 |= 0x40000u; break;  // ShoveDirection
                case 32: ob.flags_2484 |= 0x4000u; ob.biped_start_angle_2936 = value; break; // BipedStartAngle
                case 33: ob.biped_spin_angle_2940 = value; break;
                case 34: ob.biped_animation_time_2944 = value; break;
                case 35: ob.flags_2484 |= 0x2000u; break;   // InManualZone
                case 36: ob.flags_2484 |= 0x1000u; break;   // OB_Toggle
                case 37: ob.flags_2484 |= 0x800u; break;    // TrickFromManual
                case 38: ob.offboard_turn_2680 = -value; break;
                case 39: ob.offboard_magnitude_2684 = value; break;
                case 40: ob.biped_world_x_2692 = value; break;
                case 41: ob.biped_world_z_2688 = value; break;
                case 42: ob.look_x_2704 = value; break;
                case 43: ob.look_y_2708 = value; break;
                case 44: ob.offboard_jump[0] = -value; break; // OB_JumpX
                case 45: ob.offboard_jump[1] = value; break;  // OB_JumpZ
                case 46: ob.turn_scale_2908 = value; break;
                case 47: ob.magnitude_scale_2912 = value; break;
                case 48: case 49: case 50: ob.animation_end_com_2880[static_cast<std::size_t>(o.id - 48)] = value; break;
                case 51: case 52: case 53: ob.animation_translation_2864[static_cast<std::size_t>(o.id - 51)] = value; break;
                case 54: ob.animation_time_2896 = value; break;
                case 55: ob.animation_physics_blend_seconds_2904 = value; break;
                case 56: ob.cadence_end_percent_2900 = value; break;
                case 57: ob.flags_2488 |= 1u << 27; break;  // IsAnimInterpToEdge
                case 58: ob.flags_2484 |= 1u << 10; break;  // IsStumbling (State87)
                case 59: ob.object_move_z_2784 = value; break;         // ==== moving object ==== 82BDBBC4
                case 60: ob.object_move_x_2788 = value; break;         // 82BDBBE8
                case 61: ob.object_move_rotation_2792 = value; break;  // 82BDBC0C
                // Skeleton attribute dispatch 82BDA0D0 (82BDB1A8..82BDB22C, after IsStumbling / the wipeout push-offs): the
                // walk / run clips mute a lifting foot and force a planted one down. The feet manager (82D783A8) reads
                // 2484 bits 6 + side (mute) and 2 + side (force down) for the support test and the 306 / 307 feet bytes,
                // which drive the footstep sounds (SFXObj_OffBoard::UpdateParams 824E9530, CheckForFootSteps 824E9FD8).
                case 62: ob.flags_2484 |= 0x80u; break;     // IsMuteRFoot
                case 63: ob.flags_2484 |= 0x40u; break;     // IsMuteLFoot
                case 64: ob.flags_2484 |= 0x8u; break;      // IsForceDownRFoot
                case 65: ob.flags_2484 |= 0x4u; break;      // IsForceDownLFoot
                default: break;
                }
            }
            // ==== end offboard ====
            if (a.name == kFrontFlip) out.attribute_flags_2468 |= 0x80u;           // scalar_attributes.rs
            else if (a.name == kBackFlip) out.attribute_flags_2468 |= 0x40u;
            else if (a.name == kGrabbing) out.attribute_flags_2468 |= 0x20u;
            else if (a.name == kWantsLeft || a.name == kWantsRight) out.attribute_flags_2468 |= 0x10u;
            else if (a.name == kOneFootIntent) out.attribute_flags_2488 |= 0x0200'0000u; // extended_attributes.rs
            else if (a.name == kDangerZone) out.attribute_flags_2472 |= 0x8000u;
            else if (a.name == kLateTrick) out.attribute_flags_2472 |= 0x20u;
            else if (a.name == kNoDangerZone) out.attribute_flags_2472 |= 0x10u;
            else if (a.name == kChristAir) out.attribute_flags_2472 |= 0x40u;
            else if (a.name == kFootJump) out.attribute_flags_2480 |= 0x2000u;
        }
        const float scalar = std::bit_cast<float>(a.payload[0].value_or(0u));
        if (a.name == kTurn) I.processed.turn = -scalar;
        else if (a.name == kHardTurn) I.processed.hard_turn = -scalar; // scalar_attributes.rs HardTurn
        else if (a.name == kBalance) I.processed.balance = -scalar;
        else if (a.name == kBodySpin) I.processed.body_spin = -scalar;              // 82BDB084
        else if (a.name == kPhysBodySpin) I.processed.physical_body_spin = scalar;  // 82BDB970
        else if (a.name == kCarving) { I.processed.carving = true; I.processed.flags_2468 |= 0x8000'0000u; }
        else if (a.name == kPump) { I.processed.player_controlled_pump = true; I.processed.flags_2476 |= 2u; }
        else if (a.name == kEntering || a.name == kIn || a.name == kLeaving) {
            I.processed.coffin = true;
            if (a.name == kEntering) { I.processed.flags_2472 |= 2u; I.processed.flags_2476 |= 0x4000'0000u; }
            else if (a.name == kIn) { I.processed.flags_2472 |= 1u; I.processed.flags_2476 |= 0x4000'0000u; }
            else I.processed.flags_2476 |= 0xC000'0000u;
        }
        else if (a.name == kSpin && a.kind == 0) I.processed.spin = -scalar;
        else if (a.name == kBrake && a.kind == 0) I.processed.brake = scalar;
        else if (a.name == kRawTurn && a.kind == 0) I.processed.raw_turn = -scalar;
        else if (a.name == kManualBrake && a.kind == 0) I.processed.flags_2468 |= 0x2000'0000u;
        else if (a.name == kNoInput && a.kind == 0) I.processed.flags_2472 |= 0x0080'0000u;
        else if (a.name == kGrabWorld && a.kind == 0) I.processed.flags_2476 |= 0x0040'0000u;
        else if (a.name == kPlayingLanding && a.kind == 0) I.processed.flags_2476 |= 0x1000'0000u;
        else if (a.name == kBrakeContact && a.kind == 3 && (a.status & 12) != 0) {
            // contact_events.rs brake_contact: 2468 bit 28, bit 30 strength 1, bit 23 strength -1.
            const float strength = std::bit_cast<float>(a.payload[5].value_or(0u));
            I.processed.flags_2468 |= 0x1000'0000u;
            if (strength == 1.f) I.processed.flags_2468 |= 0x4000'0000u;
            if (strength == -1.f) I.processed.flags_2468 |= 0x0080'0000u;
        }
        else if (a.name == kPush && a.kind == 3 && (a.status & 12) != 0) {
            // contact_events.rs: strength 1.0 requests the push (Processed2468 bit25);
            // push speed = |trajectory bone translation| / animation timestep.
            const float strength = std::bit_cast<float>(a.payload[5].value_or(0u));
            I.processed.push_contact = true;
            push_requested = strength == 1.f;
            I.processed.flags_2468 |= 0x0800'0000u;                       // push contact
            if (strength == 1.f) I.processed.flags_2468 |= 0x0200'0000u;  // push request
            if (strength == -1.f) I.processed.flags_2468 |= 0x0100'0000u;
            const auto& t = skater.hierarchy.at(I.trajectory_bone)[3];
            const float trajectory = ref::length({t[0], t[1], t[2], 0.f});
            push_speed = push_requested ? trajectory * (1.f / dt) : 0.f;
        }
        if (a.kind == 0 && a.name == kDisableFeetTargetIK) out.attribute_flags_2480 |= 0x0800'0000u; // extended_attributes.rs
        if (a.kind == 3 && (a.status & 12) != 0) { // contact_events.rs dispatch (foot IK contact inputs)
            // ProcessedPhysIn2560: the payload bone's hierarchy index (-1 when absent).
            AttributeName bone{};
            for (std::size_t k = 0; k < 5; ++k) bone.words[k] = a.payload[k].value_or(0u);
            const auto& names = I.source->frames().bone_names;
            out.contact_bone_2560 = -1;
            for (std::size_t b = 0; b < names.size(); ++b)
                if (encode_name(names[b]) == bone) { out.contact_bone_2560 = static_cast<std::int32_t>(b); break; }
            const float strength = std::bit_cast<float>(a.payload[5].value_or(0u));
            const auto replace = [&](unsigned bit, bool set) { out.attribute_flags_2468 = (out.attribute_flags_2468 & ~(1u << bit)) | (set ? 1u << bit : 0u); };
            if (a.name == kPush) { // 2468 bits 27 / 26 (right toe, Skeleton4748 = part 19's bone) / 25 / 24
                out.attribute_flags_2468 |= 1u << 27;
                replace(26, out.contact_bone_2560 == static_cast<std::int32_t>(I.part_map.bone_indices[19]));
                replace(25, strength == 1.f);
                replace(24, strength == -1.f);
            } else if (a.name == kBrakeContact) { // 2468 bits 28 / 30 / 23
                out.attribute_flags_2468 |= 1u << 28;
                replace(30, strength == 1.f);
                replace(23, strength == -1.f);
            } else if (a.name == kRightHandGrab || a.name == kLeftHandGrab) { // the payload bone selects the hand
                out.attribute_flags_2472 |= bone == kRightHandBone ? 0x100u : 0x80u;
            }
        }
    }
    out.revert_direction_2744 = revert_attribute ? revert_direction : 0.f; // ==== slide/revert ==== Accumulator::finish
    // ==== nate pop ==== The ground reckoning reads THIS tick's animation attributes. TU3's tick: the graphs run, ProcessInput's
    // ProcessAnimAttributes 82BDA0D0 publishes their attributes (Processed2720 Balance, 2476 bit 30 coffin), the state is
    // selected, and the selected state's Update then runs the ground reckoning (82D8C8F0) on them, before the skeleton root is
    // placed. The update above ran before this tick's graph, on the previous tick's attributes, so a change of Balance to or
    // from zero (the gate of DeckAngleUsageVsSpeed: with two wheels down and no Balance the up vector leans towards the
    // deck's) reached the up vector one update late. MEASURED (tu3-20261115-145454 row 1158, a nollie laser flip out of a nose
    // manual): TU3's board target already carries the first lean step on the tick the take-off clip starts (world target
    // Z.y -0.5099 against the animation's -0.4811) and the second on the next (4.4 deg); the port made the first one tick
    // later and never the second (1.9 deg, the wheels had left the ground by then). The animated board target then sat 2.5
    // deg flatter through the pop, the front wheels left the ground and were driven 1.5 cm through it a tick later, and the
    // air came out half a tick late (66 ticks for TU3's 65). Redo this tick's update on this tick's attributes when a gate
    // changed; the graph above has read the first result, as TU3's graph reads the previous tick's reckoning.
    // --host-reckoning-attributes: the previous tick's attributes (the old order).
    if (!I.host_reckoning_attributes && ground_in && ground_before &&
        ((ground_in->animation_balance == 0.f) != (I.processed.balance == 0.f) || ground_in->prevent_up_behind_board != I.processed.coffin)) {
        reckoning = ground_before->first;
        I.frames = ground_before->second;
        ground_in->animation_balance = I.processed.balance;
        ground_in->prevent_up_behind_board = I.processed.coffin;
        const V4 up_before_redo = reckoning.up;
        reckoning.update(I.orientation_settings, *ground_in);
        trace_ground_reckoning("redo", I.orientation_settings, *ground_in, up_before_redo, reckoning);
        I.frames.calculate_transform(reckoning.up, reckoning.ground_normal);
        I.frames.calculate_dynamic_lean(reckoning.up, reckoning.dynamic_up);
        I.frames.calculate_tilt(flipped, I.tilt_vs_rotation, I.tilt_vs_slope);
        ground_reckoning_redone = true;
    }
    // The spin history the pop starts from (MEASURED: a tick stale, the first air ticks span 1.25 x TU3's; research/PHYSICS_PARITY.md).
    if (!I.host_reckoning_attributes && ground_in) ref::body_spin_update_ground(I.body_spin, I.processed.physical_body_spin);
    if (I.entry_ground && !I.host_reckoning_attributes) { // this tick's attributes for a landing's ground update too
        I.entry_ground->in.animation_balance = I.processed.balance;
        I.entry_ground->in.prevent_up_behind_board = I.processed.coffin;
    }
    // Ground propulsion 82D948B8 (PhysicsGround only; Processed2472 bit9 foot-IK
    // suppression HOST false): the speed change along the effective deck forward.
    // The HOST owner (--host-air-owner) keeps its old ground-or-takeoff gate.
    if ((publication ? phase == PhysicalPhase::ground : on_ground) && push_requested) {
        const float change = ref::push_speed_change(push_speed, forward_speed, std::fabs(forward_speed), I.push_limits);
        out.push_velocity = std::array<float, 3>{effective_z[0] * change, effective_z[1] * change, effective_z[2] * change};
        out.push_speed = push_speed;
    }
    out.conditioned_turn = conditioned;
    out.lateral_tilt = I.frames.lateral_tilt[0];
    out.target_lean = I.frames.target_lean_angle;
    out.pump_acceleration = I.pumping.pump_acceleration;
    out.bumped = bumped;
    const V4 published_up = ground_reckoning_redone ? reckoning.up : up; // ==== nate pop ==== the redone update's up vector
    out.reckoning_up = {published_up[0], published_up[1], published_up[2]};
    out.reckoning_ground_normal = {reckoning.ground_normal[0], reckoning.ground_normal[1], reckoning.ground_normal[2]};
    out.reckoning_system = I.frames.system;
    out.ground_reckoning_this_tick = ground_in.has_value(); // ==== nate pop ====
    out.air_spin_speed = I.air_state.spin_speed;
    out.air_spin_angle = I.air_state.spin_angle;
    out.board_flipped = skater.packet.board_flipped; // AnimOut stance byte of this tick (Processed2468 bit20 next tick)
    // This tick's steering attributes (the physics of this tick reads them: steering.hpp).
    out.steering_turn = I.processed.turn;
    out.steering_hard_turn = I.processed.hard_turn;
    out.steering_balance = I.processed.balance;
    out.balance_2720 = I.processed.balance; // Processed2720 (grind manager)
    out.riding_fakie = skater.packet.riding_fakie;
    out.regular_stance = skater.packet.regular_stance; // ==== trick analyzer ====
    out.riding_switch = skater.packet.riding_switch; // ==== scoring ==== stance for the Score2 takeoff/landing scales and the HUD
    out.push_contact = I.processed.push_contact;
    // REF truck steering for this tick's physics (steering.hpp). PhysicsGround runs
    // SteeringTilt 82D92440 on the animation's Turn / HardTurn / Balance with the
    // BoardToolkit control sign; GroundAnimation (the viewer's takeoff) and the air
    // pass a zero tilt. Processed2468 bit 20 is this tick's stance byte; 2472 bits
    // 27/26 come from the completed tick's wheel contacts (HOST: the lab contact
    // list for the solver's impulse reports). HOST: the speed wobble 82D93xxx owner
    // between tilt and trucks is not run (as before, SpeedWobble+36 = 0).
    {
        std::array<bool, 4> wheel{};
        if (I.board_ground && I.board_ground->part_contact) // REF Collision 3296..3299 (FillPhysOut 82C02A80)
            for (std::size_t i = 0; i < 4; ++i) wheel[i] = (*I.board_ground->part_contact)[i];
        else if (lab.full_board())
            for (const auto& c : lab.last_contacts())
                if (c.body_a < 4) wheel[c.body_a] = true;
        I.steering_in = {deck_z, deck_velocity, ref::length(com_to_deck), wheel, skater.packet.board_flipped};
        I.steering_before = Impl::HeldSteering{I.truck_steering, I.steering_push_scalar, I.steering_damped_turn, I.slide_steering_push, I.slide_damped_turn, I.wobble};
        I.steer(out, phase);
    }
    std::vector<research::AnimationAttribute> attributes;
    for (const auto& a : skater.attributes.entries()) {
        research::AnimationAttribute r;
        r.name = a.name.words;
        r.kind = a.kind;
        r.status = a.status;
        for (std::size_t i = 0; i < 6; ++i) r.payload[i] = a.payload[i].value_or(0u);
        r.begin_time = a.begin_time;
        r.end_time = a.end_time;
        attributes.push_back(r);
        auto text = attribute_text(a.name);
        if ((a.kind == 0 || a.kind == 2) && a.payload[0]) text += "=" + std::to_string(std::bit_cast<float>(*a.payload[0]));
        out.attribute_names.push_back(std::move(text));
    }
    // ProcessAnimAttributes 82BDA0D0 jump subset: JumpHeightOverride refreshes
    // the cache during the scan; the suffix clears it without TrickHeight.
    // ==== hippy ==== and the suffix's HippyJumping strength (Processed2480 bit 12 of this tick's attributes ->
    // the last TrickHeight; HOST: not applied with --host-offboard, as the other HippyJumping consumers) ====
    const bool hippy_jumping = offboard.owner && (out.offboard.flags_2480 & 0x1000u) != 0u;
    out.jump = research::process_jump_attributes(attributes, I.height_override, I.jump_settings, hippy_jumping);
    { // ==== pulldowns ==== Processed2628 / 2632, the jump controls Toolkit_CalcGroundJump 82D93618 turns into the
      // pop's forward / sideways push (skate-core attribute_finalization.rs PrepareJump / finish, S2 0.3.0 = R).
      // PrepareJump 82BDB764..B7D8: Skeleton16488 / 16492 <- cInputMap 64 / 65 (82590358 / 825903C8, left stick X / Y),
      // each through the fsel clamp to [-1, 1]. Suffix 82BDC5B0..C620: AdjustOnPrepare (stock true) publishes that cache,
      // otherwise cInputMap 64 / 68 (8255E010, right stick Y) of this tick. All RECOVERED in the TU3 listing.
      const auto clamp_control = [](float v) { const float lower = -1.f - v >= 0.f ? -1.f : v; return 1.f - lower >= 0.f ? lower : 1.f; };
      if (out.jump.prepare_jump) I.prepared_jump_controls = {clamp_control(actions.value(64)), clamp_control(actions.value(65))};
      if (I.adjust_on_prepare) {
          out.jump.jump_control_x = I.prepared_jump_controls[0];
          out.jump.jump_control_z = I.prepared_jump_controls[1];
      } else {
          out.jump.jump_control_x = clamp_control(actions.value(64));
          out.jump.jump_control_z = clamp_control(actions.value(68));
      }
    }
    for (const auto& g : intents.gestures) {
        char text[96];
        std::snprintf(text, sizeof text, "%s stick%u strength %.2f", g.name.c_str(), g.stick, g.strength);
        out.gestures.emplace_back(text);
    }
    if (const auto& gi = I.listener.gestures()) { // ==== trick analyzer ====
        out.right_stick_sample = gi->samples()[1];
        for (const auto& g : intents.gestures) if (g.stick == 1) out.right_stick_matches.push_back(g.name);
    }
    for (const auto& p : intents.published)
        if (std::fabs(p.value) > .01f) out.intents.push_back(p.name + "=" + std::to_string(p.value));
    const auto& frame = skater.motion_controller.frame;
    if (frame.current) {
        std::vector<std::string> path;
        for (std::optional<std::size_t> s = *frame.current; s; s = I.graphs.motion.binding.states[*s].parent)
            path.push_back(I.graphs.motion.binding.states[*s].name);
        for (auto it = path.rbegin(); it != path.rend(); ++it) out.state += (out.state.empty() ? "" : ".") + *it;
    } else out.state = "(none)";
    if (const auto& action = skater.action_controller.frame; action.current) {
        std::vector<std::string> path;
        for (std::optional<std::size_t> s = *action.current; s; s = I.graphs.action.binding.states[*s].parent)
            path.push_back(I.graphs.action.binding.states[*s].name);
        for (auto it = path.rbegin(); it != path.rend(); ++it) out.action_state += (out.action_state.empty() ? "" : ".") + *it;
    }
    out.tree = m.animation.current_name().value_or("(none)");
    out.physical_state = state_16;
    out.filtered_category = category;
    // ForcePhysics 82BB2868: the request is consumed once (frame.rs force_mode.take()).
    if (m.riding.force_mode) {
        out.force_mode = motion::riding::native_value(*m.riding.force_mode);
        m.riding.force_mode.reset();
    }
    out.transition_action_2636 = transition_action;
    out.offboard.packet_flags_10932 = skater.packet.flags; // ==== offboard: AnimOut 10932 of this tick ====
    out.offboard.air_dismount_revert_frames_10800 = skater.packet.air_dismount_revert_frames;
    out.offboard.physical_body_spin_2812 = I.processed.physical_body_spin; // ==== offboard ====
    I.previous_offboard_2480 = out.offboard.flags_2480;                     // ==== offboard ====
    I.previous_offboard_2484 = out.offboard.flags_2484;                     // ==== shove ==== Shoving / ShoveDirection for the next tick's probe
    out.wheel_normal = I.wheel_normal;
    out.reckoning_ground = I.frames.ground;
    out.update_ground = update_ground;
    out.update_ground_normal = update_normal;
    out.update_up = update_up;
    out.body_flipping = I.air_state.flip_active;
    out.body_flip_side = I.air_state.flip_side;
    out.flip_requested_speed = I.air_state.flip_requested_speed; // ==== wipeout: the air check's flip request ====
    out.body_spin_2640 = I.processed.body_spin;
    out.reckoning_heading = I.frames.heading;
    if (ballistic_valid) out.time_to_land = ballistic_time; // HOST stand-in (diagnostic with a publication)
    out.doing_trick = m.flags.doing_trick;
    // PhysicsGround riding inputs of this tick (main.cpp ground update).
    {
        auto& g = out.ground;
        g.balance_2720 = I.processed.balance;
        g.spin_2672 = I.processed.spin;
        g.brake_2728 = I.processed.brake;
        g.turn_2676 = I.processed.turn;
        g.raw_turn_2712 = I.processed.raw_turn;
        g.hard_turn_2716 = I.processed.hard_turn;
        g.push_target_2608 = push_speed;
        // skeleton_motion.rs publish_adjusted_board: this tick's animation board part Z.y minus the previous.
        const float at_y = f(out.parts[0][9]);
        g.board_at_y_delta_2768 = at_y - I.previous_board_at_y;
        I.previous_board_at_y = at_y;
        g.heading_adjust_2740 = I.heading_adjust_factor;
        g.pumping_absorption_56 = I.pumping.absorption;
        g.pump_acceleration = I.pumping.pump_acceleration;
        g.flags_2468 = I.processed.flags_2468;
        g.flags_2472 = I.processed.flags_2472;
        g.flags_2476 = I.processed.flags_2476;
        g.mirrored_2476_bit2 = skater.packet.mirrored;
    }
    return out;
}

} // namespace skate3::viewer::graph_skater
