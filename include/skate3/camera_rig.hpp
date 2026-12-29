// Retail Skate 3 normal gameplay camera (Low angle): CameraMan, shot tree, compass, anchors, rig trackers, framing.
// A C++ port of the readable Skate 3 candidate in the Rust recomp (skate-core/src/camera, skate-game/src/camera), which is
// itself written from TU3 82DF..82E0 listings; data comes from the private S3CAM01 profile (skate3_camera_profile, retail
// db.big camera classes). Plain float math (not the VMX-exact helpers). See research/CAMERA.md.
#pragma once
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace skate3::research {
using CamVec = std::array<float, 3>;

// Camera-owned PointGraph scalar evaluator (TU3 82481E10); independent of the physics orientation port.
struct CameraPointGraph8 {
    std::array<float, 8> x{}, y{};
    float evaluate(float input) const;
};

// What the physics/animation owners publish for one camera tick (Rust CameraSubjectSnapshot). Positions are world space.
struct CameraSubject {
    // Physical deck frame (effective basis columns x, y, z = forward) and position.
    CamVec deck_position{}, deck_x{1, 0, 0}, deck_y{0, 1, 0}, deck_z{0, 0, 1};
    CamVec velocity{}, angular_velocity{};
    CamVec up{0, 1, 0}, ground_normal{0, 1, 0};             // reckoning up; last-valid ground normal
    CamVec com{}, damped_com{}, hips{}, head{}, left_foot{}, right_foot{};
    CamVec board{};                                            // skeleton root position (board under the skater)
    // Trajectory (air) publication.
    bool trajectory_valid = false;
    CamVec launch_position{}, launch_normal{0, 1, 0}, landing_position{}, landing_normal{0, 1, 0}, apex_position{}, trajectory_heading{0, 0, 1};
    float trajectory_time = 0.f, trajectory_duration = 0.f, apex_time = 0.f;
    // Physics state.
    bool in_ground_physics = true, wiping_out = false, pushing = false, pushable_speed = false, off_board = false, reset = false;
    float pumping_acceleration = 0.f;
    // Animation / input.
    std::array<float, 4> steering{};                           // conditioned turn[4], conditioned turn[3], input turn, input kickturn
    // Stance mirroring (CameraMan::PreUpdate 82DFEC10: mirrored = Subject+669 != Subject+661): the skater animation's mirrored
    // stance (SkaterAnim bit 30, 82B97140; set for a regular rider, toggled by switch) and IsRidingFakie (PhysOut+56 byte 155).
    bool mirrored_stance = false, riding_fakie = false;
    bool preparing_to_jump = false, manual = false;
    float time_since_input = 0.f;
    // Camera positioner floor clamp (player state flag 81 / surface height) and the gravity the avoidance trajectories fall with.
    bool clamp_height = false;
    float floor_height = 0.f;
    CamVec gravity{0, -9.8f, 0};
    // ==== camera ==== skate-game camera/publication.rs: the subject's own skeleton root and the stock graph inputs the
    // OffBoard / HandPlant branches read. root_valid: root_x/y/z (with `board` its translation) are the effective
    // skeleton root (PhysOutSkeleton432, 82BE3650); otherwise the deck frame stands in for it (the HOST on-board
    // subject). use_skeleton_root: State75 (category 500), so 82DF80D8 publishes the root instead of the delayed
    // physical transform. graph_branches: the host publishes the CameraGraphSubject flags below (false: the graph
    // runs only its OnBoard air / ground states, as before).
    bool root_valid = false, use_skeleton_root = false, graph_branches = false;
    CamVec root_x{1, 0, 0}, root_y{0, 1, 0}, root_z{0, 0, 1};
    bool offboard_air = false, onboard_air = false, running_out = false, handplant = false, hippy_jump = false, hippy_hurdle = false,
         moving_object = false, dropping_in = false;
    // ==== skate3-offboard ==== cameragraph_low.xml OnBoard "HighBoneless" / "FootPlant*" / "Boneless" (the Skate 2 port's
    // Skate 3 camera/publication.rs graph subject): SkaterIsPerformingFootPlant = physics state 601; SkaterIsPerformingBoneless
    // = Processed2480 bit 11, the PushTricking animation attribute (camera_output.rs trick_125; extended_attributes.rs), which
    // the no comply (push, then ollie) and the boneless clips carry.
    bool footplant = false, boneless = false;
    // ==== speed camera ==== cameragraph_low.xml OnBoard "Road" (SkaterIsOnRoad: GlobalConditionData+36, the RAIN road
    // network contains the subject's XZ; 82DF5EF0 / 82DF68FC / 826B3B18, tools/deck_viewer/camera_road.hpp). Checked after
    // Boneless and before Ground, so on a road the speed camera is bl_road (bl_chase up to 8 m/s, bl_road_fast from 15).
    bool on_road = false;
    // ==== camera ==== the look stick, Subject+576 (setter vtable +120, getter +472): 82DF69C0 publishes PhysOutSkeleton
    // +552 / +556 (= Processed2704 / 2708, this tick's OB_LookAtX / Y attributes; 82DB75CC..75EC), X negated by the
    // front-end option byte 193 and Y by 192 (camera globals +24 / +25, 82DF76DC..7734). The compass orbit (heading 6),
    // the FreeCamManager pitch and blend types 17 / 18 / 19 read it. Zero = the stick centred (or not published).
    std::array<float, 2> look{};
    // ==== bails ==== cameragraph_low.xml "WipeOut" (checked before OffBoard / OnBoard): IsWipingOut reads `wiping_out`;
    // IsBrokenBoneSlowMo reads `broken_bone_slowmo`; IsWipeoutBodyTweak compares `wipeout_body_tweak` (the wipeout
    // control profile: 0 free fall, 1 cannon ball, 2 judo kick, 3 swan dive, 4 torpedo). research/BAILS.md "Camera".
    // wipeout_branch: the host publishes these (false: the graph skips WipeOut, as before).
    bool wipeout_branch = false;
    bool broken_bone_slowmo = false;
    unsigned wipeout_body_tweak = 0;
    // ==== bails ==== Subject+685 (PhysOut Air+452: the Wipeout300 Fill sets it while its retained-velocity flag is on,
    // 82D3F008) and Subject+560 (Collision+64 = the wipeout's predicted impact position): the follow compass (heading 7,
    // 82DF4608) then aims at the look target; 452 also gates 82DFE5CC and the reference-height smoothing 82E040C4.
    bool fixed_in_air = false;
    CamVec compass_look_target{};
    // ==== camera ==== PhysOut Air +184 (KnownAir: the predicted time until the landing), which SlowMotionController::Update
    // 82BB1EE0 reads through the entity's physical (+1808, vtable +92, +8); 0 = none.
    float predicted_air_time = 0.f;
    // ==== high camera ==== the Options "Camera Angle" (GameSettings +0xBC = ProfileBackEnd +188): 0 Low, 1 High. CameraManager's
    // update 8252FEB0 copies it into the camera globals (*(0x83085450) +20) every update (unless a forced type, +972 != 2), and
    // Default_cameragraph runs CameraLow (IsCameraTypeActive 82DF4F70 type 0, or observer mode) or CameraHigh (type 1):
    // cameragraph_low.xml / cameragraph_high.xml (research/CAMERA.md "High camera").
    unsigned camera_type = 0;
    // SkaterIsSkitching (Subject+648). The port has no skitching yet: false.
    bool skitching = false;
    // ==== high camera ==== the grind publication (PhysOut Grinds of the completed tick, publisher 82DF69C0): `grinding` =
    // Grinds +316 (Subject+670: the rig's height mode 2, SkaterIsGrinding / SkaterWasGrinding), `grind_direction` = Grinds +0
    // (the grind state's direction, Subject+384: what GrindInclineAngle measures), `grind_ledge` = Grinds +320 (the geometry
    // is a ledge, Subject+671) and `grind_high_side` = Grinds +112 (the ledge's high side, Subject+416). 82DF8E80 decides the
    // ledge side from those and the deck velocity (`velocity`, SkateboardMotion +80 = Subject+256) when a grind starts.
    bool grinding = false, grind_ledge = false;
    CamVec grind_direction{1, 0, 0}, grind_high_side{};
    // ==== career story ==== Subject+689: the "KILLED IT" stamp hits (Mission.SetKilledItShakeActivation 825C0178). CameraMan::PreUpdate
    // 82DFEAA8 then shows the second shake recording (camera/2.shk, on 50 times the speed) instead of the first.
    bool killed_it_shake = false;
};

// ==== camera ==== Sk8::Behaviours::SlowMotionController (Begin 82BB1DD8 / Update 82BB1EE0 / End 82BB20A8), the Low graph's only
// one: Air.MegaParkAirBugFix (PredictedAirTime > 2 s, not after a grind). Its attributes are slowmotion_controller/default (layout:
// timescale PointGraphData16 x +0x00 / y +0x40, fps_at_scale_one +0x80), which the host reads from db.big.
struct CameraSlowMotionSettings {
    std::array<float, 16> x{}, y{};
    float fps_at_scale_one = 60.f;
};
// cMsgSetSimRate (+0x10 fSimTime, +0x14 TicksOfSlowMotion) as the controller posts it; the host's Simulation applies it.
struct CameraSimRate {
    float sim_time = 1.f / 60.f;
    int ticks = 0;
};

struct CameraView { CamVec position{}; float yaw = 0.f, pitch = 0.f, roll = 0.f, fov_y = 1.f; }; // pitch + looks up, radians

struct ShotParams {
    float distance = 2.f, lens_length = 12.f;
    std::array<float, 4> smoothing{.8f, .8f, .8f, .8f};       // direction, elevation, yaw, pitch
    std::array<float, 10> weights{0, 0, 0, 0, 1, 0, 0, 0, 0, 0};
    float board_offset = 0.f, heading = 3.14159265f, elevation = 0.f;
    std::array<float, 3> framing{};                            // roll, yaw, pitch (radians)
    bool follow_in_air = true, mirror_for_stance = true, snap = false, use_previous = false, use_drop_predictor = false, use_free_stick = false, avoidance_override = false;
    float blur = 1.f, transition_blur = 1.f, opacity = 1.f, world_heading = 0.f;
    unsigned collision_hint = 0, anchor = 0, compass_north = 0;
    std::array<float, 4> arm{0, 0, 0, 1}, camera_orientation{0, 0, 0, 1};
};
struct ShotDefinition {
    std::string name;
    unsigned type = 0, transition_units = 0, blend_type = 0;
    ShotParams shot;
    float transition_time = .5f, blend_value = 0.f, blend_smoothing = 0.f;
    std::array<std::string, 3> children;
    std::array<float, 3> blend_points{};
};

struct TrackerLimits { // ScalarTrackerParameters
    float umbra = 0.f, penumbra = 0.f, speed = 0.f, accel_min = 0.f, accel_max = 0.f, smooth_min = 0.f, smooth_max = 0.f;
    bool overshoot_zeroes_velocity = true;
};
struct ScalarTracker {
    float target = 0.f, position = 0.f, velocity = 0.f, acceleration = 0.f, acceleration_clamp = 0.f, smoothing = 0.f;
    void update(float dt, float target, const TrackerLimits&);
    void update_angle(float dt, float target, const TrackerLimits&);
};
struct VectorTracker {
    CamVec target{}, position{}, velocity{}, acceleration{};
    float acceleration_clamp = 0.f, smoothing = 0.f;
    void update(float dt, const CamVec& target, const TrackerLimits&);
};

struct AngleSettings { float speed = 0, accel_min = 0, accel_max = 0, umbra = 0, penumbra = 0, smoothing_min = 0; };
struct CameraSettings {
    AngleSettings heading, elevation, pan, tilt;
    CameraPointGraph8 latch_curve, input_curve, pan_curve;
    float anchor_speed = 0, anchor_accel = 0, latch_scale = 0, input_threshold = 0, input_scale = 0;
    float distance_speed = 0, distance_smoothing = 0, distance_accel = 0, min_distance = 0, min_distance_wipeout = 0;
    float pan_umbra = 0, pan_penumbra = 0, pan_min_smoothing = 0;
    float max_pitch = 0, roll_response = 0, steering_threshold = 0;
    float avoid_horizon = 0, avoid_heading_smoothing = 0, avoid_elevation_smoothing = 0, avoid_ease_out = 1, avoid_radius_padding = 0;
    std::array<std::array<float, 4>, 4> shake_amplitude_curve{}, shake_frequency_curve{};
    float shake_impulse_magnitude = 0, shake_impulse_min_velocity = 0, shake_impulse_max_velocity = 1, shake_impulse_frequency = 0, shake_impulse_decay = 0;
    float shake_amplitude_min = 0, shake_amplitude_max = 0, shake_amplitude_top_speed = 0, shake_frequency_min = 0, shake_frequency_max = 0, shake_frequency_top_speed = 0;
    float shake_data_fps = 0, shake_translation_multiplier = 0, shake_rotation_multiplier = 0, shake_dutch_multiplier = 0;
    float drop_min_test = 0, drop_total_time = 0, drop_max_test = 0, drop_max_depth = 0;
    float compass_response = 0, compass_lineup_time = 0, compass_lineup_speed = 0, compass_min_speed = 0, compass_max_speed = 0, compass_max_size = 0, compass_smoothing = 0;
    // camera/freecam FreeCamElevationOffset / FreeCamElevationSpeed / FreeCamHeadingOffset / FreeCamHeadingSpeed
    // (GameCameraParameters 936 / 944 / 948 / 956, ReadAttribs 8252F6E4..F728; camera_compass.hpp update_free_cam).
    float free_cam_elevation_offset = 0, free_cam_elevation_speed = 0, free_cam_heading_offset = 0, free_cam_heading_speed = 0;
};
struct CameraProfile {
    std::unordered_map<std::string, ShotDefinition> shots;
    CameraSettings settings;
    static CameraProfile read(const std::filesystem::path&);
};

// First hit of a swept sphere (radius) along start->end as a fraction of the segment, or nothing. The host answers it from the world collision.
struct CameraHit { float fraction = 0.f; CamVec position{}, normal{}; };
using CameraCollisionFn = std::function<std::optional<CameraHit>(const CamVec& start, const CamVec& end, float radius)>;

class CameraRig {
public:
    explicit CameraRig(CameraProfile profile);
    ~CameraRig();
    CameraRig(CameraRig&&) noexcept;
    CameraRig another() const; // for another skater: the same data and queries, nothing it has seen
    void update(const CameraSubject&, float dt = 1.f / 60.f);
    // Stock .shk samples (index 0 = normal camera, 1 = variant): eight floats per record. Without samples the camera does not shake.
    void set_shake_samples(int index, const std::vector<std::array<float, 8>>& rows);
    bool load_shake_file(int index, const std::filesystem::path&);
    float shake_impulse() const;          // landing impulse currently decaying in the shake (0 = none)
    float avoidance_weight() const;       // heading weight of the wall avoidance (0 = free, 1 = fully swung back along the trail)
    void set_collision(CameraCollisionFn); // positioner collision (camera pulled in by walls and ground); none = free camera
    // The slow-motion controller's attributes; without them the graph posts no sim rate (the clock stays at 60 Hz).
    void set_slow_motion(const CameraSlowMotionSettings&);
    // The cMsgSetSimRate messages the graph posted during the updates since the last call, in order.
    std::vector<CameraSimRate> take_sim_rates();
    // ==== water ==== the positioner's own six fat lines (TU3 CameraCollisionQueryServer, with its surface mask: no water); unset = the
    // set_collision query. The drop predictor and the avoidance paths keep set_collision's.
    void set_positioner_collision(CameraCollisionFn);
    const CameraView& view() const { return view_; }
    const std::array<CamVec, 3>& basis() const { return basis_; } // right, up, at (camera frame, before the viewer's yaw/pitch/roll split)
    float fov_degrees() const { return fov_degrees_; }
    const std::string& state() const { return state_name_; }
    std::string shot() const;
    std::string describe() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    CameraView view_;
    std::array<CamVec, 3> basis_{};
    float fov_degrees_ = 0.f;
    std::string state_name_;
};
} // namespace skate3::research
