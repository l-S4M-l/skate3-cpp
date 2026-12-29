#pragma once
// Graph-driven skater for the deck viewer (research/ANIMATION_GRAPH.md):
//   controller -> animation/input (pad, Derived controller, gestures) -> AG intents
//   -> SkaterAnimation (stock ActionGraph + MotionGraph, TU3 playback trees and
//   transition smoothing) -> local pose -> hierarchy -> 24 physical parts.
// It replaces the old HOST clip sequencer. Physics is READ ONLY here: every
// observation the graphs consume is derived from the completed lab output of
// the preceding tick, either with the reference producer formula
// (skate-game physics/animation_phase.rs) or as a labelled HOST stand-in.
// The per-field decisions are tabulated in tools/deck_viewer/README.md.
#include "skate3/anim/playback_tree.hpp"
#include "skate3/anim/input/intent_map.hpp"
#include "skate3/anim/sqt.hpp"
#include "skate3/deck_lab.hpp"
#include "skate3/ollie_graph.hpp"
#include "skate3/skater_profile.hpp"
#include "skate3/skater_spawn.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace skate3::anim {
class StockCollections;
class AnimationMetadata; // ==== offboard ====
}

namespace skate3::viewer::graph_skater {

// Which reckoning the tick runs: ground = PhysicsGround 100 (ground reckoning,
// heading re-derived), takeoff = GroundAnimation 103 (ground reckoning, heading
// retained), air = PhysicsAir 200 / KnownAir 201 (air reckoning). With a
// PhysicalPublication the published state is the game's selected id; without
// one (--host-air-owner) it is the old HOST owner's 100 (ground, takeoff) /
// 200 (air).
// grind = the grind states 400..405 and Nonspecific 701 (UpdateGrindStates
// 82D8E3E0 on the ground reckoning's filters and frames, from GrindReckoningCall).
// ==== wipeout (wipeout_owner.hpp): WipeoutGround 300 runs no reckoning (frames held) ====
// ==== slide/revert (slide_revert.hpp): slide = SlideGround 101, revert = RevertGround 102. Both run
// the ground reckoning with the deck heading (Slide Update 82D3A890 -> 82D8C8F0); slide runs the
// Slide state's own steering prefix (SteeringTilt 82D92440, no SpeedWobble), revert runs no steering
// (the truck targets hold) and the revert pumping (82D435FC..36A0) ====
// ==== plants: Boneless 602 / FootPlant 601 run no reckoning (frames held); HandPlant 600 runs the plant
// reckoning 82D8E1C0 from its PlantReckoningCall (GraphSkater::set_plant_reckoning) ====
// ==== offboard (offboard_owner.hpp): biped = BipedGround 500 / OffBoardPushing 502; the Biped
// skeleton update's reckoning call (82D8E3E0 through 82BDE2CC, BipedReckoningCall) ====
// ==== grind trick (grind_trick.hpp): grind_trick = PhysState 202 (PHYSICS_STATE_GRIND_TRICK); Update 82D336F8
// runs GroundAnimation's reckoning (82D8E5C0 + 82D8C8F0, the heading retained) after turning the heading by the
// motion trajectory's rotation (GraphSkater::set_grind_trick_reckoning), and none of the ground-state side
// effects (no pumping, no spin-pair reset, a zero truck tilt as 82C040F0(0)) ====
enum class PhysicalPhase { ground, takeoff, air, grind, wipeout, slide, revert, plant, biped, grind_trick };

// ==== offboard ====
// The off-board PhysOut of the completed physics tick (ProcessOutput reset 82DE40C0..4170: every
// OffBoard field 0) plus the selected state's Fill: the common ProcessOutput 82DB7218..7258 (the
// shared Biped 720 / 716 / velocity 512 -> OffBoard 80 / 84 / 64, every state), SkateboardController
// FillPhysOut 82D76D20 (36 / 40 / 311 / 312 / 313 / 321 / 322 / 323 / 324, every state) and BipedGround
// Fill 82D32D38 / Feet Fill 82D785F8 (88 / 112 / 116 / 304 / 306 / 307 / 328 / 329 / 330 / 334 / 32).
struct OffboardPublication {
    bool owner{}; // published by the off-board owner (false: the reset, --host-offboard)
    float cadence_phase_80{};
    std::uint32_t locomotion_state_84{}, kind_88{};
    float scalar_32{}, angle_36{}, angle_40{}, scalar_92{}, scalar_112{}, distance_116{}, trajectory_time_120{};
    std::array<float, 4> vector_64{}, vector_96{}, vector_192{};
    bool flag_304{}, flag_308{}, flag_311{}, free_board_312{}, returning_board_313{}, flag_314{}, flag_315{}, flag_316{},
        hippy_hurdling_317{}, flag_318{}, flag_319{}, flag_320{}, hiding_board_321{}, dropping_board_322{},
        retrieving_board_323{}, flag_324{}, flag_328{}, flag_329{}, flag_330{}, trajectory_valid_331{}, flag_334{};
    // State flags of the common ProcessOutput 82DB7580..7790 the off-board families read: 77
    // (dismount request: the teleport's next state 500, Processed2496), 86 (BipedGround Fill), 87
    // (Processed2484 bit 10 IsStumbling).
    bool state_77{}, state_86{}, state_87{};
    // ==== moving object ==== OffBoard +0 / +4 / +8 / +C / +1C, PhysState_OffBoard_Pushing FillPhysOut 82D46FD0: the anim object
    // movement Z / X and force Z / X along the hands frame, and the animation crouch (0 in every other state: the reset).
    float anim_obj_mov_z_0{}, anim_obj_mov_x_4{}, anim_obj_force_z_8{}, anim_obj_force_x_12{}, anim_crouch_28{};
    // Biped contact correction (OffBoard 288 iff OffBoard 333): the listener's analog off-board input.
    std::optional<std::array<float, 4>> biped_correction;
    // OffBoard +128: the selected launch trajectory's velocity while 331 is set (82DB6E18; AddRunoutAttribs 82BBA5AC reads it).
    std::array<float, 4> vector_128{};
    // PhysOut +36's vector 144 / byte 164 (BipedGround Fill 82D32F10..F30, that state only): the walking velocity without its part
    // along the body's up. ProcessInput 82DB4A00..4A28 makes it Processed944 / 2488 bit 21, which a bail's Enter blends into the body.
    std::array<float, 4> walking_velocity_144{};
    bool walking_velocity_valid_164{};
    // ==== surfaces ==== the fields the special-surface publication 82DB8120 reads: the feet bytes 306 / 307
    // (BipedGround Fill / feet Fill 82D785F8) and BipedAir Fill's landing surface category 144 / height 148.
    std::array<bool, 2> flags_306_307{};
    std::uint32_t word_144{};
    float scalar_148{};
    // ==== end surfaces ====
    // ==== camera ==== the off-board trajectory the camera subject reads when 331 is set (publication.rs
    // CameraOffboardOutput: 92 duration, 152 time, 156 apex time, 160 / 176 launch normal / position, 192 / 208
    // landing normal / position, 224 heading, 240 apex) and LandingOnDeck's Ground322 (hippy jumping).
    float time_152{}, apex_time_156{};
    std::array<float, 4> vector_160{}, vector_176{}, vector_208{}, vector_224{}, vector_240{};
    bool hippy_jumping_ground_322{};
    // ==== end camera ====
};
// The Biped skeleton update's terminal reckoning call 82D8E3E0 (offboard skeleton_ground/state.rs
// finish_reckoning, ground_reckoning::update with r7 = 1) of the completed physics tick, made by this
// tick's reckoning (like KnownAirReckoning): the root's up / forward, blend 0.5.
struct BipedReckoningCall {
    std::array<float, 4> up{}, forward{};
    float blend{};
    bool reverse_stance{};
    float physical_body_spin{}; // Processed2812
};
// ProcessAnimAttributes 82BDA0D0 off-board subset of this tick's kind-0 attributes
// (scalar_attributes.rs, extended_attributes.rs, attribute_finalization.rs finish) and the
// AnimOut 10932 packet word.
struct OffboardAttributes {
    std::uint32_t flags_2476{}, flags_2480{}, flags_2484{}, flags_2488{};
    float offboard_turn_2680{}, offboard_magnitude_2684{}, biped_world_z_2688{}, biped_world_x_2692{};
    float look_x_2704{}, look_y_2708{};
    std::array<float, 2> offboard_jump{};
    float biped_start_angle_2936{}, biped_spin_angle_2940{}, biped_animation_time_2944{};
    float turn_scale_2908{1.f}, magnitude_scale_2912{1.f};
    std::array<float, 4> animation_end_com_2880{}, animation_translation_2864{};
    float animation_time_2896{}, animation_physics_blend_seconds_2904{}, cadence_end_percent_2900{-1.f};
    std::uint32_t packet_flags_10932{};
    std::int32_t air_dismount_revert_frames_10800{}; // AnimOut 10800: the AirDismounting revert frame count (bit 28 of 10932)
    float physical_body_spin_2812{}; // PhysBodySpin of this tick (82BDB970)
    // ==== moving object ==== OB_ObjectMvZ / X / Rot handlers 82BDBBC4 / 82BDBBE8 / 82BDBC0C (stored unnegated); MoveObject
    // 82D45318 reads them at 82D4546C / 82D45470 / 82D454DC as MoveObjectZ / X / Rot.
    float object_move_z_2784{}, object_move_x_2788{}, object_move_rotation_2792{};
};
// ==== end offboard ====

// PhysOut of the completed physics tick that the graphs read (ProcessOutput
// 82DB6EE8 reset + the selected state's FillPhysOut): State16 and the air
// fields of PhysicsAir Fill 82D34E90 / KnownAir Fill 82D36880. Reset values
// (82DE2F70..78): Air 184 = 0, Air 437 = false, Air 144 = world up, Air 32 = 0.
struct PhysicalPublication {
    std::uint32_t state_16{100};             // selected PhysicalStateId
    float air_184{};                         // time until collision (KnownAir), 4.0 latched (PhysicsAir)
    bool air_437{};                          // KnownAir valid
    std::array<float, 4> air_144{0.f, 1.f, 0.f, 0.f}; // landing normal
    std::array<float, 4> air_32{};           // KnownAir landing normal
    // PhysicsGround Fill 82D3A388 pointer+56 byte 168 (Animation168): the manual
    // controller's opposing-motion-without-correction byte (manual_exit). Reset false.
    bool manual_opposition_168{};
    // PhysicsGround Fill 82D3A388 (82D3A50C..548) pointer+52 byte 58: physics_mode AutoPushEnabled (layout +109) and
    // Processed2652 below physics_push +0 (8 m/s). Read by ActionGraphInputListener::Fill 825999F0. Reset false.
    bool auto_push_58{};
    // Grinds PhysOut (reset 82DE3518 + grind Fill 82D40EA0 + chromosome
    // 82DEE508, grind_state.hpp) and the grind selector flags of the completed tick.
    std::uint32_t grind_family_136{0xFFFFFFFFu};      // Grinds 136 (u32::MAX = reset)
    std::uint32_t grind_approach_268{};               // animation chromosome component 0
    std::uint32_t grind_trick_out_240{};              // classification 104
    bool grind_dropping_in_324{};                     // tipslide drop-in byte
    bool grind_tipslide_325{};                        // tipslide byte 325 (MotionGraph IsDropInWithoutTransition 82BA4268)
    bool grind_contact_318_322{};                     // Grinds 318 || 322
    std::array<std::uint32_t, 5> grind_name_156{};    // animation name (FastString words; filtered GrindState name)
    float grind_crouch_132{};
    std::int32_t grind_scorable_152{-1};
    bool air_443{};                                   // selector grind locked to middle (9653)
    bool air_452{};                                   // KnownAir Fill 82D36880: held in the air (Processed2468 bit 3)
    bool targeting_grind_213{};                       // KnownAir targeting grind (FilteredState 201)
    // ==== wipeout (wipeout_owner.hpp) ====
    // State flags of the common ProcessOutput 82DB7580..7790: 59 = Processed2468 bit 18, 63 = the
    // LandingOnDeck board flip (HOST false: no LandingOnDeck owner), 65 = IsWipeout 82DB9100,
    // 78 = IsRunout 82DB9188. Wipeout300 Fill 82D3EEE8 (state 300 only; otherwise the resets):
    // Skeleton599 / 548 / 496 / 500, Animation144 (82DE3F38 stores FLT_MAX) / 148, State82.
    bool state_59{}, state_63{}, state_65{}, state_78{};
    // ==== bails ==== State+83: written 1 by the Wipeout300 Fill (82D3EF84) and by the FootPlant Fill when its 626 || 627
    // (82D7112C); reset 0. With State75 clear it makes PlayerUI remap the left stick camera-relative (82898BC8..BE0).
    bool state_83{};
    bool wipeout_over_599{};
    float wipeout_collision_time_144{std::numeric_limits<float>::max()};
    float wipeout_no_support_time_548{};
    std::uint32_t wipeout_profile_148{};
    bool wipeout_below_surface_82{};
    float wipeout_hips_right_angle_496{}, wipeout_hips_up_angle_500{};
    // ==== end wipeout ====
    // ==== wallride (wallride.hpp) ====
    // PhysicsGround Fill 82D3A388 Ground316 (wall-ride exit, Ground+2720: the 82D38800 animated branch ran;
    // FilteredState 100 -> Air) and the common ProcessOutput 82DB7044 Air 444 (the trajectory selection's
    // wall ride; prelanding override 825954C0). Reset false.
    bool ground_wall_ride_exit_316{};
    bool air_444{};
    // ==== end wallride ====
    // ==== plants (plants.hpp; common ProcessOutput 82DB7130..7180 and FootPlantManager Fill 82D71040) ====
    // Air 324 = the HandPlantManager animation flags (bits 28..31), Air 320 = its phase (FLT_MAX reset),
    // Air 448 / 212 / 208 = the footplant active / duration / contact time (reset 0).
    // `plants`: the plant owner published them (false: --host-plants, the old HOST zeros).
    bool plants{};
    std::uint32_t handplant_flags_324{};
    float handplant_time_320{};
    bool footplant_448{};
    bool footplant_left_449{}, footplant_right_450{}; // FootPlant Fill: planted toe 15 / 19
    std::uint32_t footplant_surface_224{};
    float footplant_duration_212{}, footplant_contact_time_208{};
    // ==== end plants ====
    OffboardPublication offboard; // ==== offboard ==== (all zero without the off-board owner: the reset)
    // ==== surfaces (surfaces.hpp) ====
    // Collision+16 (Skateboard::FillPhysOut 82C02FE0: the wheel surface vote 82C08818) for the FilteredState
    // stairs counter; `surfaces` false (--host-surfaces, no riding outputs): HOST, the counter always advances.
    // Collision 3481 / 28 (82DB8120's water flag / height -> the next ProcessInput's Processed2488 bit 30 /
    // 2924) and the Wipeout300 Fill's Collision 3483 / 64 y that 82DB8120 reads. Reset 0.
    bool surfaces{};
    std::uint32_t collision_surface_16{};
    std::uint8_t collision_3481{};
    float collision_28{};
    bool collision_3483{};
    float collision_predicted_64_y{};
    // ==== end surfaces ====
};

// ==== wallride ==== BoardGround 82C07D20 of the completed tick (wallride.hpp RidingOutputs): the wheel
// normal (CollisionInfo+16 -> Ground96 / 80 -> Processed464) and the overall normal (CollisionInfo+0,
// Collision+32). nullopt (--host-wallride): the HOST mean lab contact normals.
struct BoardGroundObservation {
    std::array<float, 4> wheel_normal{0.f, 1.f, 0.f, 0.f};
    std::array<float, 4> overall_normal{0.f, 1.f, 0.f, 0.f};
    std::array<float, 4> deck_contact_normal{0.f, 1.f, 0.f, 0.f};
    std::uint32_t deck_audio_surface{};
    bool unridden{};
    // Per-part in_contact (wheels 0..3, trucks 4 / 5, deck 6) as FillPhysOut 82C02A80 publishes them:
    // Collision 3296..3299 / 3472 / 3475 / 3477. nullopt (--host-board-contacts): the lab contact list.
    std::optional<std::array<bool, 7>> part_contact;
};

// The grind states' Reckoning call of the completed physics tick (made by this
// tick's reckoning, like KnownAirReckoning): UpdateGrindStates 82D8E3E0 with
// the state's support normal, heading and smoothing (skate-core
// grind_forces/reckoning.rs), and Nonspecific Enter's spin pair reset.
struct GrindReckoningCall {
    std::array<float, 4> normal{}, heading{};
    float smoothing{};
    bool reverse_stance{};
    bool reset_spin{};
    // ==== skate3-phys ==== already run by apply_grind_reckoning inside the state update (G6): the graph tick
    // keeps the spin reset but does not repeat the reckoning.
    bool applied{};
};
// ==== skate3-phys ==== the reckoning frames after an in-update grind reckoning (the TickOutput fields it changes).
struct GrindReckoningFrames {
    std::array<std::array<float, 4>, 4> system{}, ground{};
    std::array<float, 3> up{}, ground_normal{};
};

// The KnownAir state's Reckoning calls of the completed physics tick, made by
// this tick's reckoning (the viewer runs the selected state's reckoning in the
// next graph tick): ResetBodyFlip 82D8E9E0 (KnownAir Enter / Exit), the Exit's
// spin speed / angle clear, then Update 82D35C58's BeginBodyFlip 82D8EAB0 and
// its UpdateAirStates 82D8DBD8 inputs (known_air.hpp ReckoningCall).
struct KnownAirReckoning {
    bool reset_flip{};
    bool clear_spin{};
    bool update{};
    std::optional<bool> begin_flip; // side
    std::array<float, 4> landing_normal{};
    float alignment_weight{}, body_spin_speed{}, body_flip_speed{};
    // ==== nate pop ==== already run by apply_known_air_reckoning inside the KnownAir update (TU3's order, 82D35C58): the
    // graph tick does not repeat it.
    bool applied{};
};
// ==== nate pop ==== the reckoning values after an in-update KnownAir reckoning (the TickOutput fields it changes).
struct KnownAirReckoningFrames {
    std::array<std::array<float, 4>, 4> system{};
    std::array<float, 3> up{};
    std::array<float, 4> heading{};
    float spin_angle{}, spin_speed{}, flip_requested_speed{};
    bool body_flipping{};
};

// One XInput slot as the native pad converter 8296D5F8 receives it.
struct PadState {
    std::uint16_t buttons{};
    std::uint8_t left_trigger{}, right_trigger{};
    std::int16_t left_x{}, left_y{}, right_x{}, right_y{};
    bool subtype_7{}; // XInput capability SubType == 7 (device byte 13)
};
using Pads = std::array<std::optional<PadState>, 4>; // nullopt = failed poll

struct Paths {
    std::filesystem::path asset_root; // contains private/stock/data/{anim,state,joystick}
    std::filesystem::path db_big;     // owned game data big/db.big (Attribulator vault)
    // AnimationProfile physics_mode (Processed2528 / packet 10928): 0 easy (default), 1 normal,
    // 2 hardcore: the player's difficulty, published as the packet's requested physics mode.
    std::size_t physics_mode = 0;
};
// The stock physics_mode collection keys, in the 82DB1B08 order.
inline const char* physics_mode_key(std::size_t index) {
    static const char* keys[5] = {"easy", "normal", "hardcore", "motorized", "test"};
    return keys[index < 5 ? index : 1];
}

struct TickOutput {
    std::array<research::PoseWords, 24> parts{}; // mapped physical parts, animation space (S3POSE03 layout)
    research::VectorWords com{};                 // part-weighted animation COM, animation space
    std::array<std::uint32_t, 24> com_weights{}; // the record mass fractions `com` uses (SkeletonState 4656.., 82BEBF88)
    research::JumpAttributes jump;               // ProcessAnimAttributes jump subset of this tick
    std::vector<std::string> attribute_names;    // ordered AnimOutPhysIn attribute list (MG then tree)
    std::vector<std::string> gestures;           // flick recognitions this tick ("name stick strength")
    bool hand_gesture = false;                   // a D-pad gesture plays (PhysOut Trick mCurrentGestureAnimData.mGesture is not 37)
    // ==== trick analyzer ==== GameInputManager 82696030 / UpdateInput 826962D8 for the On Screen Help analyzer: the right stick
    // as the recognisers saw it this tick (Y negated, dead zone) and the right-stick patterns they matched (FindMatch).
    std::array<float, 2> right_stick_sample{};
    std::vector<std::string> right_stick_matches;
    std::vector<std::string> intents;            // AG intents published this tick (name=value)
    std::string state, tree;                     // MotionGraph current state path and current tree
    std::string action_state;                    // ActionGraph current state path (--action-trace)
    std::uint32_t physical_state{}, filtered_category{};
    // HOST ballistic deck time-to-land against the last grounded deck height,
    // when valid. Published to the graphs only without a PhysicalPublication
    // (--host-air-owner); otherwise a diagnostic next to the published Air 184.
    std::optional<float> time_to_land;
    // ForcePhysics request of this tick (82BB2868 Begin writes Skeleton16420;
    // native_value 0 follow animation, 1 physics board, 2 animated board),
    // consumed once like frame.rs `force_mode.take()`.
    std::optional<std::uint32_t> force_mode;
    // ProcessAnimAttributes flag subset of this tick's kind-0 attributes
    // (extended_attributes.rs): 2472 DangerZone 0x8000, LateTrick 0x20,
    // NoDangerZone 0x10, ChristAir 0x40; 2480 FootJump 0x2000. jump /
    // PrepareJump are in `jump`.
    std::uint32_t attribute_flags_2472{}, attribute_flags_2480{};
    // scalar_attributes.rs: 2468 FrontFlip 0x80, BackFlip 0x40, Grabbing 0x20,
    // Wants{Left,Right}AirGrab 0x10; extended_attributes.rs 2488 OneFootIntent
    // 0x02000000 (read by KnownAir's CalculateBodyFlipSpeed).
    std::uint32_t attribute_flags_2468{}, attribute_flags_2488{};
    // Published ScoringTrick / grab / handplant names of this tick (motion.score_packet; encoded names, match with anim::encode_name),
    // flag bit 24 = a ScoringTrick node ran. The trick display consumes these; no points are decided here.
    std::optional<anim::AttributeName> score_trick, score_grab, score_handplant;
    std::string score_trick_name; // decoded scorable name for the retail audio-trick lookup
    std::uint32_t score_flags{};
    // ==== scoring ==== inputs of the TU3 ScoreModule port (score_feed.hpp): decoded grab / handplant names, this tick's
    // CalcLandingQuality 82DE61D0 result (the animation +167 / +96 / +84 / +92 fields CheckForAirSequenceReward 82DA3310
    // reads) and the skeleton COM velocity (Reckoning16; HOST deck velocity without a physical skater).
    std::string score_grab_name, score_handplant_name;
    bool landing_analyzed{};
    std::uint32_t landing_type{};
    float landing_side_speed{}, landing_spin{};
    std::array<float, 3> com_velocity{};
    // ==== stationary take-off ==== SystemReckoning +0 mDampedCentreOfMassVelocity (CentreOfMassFilter 82DE56B0: 0.75 old + 0.25
    // this tick's COM velocity), what TU3's scoring reads for a stationary take-off and a hippy jump (score_feed.hpp)
    std::array<float, 3> damped_com_velocity{};
    std::optional<float> audible_footstep_strength;
    float deck_impact{}; // Contacts +668: max of the last four deck contact acceleration samples
    std::uint32_t deck_audio_surface{};
    // Grind attribute subset (scalar_attributes.rs / extended_attributes.rs,
    // kind-0 attributes): 2476 ExitGrind 0x20000000, GrabWorld 0x00400000,
    // Entering/In/LeavingCoffin 0x40000000; 2484 IsDark 0x00200000, GrindTrick
    // 0x00100000; Processed2796..2808 PhysGrindTranslation / StabilityNudge /
    // UpDown / GrabMinHeight and Processed2720 Balance.
    std::uint32_t attribute_flags_2476{}, attribute_flags_2484{};
    float grind_translation_2796{}, grind_stability_nudge_2800{}, grind_up_down_2804{}, grind_grab_min_height_2808{};
    float balance_2720{};
    // ==== wipeout attribute subset (extended_attributes.rs / scalar_attributes.rs, kind-0 attributes) ====
    // 2468 Wipeout 0x40000; 2472 ControlledWipeout 0x80000, WipeOutRecover 0x100000; 2484 StrongWipeoutLegs
    // 0x10, StrongWipeoutArms 0x20, IsWipeoutPushOffImpulse 0x100, IsWipeoutPushOff 0x200, IsStumbling 0x400;
    // Processed2824 / 2828 WipeoutControlX / Y, 2916 / 2920 WipeoutGestureStickX / Y. Air 441's flip
    // request (Reckoning flip_requested_speed) for the air wipeout check.
    std::uint32_t wipeout_flags_2468{}, wipeout_flags_2472{}, wipeout_flags_2484{};
    std::array<float, 2> wipeout_control_2824{}, wipeout_gesture_2916{};
    float flip_requested_speed{};
    // ==== end wipeout ====
    // ==== slide/revert (kind-0 attributes) ====
    // scalar_attributes.rs Slide: Processed2732 = -Slide (the power slide value; SlideGround 101 while
    // non-zero). attribute_finalization.rs accumulator: Revert marks a revert, RevertDir carries its
    // direction (default 1.0) and sets Processed2472 bit 21; Processed2744 = the direction only with
    // Revert, else the reset 0 (RevertGround 102 while non-zero).
    float slide_2732{}, revert_direction_2744{};
    std::uint32_t revert_flags_2472{};
    // ==== end slide/revert ====
    // ==== plants: extended_attributes.rs kind-0 subset: 2480 AnimSkateboard 0x4000, OneFootAir 0x04000000,
    // FootPlanting 0x00800000, NewHandPlant 0x20000000, AnimCommittedHandPlant 0x10000000; BodyAdjustX / Z ====
    std::uint32_t plant_flags_2480{};
    std::array<float, 2> body_adjust{};
    // ==== end plants ====
    OffboardAttributes offboard; // ==== offboard ====
    bool riding_fakie{}; // the completed packet's byte 10372 (grind chromosome fakie 155)
    bool riding_switch{}; // ==== scoring ==== the completed packet's riding_switch (PhysicalStance second word)
    bool regular_stance{}; // ==== trick analyzer ==== the packet's regular_stance (animation PhysOut +0x9E is_regular_stance)
    // Processed2640: -BodySpin attribute of this tick (KnownAir body spin input).
    float body_spin_2640{};
    std::array<float, 4> reckoning_heading{}; // ReckoningFrames heading (Reckoning1200)
    // Processed2636: clamped stock action 65 (signed left-stick Y) of this tick.
    float transition_action_2636{};
    // Wheel normal (Ground96 -> Processed464: BoardGround via set_board_ground, HOST without) and the reckoning ground
    // frame (Reckoning752) used by this tick's reckoning.
    std::array<float, 4> wheel_normal{0.f, 1.f, 0.f, 0.f};
    std::array<std::array<float, 4>, 4> reckoning_ground{};
    // What the selected state's Update reads of the Reckoning (752 frame, 1216 normal, 1152 up: manual, heading, drag, pump, and
    // Processed416 / 2656). Ground runs its reckoning after those, so on such a tick these are the previous tick's.
    // GroundAnimation, Slide and Revert run it first and read reckoning_ground (research/PHYSICS_PARITY.md).
    std::array<std::array<float, 4>, 4> update_ground{};
    std::array<float, 4> update_ground_normal{0.f, 1.f, 0.f, 0.f}, update_up{0.f, 1.f, 0.f, 0.f};
    bool body_flipping{}; // Air 441 (air reckoning flip_active)
    bool body_flip_side{}; // Air 445 = reckoning +0x63D, BeginBodyFlip 82D8EAB0's side latched at the flip start
                           // (Processed2468 bit 7, CalculateBodyFlipSpeed 82D36038); published by 82DB70CC
    // Ground propulsion 82D948B8 for the next physics tick: the reference speed
    // change along the effective deck forward, requested by the graph's
    // push_contact event (strength 1). The viewer applies it with lab.add_velocity.
    std::optional<std::array<float, 3>> push_velocity;
    float push_speed{};
    // Diagnostics of the ported feedback producers (riding_reference.hpp).
    std::array<float, 8> conditioned_turn{}; // PhysOutAnimation 32..60
    float lateral_tilt{}, target_lean{}, pump_acceleration{};
    bool bumped{};
    std::array<float, 3> reckoning_up{}, reckoning_ground_normal{};
    // ==== nate pop ==== this graph tick ran a ground reckoning update, so reckoning_up is THIS tick's (TU3's Processed544
    // holds the previous tick's: the viewer swaps it in, main.cpp game_owner_tick)
    bool ground_reckoning_this_tick{};
    // Reckoning system frame (PhysOutSystemReckoning, columns X, Y, Z, translation):
    // the ground reckoning's output on the ground and in the takeoff, the air
    // reckoning's (UpdateAirStates 82D8DBD8, body spins included) in the air.
    std::array<std::array<float, 4>, 4> reckoning_system{};
    // Air reckoning spin pair (Reckoning 1572 / 1568, rad/s and rad): the body
    // spin speed published to body_tilt / landing quality, and its fixed-step angle.
    float air_spin_speed{}, air_spin_angle{};
    // Board flipped relative to the skater (a 180 shuvit): the deck X/Z are
    // negated for the effective transform (GetEffectiveTransform 82C01BF8).
    bool board_flipped{};
    // ProcessAnimAttributes steering inputs of this tick (negated Turn / HardTurn /
    // Balance scalars, Processed2468 bit 27 push contact) for the ported steering.
    float steering_turn{}, steering_hard_turn{}, steering_balance{};
    bool push_contact{};
    // REF truck targets for this tick's physics (SkateboardBody 7680/7684, radians).
    std::array<float, 2> truck_targets{};
    float truck_tilt{}; // SkateboardBody filtered steering tilt, radians (AudioState +264).
    // This tick's evaluated animation locals (SQTtoLocal 828CE348 per hierarchy bone,
    // axes X, Y, Z then translation): the base of the render pose (render_pose.rs).
    std::vector<std::array<std::array<float, 4>, 4>> pose_locals;
    bool doing_trick{};
    // ==== hands ==== Retail finger animation of this tick (hand_animation.hpp; DispatchHandsFaceAnim 82593318):
    // [0] left, [1] right; locals are hand-bank hierarchy locals (roots relative to the body hand bone).
    struct Hand {
        std::vector<std::array<std::array<float, 4>, 4>> locals;
        std::uint32_t poses{}, stream_words{};
        bool failed{};
    };
    std::array<Hand, 2> hands;
    bool hands_mirrored{}; // a Mirror node set the blend-pose buffer's flag: each hand reads the other's stream
    // ---- foot IK inputs (foot_ik.hpp, skate-game physics/foot_ik.rs update) ----
    // This tick's animation hierarchy globals (packet hierarchy): the IK's original
    // joints and its reparented targets.
    std::vector<std::array<std::array<float, 4>, 4>> pose_globals;
    // ProcessedPhysIn2560 (contact_events.rs): hierarchy index of the last active
    // kind-3 bone event's payload bone, -1 when the name is absent, 0 (the
    // ProcessedPhysIn reset) without an event.
    std::int32_t contact_bone_2560{};
    // ---- PhysicsGround riding inputs of this tick (ground_riding.hpp, main.cpp ground update) ----
    // ProcessAnimAttributes 82BDA0D0 scalars / flags of this tick (scalar_attributes.rs,
    // contact_events.rs) and the graph skater's ground producers.
    struct GroundInputs {
        float balance_2720{}, spin_2672{}, brake_2728{}, turn_2676{}, raw_turn_2712{}, hard_turn_2716{};
        float push_target_2608{};       // push_contact speed (strength 1), contact_events.rs
        float board_at_y_delta_2768{};  // skeleton_motion.rs publish_adjusted_board (animation board part Z.y delta)
        float heading_adjust_2740{};    // CalculateHeadingAdjustFactor 82DB5E10
        float pumping_absorption_56{}, pump_acceleration{}; // Pumping +56 / +48 of this tick
        bool intentional_pumping{};     // the last ground update's pump was the player's (Ground +324)
        // 2468: push_contact 27/26/25/24, brake_contact 28/30/23, ManualBrake 29, Carving 31;
        // 2472: NoInput 23, InCoffin 0, EnteringCoffin 1; 2476: PlayerControlledPump 1, GrabWorld 22,
        // PlayingLanding 28, coffin 30/31.
        std::uint32_t flags_2468{}, flags_2472{}, flags_2476{};
        bool mirrored_2476_bit2{};      // packet flag 10370 (effective animation transform 82DB4xxx)
        float wobble_tilt{};            // tilt after SpeedWobble (diagnostic)
        bool wobble_active{};
        // --wobble-trace diagnostics: SpeedWobble 82C0DBE8's inputs (tilt before it, Processed2612, the 82D38838 COM height)
        // and the activation threshold it compares the speed with.
        float wobble_tilt_in{}, wobble_speed{}, wobble_com_height{}, wobble_threshold{};
        float wobble_time{}, wobble_amplitude{}, wobble_displacement{}; // SpeedWobble +16 / +36 / +40 after the update
    } ground;
};

// Foot IK observations the graphs read (skate-game animation_phase.rs), from the
// IK owner of the completed physics tick: the IK's per-update support failure
// (SkeletonIK3185 -> push/brake disable) and the Skeleton Fill 82BE1D98 toe
// positions (physical toe parts 19 / 15 through the adjacent inverse part
// frames) for the air leg extension.
struct FootIkObservation {
    bool support_failed_this_update{};
    std::array<std::array<float, 4>, 2> toes{}; // {right toe, left toe}
};

class GraphSkater {
public:
    // Loads the stock banks and graphs (asset_root), the db.big settings and the
    // seven stock PAT files. Returns nullptr and sets `why` when any input is
    // missing or fails to load; the viewer then falls back to the bind pose.
    static std::unique_ptr<GraphSkater> load(const Paths& paths, const research::SkaterProfile& profile,
                                             const research::DeckProfile& deck, std::string& why);
    ~GraphSkater();
    GraphSkater(const GraphSkater&) = delete;
    GraphSkater& operator=(const GraphSkater&) = delete;

    // One fixed tick: pad -> input module -> AG intents, observations from the
    // completed lab output, SkaterAnimation::advance, pose -> parts, jump
    // attributes. Throws std::runtime_error with the graph diagnostics.
    // air_suggested_normal: PhysicsAir advance (82D346C0) reads the air
    // trajectory selector's suggested landing normal (selector.suggested_normal()
    // after its update this tick) for the air reckoning; nullopt = no suggestion,
    // the current landing normal (Reckoning1152, the reckoning up) is used.
    // Read only in PhysicalPhase::air.
    // publication: the game's PhysOut of the completed tick (state selection,
    // PhysicsAir / KnownAir air fields); nullptr = the HOST owner (state 100 /
    // 200 from `phase`, ballistic time-to-land).
    // known_air: the KnownAir Reckoning calls of the completed tick (nullptr:
    // none; the air phase then runs the PhysicsAir reckoning inputs).
    // grind: the grind states' reckoning call of the completed tick (required in
    // PhysicalPhase::grind).
    // biped: ==== offboard ==== the Biped skeleton update's reckoning call (PhysicalPhase::biped).
    TickOutput tick(const research::DeckLab& lab, PhysicalPhase phase, const Pads& pads, std::size_t device,
                    std::optional<std::array<float, 4>> air_suggested_normal = std::nullopt,
                    const PhysicalPublication* publication = nullptr, const KnownAirReckoning* known_air = nullptr,
                    const GrindReckoningCall* grind = nullptr, const BipedReckoningCall* biped = nullptr);
    // The db.big collections loaded for the graphs (settings of the viewer's
    // physical-player owners).
    const anim::StockCollections& collections() const;
    // ==== hands ==== the retail hand banks (SkaterLeftHand / SkaterRightHand.abin) were found and loaded;
    // side 0 left, 1 right: hand hierarchy bone names (LEFTHANDTHUMB1, ...) and parents (-1: the body hand bone).
    bool has_hands() const;
    // ==== Party Play ==== the ActionGraph intent ForceBrake for the next ticks (ActionGraphIncludes/onboardgeneral.xml ForceBrake:
    // MG intents Brake + ForceBrake -> Brake.Stationary B_STAND_* -> MotionGraphIncludes/forcebrake.xml R_STAND_IDLE2_N_0_CYC, the
    // stand with a foot down). TU3 raises it for a pinned player (cMsgPinPlayer: AI.PinAI, ForceLocalPlayerStop; INFERRED link).
    void set_force_brake(bool on);
    // ==== score parity ==== the landing grade the scoring module reads (out.landing_*; research/SCORE_PARITY_CLIPS.md
    // "Round 3"). true (default): graded on the first ground tick AFTER the touchdown tick, with that tick's deck velocity,
    // deck forward and contact normal and the touchdown tick's air spin, which matches the retail recording's touchdowns
    // (the deck velocity has already turned toward the board). false: the touchdown tick itself (the animation's copy).
    void set_landing_grade_next_tick(bool on);
    const std::vector<std::string>& hand_bone_names(std::size_t side) const;
    const std::vector<std::int32_t>& hand_bone_parents(std::size_t side) const;
    std::vector<std::array<std::array<float, 4>, 4>> hand_rest_locals(std::size_t side) const; // the hand bank RIG_TPOSE
    const anim::AnimationMetadata& metadata() const; // ==== offboard: the stock ABIN clip metadata (Biped clip metrics) ====
    // Render pose inputs (render_pose.rs / skeleton_output 82DB95E8): the animation
    // hierarchy's bone names and parents, its RIG_TPOSE rest globals (animation space),
    // and per physical part the hierarchy bone and forward physics frame
    // (ProcessData 82BD8BB4: part = bone global x physics frame).
    const std::vector<std::string>& bone_names() const;
    std::vector<std::int32_t> bone_parents() const;
    std::vector<std::array<std::array<float, 4>, 4>> rest_globals() const;
    std::array<std::size_t, 24> part_bones() const;
    std::array<research::PoseWords, 24> part_physics_frames() const;
    // The skeleton root (animation_to_world of SkeletonRootFrames 82BE0318,
    // skeleton_root.hpp) completed by the previous physics tick. The next tick
    // reads its effective X/Z (GetEffectiveRoot 82BE3650: negated while the
    // packet is mirrored, Processed2476 bit 2) for the riding conditions, the
    // fakie board axis and the off-board analog input; before the first root
    // they fall back to the effective deck (HOST).
    void set_skeleton_root(const std::array<std::array<float, 4>, 4>& animation_to_world);
    // ==== shove ==== (user 2026-11-21: RB off board hits a pedestrian with the board in hand, pushes him without) TU3's shove probe
    // (PhysicalPlayerHiLOD 82DB3CE8 -> 82D7A440 / 82D7A670 / 82D7A770, research bugfix-nov20b-rbhit.md): while state flag 86 holds
    // (RB with no grabbable prop) the host answers `shove_query` with the first pedestrian in reach of the point 0.8 m ahead
    // (LivingWorld::Manager 826BED80); a strike in the clip's Shoving window gives a hit (82DB7E38 / 82DB7FC0) the host takes.
    struct ShoveTarget { std::uint32_t id = 0; std::array<float, 3> position{}, velocity{}; };
    struct ShoveHit { std::uint32_t id = 0; std::array<float, 3> velocity{}; };
    std::function<std::optional<ShoveTarget>(const std::array<float, 3>& point)> shove_query;
    std::optional<ShoveHit> take_shove_hit();
    // ==== skate3-phys ==== a marker / location return's board target while its reset ticks run (the Skate 2 port's
    // Skate 3 animation_phase.rs / controls.rs graph_offboard): the off-board byte State75 the graph, the gestures and
    // the stick remap read comes from it instead of the published category. nullopt: the published category.
    void set_manual_board_target(std::optional<bool> on_board);
    // ==== mount-stance DIAGNOSTIC ==== POSE_CMDS / POSE_BONES / POSE_FROM / POSE_TO lines on stdout every tick: the pose
    // commands and the bones the off-board hand adjust reads (--board-offset-trace).
    void set_pose_trace(bool on);
    // ==== career story ==== an AI skater (the physical follow leader, physical_leader.hpp): these Action-graph intents replace the
    // pad's for the next tick only (PathController::GenerateActionGraphIntents writes the intents a pad would, Actor 82594310).
    void set_intent_override(std::optional<anim::input::IntentMap> intents);
    const std::vector<anim::Sqt>& pose_sqt() const; // ==== career story ==== the evaluated animation locals (SQT) of the last tick
    // Foot IK observations for the next tick (nullopt, --host-foot-ik: the old
    // HOST values, support false and the record's toe-part translations).
    void set_foot_ik(std::optional<FootIkObservation> observation);
    // ==== wallride ==== BoardGround 82C07D20's normals for the next tick (nullopt: HOST lab contact means).
    void set_board_ground(std::optional<BoardGroundObservation> observation);
    // ==== nocomply-speed ==== --host-reckoning-order: keep the viewer's extra ground reckoning update at a
    // 103 -> 601 / 602 entry (the old behaviour; diagnostic A/B).
    void set_host_reckoning_order(bool host);
    // A take-off (GroundAnimation 103 after ground / slide / revert) keeps the heading of TU3's last ground update, a tick
    // older than the viewer's: undo the viewer's last heading step. Returns the new reckoning system frame (nullopt: nothing
    // to undo, or --host-reckoning-order).
    std::optional<std::array<std::array<float, 4>, 4>> undo_takeoff_heading_step();
    // ==== nate pop ==== --host-reckoning-attributes: run the ground reckoning on the previous tick's animation attributes
    // (Balance, coffin) instead of this tick's (the old order; diagnostic A/B).
    void set_host_reckoning_attributes(bool host);
    // The completed presentation camera frame's basis columns (right, up, forward) for PlayerUI's
    // off-board left-stick remap 82898D20 (skate-game physics/controls.rs). nullopt: no camera rig
    // (HOST: the raw stick reaches the off-board intents).
    void set_camera_basis(std::optional<std::array<std::array<float, 3>, 3>> basis);
    // The player is pinned (TU3 Actor+0x770 bit 0x04000000, cMsgPinPlayer 0x7949DAC1 -> PlayerUI::ReceivePinMsg 82899C90 ->
    // SkaterManager::OnCommand 82597A70 case 7): Actor::GenerateActionGraphIntents 82594310 then skips the pad Fill and sets
    // ForceBrake = 1 (the open-world dropper's flow 122 waits for the skater to stop under it).
    void set_pinned(bool pinned);
    // ==== career story ==== Actor+1908, the inputs a challenge's EnableInputRestrictions takes from the skater (82592510 -> the
    // action listener's Fill; bit 2 also the transition action, 82DB4330). 0: none.
    void set_input_restriction(std::uint32_t mask);
    // Scripted flick: the stock pattern's coordinates (controller Y, i.e. the
    // authored Y negated) from the loaded PAT file, nullopt when absent.
    std::optional<std::vector<std::array<float, 2>>> pattern(const std::string& file, const std::string& name) const;
    // Reset/drop: the actor keeps its graph state (the reference teleport path
    // is not ported); only the HOST trackers (filtered state, time-to-land
    // plane, ground normal) restart.
    void reset_host_trackers();
    // ==== teleport-respawn ==== ResetSystems 82DB92D0's reckoning part, run by TeleportPlayerNow 82DB8998 (82DB8D38) after
    // Skateboard::TeleportReset placed the board: Reckoning::Reset 82D8C3A8 (+1136 / 1152 / 1168 / 1216 = J, +1184 / 1248 / 1264 = 0,
    // the spin pair 1568..1580 = 0; the filters keep their history), then the board root part's transform re-seeds it
    // (GetTransform 82DB9310): +1136 = J (the dynamic up, 82DB9344) and +1200 = the board's Z axis (the heading, 82DB9348), and UpdateGroundStatesFixedHeading
    // 82D8C8F0 runs on 82D8E5C0's inputs. The heading is kept (fixed), so the frames' CalculateTransform faces the new board.
    // Returns the system frame the skeleton root then reads (UpdateGroundSkateboard 82BDF7C0 -> UpdateRootTransforms 82BE0318).
    std::array<std::array<float, 4>, 4> reset_reckoning(const std::array<float, 4>& board_forward);
    // ==== wipeout: WipeoutGround Enter 82D3B5E8 zeroes the ground steering targets ====
    void zero_truck_steering();
    // ==== plants: the HandPlant Update's Reckoning::update_plant 82D8E1C0 call (plant up, heading) of the
    // completed physics tick, made by the next tick's reckoning in PhysicalPhase::plant ====
    void set_plant_reckoning(const std::array<float, 4>& up, const std::array<float, 4>& heading);
    // ==== grind trick: the GrindTrick Update's heading turn (82D33884..38E4, Skeleton12048's rotation columns
    // X / Y / Z) of the completed physics tick, made by the next tick's reckoning in PhysicalPhase::grind_trick ====
    void set_grind_trick_reckoning(const std::array<std::array<float, 4>, 3>& trajectory_rotation);
    // ==== respawn ==== the actor's checkpoint stance: 82592B68 (the physical leading foot, fakie
    // inverted) for the history and its reply, and 82592C08 / 82B97350 (save 15200, consumed by the
    // teleport graph's ResetToGivenStance) for the selected checkpoint's stance.
    void set_natural_stance(bool regular); // Character customisation, independent of checkpoint foot.
    void set_customisation(bool regular, int style); // Create-A-Skater record stance (+8208) and style (+8212)
    void set_posture(int posture); // ==== skate3-phys ==== the record's riding posture (1 stiff, 2 slouch / hunched, 3 buff)
    // ==== skate3-phys ==== G6: UpdateGrindStates 82D8E3E0 run now, inside the grind Update (the Skate 2 port's Skate 3
    // grind/advance.rs reckon(): first for 400..405, last for 701), so the same tick's substate and ground skeleton
    // update (82BDF530) read this tick's reckoning, as in TU3; returns the frames for the caller's TickOutput copy.
    GrindReckoningFrames apply_grind_reckoning(const GrindReckoningCall& call);
    // ==== nate pop ==== KnownAir Update 82D35C58 runs BeginBodyFlip / UpdateAirStates (82D35C9C, 82D35E20) before its
    // trajectory follow and skeleton update (82D35E28, 82D35E38): the viewer's KnownAir update calls this right after
    // known_air::update so this tick's root, board target and post-physics checks read the turned reckoning, as in TU3.
    KnownAirReckoningFrames apply_known_air_reckoning(const KnownAirReckoning& call, float dt);
    // ==== nate pop ==== The landing tick's ground reckoning. TU3 selects PhysicsGround in the tick the air ends: the old
    // state's Exit (KnownAir 82D35920: ResetFlipping, the spin clear), the Enter 82D37538, then PhysicsGround's Update runs
    // the ground reckoning in that same tick, before the skeleton root is placed. The graph tick runs the reckoning of the
    // state the tick STARTED in, so the first ground update came one tick late (MEASURED: after every landing the root's
    // lean followed TU3's one tick behind). The viewer calls this right after a selection that leaves 200 / 201 for a
    // ground state; `exit_call` = the pending KnownAir Exit resets (applied here, as TU3's Exit). Returns the frames for
    // the caller's TickOutput copy (system / up / heading; `applied` false when this graph tick kept no ground input).
    KnownAirReckoningFrames apply_ground_entry_reckoning(const KnownAirReckoning* exit_call, bool* applied = nullptr);
    // A selection that leaves a ground state for 200 / 201: TU3 runs only the selected state's reckoning, so the ground update
    // this graph tick ran for the state it started in does not exist there. Takes it back (research/PHYSICS_PARITY.md).
    KnownAirReckoningFrames undo_ground_reckoning();
    // PhysicsAir Update 82D346C0: trajectory, UpdateAirStates (82D349A0), then the skeleton update. Called after the trajectory
    // step, so this tick's root reads this tick's reckoning; the next graph tick does not repeat it.
    KnownAirReckoningFrames apply_physics_air_reckoning(const KnownAirReckoning* exit_call, const std::optional<std::array<float, 4>>& suggested_normal,
                                                        float state_timer, float dt);
    // Pumping 82D8F228, run by the selected state's Update (Ground 82D37EA8, Revert 82D436A0: Ground before its reckoning, Revert after), and reset by
    // Ground Enter / Exit (82D378DC / 82D37B58). Fills this tick's pump values in `out`; the next graph tick reads the crouch. From the
    // first call the graph tick no longer runs it itself. animated_board_z: Skeleton15984, the last tick's root x animation board Z.
    void update_pumping(TickOutput& out, const std::array<float, 4>& deck_position, const std::array<float, 4>& deck_z,
                        const std::array<float, 4>& animated_board_z, bool revert, float dt);
    void reset_pumping();
    // The truck steering (82C040F0) again for the state selected after the graph tick: TU3's selected state runs it in its Update, the
    // graph tick ran it for the state the tick started in. ground / slide steer, any other phase relaxes the trucks to straight.
    void steer_selected_state(TickOutput& out, PhysicalPhase phase);
    void set_truck_tightness(float tightness);      // Processed2760: the record's truck tightness (+8196)
    // ==== speed wobble ==== HOST tuning (config.ini [dev], research/SPEED_WOBBLE.md): strength x the mode's amplitude multiplier
    // and the SpeedWobble+36 the turn conditioner reads (0 = no wobble), start_offset m/s added to the mode's activation term.
    // 1 / 0 = TU3.
    void set_speed_wobble_tuning(float strength, float start_offset);
    // ==== play mode ==== Game Settings > Play Mode in place (no reload): the mode-keyed settings load() read again for `mode`
    // (0 easy, 1 normal, 2 hardcore). The caller sets the speed wobble again.
    void set_physics_mode(std::size_t mode);
    void set_gesture_selections(const std::array<std::uint32_t, 4>& up_down_left_right); // the record's D-pad gestures (+8220..+8232)
    std::uint32_t checkpoint_stance() const;
    std::uint32_t natural_checkpoint_stance() const; // ==== Party Play ==== the natural stance's leading foot (1 regular, 0 goofy)
    void request_checkpoint_stance(std::uint32_t foot);
    // ==== end respawn ====

private:
    struct Impl;
    static void run_grind_reckoning(Impl& I, const GrindReckoningCall* grind); // ==== skate3-phys ==== G6
    static void run_known_air_reckoning(Impl& I, const KnownAirReckoning& call, bool flipped, float body_spin_2640,
                                        float physical_body_spin_2812, const std::array<float, 4>& com_to_deck, float dt); // ==== nate pop ====
    static void run_known_air_resets(Impl& I, const KnownAirReckoning& call); // ==== nate pop ====
    static void run_physics_air_reckoning(Impl& I, const std::optional<std::array<float, 4>>& suggested_normal, float state_timer, bool flipped,
                                          float body_spin_2640, float physical_body_spin_2812, const std::array<float, 4>& com_to_deck, float dt);
    static KnownAirReckoningFrames reckoning_frames(const Impl& I);
    explicit GraphSkater(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};

} // namespace skate3::viewer::graph_skater
