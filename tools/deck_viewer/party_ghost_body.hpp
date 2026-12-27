#pragma once
// ==== Party Play ==== The waiting players' bodies (research/PARTY_PLAY.md section 12).
//
// TU3 simulates every party player as a skater, so a waiting player standing at his spot is solid and the live skater can knock
// him over (the user's retail capture "players cant be hit.mp4": an ollie into the waiting player at Wrong Hole, both bail and
// lie on the ground). The port simulates one skater, so a waiting player is an animated extra actor (main.cpp party_ghosts). Here:
//
// - Solid (RECOVERED shapes, HOST placement): the waiting player's own physical skeleton, the 24 parts of the skater's physics
//   profile (SkaterAssembly: the same volumes, masses and collision group 5 as the live skater's skeleton), posed every frame on
//   his stand animation through map_animation_parts (anim_parts.hpp, ProcessData 82BD8BB4) and given to the live skater's
//   solve as external bodies (DeckLab external shapes), with his board's box (group 4: the native table pairs boards with
//   boards and skeletons with skeletons, not a board with a skeleton). The live skater's side is TU3's own skeleton feedback: a
//   group-5 contact force is scaled by physics_collision SkaterSkeletonScalar and feeds the ordinary wipeout requests
//   (skeleton_feedback.hpp, wipeout.hpp check_ground SkaterSkaterThresholdScalar), so whether the hitter bails is TU3's rule.
// - Shoved and knocked over (RECOVERED rule, HOST simulation): within 2.5 m of the live skater the skeleton is simulated (Sim, below)
//   and TU3's ground wipeout check reads how far it was pushed off its pose (Wipeout_GroundMaxSquash, PoseErrors 82BEBEA8) and
//   the contact force (hit(): a riding skeleton's contact x SkaterSkeletonScalar against Wipeout_GroundSkeletonMaxContact x
//   SkaterSkaterThresholdScalar; a wiping-out skater's ragdoll unscaled against the plain limit, 82BD4A30's generic case). The
//   retail capture's case is the second: the hitter bails on the contact and his ragdoll takes the waiting player down.
//   No other skater-on-skater rule exists in TU3 (traced 2026-11-15: no skater OnEntityCollision, no message, no impulse;
//   side-session note party-play-skater-hit.md).
// - The fall (RECOVERED owner, HOST simulation): TU3's WipeoutGround Enter on that skeleton (wipeout_owner.hpp enter 82D3B5E8: the
//   board in group 7 with the wipeout material, the root drives, SetUpRagdoll 82BE6D60 limits / group 6 / ragdoll materials,
//   masses and self-collision table), then every physics tick the WipeoutGround weights (update_weights) and UpdateRagdoll's bone
//   drive strengths (ragdoll_strengths 82BEB0C8). HOST: in its own DeckLab (TU3: one simulation for all skaters; here the live
//   skater's parts are external bodies in it and its parts external bodies in the live one); the bone drives aim at the stand
//   pose (TU3: the wipeout state's animation); no air / ground control profiles, no recovery: he lies until his next placement
//   (the next turn).
// ==== career story ==== A challenge's opponent that comes off its board falls the same way, at the speed it rode with (tumble();
// living_world_system.hpp let_fall).
#include "anim_parts.hpp"
#include "offboard_owner.hpp"
#include "wipeout_owner.hpp"
#include "skate3/deck_lab.hpp"
#include "skate3/skater_assembly.hpp"
#include "skate3/skater_record.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The functions with large locals stay out of line: main.cpp's scene function, which calls them, already holds a frame near the 1 MB
// stack (inlined into it they grew it past the limit on a later scene load).
#if defined(_MSC_VER)
#define PARTY_GHOST_OUT_OF_LINE __declspec(noinline)
#else
#define PARTY_GHOST_OUT_OF_LINE __attribute__((noinline))
#endif
namespace skate3::viewer::party_ghost {
#if defined(SKATE3_HAS_SKATER_DRIVES)
namespace rs = skate3::research;
namespace wpo = skate3::viewer::wipeout_owner;
namespace wo = skate3::viewer::reference::wipeout;
namespace obo = skate3::viewer::offboard_owner;
using Mat4 = std::array<float, 16>; // column-major (render::Mat4)

inline float fl(std::uint32_t w) { return std::bit_cast<float>(w); }
inline std::uint32_t wd(float v) { return std::bit_cast<std::uint32_t>(v); }
inline rs::PoseWords pose_of(const Mat4& m) {
    rs::PoseWords p{};
    for (std::size_t k = 0; k < 16; ++k) p[k] = wd(m[k]);
    p[3] = p[7] = p[11] = p[15] = 0u;
    return p;
}
inline Mat4 mat_of(const rs::PoseWords& p) {
    Mat4 m{};
    for (std::size_t k = 0; k < 16; ++k) m[k] = fl(p[k]);
    m[3] = m[7] = m[11] = 0.f;
    m[15] = 1.f;
    return m;
}
inline Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (std::size_t c = 0; c < 4; ++c)
        for (std::size_t row = 0; row < 4; ++row) {
            float s = 0.f;
            for (std::size_t k = 0; k < 4; ++k) s += a[k * 4 + row] * b[c * 4 + k];
            r[c * 4 + row] = s;
        }
    return r;
}
inline Mat4 inverse_rigid(const Mat4& m) { // orthonormal basis + translation
    Mat4 r{};
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t row = 0; row < 3; ++row) r[c * 4 + row] = m[row * 4 + c];
    for (std::size_t row = 0; row < 3; ++row) r[12 + row] = -(r[row] * m[12] + r[4 + row] * m[13] + r[8 + row] * m[14]);
    r[15] = 1.f;
    return r;
}
// A body's frame from its words: the basis rows 16..27 and the position 4..6 (as target_clip_skater's carrier).
inline Mat4 body_frame(const rs::BodyWords& b) {
    Mat4 m{};
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t k = 0; k < 3; ++k) m[c * 4 + k] = fl(b[16 + 4 * c + k]);
    for (std::size_t k = 0; k < 3; ++k) m[12 + k] = fl(b[4 + k]);
    m[15] = 1.f;
    return m;
}
// A skater part's frame (82585CB0 through its local mass frame), the frame set_part_transform places.
inline Mat4 part_frame(const rs::SkaterPart& part) {
    return mat_of(rs::skater_part_transform(part.local_mass_frame, part.body, rs::reference_skater_spawn_candidate()));
}

// The waiting player's skeleton: a copy of the live skater's, set back to the normal riding set-up (SetUpNormal 82BE7280 through
// wipeout_owner restore_normal: group 5, animated masses, normal limits), every part enabled.
inline PARTY_GHOST_OUT_OF_LINE void init_body(std::unique_ptr<rs::SkaterAssembly>& body, const rs::SkaterAssembly& live, const wpo::StockSettings& settings) {
    body = std::make_unique<rs::SkaterAssembly>(live);
    const auto normal = std::make_unique<wpo::Owner>(settings); // (Owner takes the settings by value: kept out of the caller's frame)
    wpo::restore_normal(*normal, *body);
    body->collision_disabled = {};
    body->part_enabled.reset();
}

// The 24 mapped physical parts of a bank pose (S3POSE03 layout, animation space): map_animation_parts on the pose's globals.
inline PARTY_GHOST_OUT_OF_LINE std::array<rs::PoseWords, 24> animation_parts(const rs::AnimationPartMap& map, const std::vector<Mat4>& globals) {
    std::vector<anim::Matrix> g(globals.size());
    for (std::size_t i = 0; i < globals.size(); ++i)
        for (std::size_t c = 0; c < 4; ++c)
            for (std::size_t r = 0; r < 4; ++r) g[i][c][r] = globals[i][c * 4 + r];
    return map.map(g);
}

// The physical part each joint of a skin follows: its own bone's, else its nearest ancestor's (as the live skater's skin, character_part).
inline std::vector<int> joint_parts(const rs::SkaterProfile& profile, const std::vector<std::string>& names, const std::vector<std::int32_t>& parents) {
    std::vector<int> out(names.size(), 0);
    for (std::size_t j = 0; j < names.size(); ++j) {
        int joint = static_cast<int>(j), part = -1;
        while (joint >= 0 && part < 0) {
            const auto k = static_cast<std::size_t>(joint);
            part = profile.bone_index(names[k].substr(0, names[k].find("_REPARENTED")));
            if (part < 0) joint = k < parents.size() ? parents[k] : -1;
        }
        out[j] = (std::max)(part, 0);
    }
    return out;
}

// Places the skeleton's parts 0..23 at `placement` x their animation part (the actor's world x alignment, as its palette), the
// two extra COM followers at the COM frame (the hips' basis, the weighted part translations; target_clip_skater), rates cleared.
inline PARTY_GHOST_OUT_OF_LINE void pose_skeleton(rs::SkaterAssembly& a, const std::array<rs::PoseWords, 24>& parts, const Mat4& placement) {
    const auto ops = rs::reference_skater_spawn_candidate();
    std::array<rs::PoseWords, 24> world{};
    for (std::size_t i = 0; i < 24; ++i) world[i] = pose_of(multiply(placement, mat_of(parts[i])));
    auto com = world[23];
    for (std::size_t k = 0; k < 3; ++k) {
        float sum = 0.f;
        for (std::size_t i = 0; i < 24; ++i) sum += fl(a.weights.fractional[i]) * fl(world[i][12 + k]);
        com[12 + k] = wd(sum);
    }
    for (std::size_t i = 0; i < 26; ++i) {
        rs::set_part_transform(a.state.parts[i], i < 24 ? world[i] : com, ops);
        auto& b = a.state.parts[i].body;
        for (std::size_t k = 0; k < 3; ++k) { b[8 + k] = 0u; b[12 + k] = 0u; b[40 + k] = 0u; }
    }
}

// The external shapes a skeleton (and a board box) give another simulation, in DeckLab order (capsules, then boxes), with the
// owner of each (`part`: 0..25 a skeleton part, 26 the board).
struct Shapes {
    std::vector<rs::DeckLab::ExternalCapsule> capsules;
    std::vector<rs::DeckLab::ExternalBox> boxes;
    std::vector<int> capsule_part, box_part;
    void clear() { capsules.clear(); boxes.clear(); capsule_part.clear(); box_part.clear(); }
};
// Every collision-enabled part's volume at its body (SkaterAssembly::volumes: a sphere, a capsule along the body's Z, or a box),
// its mass (the live inverse mass), its velocity (or zero) and the skeleton's collision group.
inline PARTY_GHOST_OUT_OF_LINE void add_skeleton(Shapes& out, const rs::SkaterAssembly& a, bool moving) {
    for (unsigned part = 0; part < 26; ++part) {
        if (!a.collision_enabled(part) || a.collision_disabled[part]) continue;
        const auto& b = a.state.parts[part].body;
        const auto& d = a.definition.parts[part];
        const float inverse_mass = fl(a.state.parts[part].inertia[4]);
        if (!(inverse_mass > 0.f) || !std::isfinite(inverse_mass)) continue;
        const float mass = 1.f / inverse_mass;
        const skate3::Vec3 c{fl(b[4]), fl(b[5]), fl(b[6])};
        const skate3::Vec3 v = moving ? skate3::Vec3{fl(b[8]), fl(b[9]), fl(b[10])} : skate3::Vec3{};
        const std::uint32_t group = a.pair_group(part);
        if (d.shape == rs::SkaterShape::box) {
            rs::DeckLab::ExternalBox x;
            x.centre = c;
            x.x = {fl(b[16]), fl(b[17]), fl(b[18])};
            x.y = {fl(b[20]), fl(b[21]), fl(b[22])};
            x.z = {fl(b[24]), fl(b[25]), fl(b[26])};
            x.half = {fl(d.half_extents[0]), fl(d.half_extents[1]), fl(d.half_extents[2])};
            if (!(x.half.x > 0.f) || !(x.half.y > 0.f) || !(x.half.z > 0.f)) continue;
            x.mass = mass;
            x.velocity = v;
            x.group = group;
            out.boxes.push_back(x);
            out.box_part.push_back(static_cast<int>(part));
        } else {
            const float radius = fl(d.radius);
            if (!(radius > 0.f)) continue;
            const float half = d.shape == rs::SkaterShape::capsule ? fl(d.half_length) : 0.f;
            const skate3::Vec3 axis{fl(b[24]), fl(b[25]), fl(b[26])};
            rs::DeckLab::ExternalCapsule x;
            x.a = {c.x - axis.x * half, c.y - axis.y * half, c.z - axis.z * half};
            x.b = {c.x + axis.x * half, c.y + axis.y * half, c.z + axis.z * half};
            x.radius = radius;
            x.mass = mass;
            x.velocity = v;
            x.group = group;
            out.capsules.push_back(x);
            out.capsule_part.push_back(static_cast<int>(part));
        }
    }
}
// The board as one box (HOST: TU3's board is its seven bodies, group 4): the board bundle's bind-space box through the frame its
// first joint's palette gives it, the board's mass.
inline PARTY_GHOST_OUT_OF_LINE void add_board(Shapes& out, const Mat4& m, const std::array<float, 6>& bounds, float mass, const skate3::Vec3& velocity, std::uint32_t group) {
    skate3::Vec3 axes[3];
    float scale[3]{};
    for (std::size_t c = 0; c < 3; ++c) {
        const float l = std::sqrt(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
        if (!(l > 1e-6f)) return;
        scale[c] = l;
        axes[c] = {m[c * 4] / l, m[c * 4 + 1] / l, m[c * 4 + 2] / l};
    }
    const float mid[3]{(bounds[0] + bounds[3]) * .5f, (bounds[1] + bounds[4]) * .5f, (bounds[2] + bounds[5]) * .5f};
    rs::DeckLab::ExternalBox x;
    x.centre = {m[12] + m[0] * mid[0] + m[4] * mid[1] + m[8] * mid[2], m[13] + m[1] * mid[0] + m[5] * mid[1] + m[9] * mid[2],
                m[14] + m[2] * mid[0] + m[6] * mid[1] + m[10] * mid[2]};
    x.x = axes[0];
    x.y = axes[1];
    x.z = axes[2];
    x.half = {(bounds[3] - bounds[0]) * .5f * scale[0], (bounds[4] - bounds[1]) * .5f * scale[1], (bounds[5] - bounds[2]) * .5f * scale[2]};
    if (!(x.half.x > 0.f) || !(x.half.y > 0.f) || !(x.half.z > 0.f) || !(mass > 0.f)) return;
    x.mass = mass;
    x.velocity = velocity;
    x.group = group;
    out.boxes.push_back(x);
    out.box_part.push_back(26);
}

// TU3's ground wipeout force check (check_ground 82D8F9E0 on the regional forces, SkeletonCollision feedback 82BD4A30) from the
// waiting player's side, on the live simulation's last solve: for every contact with impulse between one of his shapes
// (his skeleton parts 1..23 among the external bodies) and a live board body or skeleton part, |v_other . n| (his own velocity zero,
// INFERRED), x SkaterSkeletonScalar against a skeleton (group 5 case), unscaled against the board (group 4 case).
struct Thresholds {
    float skeleton_scalar{}, skater_threshold_scalar{}, max_contact{}, max_arm_contact{};
};
struct Hit {
    float force{}, threshold{};
    int part{-1};
    bool skater{};
    bool over() const { return part >= 0 && force > threshold; }
};
// `ext_ghost` / `ext_part`: per external index of the live solve, the waiting player and his part (0..25, 26 the board; -1 other).
inline PARTY_GHOST_OUT_OF_LINE Hit hit(const rs::DeckLab& lab, const std::vector<int>& ext_ghost, const std::vector<int>& ext_part, int ghost, const Thresholds& t) {
    Hit best;
    const auto& solved = lab.solved_contacts();
    const auto* live = lab.skater();
    const auto bodies = lab.bodies();
    float body_force = 0.f, arm_force = 0.f, skater_force = 0.f;
    int body_part = -1, arm_part = -1;
    for (const auto& w : solved.rows) {
        if (!(fl(w[20]) > 0.f)) continue;
        for (const bool side_a : {true, false}) {
            const std::uint32_t own = side_a ? w[31] : w[43], other = side_a ? w[43] : w[31];
            if (own < solved.external_base || own - solved.external_base >= ext_ghost.size() || ext_ghost[own - solved.external_base] != ghost) continue;
            const int part = ext_part[own - solved.external_base];
            if (part <= 0 || part >= 24) continue; // record_force needs part > 0; the board box is not his skeleton
            skate3::Vec3 v{};
            bool skeleton = false;
            if (other < bodies.size()) {
                const auto& b = bodies[other];
                v = {fl(b[8]), fl(b[9]), fl(b[10])};
            } else if (live && other >= solved.actor_base && other < solved.actor_base + 24) {
                const auto& b = live->state.parts[other - solved.actor_base].body;
                v = {fl(b[8]), fl(b[9]), fl(b[10])};
                // RECOVERED (82BD4A30): only another skater's riding skeleton (group 5) takes SkaterSkeletonScalar and makes the thresholds
                // x SkaterSkaterThresholdScalar; a wiping-out skater's ragdoll (6 / 7) is the generic case, unscaled
                skeleton = live->pair_group(static_cast<unsigned>(other - solved.actor_base)) == 5u;
            } else continue;
            const skate3::Vec3 n{fl(w[28]), fl(w[29]), fl(w[30])};
            float force = std::fabs(v.x * n.x + v.y * n.y + v.z * n.z);
            if (skeleton) { force *= t.skeleton_scalar; skater_force = std::max(skater_force, force); }
            const bool arm = part >= 3 && part <= 10; // INFERRED: the hand / arm parts (ragdoll_strengths' upper set) are the arm regions
            if (arm) { if (force > arm_force) { arm_force = force; arm_part = part; } }
            else if (force > body_force) { body_force = force; body_part = part; }
        }
    }
    const float scale = skater_force > 0.f ? t.skater_threshold_scalar : 1.f;
    const float body_limit = t.max_contact * scale, arm_limit = t.max_arm_contact;
    const bool body_over = body_part >= 0 && body_force > body_limit, arm_over = arm_part >= 0 && arm_force > arm_limit;
    if (body_over || (!arm_over && body_part >= 0 && (arm_part < 0 || body_force / body_limit >= arm_force / arm_limit))) {
        best = {body_force, body_limit, body_part, skater_force > 0.f};
    } else if (arm_part >= 0) {
        best = {arm_force, arm_limit, arm_part, skater_force > 0.f};
    }
    return best;
}

// The waiting player's physical skeleton while the live skater is near him (HOST: TU3 simulates every party skater all the time;
// here only within a few metres, and in its own DeckLab with his board, the live skater's parts external bodies in it). Standing, it is
// driven to the stand pose as the live skater's skeleton is to its animation (main.cpp target_clip_skater: update_animation on the
// animation-space parts, the four root targets on the pose in the world). TU3's ground wipeout check then reads how far a shove moved
// it off the pose: PoseErrors 82BEBEA8 (each part's translation against its target; maximum_error over parts 23, 17, 18, 16, 21, 22,
// 20, 1) over Wipeout_GroundMaxSquash knocks him over (check_ground 82D8F9E0, request 18). Fallen: WipeoutGround (fall()).
struct Sim {
    std::unique_ptr<rs::DeckLab> lab;
    std::unique_ptr<wpo::Owner> owner;     // the wipeout owner, once fallen
    std::array<rs::PoseWords, 24> stand{}; // the animation-space stand pose (the drives' targets; after the fall: HOST, as TU3's wipeout clips)
    Mat4 placement{};                      // the stand pose in the world (the actor's world x alignment, lifted)
    std::array<Mat4, 26> fall_parts{};     // each part's frame at the fall (the palettes follow their part from there)
    Mat4 fall_deck{};
    std::vector<Mat4> fall_body, fall_board;
    float error{}, peak_error{}, time{};
    float contact_timer{}, effect_time{}; // SkeletonCollision's timer (82BD4A30): set to CollisionEffectTime by a contact
    std::uint64_t ticks{};
    bool fallen() const { return owner != nullptr; }
};
// The stand pose in the world (parts 0..23 at placement x part) and its COM frame (the hips' basis, the weighted part translations).
inline PARTY_GHOST_OUT_OF_LINE std::array<rs::PoseWords, 24> world_pose(const std::array<rs::PoseWords, 24>& stand, const Mat4& placement) {
    std::array<rs::PoseWords, 24> world{};
    for (std::size_t i = 0; i < 24; ++i) world[i] = pose_of(multiply(placement, mat_of(stand[i])));
    return world;
}
inline PARTY_GHOST_OUT_OF_LINE rs::PoseWords com_frame(const rs::SkaterAssembly& a, const std::array<rs::PoseWords, 24>& world) {
    auto com = world[23];
    for (std::size_t k = 0; k < 3; ++k) {
        float sum = 0.f;
        for (std::size_t i = 0; i < 24; ++i) sum += fl(a.weights.fractional[i]) * fl(world[i][12 + k]);
        com[12 + k] = wd(sum);
    }
    return com;
}
inline PARTY_GHOST_OUT_OF_LINE void drive_to_stand(Sim& s) {
    auto& a = *s.lab->skater();
    const auto world = world_pose(s.stand, s.placement);
    const auto com = com_frame(a, world);
    // the drive weight (CollisionFeedback 82BD4A30: 1 - timer / CollisionEffectTime): a contact slackens the bone drives to their
    // collision strengths (update_skater_drives), as the live skater's (main.cpp passes feedback.drive_weight)
    const float ratio = s.effect_time > 0.f ? std::clamp(s.contact_timer / s.effect_time, 0.f, 1.f) : 0.f;
    a.update_animation(s.stand, false, wd(1.f - ratio));
    a.set_targets({world[23], world[0], com, com});
}
// A copy of the posed skeleton (pose_skeleton) on his board (part 0's frame: the deck) in a simulation of its own.
inline PARTY_GHOST_OUT_OF_LINE std::unique_ptr<Sim> activate(const rs::DeckProfile& profile, const rs::SkaterAssembly& posed, const std::array<rs::PoseWords, 24>& stand,
                                     const Mat4& placement) {
    auto s = std::make_unique<Sim>();
    s->stand = stand;
    s->placement = placement;
    s->lab = std::make_unique<rs::DeckLab>(profile);
    auto& lab = *s->lab;
    const Mat4 deck = mat_of(world_pose(stand, placement)[0]);
    lab.reset({deck[12], deck[13], deck[14]});
    obo::board_pose::M frame{};
    for (std::size_t c = 0; c < 4; ++c) frame[c] = {deck[c * 4], deck[c * 4 + 1], deck[c * 4 + 2], c == 3 ? 1.f : 0.f};
    obo::board_pose::set_board_transform(lab, frame);
    lab.attach_skater(posed);
    auto& a = *lab.skater();
    const auto ops = rs::reference_skater_spawn_candidate();
    for (std::size_t i = 0; i < 26; ++i) {
        auto& b = a.state.parts[i].body;
        for (std::size_t k = 0; k < 3; ++k) { b[8 + k] = 0u; b[12 + k] = 0u; b[36 + k] = profile.simulation[36 + k]; b[40 + k] = 0u; }
    }
    // the record / COM publication from the pose (SkeletonState::Reset 82BEBBB0, as main.cpp reset_skater_to_animation)
    a.record = {};
    a.com = {};
    rs::seed_com_publication(a.com, a.state);
    for (int k = 0; k < 2; ++k)
        rs::update_physical_record(a.record, rs::skater_part_transform(a.state.parts[0].local_mass_frame, a.state.parts[0].body, ops), a.state, a.weights, ops);
    a.com.centre_of_mass = a.com.previous = a.record.centre_of_mass;
    drive_to_stand(*s);
    return s;
}
// The palettes on the simulated skeleton: each joint follows its part (`joint_part`) rigidly, standing from its stand target
// (`palette`: this frame's animation palette; the board as drawn), fallen from the fall (the board its deck).
inline PARTY_GHOST_OUT_OF_LINE void follow(const Sim& s, const std::vector<int>& joint_part, const std::vector<Mat4>& palette, bool board_joints, std::vector<Mat4>& out) {
    const auto& a = *s.lab->skater();
    std::array<Mat4, 26> delta{};
    Mat4 board{};
    board[0] = board[5] = board[10] = board[15] = 1.f;
    if (s.fallen()) {
        for (std::size_t i = 0; i < 26; ++i) delta[i] = multiply(part_frame(a.state.parts[i]), inverse_rigid(s.fall_parts[i]));
        board = multiply(body_frame(s.lab->body()), inverse_rigid(s.fall_deck));
    } else {
        const auto world = world_pose(s.stand, s.placement);
        for (std::size_t i = 0; i < 24; ++i) delta[i] = multiply(part_frame(a.state.parts[i]), inverse_rigid(mat_of(world[i])));
        delta[24] = delta[25] = delta[23];
    }
    const auto& reference = s.fallen() ? (board_joints ? s.fall_board : s.fall_body) : palette;
    out.resize(reference.size());
    for (std::size_t j = 0; j < reference.size(); ++j) {
        const int p = board_joints ? -1 : j < joint_part.size() ? joint_part[j] : 0;
        out[j] = multiply(p < 0 ? board : delta[static_cast<std::size_t>(std::clamp(p, 0, 25))], reference[j]);
    }
}
// WipeoutGround Enter (wipeout_owner.hpp enter 82D3B5E8) on the simulated skeleton, where the shove left it.
inline PARTY_GHOST_OUT_OF_LINE void fall(Sim& s, const wpo::StockSettings& settings, const std::vector<int>& joint_part, const std::vector<Mat4>& body_palette,
                 const std::vector<Mat4>& board_palette) {
    if (s.fallen()) return;
    follow(s, joint_part, body_palette, false, s.fall_body); // the palettes as drawn this moment
    s.fall_board = board_palette;
    auto& lab = *s.lab;
    auto& a = *lab.skater();
    for (std::size_t i = 0; i < 26; ++i) s.fall_parts[i] = part_frame(a.state.parts[i]);
    s.fall_deck = body_frame(lab.body());
    s.owner = std::make_unique<wpo::Owner>(settings);
    wpo::EnterContext ec;
    ec.lab = &lab;
    ec.actor = &a;
    wpo::enter(*s.owner, ec);
    s.time = 0.f;
}
// Somebody on the move comes off the board: from the pose `globals` (bank) at `placement`, drawn as `body_palette` and `board_palette`, at `velocity` m/s.
inline PARTY_GHOST_OUT_OF_LINE std::unique_ptr<Sim> tumble(const rs::DeckProfile& profile, const rs::SkaterAssembly& live, const wpo::StockSettings& settings,
                                                           const rs::AnimationPartMap& map, const std::vector<Mat4>& globals, const Mat4& placement,
                                                           const std::array<float, 3>& velocity, const std::vector<int>& joint_part,
                                                           const std::vector<Mat4>& body_palette, const std::vector<Mat4>& board_palette) {
    std::unique_ptr<rs::SkaterAssembly> posed;
    init_body(posed, live, settings);
    const auto pose = animation_parts(map, globals);
    pose_skeleton(*posed, pose, placement);
    auto s = activate(profile, *posed, pose, placement);
    fall(*s, settings, joint_part, body_palette, board_palette);
    for (auto& part : s->lab->skater()->state.parts)
        for (std::size_t k = 0; k < 3; ++k) part.body[8 + k] = wd(velocity[k]);
    for (std::size_t part = 0; part < s->lab->bodies().size(); ++part) s->lab->set_part_linear_velocity(part, {velocity[0], velocity[1], velocity[2]});
    return s;
}
// One physics tick. Standing: the drives to the stand pose, the solve, then TU3's pose error. Fallen: the WipeoutGround weights
// (update_weights; contact = a skeleton contact on the last solve), the angular root drive and UpdateRagdoll's bone drive strengths
// (ragdoll_strengths 82BEB0C8) toward the stand pose, then the solve. `others`: the live skater's parts.
inline PARTY_GHOST_OUT_OF_LINE void tick(Sim& s, const skate3::CollisionWorld& world, const Shapes& others) {
    auto& lab = *s.lab;
    auto& a = *lab.skater();
    if (!s.fallen()) { drive_to_stand(s); s.contact_timer = std::max(0.f, s.contact_timer - wo::kDt); }
    else {
        auto& o = *s.owner;
        bool contact = false;
        const auto& solved = lab.solved_contacts();
        for (const auto& w : solved.rows) {
            const bool a_part = w[31] >= solved.actor_base && w[31] < solved.actor_base + 24, b_part = w[43] >= solved.actor_base && w[43] < solved.actor_base + 24;
            if (a_part != b_part) { contact = true; break; }
        }
        o.state.time += wo::kDt;
        const auto weight = wo::update_weights(o.state, o.s.weights, contact, false, 0u, {0.f, 0.f});
        wpo::set_angular_root(o, a, weight.target_weight);
        const auto strengths = wo::ragdoll_strengths(o.s.drives, {weight.start, weight.end, weight.controlled, 0.f, 0.f});
        const auto ops = rs::reference_skater_spawn_candidate();
        std::array<rs::PoseWords, 24> inverses{};
        for (std::size_t part = 1; part < 24; ++part) inverses[part] = pose_of(inverse_rigid(mat_of(s.stand[part])));
        for (std::size_t part = 1; part < 23; ++part) { // as wipeout_owner update_skeleton (82BEB0C8 on the animation-volume buffer)
            auto& bone = a.drives.bones[part - 1];
            bone.dynamics.mode = strengths.bones[part].mode;
            for (std::size_t k = 0; k < 2; ++k) bone.dynamics.strengths[k] = wd(strengths.bones[part].strengths[k]);
            for (unsigned channel = 0; channel < 2; ++channel) {
                if (!bone.active[channel]) continue;
                bone.frames[channel] = rs::skater_bone_drive_frames(s.stand[part], inverses[part], inverses[bone.parent[channel]], ops);
                rs::enable_skater_bone_drive(bone.dynamics, channel, bone.dynamics.strengths[channel], a.drives.settings, ops);
            }
        }
    }
    lab.set_external_shapes(others.capsules, others.boxes);
    lab.tick(world);
    if (!s.fallen()) { // PoseErrors::update / maximum_error (82BEBEA8), each part against its target
        const auto targets = world_pose(s.stand, s.placement);
        float worst = 0.f;
        for (const std::size_t part : {23u, 17u, 18u, 16u, 21u, 22u, 20u, 1u}) {
            const Mat4 p = part_frame(a.state.parts[part]);
            const float dx = p[12] - fl(targets[part][12]), dy = p[13] - fl(targets[part][13]), dz = p[14] - fl(targets[part][14]);
            worst = std::max(worst, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        s.error = worst;
        s.peak_error = std::max(s.peak_error, worst);
    }
    s.time += wo::kDt;
    ++s.ticks;
}
// The simulated skeleton's centre-of-mass speed (diagnostics).
inline float speed(const Sim& r) {
    const auto& v = r.lab->skater()->com.velocity;
    return std::sqrt(fl(v[0]) * fl(v[0]) + fl(v[1]) * fl(v[1]) + fl(v[2]) * fl(v[2]));
}
#endif
} // namespace skate3::viewer::party_ghost
