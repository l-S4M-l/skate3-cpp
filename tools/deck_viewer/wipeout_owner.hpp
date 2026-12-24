#pragma once
// The deck viewer's wipeout owner (skate-game physics/wipeout.rs, wipeout/{settings,
// observations}.rs, wipeout_states/*.rs, skeleton_controller.rs, skeleton_feedback.rs,
// known_air.rs post_physics, grind/post.rs), on the viewer's DeckLab / SkaterAssembly
// words. The arithmetic lives in wipeout.hpp / skeleton_feedback.hpp; this file holds
// the stock settings reads (StockCollections, the same readers as the other ports),
// the live-skater word transfers and the update order of the reference owners.
// HOST items (no producer in the viewer) are marked HOST where they are read.
#include "wipeout.hpp"
#include "skeleton_feedback.hpp"
#include "air_trajectory.hpp"
#include "foot_ik.hpp"
#include "skate3/anim/stock_collections.hpp"
#include "skate3/deck_lab.hpp"
#include <array>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::wipeout_owner {

namespace rf = reference;
namespace wo = reference::wipeout;
namespace fb = reference::feedback;
namespace tr = reference::trajectory;
using wo::V;
using rf::Frame;

inline constexpr std::array<const char*, 5> kProfileKeys{"free_fall", "cannon_ball", "judo_kick", "swan_dive", "torpedo"};
// ragdoll/settings.rs: joint i drives physical part i + 1.
inline constexpr std::array<const char*, 22> kJointNames{
    "JOINT_NECK_NECK1", "JOINT_SPINE3_NECK", "JOINT_LEFT_FOREARM_HAND", "JOINT_LEFT_ARM_FOREARM", "JOINT_LEFT_SHOULDER_ARM",
    "JOINT_SPINE3_LEFT_SHOULDER", "JOINT_RIGHT_FOREARM_HAND", "JOINT_RIGHT_ARM_FOREARM", "JOINT_RIGHT_SHOULDER_ARM",
    "JOINT_SPINE3_RIGHT_SHOULDER", "JOINT_SPINE2_SPINE3", "JOINT_SPINE1_SPINE2", "JOINT_SPINE_SPINE1", "JOINT_HIPS_SPINE",
    "JOINT_LEFT_FOOT_TOE_BASE", "JOINT_LEFT_LEG_FOOT", "JOINT_LEFT_UPLEG_LEG", "JOINT_HIPS_LEFT_LEG", "JOINT_RIGHT_FOOT_TOE_BASE",
    "JOINT_RIGHT_LEG_FOOT", "JOINT_RIGHT_UPLEG_LEG", "JOINT_HIPS_RIGHT_LEG"};

// PHYS_TPOSE bone names and the two bone-record limit words (21 swing, 20 twist) per part.
struct BoneInputs {
    std::array<std::string, 24> names;
    std::array<std::array<std::uint32_t, 2>, 24> limit_words{};
};

// ============================================================ stock settings
struct StockSettings {
    wo::Settings requests;                // physics_wipeout/default (wipeout/settings.rs)
    std::array<wo::Mode, 5> modes{};      // physics_mode easy..test
    wo::GrindPostSettings grind_post;     // physics_wipeout layout 164..212
    wo::RecoverySettings recovery;        // wipeout_states/settings.rs
    wo::WeightSettings weights;
    float board_restitution{}, board_friction{}, deck_angular_drag{}, push_force{};
    std::array<fb::ContactMaterial, 3> standard_materials{}; // wheel, truck, deck
    wo::Profiles profiles{};
    wo::RagdollDriveSettings drives;      // drive_settings.rs
    std::array<std::array<float, 4>, 22> normal_limits{}, ragdoll_limits{};
    bool inverse_mass{}, inverse_inertia{};
    std::array<float, 2> ragdoll_drag{};  // LinearDrag / AngularDrag x 822F860C
    std::array<fb::ContactMaterial, 2> ragdoll_materials{}; // body, head
    fb::FeedbackSettings feedback;        // skeleton_body_collision_settings.rs
    float maximum_ground_angle_degrees{}; // physics_reckoning MaxAllowedGroundNormalFromUp (BoardGround 82C07D20)
    float air_falling_min_up_y_260{}, air_falling_max_angle_264{}; // KnownAir upside-down check

    static StockSettings load(const anim::StockCollections& d, const BoneInputs& bones) {
        StockSettings s;
        const auto w = [&](const char* name) { return d.real("physics_wipeout", "default", name); };
        auto& g = s.requests.ground;
        g.vehicle_scalar = w("Wipeout_GroundVehicleScalar");
        g.vehicle_contact = w("Wipeout_GroundVehicleContact");
        g.skitch_contact = w("Wipeout_GroundSkitchingContact");
        g.skitch_scalar = w("Wipeout_GroundSkitchingScalar");
        g.skitch_arms_scalar = w("Wipeout_GroundSkitchingScalarArms");
        g.skater_scalar = w("SkaterSkaterThresholdScalar");
        g.max_squash = w("Wipeout_GroundMaxSquash");
        g.max_squash_coffin = w("Wipeout_GroundMaxSquashCoffin");
        g.max_displacement = w("Wipeout_GroundSkeletonMaxDisp");
        g.max_contact = w("Wipeout_GroundSkeletonMaxContact");
        g.max_arm_contact = w("Wipeout_GroundSkeletonMaxContactArms");
        g.max_deck_error = w("Wipeout_GroundMaxAngularDeckError");
        g.opposing_contact = w("Wipeout_GroundOpposingContact");
        g.y_acceleration = w("Wipeout_GroundYAcceleration");
        g.light_dmo_scalar = w("WipeoutGroundLightDMOScalar");
        g.player_scalar = w("DeckAccPlayerScalar");
        g.ai_scalar = w("DeckAccAIScalar");
        g.skitch_acc_scalar = w("DeckAccSkitchScalar");
        g.balance_total = w("Wipeout_GroundBalanceTotal");
        g.balance_min_speed = w("Wipeout_GroundBalanceMinSpeed");
        g.balance_base = w("Wipeout_GroundBalanceBase");
        auto& a = s.requests.air;
        a.xz_trick = w("Wipeout_AirXZTrick");
        a.y_trick = w("Wipeout_AirYTrick");
        a.xz_acceleration = w("Wipeout_AirXZAcceleration");
        a.y_acceleration = w("Wipeout_AirYAcceleration");
        a.max_squash = w("Wipeout_AirMaxSquash");
        a.max_displacement = w("Wipeout_AirSkeletonMaxDisp");
        a.max_contact = w("Wipeout_AirSkeletonMaxContact");
        a.max_arm_contact = w("Wipeout_AirSkeletonMaxContactArms");
        a.body_flip_scalar = w("Wipeout_AirBodyFlipScalar");
        a.body_flip_acc_scalar = w("DeckAccBodyFlipScalar");
        a.light_dmo_scalar = w("WipeoutAirLightDMOScalar");
        a.ignore_danger_frames = static_cast<std::int32_t>(d.integer("physics_wipeout", "default", "FramesAtStartOfAirToIgnoreDangerZone"));
        a.max_landing_speed = w("Wipeout_AirMaxSpeedIntoGround");
        a.max_stairs_speed = w("Wipeout_AirMaxSpeedIntoStairs");
        a.max_grind_speed = w("Wipeout_AirMaxSpeedIntoCollisionNearGrind");
        const auto graph = d.words<20>("physics_wipeout", "default", "Hash_4F08D9BAE6831524"); // PointNegGraph: 4 metadata words
        for (std::size_t i = 0; i < 8; ++i) { a.max_landing_angle.x[i] = rf::bits(graph[4 + i]); a.max_landing_angle.y[i] = rf::bits(graph[12 + i]); }
        s.requests.lean_contact_y = w("Wipeout_GroundLeanContactYThresh");
        static constexpr std::array<const char*, 5> mode_keys{"easy", "normal", "hardcore", "motorized", "test"};
        for (std::size_t i = 0; i < 5; ++i) {
            auto& m = s.modes[i];
            m.check_squash = d.boolean("physics_mode", mode_keys[i], "Hash_CC890A3BDCF6290A");
            m.check_bad_landing = d.boolean("physics_mode", mode_keys[i], "WipeoutCheckForBadLanding");
            m.ground_xz = d.real("physics_mode", mode_keys[i], "Wipeout_GroundXZAcceleration");
            m.bad_landing_scale = d.real("physics_mode", mode_keys[i], "Hash_D978550D6DB4E6F7"); // 82D90D40..94
        }
        s.grind_post = {w("Wipeout_GroundSkeletonMaxContactArms"), w("Wipeout_GroundSkeletonMaxContact"), w("Wipeout_GrindXZDeck"),
                        w("Wipeout_GrindSkeletonMaxDisp"), w("Wipeout_GrindMaxAngularDeckError")};
        s.recovery = {w("TeleportMinTimeForAutoReset"), w("TeleportMinTimeAfterSettlingForAutoReset"), w("TeleportMaxTime"),
                      w("TeleportAutoResetFadeOutTime"), w("WipeoutOverSpeed"), w("WipeoutOverMinTime")};
        s.weights = {w("TimeToRemoveHook"), w("TimeToRemoveDrives"), w("DynamicDriveWeightVelCollision"), w("DynamicDriveWeightVelControlled")};
        s.board_restitution = w("SkateboardRestitution");
        s.board_friction = w("SkateboardFriction");
        s.deck_angular_drag = d.real("physicsdeck", "default", "DeckAngularDrag") * rf::bits(0x426FFFFFu);
        s.push_force = w("LivingWorldPushForce");
        const auto material = [&](const char* c, const std::string& prefix) {
            return fb::ContactMaterial{d.real(c, "default", prefix + "StaticFriction"), d.real(c, "default", prefix + "DynamicFriction"),
                                       d.real(c, "default", prefix + "Restitution")};
        };
        s.standard_materials = {material("physicswheels", "Wheel"), material("physicstrucks", "Truck"), material("physicsdeck", "Deck")};
        for (std::size_t i = 0; i < 5; ++i) { // the constructor's verified handle bindings 82D3B1EC..B25C
            const char* c = "physics_wipeout_control";
            const char* k = kProfileKeys[i];
            const auto f = [&](const char* name) { return d.real(c, k, name); };
            const auto b = [&](const char* name) { return d.boolean(c, k, name); };
            const auto v = [&](const char* name) {
                const auto words = d.words<4>(c, k, name);
                return V{rf::bits(words[0]), rf::bits(words[1]), rf::bits(words[2]), rf::bits(words[3])};
            };
            auto& p = s.profiles[i];
            p.roll_axis = v("RollOnGroundAxis");
            p.horizontal_axis = v("HorizAlignAxis");
            p.align_euler = v("AlignAxisEuler");
            const auto spin = d.words<20>(c, k, "SpinVsTime");
            for (std::size_t j = 0; j < 8; ++j) { p.spin_vs_time.x[j] = rf::bits(spin[4 + j]); p.spin_vs_time.y[j] = rf::bits(spin[12 + j]); }
            p.direction_follow = f("Hash_1BC908CDB3520A8E");
            p.torque_velocity = f("TorqueVelScalar");
            p.torque_distance = f("TorqueDistScalar");
            p.spin_inertia = f("SpinInertia");
            p.roll_on_ground = b("RollOnGround");
            p.ground_roll_torque = f("RollingOnGroundTorqueVelScalar");
            p.sideways_spin = f("Hash_40B2B3C1A87A4D76");
            p.forward_spin = f("Hash_9047531918285FC3");
            p.horizontal_directed = b("Hash_6009FD75F9EDC436");
            p.drift_maximum_speed = f("DriftMaxSpeed");
            p.drift_forward = f("DriftFactorZ");
            p.drift_sideways = f("DriftFactorX");
            p.align_with_velocity = b("AlignWithVel");
            p.align_ground_with_velocity = b("Hash_9626703A9939FE36");
            p.ground_align_torque = f("AlignOnGroundTorqueVelScalar");
            p.tilt_degrees = f("Hash_B65276A8CC7FB760");
            p.drift_drag = f("Hash_7E6B3A99C0A33ABC");
        }
        auto& dr = s.drives;
        auto& body = s.feedback.body;
        body.compliant[0] = true; // 82BE7484
        for (std::size_t part = 1; part < 24; ++part) {
            const auto words = d.words<9>("physics_skeleton_drives", "default", "PART_" + bones.names[part]);
            for (std::size_t i = 0; i < 5; ++i) dr.bone[part][i] = rf::bits(words[i]);
            body.compliant[part] = (words[7] >> 24) != 0u;
            body.priority[part] = rf::bits(words[8]);
        }
        static constexpr std::array<const char*, 4> roots{"root_drive_start_scalar", "root_drive_scalar", "root_drive_controlled_scalar",
                                                          "root_drive_end_scalar"};
        for (std::size_t i = 0; i < 4; ++i) dr.root[i] = d.real("physics_skeleton_drives", "default", roots[i]);
        dr.strength = {d.real("animation", "default", "DriveStrengthLocal"), d.real("animation", "default", "DriveStrengthRootLocal")};
        dr.hook_spring = d.real("physics_animation", "default", "HookSoftDsp");
        dr.hook_strength = d.real("physics_animation", "default", "HookSoftStr");
        dr.hook_damping = d.real("physics_animation", "default", "HookSoftDmp");
        const float swing_scalar = d.real("physics_skeleton_joints", "default", "SwingRagdollScalar");
        const float twist_scalar = d.real("physics_skeleton_joints", "default", "TwistRagdollScalar");
        const auto cosine = [](float x) { return rf::grind::math::native_cos(x); }; // trigonometry.rs cos
        for (std::size_t i = 0; i < 22; ++i) {
            const auto words = d.words<5>("physics_skeleton_joints", "default", kJointNames[i]);
            const float sw = rf::bits(bones.limit_words[i + 1][0]), tw = rf::bits(bones.limit_words[i + 1][1]);
            s.normal_limits[i] = wo::joint_limits(sw * rf::bits(words[1]), tw * rf::bits(words[2]), cosine);
            s.ragdoll_limits[i] = wo::joint_limits((sw * rf::bits(words[3])) * swing_scalar, (tw * rf::bits(words[4])) * twist_scalar, cosine);
        }
        s.inverse_mass = d.boolean("physics_wipeout", "default", "DoInverseMass");
        s.inverse_inertia = d.boolean("physics_wipeout", "default", "DoInverseInertia");
        s.ragdoll_drag = {w("LinearDrag") * rf::bits(0x426FFFFFu), w("AngularDrag") * rf::bits(0x426FFFFFu)};
        const auto skeleton_material = [&](const char* friction, const char* restitution) {
            const float value = d.real("physics_skeleton", "default", friction);
            return fb::ContactMaterial{value, value, d.real("physics_skeleton", "default", restitution)};
        };
        s.ragdoll_materials = {skeleton_material("FrictionRagdoll", "RestitutionRagdoll"),
                               skeleton_material("FrictionRagdollHead", "RestitutionRagdollHead")};
        body.enabled = d.boolean("physics_skeleton", "default", "EnableCollision");
        body.normal_material = skeleton_material("FrictionNormal", "RestitutionNormal");
        body.effect_time = d.real("physics_skeleton", "default", "CollisionEffectTime");
        const auto c = [&](const char* name) { return d.real("physics_collision", "default", name); };
        const auto cv = [&](const char* name) {
            const auto words = d.words<4>("physics_collision", "default", name);
            return V{rf::bits(words[0]), rf::bits(words[1]), rf::bits(words[2]), rf::bits(words[3])};
        };
        auto& fs = s.feedback;
        fs.response = {c("Hash_FBF5CD7734E8AE5A"), c("Hash_AD7ECC44569EBEF9"), c("Hash_06C10E1F5E1B4730"), c("Hash_1430BD50F0A33475")};
        fs.small_object_mass = d.real("physics_skeleton", "default", "SmallObjectMassThreshold");
        fs.ground_plane_max_distance = c("GroundPlaneMaxDist");
        fs.ground_plane_max_angle = c("GroundPlaneMaxAngle");
        fs.skater_scalar = c("SkaterSkeletonScalar");
        fs.ai_scalar = c("AISkeletonScalar");
        fs.groin_offset = cv("GroinLocalOffset");
        fs.face_offset = cv("FaceLocalOffset");
        fs.groin_radius = c("GroinRadius");
        fs.face_radius = c("FaceRadius");
        s.maximum_ground_angle_degrees = d.real("physics_reckoning", "default", "MaxAllowedGroundNormalFromUp");
        s.air_falling_min_up_y_260 = w("Wipeout_AirFallingMinUpY");
        s.air_falling_max_angle_264 = w("Wipeout_AirFallingMaxAngle");
        return s;
    }
};

// ============================================================ prediction.rs (Wipeout Update 82D3C02C..C288)
// The completed query precedes the next submit; the host query is synchronous.
struct Prediction {
    tr::QueryResult result = tr::QueryResult::miss();
    struct Pending { tr::QueryResult result; tr::Trajectory trajectory; bool surface_query{}; };
    std::optional<Pending> pending;
    void reset() { pending.reset(); result = tr::QueryResult::miss(); }
    void advance(wo::State& state, const tr::TrajectoryWorld& world, const V& com_position, const V& gravity) {
        if (pending) {
            const Pending p = *pending;
            pending.reset();
            result = p.result;
            if (p.surface_query) {
                if (!p.result.valid() || (p.result.surface & 0xF80u) != 0x600u) { state.below_surface = false; state.special_surface = false; }
            } else if (p.result.valid()) {
                state.predicted_time = p.result.contact_time;
                state.imminent_surface_twelve = (p.result.surface & 0xF80u) == 0x600u && p.result.contact_time < 0.1f;
                state.predicted_position = p.trajectory.position_at(p.result.contact_time);
            } else {
                state.predicted_position = p.trajectory.position_at(3.f); // the miss branch preserves 832 and 573
            }
        }
        const bool surface_query = state.below_surface;
        state.surface_query = surface_query;
        tr::QueryRequest request;
        if (surface_query) {
            V position = com_position;
            position[1] = state.surface_height + 0.1f;
            request.trajectory = {position, {0.f, -0.2f, 0.f, 0.f}, {}, 1.f};
            request.radius = 0.01f;
        } else {
            request.trajectory = {com_position, state.velocity, gravity, 3.f};
            request.radius = 0.3f;
        }
        request.start_error = request.end_error = 1.f;
        result = world.query(request);
        pending = Pending{result, request.trajectory, surface_query};
    }
};

// ============================================================ skeleton_board_frames.rs update_com_lift
struct ComLift {
    float lift_height{};
    Frame com_frame = rf::kIdentity, lifted_com_frame = rf::kIdentity;
    void update(const Frame& animation_to_world, const V& position, float requested_height) {
        const float step = rf::bits(0x3D23D70Au); // 82216FEC .04
        const float low = lift_height - step, high = lift_height + step;
        const float above_low = low - requested_height >= 0.f ? low : requested_height;
        lift_height = high - above_low >= 0.f ? above_low : high;
        Frame frame = animation_to_world;
        frame[3] = position;
        com_frame = rf::orthonormalize(frame);
        lifted_com_frame = com_frame;
        const float height = lift_height + rf::bits(0x3E99999Au); // 820D06C0 .3
        for (std::size_t i = 0; i < 4; ++i) lifted_com_frame[3][i] = std::fma(com_frame[1][i], height, com_frame[3][i]);
    }
};

#if defined(SKATE3_HAS_SKATER_DRIVES)
// ============================================================ live-skater word transfers
inline Frame frame_of(const research::PoseWords& w) {
    Frame m{};
    for (std::size_t c = 0; c < 4; ++c) for (std::size_t k = 0; k < 4; ++k) m[c][k] = rf::bits(w[4 * c + k]);
    return m;
}
inline research::PoseWords words_of(const Frame& m) {
    research::PoseWords w{};
    for (std::size_t c = 0; c < 4; ++c) for (std::size_t k = 0; k < 4; ++k) w[4 * c + k] = std::bit_cast<std::uint32_t>(m[c][k]);
    return w;
}
inline V vec_of(const research::VectorWords& w) { return {rf::bits(w[0]), rf::bits(w[1]), rf::bits(w[2]), rf::bits(w[3])}; }
inline research::ContactMaterialWords material_words(const fb::ContactMaterial& m) {
    return {std::bit_cast<std::uint32_t>(m.static_friction), std::bit_cast<std::uint32_t>(m.dynamic_friction),
            std::bit_cast<std::uint32_t>(m.restitution)};
}
// SkeletonBody fields the wipeout code reads / writes (wipeout.hpp Skeleton).
inline wo::Skeleton read_skeleton(const research::SkaterAssembly& a) {
    wo::Skeleton s;
    for (std::size_t i = 0; i < 26; ++i) {
        const auto& p = a.state.parts[i];
        s.linear_velocity[i] = {rf::bits(p.body[8]), rf::bits(p.body[9]), rf::bits(p.body[10]), 0.f};
        s.force_acceleration[i] = {rf::bits(p.body[36]), rf::bits(p.body[37]), rf::bits(p.body[38]), 0.f};
        s.inverse_mass[i] = rf::bits(p.inertia[4]);
        s.linear_drag[i] = rf::bits(p.inertia[8]);
        s.angular_drag[i] = rf::bits(p.inertia[9]);
        s.pose[i] = frame_of(a.record.pose[i]);
        s.positions[i] = vec_of(a.record.positions[i]);
        s.velocities[i] = vec_of(a.record.velocities[i]);
    }
    s.centre_of_mass = vec_of(a.record.centre_of_mass);
    s.centre_of_mass_velocity = vec_of(a.record.centre_of_mass_velocity);
    for (std::size_t i = 0; i < 24; ++i) s.fractional[i] = rf::bits(a.weights.fractional[i]);
    return s;
}
inline void write_skeleton(research::SkaterAssembly& a, const wo::Skeleton& s) {
    for (std::size_t i = 0; i < 26; ++i) {
        auto& p = a.state.parts[i];
        for (std::size_t k = 0; k < 3; ++k) {
            p.body[8 + k] = std::bit_cast<std::uint32_t>(s.linear_velocity[i][k]);
            p.body[36 + k] = std::bit_cast<std::uint32_t>(s.force_acceleration[i][k]);
        }
        if (s.cool_down_cleared[i]) p.body[43] = 0u;
        p.inertia[4] = std::bit_cast<std::uint32_t>(s.inverse_mass[i]);
        p.inertia[8] = std::bit_cast<std::uint32_t>(s.linear_drag[i]);
        p.inertia[9] = std::bit_cast<std::uint32_t>(s.angular_drag[i]);
    }
}
// rigid_body.rs world_inverse_inertia (dynamic_update.rs inverse_inertia) from the live basis
// columns (body words 16 / 20 / 24) into the packed words 28..30 (full) and 32..34 (split).
inline void refresh_world_inverse_inertia(research::BodyWords& b, const research::InertiaWords& inertia) {
    const auto col = [&](std::size_t o) { return V{rf::bits(b[o]), rf::bits(b[o + 1]), rf::bits(b[o + 2]), 0.f}; };
    const V ri = col(16), up = col(20), at = col(24);
    const float t0 = rf::bits(inertia[0]), t1 = rf::bits(inertia[1]), t2 = rf::bits(inertia[2]);
    V r{}, u{}, a{};
    for (std::size_t i = 0; i < 4; ++i) { r[i] = ri[i] * t0; u[i] = up[i] * t1; a[i] = at[i] * t2; }
    V full{}, split{};
    for (std::size_t i = 0; i < 4; ++i) full[i] = std::fma(a[i], at[0], std::fma(r[i], ri[0], u[i] * up[0]));
    const auto p = [](const V& v) { return V{v[2], v[1], v[1], v[3]}; };
    const auto s = [](const V& v) { return V{v[2], v[1], v[2], v[3]}; };
    const V pat = p(at), sa = s(a), pri = p(ri), sr = s(r), pup = p(up), su = s(u);
    for (std::size_t i = 0; i < 4; ++i) split[i] = std::fma(pat[i], sa[i], std::fma(pri[i], sr[i], pup[i] * su[i]));
    for (std::size_t k = 0; k < 3; ++k) {
        b[28 + k] = std::bit_cast<std::uint32_t>(full[k]);
        b[32 + k] = std::bit_cast<std::uint32_t>(split[k]);
    }
    // ==== bail physics ==== RECOVERED: both set-ups then splat the Inertia's inverse mass (+16) into the W lane of
    // body+112 (word 31): SetUpRagdoll 82BE6FA4..6FB8, SetUpNormal 82BE7438..744C (lwz +92; lvlx +16; vspltw; vrlimi 1,0).
    // Word 31 is the inverse mass every row builder reads (contacts words 35 / 39, joints, drives 82AE23F4 lvlx body+124),
    // and the per-tick integrator never rewrites it, so without this the ragdoll kept the ANIMATED masses in the solve
    // (hips 99.9 kg instead of the ragdoll 3.1 kg) while its inertia tensors were the ragdoll ones.
    b[31] = inertia[4];
}
// rigid_body spherical: 1 / the minimum inverse tensor lane.
inline std::uint32_t spherical_word(const research::InertiaWords& w) {
    float minimum = rf::bits(w[0]);
    if (minimum >= rf::bits(w[1])) minimum = rf::bits(w[1]);
    if (minimum >= rf::bits(w[2])) minimum = rf::bits(w[2]);
    return std::bit_cast<std::uint32_t>(1.f / minimum);
}
#endif

// ============================================================ the owner state
struct Owner {
    StockSettings s;
    wo::Requests requests;            // skate-game physics/wipeout.rs Wipeout.state
    wo::State state;                  // WipeoutGround 300
    wo::ContactResponse contact;
    Prediction prediction;
    wo::SkeletonController controller;
    bool is_ragdoll{}, partial_ragdoll{}; // SkeletonCollisionMode
    bool board_wiping_out{};          // GamePhysics board_wiping_out
    ComLift com_lift;                 // Skeleton15824 / 15888 while the wipeout skeleton owns them
    std::optional<Frame> skate_root;  // Skeleton15760 (the previous movement branch's root)
    fb::CollisionFeedback feedback;
    fb::PoseErrors pose_errors;
    fb::BoardGround board_ground;
    fb::WheelLineState wheel_lines;
    V collision_pose_error{};
    std::optional<float> collision_maximum_error;
    std::array<V, 2> collision_extra_errors{}; // ==== offboard ==== Skeleton16288 / 16304 (the response's extra errors)
    float landing_angle_2736{};       // Processed2736 <- Skateboard172 of the completed tick
    wo::Output output{};              // Fill 82D3EEE8 of the completed tick (state 300)
    std::uint64_t wipeouts{}, ragdoll_requests{};
    // ==== bail physics ==== the skater's self-collision table SetUpNormal goes back to (82BE7294: the normal table the
    // SkaterAssembly was built with, TU3's 82BE82C0 in the viewer; captured at the first ragdoll set-up: research/BAILS.md 8)
    std::optional<std::array<std::array<bool, 26>, 26>> normal_self_culling;

    // Constructor 82BD5F48 / 6038 + the final Body constructor Reset (priority cleared until SetUpNormal).
    explicit Owner(StockSettings settings) : s(std::move(settings)), feedback(s.feedback) {
        requests.initialize_player(); // Player 82DB3024, after the component ctor
    }
    const wo::Mode& mode(std::size_t physics_mode) const {
        if (physics_mode >= 5) throw std::runtime_error("Undefined wipeout physics mode");
        return s.modes[physics_mode];
    }
};

#if defined(SKATE3_HAS_SKATER_DRIVES)
// ============================================================ collision_mode.rs on the SkaterAssembly
// Physical part of 82BE6D60 (the caller installs the joint limits first). The viewer's
// constructor byte 8227 culls every self pair, so the ragdoll keeps the all-culled table.
inline void apply_ragdoll_properties(Owner& o, research::SkaterAssembly& a) {
    // ==== bail physics ==== 82BE6DBC..6DCC: the assembly's culling table = SkeletonBody+3036, the ragdoll table 82BE8728 (68 colliding
    // part pairs in single player); the port's riding table is restored by restore_normal.
    if (!o.normal_self_culling) o.normal_self_culling = a.self_culling;
    a.self_culling = research::skater_ragdoll_culling();
    a.assembly_group = 6;
    a.part_group = {}; // set_group(6) writes every part (SkaterAssembly::part_group): the off-board biped's leg / torso groups go
    for (auto& part : a.state.parts) {
        part.inertia[8] = std::bit_cast<std::uint32_t>(o.s.ragdoll_drag[0]);
        part.inertia[9] = std::bit_cast<std::uint32_t>(o.s.ragdoll_drag[1]);
    }
    for (std::size_t part = 1; part < 24; ++part) {
        auto& p = a.state.parts[part];
        const auto& authored = a.definition.parts[part];
        a.collision_disabled[part] = false; // disable count 0, enabled
        a.material_override[part] = material_words(o.s.ragdoll_materials[part == 1 || part == 3 || part == 7 ? 1u : 0u]);
        if (o.s.inverse_mass) p.inertia[4] = authored.inverse_mass_ragdoll;
        if (o.s.inverse_inertia) {
            for (std::size_t k = 0; k < 3; ++k) p.inertia[k] = authored.ragdoll_inverse_inertia[k];
            p.inertia[5] = spherical_word(p.inertia);
        }
        refresh_world_inverse_inertia(p.body, p.inertia);
    }
    o.is_ragdoll = true;
}
// The post-body portions of the selector modes 7..10.
inline void finish_ragdoll_request(Owner& o, research::SkaterAssembly& a, std::uint32_t mode) {
    if (mode == 7 || mode == 10) {
        o.partial_ragdoll = false; // 82BE3350: the root and extra volumes stay disabled (SkaterAssembly::collision_enabled)
    } else if (mode == 8) {
        // 82D915A0..C4: the material at SkeletonBody+3076 for all bones. ==== bail physics ==== RECOVERED: the constructor's
        // {0.5, 0.3, 0.4} (82BE457C..8C) is overwritten by body init 82BE4900 with f29 = 0.0 (82BE4A48 lfs 82165A10; stores
        // 82BE5130 / 5138 / 5140), so the live material is {0, 0, 0}.
        for (std::size_t part = 1; part < 24; ++part) a.material_override[part] = material_words({0.f, 0.f, 0.f});
    } else if (mode == 9) {
        a.assembly_group = 7;
    } else {
        throw std::logic_error("Only the wipeout requests 8..11 enter the ragdoll adapter");
    }
}
// ragdoll.rs request through the SkeletonController gate 82D911A8 (selector 82D913C0).
inline void ragdoll_request(Owner& o, research::SkaterAssembly& a, std::uint32_t requested) {
    const auto mode = o.controller.select_request(requested);
    if (!mode) return;
    if (*mode < 7 || *mode > 10)
        throw std::logic_error("Wipeout ragdoll request selected a driven collision mode (no viewer skeleton controller owner)");
    const auto& limits = *mode == 10 ? o.s.normal_limits : o.s.ragdoll_limits; // request 11 -> 82BE3350(true): normal limits
    for (std::size_t j = 0; j < 22; ++j)
        for (std::size_t k = 0; k < 4; ++k) a.joints[j].parameters[10 + k] = std::bit_cast<std::uint32_t>(limits[j][k]);
    apply_ragdoll_properties(o, a);
    finish_ragdoll_request(o, a, *mode);
    ++o.ragdoll_requests;
}
// Teleporting 702 (skate-core player/teleport_state.rs, TU3 VT823272FC: Enter 82D431D8, Update
// 82D431F0, FillPhysOut 82D43280). The wipeout recovery's State69 reaches CalcSuggestedState as
// Processed2472 bit 18; without Processed2468 bit 1 the Update asks the actor for a checkpoint
// (82592518), whose reply arrives with the next input (825926F8: 2468 bit 1, 1536 / 1600). HOST:
// the viewer has no checkpoint history (respawn.rs), so main.cpp replies with its own reset spot
// on the board (the matrix is not carried: the reset drops the deck there, as T does).
struct Teleport {
    bool ready{}, received{}, on_board{true}; // 116 bits 31 / 30 / 29
    void enter() { ready = false; received = false; on_board = true; }
    // true: the reply was captured; false: RequestCheckpoint.
    bool update(std::uint32_t flags_2468, std::uint8_t byte_1600) {
        if ((flags_2468 & 2u) == 0u) return false;
        received = true;
        ready = true;
        on_board = (byte_1600 & 1u) != 0u; // rlwimi 82D43254: byte 1600 bit 0
        return true;
    }
    // The published next state (State8; State61 = 1, board 272 = 1) once a target is ready.
    std::optional<std::uint32_t> next_state() const {
        if (!ready) return std::nullopt;
        return on_board ? 100u : 500u;
    }
};
// SetUpNormal 82BE7280 at the teleport owner (82DB8E40): normal limits, the collision
// observations' SetUpNormal, zero drags, the authored animated mass / inertia / material
// and the normal collision group.
inline void restore_normal(Owner& o, research::SkaterAssembly& a) {
    for (std::size_t j = 0; j < 22; ++j)
        for (std::size_t k = 0; k < 4; ++k) a.joints[j].parameters[10 + k] = std::bit_cast<std::uint32_t>(o.s.normal_limits[j][k]);
    o.feedback.set_up_normal();
    if (o.normal_self_culling) a.self_culling = *o.normal_self_culling; // ==== bail physics ==== SetUpNormal's table (see the Owner field)
    a.assembly_group = 5;
    a.part_group = {}; // the normal group on every part: a respawn from off board kept the biped's 17 / 18 until the next air Enter
    for (std::size_t part = 0; part < 26; ++part) {
        auto& p = a.state.parts[part];
        p.inertia[8] = p.inertia[9] = 0u;
        if (part >= 1 && part < 24) {
            const auto& authored = a.definition.parts[part];
            p.inertia[4] = authored.inverse_mass_animated;
            for (std::size_t k = 0; k < 3; ++k) p.inertia[k] = authored.inertia[k];
            p.inertia[5] = spherical_word(p.inertia);
            refresh_world_inverse_inertia(p.body, p.inertia);
            a.material_override[part].reset();
        }
    }
    o.is_ragdoll = false;
}
// The joint limits the viewer built (82BE58A8) must equal the stock normal limits read here:
// checks the joint name order, the bone words and the cosine.
inline void verify_normal_limits(const Owner& o, const research::SkaterAssembly& a) {
    for (std::size_t j = 0; j < 22; ++j) {
        if (a.joints[j].child != j + 1) throw std::runtime_error("Wipeout ragdoll limits expect joint j to drive part j + 1");
        for (std::size_t k = 0; k < 4; ++k)
            if (a.joints[j].parameters[10 + k] != std::bit_cast<std::uint32_t>(o.s.normal_limits[j][k]))
                throw std::runtime_error("Stock normal joint limits differ from the skater's 82BE58A8 limits (joint " + std::to_string(j) + ")");
    }
}

// ============================================================ the Processed values of one tick
struct Processed {
    std::uint32_t flags_2468{}, flags_2472{}, flags_2476{}, flags_2480{}, flags_2484{}, flags_2488{};
    std::uint32_t category_2512{};       // State12 of the completed tick
    float timestep_2604{}, state_timer_2664{}, time_on_ground_2752{}, speed_2652{};
    V deck_velocity_400{};               // SkateboardMotion 80
    V ground_normal_464{};               // Ground96 (HOST wheel normal)
    V up_544{};                          // Reckoning96
    V com_position_592{}, com_velocity_608{}; // Reckoning64 / 16
    Frame effective_192 = rf::kIdentity; // the previous skeleton root, X/Z negated under 2476 bit 2
    std::array<float, 2> wipeout_control_2824{}, wipeout_gesture_2916{};
    float collision_scalar_2924{};       // ==== surfaces ==== REF Collision28 (82DB8120's water height); 0 with --host-surfaces
    V walking_velocity_944{};            // the completed on-foot tick's walking velocity, read under 2488 bit 21
    V living_world_push_1520{};          // Processed+0x5F0: the takedown's unit direction (Actor ExternalPlayerImpulse), read under 2468 bit 2
    std::int32_t jump_fix_frames{};      // Player1308
    wo::RequestInput request_input() const { return {flags_2468, flags_2476, flags_2480, flags_2484, up_544[1], category_2512}; }
};

// wipeout/observations.rs Frame from the completed owners.
struct ObservationInputs {
    Frame deck = rf::kIdentity, input_board = rf::kIdentity, world_to_animation = rf::kIdentity;
    bool flip_active{};
    float flip_requested_speed{}, system_up_y{};
    bool grind_locked_to_middle{};
    std::optional<V> grind_normal;
};
inline wo::Frame observations(const Owner& o, const Processed& p, const ObservationInputs& in) {
    if (!o.collision_maximum_error) throw std::runtime_error("Wipeout requires completed Skeleton pose-error feedback");
    wo::Frame f;
    f.flags_2468 = p.flags_2468; f.flags_2472 = p.flags_2472; f.flags_2476 = p.flags_2476; f.flags_2480 = p.flags_2480; f.flags_2484 = p.flags_2484;
    f.category = p.category_2512;
    f.timestep = p.timestep_2604;
    f.time_on_ground = p.time_on_ground_2752;
    f.speed = p.speed_2652;
    f.animation_up = p.up_544;
    f.landing_angle = o.landing_angle_2736;
    f.deck_velocity = p.deck_velocity_400;
    f.com_velocity = p.com_velocity_608;
    f.jump_fix_frames = p.jump_fix_frames;
    f.deck = in.deck;
    f.input_board = in.input_board;
    f.world_to_animation = in.world_to_animation;
    const auto& b = o.board_ground;
    f.closing_velocity = b.closing_velocity;
    f.board_material_flags = b.collision_flags;
    f.board_contact = b.part_contact_count != 0;
    f.wheel_contact = b.wheel_contact_count != 0;
    f.board_contact_normal = b.overall_normal;
    f.opposing_contact = b.opposing_contact;
    for (std::size_t i = 0; i < 8; ++i) f.regions_force[i] = o.feedback.regions[i].force;
    f.maximum_skater_force = o.feedback.maximum_skater_force;
    f.vehicle_force = o.feedback.maximum_group_8_force;
    f.group_8 = o.feedback.flags.group_8;
    f.conflicting = o.feedback.flags.conflicting;
    f.compliant = o.feedback.flags.compliant;
    f.highest_normal = o.feedback.highest_normal;
    f.pose_error = o.collision_pose_error;
    f.maximum_pose_error = *o.collision_maximum_error;
    f.flip_active = in.flip_active;
    f.flip_requested_speed = in.flip_requested_speed;
    f.system_up_y = in.system_up_y;
    f.grind_selected = in.grind_locked_to_middle;
    f.grind_normal_valid = in.grind_normal.has_value();
    f.grind_normal = in.grind_normal.value_or(V{0.f, 1.f, 0.f, 0.f}); // unused when invalid
    return f;
}

// ============================================================ post-physics contact observations
// skate-game riding_outputs finish_post_physics (BoardGround 82C07D20) and skeleton_feedback.rs
// publish (SkeletonCollision 82BD4A30, Fill 82BD60C8, pose errors 82BEBEA8, response 82BE2438),
// built from DeckLab's solved rows the way contact_feedback board_reports.rs / skeleton_feedback.rs
// collect() do.
struct ContactInputs {
    const research::DeckLab* lab{};
    V reckoning_up{};          // Reckoning1152 (BoardGround normals)
    V ground_normal_1216{};    // Reckoning1216 (collision plane, normal response)
    V plane_point{};           // Processed496 (ground history contact position)
    V reference_velocity{};    // Skeleton deck velocity at ProcessData (state 201: the hips record velocity)
    V com_velocity{};          // Skeleton16176 before this tick's publication
    Frame animation_to_world = rf::kIdentity;
    std::array<Frame, 24> drive_frames{}; // Skeleton12624 used by this tick's drives
    // ==== offboard: skeleton_feedback.rs publish: category 500 outside 501 / 503, and 501 / 503 ====
    bool offboard{}, entering_offboard{};
    // ==== DMO physics ==== the board's +0x20C0 bit 0x40 (the possession alignment is on) and +0x414 (its flag_1044) for 82C07D20's
    // group-12 case (BoardGround::update; the off-board owner's LiveState)
    bool board_alignment_active{}, board_alignment_flag_1044{};
    // ==== nate pop ==== SkateboardController +448 == 1 (HoldSkateboard 82D75370: the board is in the hand), read by
    // Update4_PostEngineAdjust 82DB6D5C..6D90 for Skeleton::UpdatePostPhysics' partial-ragdoll request.
    bool board_held{};
};
inline V body_v4(const research::BodyWords& b, std::size_t o) { return {rf::bits(b[o]), rf::bits(b[o + 1]), rf::bits(b[o + 2]), 0.f}; }
inline void observe_contacts(Owner& o, const research::SkaterAssembly& actor, const Processed& p, const ContactInputs& in) {
    const auto& lab = *in.lab;
    const auto& solved = lab.solved_contacts();
    const auto bodies = lab.bodies();
    // board_step.rs contact_body: every board / skater body subscribes to post-solver feedback
    // (state | 8, carried into the compiled row word 11). DeckLab's contact body states omit that
    // bit (it changes no dynamics), so the observed copy of the rows carries it here.
    auto rows = solved.rows;
    for (auto& w : rows) w[11] |= 8u;
    // Rates by reaction id: board 0..6, skater actor_base + part, targets target_base + i; the
    // static world (and the board hook target, which has no volume) resolve to nothing.
    const auto body_of = [&](std::uint32_t id) -> const research::BodyWords* {
        if (id < bodies.size()) return &bodies[id];
        if (id >= solved.actor_base && id < solved.actor_base + 26) return &actor.state.parts[id - solved.actor_base].body;
        if (id >= solved.target_base && id < solved.target_base + 4) return &actor.drives.targets[id - solved.target_base].body;
        if (id >= solved.external_base && id < solved.external_base + solved.external_bodies.size()) return &solved.external_bodies[id - solved.external_base]; // ==== living world ====
        if (id >= solved.pool_base && id - solved.pool_base < solved.pool_bodies.size()) return &solved.pool_bodies[id - solved.pool_base]; // ==== DMO physics ====
        return nullptr;
    };
    // ==== DMO physics ==== a body of the DeckLab's pool (a DMO: groups 12 / 14)
    const auto pool = [&](std::uint32_t id) -> std::optional<std::size_t> {
        if (id >= solved.pool_base && id - solved.pool_base < solved.pool_bodies.size()) return id - solved.pool_base;
        return std::nullopt;
    };
    // ==== living world ==== a living-world capsule (DeckLab external body, e.g. a pedestrian's group 11 body)
    const auto external = [&](std::uint32_t id) -> std::optional<std::size_t> {
        if (id >= solved.external_base && id < solved.external_base + solved.external_bodies.size()) return id - solved.external_base;
        return std::nullopt;
    };
    const auto lanes = [](const std::array<std::uint32_t, 64>& w, std::size_t k) {
        return V{rf::bits(w[k]), rf::bits(w[k + 1]), rf::bits(w[k + 2]), rf::bits(w[k + 3])};
    };
    // ---- board_reports.rs collect: a board part against the world or an attached body.
    std::vector<fb::BoardContactReport> board_reports;
    for (const auto& w : rows) {
        if ((w[11] & 8u) == 0u || !(rf::bits(w[20]) > 0.f)) continue;
        const std::uint32_t a = w[31], b = w[43];
        const bool a_board = a < 7, b_board = b < 7;
        // ==== DMO physics ==== a DMO and (==== living world ====) a pedestrian's skater capsule are other entities' assemblies: 82C07D20
        // sets a flag by their group and handles the record as a ground contact (82C07F50..82C080D4)
        const bool a_world = a == solved.world_id || pool(a).has_value() || external(a).has_value(),
                   b_world = b == solved.world_id || pool(b).has_value() || external(b).has_value();
        const bool a_attached = a >= solved.actor_base && a < solved.world_id, b_attached = b >= solved.actor_base && b < solved.world_id;
        std::size_t part{};
        bool is_a{};
        if (a_board && (b_world || b_attached)) { part = a; is_a = true; }
        else if (b_board && (a_world || a_attached)) { part = b; is_a = false; }
        else continue;
        if (board_reports.size() == 16) break;
        const auto center = [&](std::uint32_t id) { const auto* bw = body_of(id); return bw ? body_v4(*bw, 4) : V{}; };
        const auto velocity = [&](std::uint32_t id) { const auto* bw = body_of(id); return bw ? body_v4(*bw, 8) : V{}; };
        const V normal = lanes(w, 28), ap = lanes(w, 0), bp = lanes(w, 4), ac = center(a), bc = center(b);
        const float a_weight = rf::bits(w[35]), b_weight = rf::bits(w[39]);
        const float inverse_weight = 1.f / (b_weight + a_weight);
        fb::BoardContactReport r;
        r.part = part;
        const float sign = is_a ? 1.f : -1.f;
        r.normal = {normal[0] * sign, normal[1] * sign, normal[2] * sign, 0.f};
        for (std::size_t i = 0; i < 3; ++i) r.position[i] = std::fma(ac[i] + ap[i], a_weight, (bc[i] + bp[i]) * b_weight) * inverse_weight;
        const V own = velocity(static_cast<std::uint32_t>(part)), other = velocity(is_a ? b : a);
        r.relative_linear_velocity = {own[0] - other[0], own[1] - other[1], own[2] - other[2], 0.f};
        r.other_surface = static_cast<std::uint16_t>(is_a ? w[55] : w[55] >> 16);
        r.own_entity = is_a ? b_attached : a_attached; // the attached bodies are the rider's skeleton (82C07F38..7F4C)
        if (const auto dmo = pool(is_a ? b : a); dmo && *dmo < solved.pool_groups.size()) r.other_group = solved.pool_groups[*dmo]; // ==== DMO physics ==== 12 / 14: 82C07D20's flags
        else if (const auto capsule = external(is_a ? b : a); capsule && *capsule < solved.external_groups.size())
            r.other_group = solved.external_groups[*capsule]; // ==== living world ==== 11 -> 0x8000000
        r.other_linear_velocity = other; // ==== DMO physics ==== 82D9C818 (the group-12 case)
        board_reports.push_back(r);
    }
    o.board_ground.update(board_reports, o.wheel_lines, in.reckoning_up, o.s.maximum_ground_angle_degrees, o.board_wiping_out,
                          in.board_alignment_active, in.board_alignment_flag_1044);
    std::array<V, 7> velocities{};
    for (std::size_t i = 0; i < 7 && i < bodies.size(); ++i) velocities[i] = body_v4(bodies[i], 8);
    o.board_ground.sample_velocities(velocities);
    // ---- skeleton_feedback.rs collect: skater parts 0..23 against the static world, 16 reports.
    const auto spies = fb::spy_contact_jacobians(rows, lab.update_frequency(), [&](std::uint32_t id) {
        const auto* bw = body_of(id);
        return bw ? body_v4(*bw, 4) : V{};
    });
    std::vector<fb::ContactReport> reports;
    const auto contact_body = [&](std::uint32_t id) {
        if (id >= solved.actor_base && id < solved.actor_base + 26) {
            const auto& part = actor.state.parts[id - solved.actor_base];
            return fb::ContactBody{part.body[35], rf::bits(part.inertia[4]), body_v4(part.body, 8)};
        }
        if (const auto k = external(id)) { const auto& b = solved.external_bodies[*k]; return fb::ContactBody{b[35], rf::bits(b[31]), body_v4(b, 8)}; } // ==== living world ====
        if (const auto k = pool(id)) { const auto& b = solved.pool_bodies[*k]; return fb::ContactBody{b[35], rf::bits(b[31]), body_v4(b, 8)}; } // ==== DMO physics ====
        return fb::ContactBody{1u, 0.f, {}}; // the static world
    };
    for (const auto& spy : spies) {
        // own board / self contacts are not observed; the world, the living-world capsules and the DMOs are
        if (spy.body_a != solved.world_id && spy.body_b != solved.world_id && !external(spy.body_a) && !external(spy.body_b) && !pool(spy.body_a) && !pool(spy.body_b)) continue;
        for (const bool side_a : {true, false}) {
            const std::uint32_t own = side_a ? spy.body_a : spy.body_b;
            if (own < solved.actor_base || own >= solved.actor_base + 24) continue;
            fb::ContactReport r;
            r.part = own - solved.actor_base;
            r.point = spy.position;
            const float sign = side_a ? 1.f : -1.f;
            for (std::size_t i = 0; i < 4; ++i) r.normal[i] = spy.normal[i] * sign;
            r.tag = side_a ? spy.tag & 0xFFFFu : spy.tag >> 16;
            const auto other = external(side_a ? spy.body_b : spy.body_a); // ==== living world ====
            r.other_group = other ? solved.external_groups[*other] : 0u; // the static world (group 0) or the capsule's group
            if (const auto dmo = pool(side_a ? spy.body_b : spy.body_a)) r.other_group = solved.pool_groups[*dmo]; // ==== DMO physics ==== 12 / 14
            r.body_a = contact_body(spy.body_a);
            r.body_b = contact_body(spy.body_b);
            r.side_a = side_a;
            r.solved_vector = spy.friction_force; // spy + 80
            reports.push_back(r);
        }
    }
    if (reports.size() > 16) reports.resize(16);
    std::array<Frame, 26> pose{}, frames{};
    std::array<V, 26> record_velocities{};
    const auto ops = research::reference_skater_spawn_candidate();
    for (std::size_t i = 0; i < 26; ++i) {
        pose[i] = frame_of(actor.record.pose[i]);
        record_velocities[i] = vec_of(actor.record.velocities[i]);
        frames[i] = frame_of(research::skater_part_transform(actor.state.parts[i].local_mass_frame, actor.state.parts[i].body, ops));
    }
    std::array<float, 24> part_weights{};
    for (std::size_t i = 0; i < 24; ++i) part_weights[i] = rf::bits(actor.weights.part[i]);
    fb::CollisionInput ci;
    ci.dt = p.timestep_2604;
    ci.plane_point = in.plane_point;
    ci.plane_normal = in.ground_normal_1216;
    ci.reference_velocity = in.reference_velocity;
    ci.com_velocity = in.com_velocity;
    ci.ragdoll = o.is_ragdoll;
    ci.disable_ground_filter = (p.flags_2472 & 0x8000u) != 0u;
    ci.ai_collision_scalar = (p.flags_2472 & 0x1000'0000u) != 0u;
    ci.offboard = in.offboard; ci.entering_offboard = in.entering_offboard; ci.category_600 = false; // ==== offboard ==== (no plants: category 600 false)
    // ==== nate pop ==== Update4_PostEngineAdjust 82DB6CF0 (RECOVERED): after Skateboard::UpdatePostPhysics (82DB6D1C, this
    // tick's contact count), request = SkateboardController +448 == 1 (held) && SkateboardBody +0x364 (any part in contact)
    // != 0, passed to Skeleton::UpdatePostPhysics 82BD80D8 -> SkeletonCollision info +0x5A: the timer restarts and the bone
    // drives go soft for CollisionEffectTime. In recordings: the tick a carried board touches down (run-jump mounts, get-offs,
    // some take-offs with the board in the hand); Processed2484 bit 26 is this timer running.
    ci.request_partial_ragdoll = in.board_held && o.board_ground.part_contact_count != 0;
    ci.pose = &pose;
    ci.velocities = &record_velocities;
    ci.part_weights = &part_weights;
    ci.body_frames = &frames;
    o.feedback.update(ci, reports);
    (void)o.feedback.fill_response(record_velocities, part_weights);
    // ExtraTargetPositions {com, lifted COM, following COM} = targets 3, 2, 3 (82BE18B8).
    o.pose_errors.targets = {frame_of(actor.drives.targets[3].requested)[3], frame_of(actor.drives.targets[2].requested)[3],
                             frame_of(actor.drives.targets[3].requested)[3]};
    o.pose_errors.update(pose, in.animation_to_world, in.drive_frames);
    const auto response = o.partial_ragdoll ? o.pose_errors.partial_response() : o.pose_errors.normal_response(o.feedback, in.ground_normal_1216);
    o.collision_pose_error = response.impulse;
    o.collision_maximum_error = response.maximum_error;
    o.collision_extra_errors = response.extra; // ==== offboard ====
}

// ============================================================ WipeoutGround 300 (wipeout_states/*.rs)
inline void set_target_drive(research::SkaterAssembly& a, std::size_t offset, const wo::DriveParams& params) {
    for (std::size_t k = 0; k < 3; ++k) a.drives.target_parameters[0][offset + k] = std::bit_cast<std::uint32_t>(params[k]);
    a.drives.target_parameters[0][offset + 3] = 1u; // RetailDriveType::SoftDrive
}
inline void set_linear_root(const Owner& o, research::SkaterAssembly& a, float weight) { set_target_drive(a, 0, wo::linear_root(o.s.drives, weight)); }
inline void set_angular_root(const Owner& o, research::SkaterAssembly& a, float weight) { set_target_drive(a, 4, wo::angular_root(o.s.drives, weight)); }

struct EnterContext {
    research::DeckLab* lab{};
    research::SkaterAssembly* actor{};
    rf::foot_ik::FootIk* foot_ik{};
    Processed p;
};
// lifecycle.rs Enter 82D3B5E8.
inline void enter(Owner& o, EnterContext& c) {
    auto& lab = *c.lab;
    auto& a = *c.actor;
    const auto& p = c.p;
    // skeleton_elapsed_16505 = false: no viewer consumer.
    o.state = wo::State{};
    o.contact.reset();
    o.prediction.reset();
    o.board_wiping_out = true;
    lab.set_collision_group(7);
    lab.set_angular_drag(6, 0.f); // deck angular drag
    const fb::ContactMaterial board{o.s.board_friction, o.s.board_friction, o.s.board_restitution};
    lab.set_board_material_override(material_words(board));
    lab.set_truck_targets({0u, 0u}); // ground steering targets = 0 (the graph skater's are zeroed by the caller)
    lab.enter_ground();              // the hook's angular and linear drives disabled
    if (c.foot_ik) { // the limb ownership flags and target history survive
        for (auto& limb : c.foot_ik->state.limbs) { limb.board_blend = 0.f; limb.external_blend = 0.f; limb.mode = rf::foot_ik::Mode::disabled; }
        c.foot_ik->enable_feet(false);
    }
    set_angular_root(o, a, 0.5f);
    set_linear_root(o, a, 0.f);
    auto sk = read_skeleton(a);
    // 82D3B748..B768: a bail out of the on-foot state starts within 2 m/s of the walking velocity, so the speed of a step up a ledge
    // (up to the full running speed, straight up) does not throw the body.
    if ((p.flags_2488 & 0x0020'0000u) != 0u) wo::body::blend_velocity(sk, p.walking_velocity_944);
    // HOST: the 1792 interaction probe (Processed1856 / 1880, the AI skaters' input) has no producer in the viewer.
    // 82D3B7CC..82D3B830: Processed2468 bit 2, a living-world takedown (TakeDownTargetableSuccess -> Actor sub_82592390: Actor+0x770
    // bit 30 and the unit vector pedestrian -> skater -> AnimOutPhysIn+0x2900 / +0x28F0 -> ProcessAnimOut 82DB5C50): part 12
    // (PART_SPINE2) is displaced by that direction x physics_wipeout LivingWorldPushForce (0.01). Its producer is the zombie
    // takedown (tools/deck_viewer/living_world_system.hpp zombie_chase).
    if ((p.flags_2468 & 4u) != 0u) sk.apply_part_displacement(12, wo::math::scale(p.living_world_push_1520, o.s.push_force));
    if (o.requests.reasons[6]) { // a landing too fast into the ground
        const V normal = p.up_544;
        wo::body::remove_normal_velocity(sk, normal);
        for (std::size_t i = 0; i < lab.bodies().size(); ++i) {
            const auto v3 = lab.part_linear_velocity(i);
            const V v{v3.x, v3.y, v3.z, 0.f};
            const V next = wo::math::sub(v, wo::math::scale(normal, wo::math::dot(normal, v)));
            lab.set_part_linear_velocity(i, {next[0], next[1], next[2]});
        }
        lab.set_deck_angular_velocity({0.f, 0.f, 0.f});
    }
    wo::body::limit_velocity(sk, 20.f);
    o.state.special_surface = (p.flags_2488 & 0x4000'0000u) != 0u; // ==== surfaces ==== REF Collision3481 (never set with --host-surfaces)
    o.state.surface_height = p.collision_scalar_2924;
    write_skeleton(a, sk);
    ragdoll_request(o, a, o.state.special_surface ? 10u : 8u);
    for (auto& part : a.state.parts) part.inertia[8] = 0u;
    o.state.move_board = (p.flags_2472 & 0x800u) != 0u; // HOST: no viewer producer of 2472 bit 11
    o.state.board_offset = {};                           // HOST: Processed816
    o.state.board_move_frames = 0;
    o.state.predicted_time = std::numeric_limits<float>::max();
    o.state.airborne_frames = 15;
    if ((p.flags_2468 & 8u) != 0u) { sk = read_skeleton(a); wo::body::set_velocity(sk, p.com_velocity_608); write_skeleton(a, sk); }
    o.state.velocity = vec_of(a.com.velocity); // board_frames.com_velocity (Skeleton16176)
    // Skeleton15760 / 15824 / 15888 as the preceding movement branch left them (its published targets);
    // HOST lift height 0: the viewer's riding targets carry no COM lift.
    o.skate_root = frame_of(a.drives.targets[1].requested);
    o.com_lift = ComLift{};
    o.com_lift.com_frame = frame_of(a.drives.targets[3].requested);
    o.com_lift.lifted_com_frame = frame_of(a.drives.targets[2].requested);
    ++o.wipeouts;
}
// lifecycle.rs Exit 82D3B990. The ragdoll persists until the teleport's SetUpNormal.
inline void exit(Owner& o, research::DeckLab& lab) {
    o.board_wiping_out = false;
    lab.set_angular_drag(6, o.s.deck_angular_drag);
    lab.set_collision_group(4);
    lab.set_board_material_override(std::nullopt);
    lab.set_wheel_material(lab.standard_wheel_material()); // the standard materials (HOST: the profile's, see the README)
    o.state.prevent_manual = false;
}

struct AdvanceContext {
    research::DeckLab* lab{};
    research::SkaterAssembly* actor{};
    const tr::TrajectoryWorld* world{};
    rf::SkeletonRootFrames* roots{};
    Processed p;
    V physical_com{};                       // Skeleton16144 (board_frames.centre_of_mass)
    V gravity{};                            // simulation gravity
    std::array<Frame, 24> animation_parts{}; // the mapped animation volumes (record / Skeleton12624 from ProcessData)
    Frame animation_to_world_input = rf::kIdentity; // the root at ProcessInput (control_ground)
    std::function<std::array<Frame, 24>()> first_tick_drive_frames; // GeneralUpdate IK at Processed2664 == 0
    std::array<Frame, 24> drive_frames{};   // out: the frames the drives consumed (Skeleton12624)
};
// Skeleton::UpdateWipeout 82BDFA88 on the live owners.
inline void update_skeleton(Owner& o, AdvanceContext& c, const wo::WeightOutput& weight) {
    auto& a = *c.actor;
    const auto& p = c.p;
    auto& roots = *c.roots;
    roots.initialize_heading = false;
    const auto r = wo::update_roots(c.animation_parts[23], frame_of(a.record.pose[23]), vec_of(a.record.velocities[23]), c.physical_com,
                                    p.com_velocity_608, p.state_timer_2664);
    roots.animation_to_world = r.animation_to_world;
    roots.world_to_animation = r.world_to_animation;
    // 82BDFAC8: the retained velocity skips 82BE1618 and its nested 82BE18B8.
    if (!o.state.retained_velocity_active) {
        const Frame hips = rf::orthonormalize(rf::compose_affine(r.animation_to_world, c.animation_parts[23]));
        const Frame root = rf::orthonormalize(o.skate_root.value_or(r.animation_to_world));
        a.set_targets({words_of(hips), words_of(root), words_of(o.com_lift.lifted_com_frame), words_of(o.com_lift.com_frame)});
    }
    o.skate_root = r.animation_to_world;
    o.com_lift.update(r.animation_to_world, c.physical_com, 0.f);
    c.drive_frames = p.state_timer_2664 == 0.f && c.first_tick_drive_frames ? c.first_tick_drive_frames() : c.animation_parts;
    // UpdateRagdoll 82BEB0C8 on the animation-volume buffer.
    const auto strengths = wo::ragdoll_strengths(o.s.drives, {weight.start, weight.end, weight.controlled,
                                                              (p.flags_2484 & 0x20u) != 0u ? weight.extra : 0.f,
                                                              (p.flags_2484 & 0x10u) != 0u ? weight.extra : 0.f});
    const auto ops = research::reference_skater_spawn_candidate();
    std::array<research::PoseWords, 24> pose{}, inverses{};
    for (std::size_t part = 0; part < 24; ++part) pose[part] = words_of(c.drive_frames[part]);
    for (std::size_t part = 1; part < 24; ++part) inverses[part] = words_of(rf::foot_ik::inverse_affine(c.drive_frames[part]));
    for (std::size_t part = 1; part < 23; ++part) {
        auto& bone = a.drives.bones[part - 1];
        bone.dynamics.mode = strengths.bones[part].mode;
        for (std::size_t k = 0; k < 2; ++k) bone.dynamics.strengths[k] = std::bit_cast<std::uint32_t>(strengths.bones[part].strengths[k]);
        for (unsigned channel = 0; channel < 2; ++channel) {
            if (!bone.active[channel]) continue;
            bone.frames[channel] = research::skater_bone_drive_frames(pose[part], inverses[part], inverses[bone.parent[channel]], ops);
            research::enable_skater_bone_drive(bone.dynamics, channel, bone.dynamics.strengths[channel], a.drives.settings, ops);
        }
    }
}
// contact.rs: the material responses and the collision-policy requests (82D3EC08).
inline void update_contact(Owner& o, research::SkaterAssembly& a, wo::Skeleton& sk, bool contact, const V& com_velocity,
                           const V& effective_axis, const std::array<float, 2>& controls) {
    wo::ContactResponseInput in;
    in.com_velocity_608 = com_velocity;
    if (o.feedback.flags.material_10) in.material10_normal = o.feedback.material_normals[0];
    if (o.feedback.flags.material_11) in.material11_normal = o.feedback.material_normals[1];
    in.effective_axis_224 = effective_axis;
    in.wipeout_control_2824_2828 = controls;
    const auto out = o.contact.update(sk, in);
    auto& s = o.state;
    s.material_ten_response = out.material10_finished_77;
    const bool air_mode = !contact && !(s.predicted_time <= 0.3f); // unordered values retain true
    const bool air_changed = s.air_collision_mode != air_mode;
    s.air_collision_mode = air_mode;
    const bool material_changed = s.material_eleven_response != out.material11_active_73;
    s.material_eleven_response = out.material11_active_73;
    if (!s.special_surface && (air_changed || material_changed)) {
        const std::uint32_t requested = s.material_eleven_response ? 9u : air_mode ? 11u : 8u;
        write_skeleton(a, sk);
        ragdoll_request(o, a, requested);
        sk = read_skeleton(a);
    }
}
// update.rs: the complete Wipeout300 update order 82D3B9C8.
inline void advance(Owner& o, AdvanceContext& c) {
    auto& a = *c.actor;
    const auto& p = c.p;
    auto& s = o.state;
    const bool contact = o.feedback.flags.any || s.below_surface;
    s.airborne_frames = contact ? -1 : s.airborne_frames + 1;
    if (!s.special_surface && (p.flags_2488 & 0x4000'0000u) != 0u) { // ==== surfaces ==== REF Collision3481 (never set with --host-surfaces)
        s.special_surface = true;
        s.surface_height = p.collision_scalar_2924;
        ragdoll_request(o, a, 10);
    }
    auto sk = read_skeleton(a);
    const V velocity = p.com_velocity_608;
    if (velocity[1] > 5.f && velocity[1] - s.velocity[1] > 5.f) wo::body::limit_velocity(sk, 5.f);
    s.velocity = velocity;
    const float speed = wo::math::length(velocity);
    wo::retained_velocity(s, sk, [&](float w) { set_linear_root(o, a, w); }, contact, p.flags_2468, velocity);
    const V position = p.com_position_592;
    if (s.special_surface) {
        s.below_surface = position[1] - s.surface_height < 0.f;
        wo::body::special_surface(sk, s.surface_height);
    }
    const Frame& effective = p.effective_192;
    const auto& controls = p.wipeout_control_2824;
    const auto& gesture = p.wipeout_gesture_2916;
    if (!s.below_surface) {
        update_contact(o, a, sk, contact, velocity, effective[2], controls);
        const float drag = s.slow && contact ? (s.over ? wo::math::clamp(s.settled_time * 0.15f + 0.05f, 0.f, 0.5f) : 0.05f) : 0.f;
        wo::body::set_wipeout_drag(sk, drag);
    }
    s.time += wo::kDt;
    s.response_time += wo::kDt;
    s.extra_weight_zero_time += wo::kDt;
    if (s.extra_weight > 0.f) s.extra_weight_zero_time = 0.f;
    s.response_scalar = 0.f;
    s.slow_time += wo::kDt;
    s.maximum_speed = speed - s.maximum_speed >= 0.f ? speed : s.maximum_speed;
    if (speed > 2.f) s.slow_time = 0.f;
    wo::update_response_counter(s, contact);
    const V& com = c.physical_com;
    bool control_applied = false;
    if (s.below_surface || s.imminent_surface_twelve) {
        wo::control_air(s, sk, com, controls, true);
    } else if ((p.flags_2484 & 0x100u) != 0u && s.response_time >= 0.1f) {
        const auto normal = wo::response_normal(o.feedback.flags.compliant ? std::optional<V>(o.feedback.highest_normal) : std::nullopt,
                                                o.prediction.result.valid() ? std::optional<V>(o.prediction.result.landing_normal) : std::nullopt);
        wo::trigger_response(s, sk, normal, controls);
    } else if (s.airborne_frames > 15 && !s.over) {
        wo::prepare_profile(s, o.s.profiles, gesture, controls);
        const auto& profile = o.s.profiles[s.profile];
        wo::control_profile_air(s, sk, com, effective, controls, profile);
        wo::drift(s, sk, profile);
        control_applied = true;
    } else if ((!contact && s.airborne_frames > 15) || s.over) {
        control_applied = wo::control_air(s, sk, com, controls, contact);
    } else {
        wo::prepare_profile(s, o.s.profiles, gesture, controls);
        wo::control_ground(s, sk, com, effective, p.ground_normal_464, o.s.profiles[s.profile], c.animation_to_world_input,
                           c.animation_parts[3], c.animation_parts[7]);
        control_applied = true;
    }
    const auto weight = wo::update_weights(s, o.s.weights, contact, control_applied, p.flags_2472, gesture);
    write_skeleton(a, sk);
    // ground steering update(0, SteeringTiltBlending): the graph skater's wipeout phase (truck targets zeroed at Enter).
    set_angular_root(o, a, weight.target_weight);
    update_skeleton(o, c, weight);
    if (s.move_board && s.board_move_frames < 21u)
        throw std::logic_error("HOST: the wipeout board offset force needs a MoveBoard producer (Processed2472 bit 11)");
    wo::manage_recovery(s, p.flags_2468, p.flags_2472, p.flags_2484, p.timestep_2604, o.s.recovery);
    o.prediction.advance(s, *c.world, position, c.gravity);
}
// lifecycle.rs post_physics (82D3ED30).
inline void post_physics(Owner& o, const research::SkaterAssembly& a) {
    wo::recovery_post_physics(o.state, vec_of(a.record.velocities[23]), vec_of(a.record.velocities[1]), o.feedback.flags.compliant, o.s.recovery);
}
// output.rs Fill 82D3EEE8.
inline wo::Output fill(const Owner& o, const research::SkaterAssembly& a) {
    const auto normal = wo::response_normal(o.feedback.flags.compliant ? std::optional<V>(o.feedback.highest_normal) : std::nullopt,
                                            o.prediction.result.valid() ? std::optional<V>(o.prediction.result.landing_normal) : std::nullopt);
    return wo::fill_output(o.state, frame_of(a.record.pose[23]), normal);
}
#endif

} // namespace skate3::viewer::wipeout_owner
