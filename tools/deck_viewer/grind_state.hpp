#pragma once
// TU3 grind physical states 400..405 and Nonspecific 701 (skate-game), ported
// for the deck viewer from the Rust reference (read only); arithmetic policy as
// grind_core.hpp:
//   physics/grind.rs + grind/{state,runtime,phase,lifecycle,advance,contact,
//     involuntary,substate,substate/settings,substate/nonspecific,output,settings,
//     rng,tip_nudge,launch,forces,board}.rs: common ctor 82D3F210, Enter 82D3F318,
//     Exit 82D3F430 / 82D3F448, Update 82D3F4E8, substate 82D40AF8, family
//     substate-1 bodies (82D40890 orientation, 82D3FD88 friction, 82D3FA18 pin,
//     82D41D70 50-50), substate-2 releases (82D41250, 82D42948, 82D420EC), tip
//     nudge 82D421B0, Fill 82D40EA0 (+ family overrides, tipslide 82D42788),
//     wheel spin 82D3F710 / 82D3F7D0, AddWorldForce 82C03F98, SetVelocity 82C04168,
//     Nonspecific 82D42D80 / 82D42DF0 / 82D430A0
//   physics/grind_chromosome.rs + grind_chromosome/pose.rs + grind_names.rs:
//     chromosome 82DEE508 / 82DEE918 / 82DEF518 / 82DEED98 / 82DEEEE0, names 82DE6678
//   physics/grind_camera.rs: contact conditioner 82DF0640
//   skate-core player/input_phase/grind_output.rs: Grinds PhysOut block (reset 82DE3518)
//   skate-core physics/filtered_state.rs GrindState
#include "grind_game.hpp"
#include "skate3/anim/playback_tree.hpp"
#include <deque>

namespace skate3::viewer::reference::grind {

enum class Family : std::uint32_t { FiftyFifty = 0, Boardslide = 1, Tipslide = 2, FiveO = 3, Backslash = 4, Darkslide = 5 };
std::optional<Family> family_from_physical_state(std::uint32_t state);
const char* family_name(Family family);

// ---- skate-core GrindOutputFields (PhysOut Grinds; ProcessOutput resets it every tick) ----
struct GrindOutputFields {
    V direction_0{1.f, 0.f, 0.f, 0.f}, point_16{}, normal_32{0.f, 1.f, 0.f, 0.f}, across_48{0.f, 1.f, 0.f, 0.f};
    V primitive_start_64{}, primitive_end_80{}, camera_target_96{}, high_side_112{};
    float impact_speed_128{}, crouch_132{};
    std::array<std::uint32_t, 2> words_136_140{0xFFFFFFFFu, 0u};
    std::uint32_t animation_id_144{}, scoring_id_148{}, scorable_id_152{0xFFFFFFFFu};
    anim::AttributeName animation_name_156 = anim::encode_name("");
    anim::AttributeName scoring_name_176 = anim::encode_name("");
    std::uint32_t audio_surface_216{};
    std::array<std::uint64_t, 2> spline_guids_224_232{~0ull, ~0ull};
    std::uint32_t trick_out_240{};
    std::array<std::uint32_t, 6> volatile_chromosome_244{0, 0, 0, 0, 0, 0xFFFFFFFFu};
    std::array<std::uint32_t, 6> animation_chromosome_268{0, 0, 0, 0, 0, 0xFFFFFFFFu};
    std::array<std::uint32_t, 6> scoring_chromosome_292{0, 0, 0, 0, 0, 0xFFFFFFFFu};
    std::uint8_t grinding_316{}, leaving_317{}, flag_318{}, flag_319{}, is_ledge_320{}, curb_321{}, flag_322{}, flag_323{},
        dropping_in_324{}, tipslide_325{}, tipslide_326{};
};

// ---- grind/output.rs ----
struct OutputState {
    V direction{0.f, 1.f, 0.f, 0.f}, normal{0.f, 1.f, 0.f, 0.f}, across{0.f, 1.f, 0.f, 0.f};
    float crouch{};
    bool leaving{};
    std::uint32_t substate{};
    std::uint32_t classification_104{};
    bool just_jumped{};
    V jump_velocity{};
    bool slide_wipeout{};
    V slide_impulse{};
    std::array<bool, 3> tipslide_97_98_99{};
};
struct SideEffects {
    std::optional<V> air_jump_velocity_128, wipeout_impulse_16;
};
SideEffects fill_fields(Family family, const OutputState& state, const ManagerObservation& manager, GrindOutputFields& out);

// ---- grind/state.rs ----
struct PhysicalState {
    OutputState output{};
    Frame4 frame{V{1.f, 0.f, 0.f, 0.f}, V{0.f, 1.f, 0.f, 0.f}, V{0.f, 0.f, 1.f, 0.f}, V{}};
    bool already_jumped{};
    std::int32_t updates{}, leaving_updates{};
    bool preparing_jump{};
    void enter(Family family, const Frame4& board);
};

// ---- grind/rng.rs (82970628 arithmetic, MotionRandom seed words 821642B0) ----
class OrientationRandom {
public:
    std::array<std::uint32_t, 3> take_three();
private:
    std::uint32_t next_u32();
    std::array<std::uint32_t, 8> words_{0u, 0u, 0xf22d0e56u, 0x883126e9u, 0xc624dd2fu, 0x0702c49cu, 0x9e353f7du, 0x6fdf3b64u};
};

// ---- grind/settings.rs + substate/settings.rs ----
struct RuntimeSettings {
    float standard_angular_drag{};
    PointGraph<4> pin_vs_slope{};
    float look_ahead{};
    PointGraph<4> exit_assist{};
    float max_arm_contact_164{}, max_body_contact_168{}, xz_acceleration_204{}, max_displacement_208{}, max_angular_deck_error_212{};
    V ground_normal_smoothing{};
    PointGraph<8> tilt_vs_rotation{}, tilt_vs_slope{};
    float animated_board_threshold{};
    std::array<std::array<std::array<float, 2>, 3>, 5> vertical{}; // mode, jump group, [low, high]
    static RuntimeSettings load(const anim::StockCollections& data);
    std::vector<std::uint32_t> words() const; // reference comparison order
    float vertical_jump(Family family, std::uint32_t mode, float strength) const; // virtual 64 (throws on a bad mode)
};
float side_jump(Family family, std::uint32_t geometry_kind); // virtual 60

// ---- grind_names.rs ----
struct GrindName {
    std::int32_t skating_id{};
    const char* attribute{};
    const char* display{};
    std::int32_t scorable_id{};
};
std::optional<GrindName> lookup_grind_name(const std::array<std::uint32_t, 6>& c);

// ---- grind_chromosome.rs ----
struct ApproachPose {
    V right{}, position{};
    std::array<V, 2> feet{};
    bool fakie{};
};
struct ChromosomeInput {
    std::uint32_t category{};
    bool grinding_316{}, air_event_439{};
    std::optional<Family> family;
    V basic_right_0{}, basic_forward_32{}, basic_position_48{}, basic_location_axis_96{}, basic_twist_axis_128{},
        basic_location_position_144{};
    std::array<V, 2> feet_256_272{};
    bool fakie_155{};
    V point{}, direction{}, normal{}, across{};
};
struct ChromosomePublication {
    std::array<std::uint32_t, 6> volatile_components{};
    std::optional<std::array<std::uint32_t, 6>> animation, scoring;
};
class Chromosome {
public:
    Chromosome(); // uninitialized(): saved fakie not yet observed
    void initialize_host_fakie(bool observed_fakie);
    std::optional<ChromosomePublication> update(const ChromosomeInput& input);
private:
    ApproachPose reference() const;
    std::uint32_t travel(const ChromosomeInput& input, Family family);
    std::deque<ApproachPose> history_;
    ApproachPose saved_{};
    bool saved_fakie_initialized_{};
    std::uint32_t approach_{};
    std::uint32_t previous_category_{};
    std::optional<Family> previous_kind_;
    std::int32_t away_frames_{31};
    bool reversed_{};
    std::optional<std::uint32_t> orientation_;
    std::optional<std::array<std::uint32_t, 6>> pending_;
    std::int32_t pending_frames_{};
    std::optional<std::array<std::uint32_t, 6>> animation_, scoring_;
};
void publish_chromosome(const ChromosomePublication& p, GrindOutputFields& out);

// ---- grind_camera.rs ----
struct CameraContact {
    V point{}, direction{};
    std::array<V, 2> endpoints{};
    std::uint32_t family{};
};
class GrindCamera {
public:
    void update(const std::optional<CameraContact>& contact, V& direction_0, V& camera_target_96);
    void condition_fields(GrindOutputFields& out);
private:
    V current_{}, previous_{}, error_{}, midpoint_{};
    std::uint32_t family_{};
    bool active_{};
};

// ---- the physical states ----
// Board operations of the live lab (HOST adapters of the native board calls).
struct GrindReckoning;
struct GrindBoard {
    std::function<void(const V& force, const V& point)> apply_world_force; // AddWorldForce 82C03F98 (deck)
    std::function<void(const Frame4& frame)> set_hook_transform;           // hook target
    std::function<void()> enable_angular_only;                             // 82C05658
    std::function<void()> disable_animation;                               // hook off
    std::function<void(const V& velocity)> set_velocity_all;               // SetVelocity 82C04168, every part
    std::function<void(float)> set_deck_angular_drag;
    std::function<void(std::size_t wheel, float)> set_wheel_angular_drag;
    std::function<void(bool disabled)> set_feet_collision_disabled;        // parts 19, 15, 20, 16 (82D91330)
    std::function<void(std::size_t reason)> request_wipeout;              // wipeout manager Request
    // ==== skate3-phys ==== (the Skate 2 port's Skate 3 grind/substate.rs collision_force, nonspecific.rs)
    // 82D944E8 with physics_collision: when it applies, the caller queues force 15 and this returns the response's
    // target velocity (prediction only); nullopt otherwise. Empty: not run (the old behaviour).
    std::function<std::optional<V>()> collision_response;
    // 82D94190 anti-flip (riding AntiFlipTorqueX / Z, balance, deck Z / X, Processed544) through 82C075B8.
    std::function<void()> apply_anti_flip;
    // ==== skate3-phys ==== G6: run UpdateGrindStates 82D8E3E0 now (first in 400..405, last in 701, as the Skate 2 port's
    // grind/advance.rs). Empty: deferred to the next graph tick (the old behaviour, --host-grind-reckoning).
    std::function<void(const GrindReckoning&)> apply_reckoning;
};
struct GrindTickInput {
    Frame4 deck{};            // BoardToolkit deck (Processed64..127)
    V effective_forward{};    // BoardToolkit effective[2]
    float total_mass_2660{};
    float update_frequency{}; // simulation frequency
    const ManagerProcessed* processed{};
    std::uint32_t state_variant_2528{}; // physics_mode index (easy 0)
    float jump_strength{}, stability_nudge_2800{};
    std::array<bool, 4> wheel_contacts{};
};
// UpdateGrindStates 82D8E3E0 inputs for the viewer's reckoning (run by the next graph tick).
struct GrindReckoning {
    V normal{}, heading{};
    float smoothing{};
    bool reverse_stance{};
};
struct GrindTickResult {
    std::optional<GrindReckoning> reckoning;
    std::optional<V> prediction_velocity; // 82D40CFC predicted board position = position + v dt
    bool jumped_now{};                    // 82D40D28: animated skeleton update, slow blend
    bool ground_skeleton{};               // 82BDF530 + 82C04368
    bool animated_skeleton_target{};      // Nonspecific: animated (else ground) target when 2472 bit 22
    std::optional<V> launched_velocity;   // Nonspecific pop: 82D42E8C reapplies it after the skeleton update
    bool reckoning_applied{};             // ==== skate3-phys ==== G6: GrindBoard::apply_reckoning ran it
};

class GrindRuntime {
public:
    explicit GrindRuntime(RuntimeSettings settings) : settings_(std::move(settings)) {}
    const RuntimeSettings& settings() const { return settings_; }
    std::optional<Family> active() const { return active_; }
    bool nonspecific_active() const { return nonspecific_active_; }
    const PhysicalState& state(Family f) const { return states_[static_cast<std::size_t>(f)]; }
    // grind/phase.rs enter / exit (state 400..405 or 701).
    void enter(std::uint32_t state, const Frame4& deck, const GrindBoard& board);
    void exit(const GrindBoard& board);
    // grind/advance.rs (common 82D3F4E8 or Nonspecific 82D42DF0). Returns the
    // reckoning / skeleton requests for the viewer.
    GrindTickResult advance(const GrindTickInput& in, const ManagerObservation& manager, Jumper& jumper, std::uint32_t& flags_2476,
                            const GrindBoard& board);
    // grind/phase.rs fill: Grinds output and the Air 442 / 128 launch publication.
    SideEffects fill(const ManagerObservation& manager, GrindOutputFields& out) const;
    bool nonspecific_jumped() const { return nonspecific_jumped_; }
    const V& nonspecific_jump_velocity() const { return nonspecific_jump_velocity_; }
    // Diagnostic (--grind-friction-trace): the inputs and result of this tick's friction op 82D3FD88.
    struct FrictionTrace {
        bool applied{};
        std::uint32_t family{}, kind{}, material{}, flags_1476{};
        float strength{}, load{}, friction_vs_time{}, material_multiplier{}, flag_multiplier{}, speed{};
        V force{}, velocity{};
    };
    const FrictionTrace& last_friction() const { return last_friction_; }
private:
    FrictionTrace last_friction_;
    void substate_execute(const GrindTickInput& in, const ManagerObservation& manager, Jumper& jumper, std::uint32_t& flags_2476,
                          const GrindBoard& board, GrindTickResult& result);
    void contact_advance(const GrindTickInput& in, const ManagerObservation& manager, const GrindBoard& board);
    void involuntary_advance(const GrindTickInput& in, const ManagerObservation& manager, const GrindBoard& board);
    void exit_lifecycle(const GrindBoard& board);
    std::array<PhysicalState, 6> states_{};
    std::optional<Family> active_;
    bool nonspecific_active_{}, nonspecific_jumped_{};
    V nonspecific_jump_velocity_{};
    OrientationRandom random_;
    RuntimeSettings settings_;
};

// skate-core filtered_state.rs GrindState from the published Grinds block.
struct FilteredGrind {
    std::int32_t kind{-1}, scorable_id{-1};
    anim::AttributeName name = anim::encode_name(""), scoring_name = anim::encode_name("");
    bool on_front{};
    float crouch{};
    std::uint64_t pathed_guid{~0ull}, local_guid{~0ull};
};
FilteredGrind filtered_grind(const GrindOutputFields& out);

} // namespace skate3::viewer::reference::grind
