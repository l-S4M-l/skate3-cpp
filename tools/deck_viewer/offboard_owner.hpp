#pragma once
// The deck viewer's TU3 off-board owner glue (README "Off-board"): skate-game
// physics/biped_ground.rs (+ services.rs, ground_board.rs, lifecycle.rs, feet.rs),
// physics/offboard/skeleton_ground*.rs, board_manager/runtime.rs, the
// SetPhysicsState controller branch (player_state/transition.rs) and the board
// SetTransform 82C0B2C8 (skate-core physics/board_pose.rs), on the viewer's DeckLab /
// SkaterAssembly / foot IK owners. The numerical slices are the differential-tested
// ports offboard_{controller,contacts,possession,air}.hpp; this header only
// sequences them in the reference's order and adapts the live owners. Where the
// viewer has no producer the input is named HOST below (and in the README).
#include "../../viewer/examples/frame_profile.hpp" // HOST diagnostic (SKATE3_FRAME_PROFILE)
#include "offboard_controller.hpp"
#include "offboard_contacts.hpp"
#include "offboard_possession.hpp"
#include "offboard_air.hpp"
#include "foot_ik.hpp"
#include "graph_skater.hpp"
#include "skeleton_root.hpp"
#include "wipeout_owner.hpp"
#include "skate3/animation_pose.hpp"
#include "skate3/deck_lab.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace skate3::viewer::offboard_owner {
namespace ob = reference::offboard;
namespace rf = reference;
using ob::Frame;
using ob::Vector;

// ============================================================ board_pose.rs (BoardRuntime::set_transform 82C0B2C8)
// The complete TU3 board SetTransform and its part/pose dependencies, in the reference's
// guest lane order (arithmetic.rs, normalization.rs, part.rs). Board parts carry identity
// local mass frames (82C09290 resets them; the DeckLab body pose is the part pose).
namespace board_pose {
using V = std::array<float, 4>;
using M = std::array<V, 4>;
inline V add(const V& a, const V& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]}; }
inline V sub(const V& a, const V& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]}; }
inline V mul(const V& a, const V& b) { return {a[0] * b[0], a[1] * b[1], a[2] * b[2], a[3] * b[3]}; }
inline V splat(float v) { return {v, v, v, v}; }
inline V madd(const V& a, const V& b, const V& c) {
    return {std::fma(a[0], b[0], c[0]), std::fma(a[1], b[1], c[1]), std::fma(a[2], b[2], c[2]), std::fma(a[3], b[3], c[3])};
}
inline V nmsub(const V& a, const V& b, const V& c) {
    return {std::fma(-a[0], b[0], c[0]), std::fma(-a[1], b[1], c[1]), std::fma(-a[2], b[2], c[2]), std::fma(-a[3], b[3], c[3])};
}
inline V perm(const V& a, const std::array<std::size_t, 4>& p) { return {a[p[0]], a[p[1]], a[p[2]], a[p[3]]}; }
inline float dot(const V& a, const V& b, bool four) {
    const float d3 = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    return four ? d3 + a[3] * b[3] : d3;
}
inline float rsqrt(float v) {
    float e = ob::rsqrt_estimate(v);
    for (int i = 0; i < 2; ++i) {
        const float s = e * e;
        const float h = e * 0.5f;
        e = std::fma(h, std::fma(-v, s, 1.f), e);
    }
    return e;
}
inline V normalize(const V& v, bool four) { return mul(v, splat(rsqrt(dot(v, v, four)))); }
inline V cross(const V& a, const V& b) {
    return perm(nmsub(perm(a, {1, 2, 0, 3}), b, mul(a, perm(b, {1, 2, 0, 3}))), {1, 2, 0, 3});
}
inline M compose(const M& a, const M& b) {
    M out{};
    for (std::size_t i = 0; i < 4; ++i) {
        const V first = i == 3 ? madd(splat(b[i][0]), a[0], a[3]) : mul(splat(b[i][0]), a[0]);
        out[i] = madd(splat(b[i][2]), a[2], madd(splat(b[i][1]), a[1], first));
    }
    return out;
}
inline M inverse_rigid(const M& m) {
    M out{};
    for (std::size_t i = 0; i < 3; ++i) out[i] = {m[0][i], m[1][i], m[2][i], 0.f};
    out[3] = {};
    const V neg = sub(V{}, m[3]);
    out[3] = madd(splat(neg[0]), out[0], madd(splat(neg[1]), out[1], mul(splat(neg[2]), out[2])));
    return out;
}
// 825C5710: z/y/x projection against the ORIGINAL input axes, then normalization.
inline M orthonormalize_rotation(const M& original) {
    M out = original;
    for (std::size_t axis = 3; axis-- > 0;) {
        V residual = original[axis];
        for (std::size_t other = 3; other-- > axis + 1;) residual = sub(residual, mul(out[other], splat(dot(out[other], original[axis], false))));
        out[axis] = normalize(residual, false);
    }
    return out;
}
// 82AE0A40: native magnitude gates, least-parallel pair selection, two normalized crosses.
inline M orthonormalize_part_basis(M m) {
    std::array<float, 3> squares{};
    for (std::size_t i = 0; i < 3; ++i) squares[i] = dot(m[i], m[i], false);
    std::array<float, 3> magnitudes{};
    for (std::size_t i = 0; i < 3; ++i) {
        const float root = squares[i] * rsqrt(squares[i]);
        magnitudes[i] = squares[i] == 0.f ? 0.f : root;
    }
    for (std::size_t axis = 0; axis < 3; ++axis) m[axis] = mul(m[axis], splat(rsqrt(squares[axis])));
    std::size_t u = 0, v = 1, w = 2;
    if (!(magnitudes[0] > 0.f)) { u = 1; v = 2; w = 0; }
    else if (!(magnitudes[1] > 0.f)) { u = 2; v = 0; w = 1; }
    else if (!(magnitudes[2] > 0.f)) { u = 0; v = 1; w = 2; }
    else {
        const float ca = std::fabs(dot(m[2], m[0], false));
        const float bc = std::fabs(dot(m[1], m[2], false));
        const float ab = std::fabs(dot(m[0], m[1], false));
        if (ca > bc) {
            if (ab > bc) { u = 1; v = 2; w = 0; } else { u = 0; v = 1; w = 2; }
        } else if (ab > ca) { u = 2; v = 0; w = 1; } else { u = 0; v = 1; w = 2; }
    }
    m[w] = normalize(cross(m[u], m[v]), false);
    m[v] = normalize(cross(m[w], m[u]), false);
    return m;
}
// part.rs quaternion (sign masks 82F83360/90/C0).
inline V quaternion(const M& m) {
    const V& ri = m[0];
    const V& up = m[1];
    const V& at = m[2];
    const V rx{ri[0], ri[0], -ri[0], -ri[0]};
    const V uy{up[1], -up[1], up[1], -up[1]};
    const V az{at[2], -at[2], -at[2], at[2]};
    const V first = add(rx, uy);
    const V d = add(first, add(az, splat(1.f)));
    const V inv{rsqrt(d[0]), rsqrt(d[1]), rsqrt(d[2]), rsqrt(d[3])};
    const V roots = mul(d, inv);
    const V halves = mul(splat(0.5f), inv);
    const V a{up[2], at[0], ri[1], 0.5f};
    const V b{at[1], ri[2], up[0], 0.f};
    const V minus = sub(a, b);
    const V plus = add(a, b);
    const V y = mul(V{plus[2], minus[3], plus[0], minus[1]}, V{halves[2], roots[2], halves[2], halves[2]});
    const V z = mul(V{plus[1], plus[0], minus[3], minus[2]}, V{halves[3], halves[3], roots[3], halves[3]});
    const V x = mul(V{minus[3], plus[2], plus[1], minus[0]}, V{roots[1], halves[1], halves[1], halves[1]});
    const V w = mul(minus, V{halves[0], halves[0], halves[0], roots[0]});
    const V yz = up[1] > at[2] ? y : z;
    const V xyz = ri[0] > up[1] && ri[0] > at[2] ? x : yz;
    return normalize(first[0] + at[2] > 0.f ? w : xyz, true);
}
inline M body_matrix(const research::BodyWords& body) {
    const auto load = [&](std::size_t off) { return V{rf::bits(body[off]), rf::bits(body[off + 1]), rf::bits(body[off + 2]), rf::bits(body[off + 3])}; };
    return {load(16), load(20), load(24), load(4)};
}
// 82BD4318 on a live body: pose / caches, the requested part matrix kept by the caller.
inline void set_part_transform(research::BodyWords& body, const research::InertiaWords* inertia, const M& requested) {
    const M m = orthonormalize_part_basis(requested);
    const auto store_xyz = [&](std::size_t off, const V& v) {
        for (std::size_t i = 0; i < 3; ++i) body[off + i] = std::bit_cast<std::uint32_t>(v[i]);
    };
    store_xyz(16, m[0]);
    store_xyz(20, m[1]);
    store_xyz(24, m[2]);
    store_xyz(4, m[3]);
    const V q = quaternion(m);
    for (std::size_t i = 0; i < 4; ++i) body[i] = std::bit_cast<std::uint32_t>(q[i]);
    if (inertia) {
        const V& ri = m[0];
        const V& up = m[1];
        const V& at = m[2];
        const V r = mul(ri, splat(rf::bits((*inertia)[0])));
        const V u = mul(up, splat(rf::bits((*inertia)[1])));
        const V a = mul(at, splat(rf::bits((*inertia)[2])));
        const V full = madd(a, splat(at[0]), madd(r, splat(ri[0]), mul(u, splat(up[0]))));
        const auto p = [](const V& v) { return perm(v, {2, 1, 1, 3}); };
        const auto s = [](const V& v) { return perm(v, {2, 1, 2, 3}); };
        const V split = madd(p(at), s(a), madd(p(ri), s(r), mul(p(up), s(u))));
        store_xyz(28, full);
        store_xyz(32, split);
        body[31] = (*inertia)[4];
    }
}
// set_board_transform: deck part 6 to the orthonormalized request, parts 0..5 moved by its
// common rigid delta; the separate hook receives the ORIGINAL requested pose.
inline void set_board_transform(const std::array<research::BodyWords*, 7>& bodies, const std::array<const research::InertiaWords*, 7>& inertias,
                                research::BodyWords* hook, const M& requested) {
    const M old_deck = body_matrix(*bodies[6]);
    const M normalized = orthonormalize_rotation(requested);
    const M delta = compose(normalized, inverse_rigid(old_deck));
    set_part_transform(*bodies[6], inertias[6], normalized);
    for (std::size_t part = 0; part < 6; ++part) {
        const M moved = compose(delta, body_matrix(*bodies[part]));
        set_part_transform(*bodies[part], inertias[part], orthonormalize_rotation(moved));
    }
    if (hook) set_part_transform(*hook, nullptr, requested);
}
inline void set_board_transform(research::DeckLab& lab, const M& requested) {
    std::array<research::BodyWords*, 7> bodies{};
    std::array<const research::InertiaWords*, 7> inertias{};
    for (std::size_t i = 0; i < 7; ++i) { bodies[i] = &lab.board_body(i); inertias[i] = &lab.board_inertia(i); }
    set_board_transform(bodies, inertias, lab.has_hook() ? &lab.hook_body_words() : nullptr, requested);
}
} // namespace board_pose

// ============================================================ the possession Effects' board (BoardRuntime semantics on DeckLab)
struct LabBoard {
    research::DeckLab& lab;
    void hook_enable_animation_soft(std::uint8_t& animated) { lab.hook_enable_animation_soft(); animated = 1; }
    void hook_enable_linear_and_angular_soft(std::uint8_t& animated, const std::array<std::uint32_t, 4>& linear) {
        lab.hook_enable_linear_and_angular_soft(linear); // ==== drop-in ==== 82D75AC8's hook (put_on_ground)
        animated = 1;
    }
    void hook_enable_angular_only(std::uint8_t& animated) { lab.enter_air(); animated = 1; }
    void hook_disable_animation(std::uint8_t& animated) { lab.enter_ground(); animated = 0; }
    void hook_disable_linear() { lab.hook_disable_linear(); }
    void set_angular_drag(std::size_t body, float drag) { lab.set_angular_drag(body, drag); }
    void set_collision_group(std::uint32_t group) { lab.set_collision_group(group); }
    void set_linear_velocity(std::size_t body, const ob::Vector3& v) {
        auto& b = lab.board_body(body);
        b[8] = std::bit_cast<std::uint32_t>(v.x);
        b[9] = std::bit_cast<std::uint32_t>(v.y);
        b[10] = std::bit_cast<std::uint32_t>(v.z);
    }
    ob::board_possession_game::AffineTransform part_transform(std::size_t part) const {
        const auto m = board_pose::body_matrix(lab.board_body(part));
        ob::board_possession_game::AffineTransform t;
        for (std::size_t i = 0; i < 3; ++i) t.columns[i] = {m[i][0], m[i][1], m[i][2]};
        t.translation = {m[3][0], m[3][1], m[3][2]};
        return t;
    }
    static board_pose::M matrix(const ob::board_possession_game::AffineTransform& t) {
        board_pose::M m{};
        for (std::size_t i = 0; i < 3; ++i) m[i] = {t.columns[i][0], t.columns[i][1], t.columns[i][2], 0.f};
        m[3] = {t.translation.x, t.translation.y, t.translation.z, 0.f};
        return m;
    }
    void set_transform(const ob::board_possession_game::AffineTransform& target) { board_pose::set_board_transform(lab, matrix(target)); }
    void set_hook_transform(const ob::board_possession_game::AffineTransform& target) {
        const auto m = matrix(target);
        research::BoardPose pose{};
        for (std::size_t c = 0; c < 4; ++c)
            for (std::size_t k = 0; k < 4; ++k) pose[c][k] = std::bit_cast<std::uint32_t>(m[c][k]);
        lab.set_hook_target(research::animation_board_quaternion(pose, research::reference_joint_build_candidate()), pose);
    }
    ob::Vector3 position(std::size_t body) const {
        const auto& b = lab.board_body(body);
        return {rf::bits(b[4]), rf::bits(b[5]), rf::bits(b[6])};
    }
    ob::Vector3 angular_velocity(std::size_t body) const {
        const auto& b = lab.board_body(body);
        return {rf::bits(b[12]), rf::bits(b[13]), rf::bits(b[14])};
    }
    // rigid_body.rs unpack_world_inverse_inertia (full 28..30 / split 32..34).
    std::array<std::array<float, 3>, 3> world_inverse_inertia(std::size_t body) const {
        const auto& b = lab.board_body(body);
        const float f0 = rf::bits(b[28]), f1 = rf::bits(b[29]), f2 = rf::bits(b[30]), s0 = rf::bits(b[32]), s1 = rf::bits(b[33]),
                    s2 = rf::bits(b[34]);
        return {{{f0, f1, f2}, {f1, s1, s2}, {f2, s2, s0}}};
    }
    ob::Vector3 torque_acceleration(std::size_t body) const {
        const auto& b = lab.board_body(body);
        return {rf::bits(b[40]), rf::bits(b[41]), rf::bits(b[42])};
    }
    void set_torque_acceleration(std::size_t body, const ob::Vector3& v) {
        auto& b = lab.board_body(body);
        b[40] = std::bit_cast<std::uint32_t>(v.x);
        b[41] = std::bit_cast<std::uint32_t>(v.y);
        b[42] = std::bit_cast<std::uint32_t>(v.z);
    }
    void set_cool_down(std::size_t body, std::uint32_t value) { lab.board_body(body)[43] = value; }
};

// ============================================================ collision_mode.rs select_driven on the SkaterAssembly
// Request 4 -> mode 3 (select_biped 82D914B0 / 82BE5248), requests 6 / 7 -> modes 5 / 6
// (normal_collision 82BE70D8 + the root / extra disables). `partial_ragdoll` is the shared
// SkeletonCollisionMode byte (the wipeout owner's, when present).
// The resulting policy as data (`enabled` nullopt: the normal policy, parts 1..23 enabled when the
// skeleton's collision setting is on; `groups` 0: the assembly group).
struct CollisionPolicy {
    std::uint32_t assembly_group{5};
    std::optional<std::array<bool, 26>> enabled;
    std::array<std::uint32_t, 26> groups{};
    bool partial_ragdoll{};
};
inline CollisionPolicy driven_policy(std::uint32_t mode) {
    CollisionPolicy out;
    switch (mode) {
    case 3: {
        out.assembly_group = 6;              // set_group(6)
        std::array<bool, 26> enabled{};      // disable_all(false)
        out.groups.fill(6);
        const auto enable_bone = [&](std::size_t part) { enabled[part] = true; out.groups[part] = 5; }; // disable counts are 0 (no viewer owner)
        for (const std::size_t part : {17u, 21u, 15u, 19u, 16u, 20u}) { enable_bone(part); out.groups[part] = 17; }
        for (const std::size_t part : {5u, 4u, 3u, 9u, 8u, 7u, 2u, 1u}) enable_bone(part);
        for (const std::size_t part : {6u, 10u, 11u, 12u, 13u, 14u, 23u}) { enable_bone(part); out.groups[part] = 18; }
        out.partial_ragdoll = true;
        for (const std::size_t part : {24u, 25u}) { out.groups[part] = 20; enabled[part] = true; }
        out.enabled = enabled;
        return out;
    }
    case 5:
    case 6: // normal_collision: group 5, root off, eligible bones on; then partial off, root / extras off
        out.assembly_group = 5;
        out.partial_ragdoll = false;
        return out;
    default: throw std::logic_error("Off-board skeleton request selected a mode outside the driven selector (no viewer owner)");
    }
}
inline void select_driven(research::SkaterAssembly& a, std::uint32_t mode, bool& partial_ragdoll) {
    const CollisionPolicy p = driven_policy(mode);
    a.assembly_group = p.assembly_group;
    a.part_enabled = p.enabled;
    a.part_group = p.groups;
    partial_ragdoll = p.partial_ragdoll;
}

// ============================================================ foot_ik_queries.rs StartSkeletonLineTests 82DB63C0
// The hips / left toe / right toe line tests (Processed1056 / 960 / 1008 of the next tick), the
// same zero-gravity one-second TrajectoryQuery with radius 0x3CF5C28F: one segment, the
// nearest clamped triangle_segment fraction (first equal hit retained), the authored face
// normal and the triangle's surface tag. Single player: no external line provider.
struct LineTest {
    Vector position{};
    Vector normal{0.f, 1.f, 0.f, 0.f};
    std::uint32_t surface{};
    bool valid{};
};
inline LineTest skeleton_line_test(const ob::board_world::BoardWorld& world, const Vector& start, const Vector& velocity) {
    LineTest result;
    Vector end{};
    for (std::size_t i = 0; i < 4; ++i) end[i] = std::fma(velocity[i], 1.f, start[i]); // TrajectoryQuery::evaluate(1)
    Vector delta{};
    for (std::size_t i = 0; i < 4; ++i) delta[i] = end[i] - start[i];
    bool visible = false;
    for (std::size_t i = 0; i < 3; ++i) visible = visible || std::fabs(delta[i]) > rf::bits(0x37800000u);
    if (!visible) return result;
    const float radius = rf::bits(0x3CF5C28Fu);
    const ob::Vector3 origin{start[0], start[1], start[2]}, finish{end[0], end[1], end[2]};
    const std::array<float, 3> o{start[0], start[1], start[2]}, d{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
    float nearest = std::numeric_limits<float>::max();
    for (const std::size_t index : world.line_candidates(origin, finish, radius)) {
        const auto& t = world.triangles()[index];
        rf::trajectory::TriangleLineHit hit{};
        const std::array<std::array<float, 3>, 3> vertices{{{t.vertices[0].x, t.vertices[0].y, t.vertices[0].z},
                                                            {t.vertices[1].x, t.vertices[1].y, t.vertices[1].z},
                                                            {t.vertices[2].x, t.vertices[2].y, t.vertices[2].z}}};
        if (!rf::trajectory::triangle_segment(hit, o, d, vertices, radius, 0.f)) continue;
        const float lower = -hit.fraction >= 0.f ? 0.f : hit.fraction;
        const float fraction = 1.f - lower >= 0.f ? lower : 1.f;
        if (fraction < nearest) {
            nearest = fraction;
            result.position = {hit.position[0], hit.position[1], hit.position[2], 0.f};
            const auto n = rf::trajectory::triangle_feature_normal(vertices);
            result.normal = {n[0], n[1], n[2], 0.f};
            result.surface = t.tag;
            result.valid = true;
        }
    }
    return result;
}
// hips 23 (velocity (0,-100,0)), left toe 15 and right toe 19 (raised 0x3EA8F5C3, -1.5 below).
inline std::array<LineTest, 3> skeleton_line_tests(const ob::board_world::BoardWorld& world, const std::array<Frame, 24>& parts) {
    std::array<LineTest, 3> out{};
    out[2] = skeleton_line_test(world, parts[23][3], {0.f, -100.f, 0.f, 0.f});
    const Vector raised{0.f, rf::bits(0x3EA8F5C3u), 0.f, 0.f}, lowered{0.f, -1.5f, 0.f, 0.f};
    Vector velocity{};
    for (std::size_t lane = 0; lane < 4; ++lane) velocity[lane] = lowered[lane] - raised[lane];
    const std::array<std::size_t, 2> feet{15, 19};
    for (std::size_t foot = 0; foot < 2; ++foot) {
        Vector start{};
        for (std::size_t lane = 0; lane < 4; ++lane) start[lane] = parts[feet[foot]][3][lane] + raised[lane];
        out[foot] = skeleton_line_test(world, start, velocity);
    }
    return out;
}

// ============================================================ the owner
// The ProcessedPhysIn view of this tick the off-board owner reads (main.cpp fills it in
// frame.rs order). Line tests: {left 960, right 1008, hips 1056}.
struct Processed {
    std::uint32_t flags_2468{}, flags_2472{}, flags_2476{}, flags_2480{}, flags_2484{}, flags_2488{};
    std::uint32_t state_2504{}, state_2508{}, category_2512{}, category_2516{};
    float timestep_2604{}, state_timer_2664{};
    std::uint32_t frames_since_teleport_2584{};
    Vector up_544{}, position_592{}, velocity_608{};
    Frame effective_192 = ob::IDENTITY;   // the previous skeleton root, X/Z negated under 2476 bit 2
    Vector velocity_912{};                 // OffBoard 64 of the completed tick
    Vector direction_400{};                // SkateboardMotion 80 (deck velocity)
    Vector hide_direction_464{};           // Ground96 (HOST wheel normal)
    std::array<LineTest, 3> lines{};       // 960 / 1008 / 1056
    std::uint32_t actor_query_2948{}, actor_query_2952{}; // the host's actor query slots (0 in single player, input_phase.rs)
    float secondary_ground_timer_2852{};   // Ground PhysOut 296 owner (never written: 0)
    float physical_body_spin_2812{};
    graph_skater::OffboardAttributes attributes{}; // this tick's off-board attribute subset (fields 2864.. / extra 2680..)
    Vector skeleton_motion_velocity{};     // animated_skeleton.motion.velocity_world (82BD8B70 process_trajectory)
    Vector animation_com_10960{};          // animated record centre of mass (animation space)
    // ---- read by BipedAir 501 / LandingOnDeck 503 (milestone 3)
    Frame toolkit_deck_64 = ob::IDENTITY;  // BoardToolkit deck (PrepareBoardToolkit at ProcessInput: the deck part, lanes w = 0)
    std::uint32_t wheel_count_2556{};      // Collision wheel_count_0
    float jump_strength{};                 // animation_input.extra.jump_strength
    ob::air_launch::DepartureGeometry grind_1120{}; // Processed1120 / 1136 (GrindManager investigation; zero without the grind owner)
    std::uint32_t surface_mode_2540{1};    // ==== surfaces ==== Processed2540 (surfaces.hpp select_surface; 1 = smooth with --host-surfaces)
};

// The SkateboardController's live board materials (physics settings wheel / truck / deck slots).
using Material = ob::board_possession_game::ContactMaterial;
inline Material material_of(const research::ContactMaterialWords& w) { return {rf::bits(w.static_friction), rf::bits(w.dynamic_friction), rf::bits(w.restitution)}; }
inline research::ContactMaterialWords words_of(const Material& m) {
    return {std::bit_cast<std::uint32_t>(m.static_friction), std::bit_cast<std::uint32_t>(m.dynamic_friction), std::bit_cast<std::uint32_t>(m.restitution)};
}

struct Owner {
    // ==== skate3-phys ==== BipedGround Enter after an off-board marker return: reset the physical skater to the standing
    // drive pose before the first Biped update (the Skate 2 port's Skate 3 offboard_reset_pose_pending).
    bool reset_pose_pending{};
    ob::settings::Settings settings;
    ob::ground_lifecycle::CollisionSettings collision_settings{};
    // ---- skate-game biped_ground::Owner
    ob::controller::Controller controller;
    std::optional<ob::controller::GroundResult> result;
    ob::ground_entry::State ground{};
    ob::ContactPrefix contact = ob::ContactPrefix::reset();
    std::optional<ob::ground_query::GroundAdjustment> geometry_adjustment;
    Frame retained_board = ob::IDENTITY; // skeleton_ground State 16016 (ctor 82BD7760 identity)
    ob::ground_geometry::State geometry;
    // ---- shared off-board owners (SkaterRuntime)
    ob::contact_toolkit::Owner toolkit;                   // offboard_contact
    ob::board_possession::manager::State feet;            // offboard_feet (Ground state56)
    ob::grab_runtime::Owner grab;                         // offboard_grab
    ob::grab_scene_game::Registry grab_registry;          // GamePhysics offboard_grab_scene (no grab objects)
    ob::board_manager::Owner possession;                  // board_possession
    ob::board_manager::runtime::LiveState live;           // board_possession_live
    ob::player_lifecycle::SkateboardControllerFields fields{}; // skateboard_controller.fields (ctor 82D74DD8: 448 = 0)
    std::uint8_t board_animated_290{};                    // ground_lifecycle.board_animated_290
    Material wheel_material{}, truck_material{}, deck_material{}; // physics settings material slots
    Material authored_truck_material{}, authored_deck_material{};
    std::unique_ptr<ob::board_world::BoardWorld> world;   // the static BoardWorld of the toolkit / geometry / line tests
    // ---- skeleton owners the off-board states write (SkeletonInputRuntime / AnimatedSkeleton)
    wipeout_owner::ComLift com_lift;                      // board_frames 15824 / 15888 lift
    Frame animation_target = ob::IDENTITY;                // board_frames.animation_target (Processed0..48)
    std::array<Frame, 24> drive_frames{};                 // Skeleton12624 (mapped at ProcessData, IK output after GeneralUpdate)
    Vector previous_root_position{}, root_velocity{};     // Skeleton16352 / 16336 (GeneralUpdate 82BDCA50)
    Frame next_trajectory = ob::IDENTITY;                 // SkeletonMotion next trajectory (cleared by finish_ground)
    std::array<LineTest, 3> lines_player{};               // the published line tests (Processed of the next tick)
    rf::wipeout::SkeletonController own_controller;       // the shared SkeletonController (the wipeout owner's when present)
    bool own_partial_ragdoll{}, own_board_wiping_out{};
    std::uint32_t alignment_flags_872{};                  // 0x0400_0000 release bit of publish when no BoardGround owner exists
    std::uint64_t enters{}, ground_updates{}, holds{}, let_gos{};
    // ---- the off-board air owners (SkaterRuntime offboard_air_selector, biped_air, landing_deck, landing_on_deck)
    ob::air_selector_game::AirSelector selector{ob::air_selector_game::Settings{}}; // the ONE persistent selector (Ground launch and 501)
    ob::biped_air_game::BipedAir biped_air;               // State 501
    ob::landing_deck_game::Owner landing;                 // LandingOnDeckManager 68 (shared by 501 and 503)
    ob::landing_on_deck::Runtime landing_runtime;         // State 503
    ob::Vector3 gravity{};                                // simulation gravity acceleration
    rf::wipeout::Requests host_requests;                  // HOST (--host-wipeout): the requests nobody reads
    bool host_ground_record_board{};                      // HOST (--host-ground-record-board): BipedGround's held-board target from the record board
    std::uint64_t ground_launches{}, air_enters{}, air_updates{}, landing_enters{}, landing_updates{};

    Owner(ob::settings::Settings s, ob::ground_lifecycle::CollisionSettings c, ob::ground_geometry::State g, ob::board_manager::Owner p,
          ob::board_manager::runtime::LiveState l)
        : settings(std::move(s)), collision_settings(c), controller(settings.controller, settings.metrics), geometry(std::move(g)),
          possession(std::move(p)), live(std::move(l)) {}
};

// skate-game GamePhysics / SkaterRuntime load of every off-board owner.
// `prebuilt` (HOST performance, research/PERFORMANCE.md): the BoardWorld of this same asset, built earlier on a worker, with its count
// of left-out triangles; null builds it here.
inline std::unique_ptr<Owner> load(const anim::StockCollections& data, const anim::AnimationMetadata& metadata, const research::DeckLab& lab,
                                   const research::DeckProfile& profile, const CollisionAsset& asset,
                                   std::unique_ptr<ob::board_world::BoardWorld> prebuilt = nullptr, std::size_t prebuilt_invalid = 0) {
    if (!lab.full_board() || !profile.board) throw std::runtime_error("The off-board owner needs the full seven-body board");
    ob::board_manager::runtime::PhysicsSettingsView view;
    // HOST material / volume construction values: the profile's authored part materials and enables
    // (the viewer's DeckLab builds its board from the same S3DECK profile).
    view.truck_collisions = true;
    for (const auto& c : profile.children) view.deck_children_collision.push_back(c.enabled);
    view.standard_wheel_material = material_of(lab.standard_wheel_material());
    const auto records = research::build_board_records(*profile.board, research::reference_board_record_candidate());
    view.truck_material = material_of(records.parts[4].material);
    view.deck_material = material_of(profile.material);
    view.truck_collisions = records.parts[4].enabled;
    auto owner = std::make_unique<Owner>(ob::settings::Settings::load(data, metadata), ob::collision_settings::load(data),
                                         ob::ground_geometry::State::load(data), ob::board_manager::Owner::load(data),
                                         ob::board_manager::runtime::LiveState::load(data, view));
    owner->wheel_material = view.standard_wheel_material;
    owner->truck_material = owner->authored_truck_material = view.truck_material;
    owner->deck_material = owner->authored_deck_material = view.deck_material;
    std::size_t invalid = 0; // HOST: the park / DMO soups in `asset` may hold triangles 82AC75B8 rejects (left out, not fatal)
    if (prebuilt) { owner->world = std::move(prebuilt); invalid = prebuilt_invalid; }
    else owner->world = std::make_unique<ob::board_world::BoardWorld>(ob::board_world::retail_collision_world(asset, &invalid));
    if (invalid) std::printf("OFFBOARD world: %zu invalid triangles left out (triangle_from_volume 82AC75B8 rejects them)\n", invalid);
    owner->grab_registry = ob::grab_scene_game::Registry::create({}, {}, {});
    owner->selector = ob::air_selector_game::AirSelector(ob::air_selector_game::Settings::load(data));
    owner->biped_air = ob::biped_air_game::BipedAir::load(data);
    owner->landing = ob::landing_deck_game::Owner::load(data);
    owner->landing_runtime = ob::landing_on_deck::Runtime::load(data);
    owner->gravity = {rf::bits(profile.simulation[36]), rf::bits(profile.simulation[37]), rf::bits(profile.simulation[38])};
    return owner;
}

// The live material slots and volume flags onto the DeckLab after an Effects call
// (publish_volumes; the colliders read the three slots).
inline void publish_board(Owner& o, research::DeckLab& lab) {
    const bool released = o.wheel_material == o.truck_material && o.truck_material == o.deck_material;
    if (released && !(o.truck_material == o.authored_truck_material && o.deck_material == o.authored_deck_material)) {
        lab.set_board_material_override(words_of(o.wheel_material)); // released_board: one material on all three
    } else {
        if (!(o.truck_material == o.authored_truck_material) || !(o.deck_material == o.authored_deck_material))
            throw std::logic_error("Board material slots outside the standard / released combinations");
        lab.set_board_material_override(std::nullopt);
        lab.set_wheel_material(words_of(o.wheel_material));
    }
    lab.set_volume_flags(o.live.volumes.deck, o.live.volumes.trucks, o.live.volumes.wheels, o.live.volumes.deck_children);
}

// Context of one off-board call: the live owners main.cpp shares.
struct Context {
    research::DeckLab* lab{};
    research::SkaterAssembly* actor{};
    rf::foot_ik::FootIk* foot_ik{};
    rf::SkeletonRootFrames* roots{};
    wipeout_owner::Owner* wipeout{}; // shared requests / controller / feedback / board ground (nullptr: --host-wipeout)
    Processed p;
    const std::array<research::PoseWords, 24>* parts{}; // this tick's mapped animation parts (animation record pose)
    // ==== skate3-phys ==== a marker / location return OFF the board is still on its reset ticks (the Skate 2 port's
    // Skate 3 teleport_state.rs manual_on_board == Some(false), kept until a 5xx state is published).
    bool manual_offboard_return{};
};
inline rf::wipeout::SkeletonController& controller_of(Owner& o, Context& c) { return c.wipeout ? c.wipeout->controller : o.own_controller; }
inline bool& partial_ragdoll_of(Owner& o, Context& c) { return c.wipeout ? c.wipeout->partial_ragdoll : o.own_partial_ragdoll; }
inline bool& board_wiping_out_of(Owner& o, Context& c) { return c.wipeout ? c.wipeout->board_wiping_out : o.own_board_wiping_out; }
// skeleton_controller.rs request (82D911A8) -> select_driven.
inline void request_collision(Owner& o, Context& c, std::uint32_t requested) {
    if (const auto mode = controller_of(o, c).select_request(requested)) select_driven(*c.actor, *mode, partial_ragdoll_of(o, c));
}
inline Frame frame_of(const research::PoseWords& w) { return wipeout_owner::frame_of(w); }

// PrepareBoardToolkit 82C01440..60: the toolkit deck = the unmodified deck part transform (lanes w = 0).
inline Frame toolkit_deck(research::DeckLab& lab) {
    const auto deck = board_pose::body_matrix(lab.board_body(6));
    Frame m{deck[0], deck[1], deck[2], deck[3]};
    for (auto& column : m) column[3] = 0.f;
    return m;
}
// board_manager/runtime.rs observe as its pure inputs.
inline ob::board_manager::runtime::ObserveInput observe_input(Owner& o, Context& c) {
    auto& lab = *c.lab;
    ob::board_manager::runtime::ObserveInput in;
    const auto deck = board_pose::body_matrix(lab.board_body(6));
    in.toolkit_deck = Frame{deck[0], deck[1], deck[2], deck[3]}; // 82C01440..60: Processed64 = the unmodified deck part transform
    for (auto& column : *in.toolkit_deck) column[3] = 0.f;
    (*in.toolkit_deck)[3] = {deck[3][0], deck[3][1], deck[3][2], 0.f};
    in.deck_frame = *in.toolkit_deck;
    in.effective_anim_transform_192 = c.p.effective_192;
    in.position_592 = c.p.position_592;
    in.velocity_912 = c.p.velocity_912;
    in.direction_400 = c.p.direction_400;
    in.hide_direction_464 = c.p.hide_direction_464;
    in.flags_2476 = c.p.flags_2476;
    in.flags_2480 = c.p.flags_2480;
    in.flags_2488 = c.p.flags_2488;
    if (c.wipeout) {
        in.collision_flags = c.wipeout->board_ground.collision_flags;
        in.physics_surfaces = c.wipeout->wheel_lines.physics_surfaces;
        for (std::size_t i = 0; i < 4; ++i) in.wheel_in_contact[i] = c.wipeout->board_ground.parts[i].in_contact;
        in.hand_group_3 = {c.wipeout->feedback.bones[3].groups[3], c.wipeout->feedback.bones[7].groups[3]};
    } else {
        // HOST (--host-wipeout): no BoardGround / collision feedback owner. The release bit the
        // alignment test publishes is kept here; surfaces 0, hand contact false.
        in.collision_flags = o.alignment_flags_872;
        for (const auto& contact : lab.last_contacts())
            if (contact.body_a < 4) in.wheel_in_contact[contact.body_a] = true;
    }
    in.hand_pose_translation = {frame_of(c.actor->record.pose[3])[3], frame_of(c.actor->record.pose[7])[3]};
    in.drive_frames_0_3_7 = {o.drive_frames[0], o.drive_frames[3], o.drive_frames[7]};
    in.animation_to_world = c.roots->animation_to_world;
    return in;
}
inline auto effects(Owner& o, Context& c, LabBoard& board) {
    return o.live.effects(board, o.wheel_material, o.truck_material, o.deck_material, board_wiping_out_of(o, c), o.board_animated_290,
                          c.p.timestep_2604);
}

// SetPhysicsState 82DB8540's controller branch (player_state/transition.rs set: observe, Transition,
// prepare_skateboard_controller, finish, publish_volumes) for `requested`.
inline void set_physics_state(Owner& o, Context& c, rf::PhysicalStateId requested) {
    LabBoard board{*c.lab};
    auto e = effects(o, c, board);
    const auto observation = ob::board_manager::runtime::observe(observe_input(o, c));
    ob::board_manager::Transition<decltype(e)> transition(o.possession, observation, e, o.fields);
    const auto before = o.fields.state_448;
    ob::player_lifecycle::prepare_skateboard_controller(requested, o.fields, c.p.flags_2480, transition);
    transition.finish(o.fields);
    publish_board(o, *c.lab);
    if (o.fields.state_448 == 1 && before != 1) ++o.holds;
    if (o.fields.state_448 != 1 && before == 1) ++o.let_gos;
}

// PhysState_OffBoard_Pushing::Enter's board drop (82D44300..82D44364, offboard_possession.hpp pushing_board::enter): a held
// board is let go (448 = 2) where the hand had it and lies free while the skater pushes; a returning one is hidden (448 = 3).
// TU3 runs it after Reset, the hold point and the FeetIK enter 82D770D8, before the skeleton request 4. Nothing else in the
// Pushing class (82D43B90..82D47278) touches the controller (its +76 link is read only at 82D44300; the Exit 82D47108 sends
// the Freeze message, vtable slot 5 82D449B8 clears skeleton flags), so the board stays free in 500 until UpdateState
// 82D75F00 retrieves it (OB_RetrieveBoard, a mount) or hides it.
inline void enter_pushing(Owner& o, Context& c) {
    LabBoard board{*c.lab};
    auto e = effects(o, c, board);
    const auto before = o.fields.state_448;
    if (ob::pushing_board::enter(o.fields, o.possession, [&] { return ob::board_manager::runtime::observe(observe_input(o, c)); }, e))
        publish_board(o, *c.lab);
    if (o.fields.state_448 != 1 && before == 1) ++o.let_gos;
}

// The possession hand drives for this tick's solve (solve.rs append_drives).
inline void publish_hand_drives(Owner& o, Context& c) {
    const auto& actor = *c.actor;
    const auto descriptions = o.possession.append_drives(c.lab->board_body(6)[35], {actor.state.parts[3].body[35], actor.state.parts[7].body[35]});
    std::array<std::optional<research::DeckLab::HandDrive>, 2> drives{};
    for (std::size_t i = 0; i < 2; ++i) {
        if (!descriptions[i]) continue;
        research::DeckLab::HandDrive d;
        d.frames = descriptions[i]->frames;
        const auto& l = descriptions[i]->linear;
        const auto& a = descriptions[i]->angular;
        d.dynamics = {std::bit_cast<std::uint32_t>(l.spring_or_max_velocity), std::bit_cast<std::uint32_t>(l.damping),
                      std::bit_cast<std::uint32_t>(l.max_strength), l.drive_type,
                      std::bit_cast<std::uint32_t>(a.spring_or_max_velocity), std::bit_cast<std::uint32_t>(a.damping),
                      std::bit_cast<std::uint32_t>(a.max_strength), a.drive_type};
        d.skater_part = i == 0 ? 3u : 7u;
        drives[i] = d;
    }
    c.lab->set_hand_drives(drives);
}

// biped_ground.rs enter (82D30808..): GetEffectiveRoot, Ground placement, feet ConsiderReset,
// skeleton request 4, grab manager reset. `previous_root` is the root before this tick's skeleton
// update (Processed192 is its effective transform).
inline void enter_ground(Owner& o, Context& c) {
    const auto& p = c.p;
    // Owner::reset 82D30BD0, then the geometry release.
    o.result.reset();
    o.toolkit.reset_history();
    o.ground = ob::ground_entry::State{};
    o.contact = ob::ContactPrefix::reset();
    o.geometry_adjustment.reset();
    o.geometry.reset();
    ob::ground_entry::Input in;
    in.animation_frame = p.effective_192; // 82D30848 GetEffectiveRoot82BE3650 on the root before this tick's update
    in.processed_velocity_608 = p.velocity_608;
    in.processed_flags_2484 = p.flags_2484;
    in.processed_flags_2476 = p.flags_2476;
    in.requested_angle_2936 = p.attributes.biped_start_angle_2936;
    in.requested_duration_2896 = p.attributes.animation_time_2896;
    in.previous_state_2504 = p.state_2504;
    in.previous_frame_up_208 = p.effective_192[1];
    in.body_position_15872 = o.com_lift.com_frame[3]; // 82BDE398..3E0: COM frame 15824 + 48
    // ==== skate3-phys ==== (Skate 2 port's Skate 3 biped_ground.rs enter; a PC host fix there, no TU3 address): an
    // off-board marker / location return reaches this Enter through the PhysicsGround reset ticks, whose reckoning
    // velocity (Processed608) and crouched board pose are not the skater's; entered with them the biped set off and
    // bailed on its 3rd tick (pose error, request 18). TU3's 500 entry sees a settled ~0 Processed608 (recording
    // tu3-20261031-143423 rows 1124..1126). Start such a return standing: no entry velocity, the COM seeded from the
    // standing pose (this tick's hips drive frame), and the physical pose reset before the first update.
    if (c.manual_offboard_return && c.parts) {
        in.processed_velocity_608 = {};
        in.body_position_15872 = rf::compose_affine(p.effective_192, frame_of((*c.parts)[23]))[3];
        o.reset_pose_pending = true;
    }
    const auto placement = o.ground.enter(in);
    o.controller.place({placement.frame, placement.planar_velocity, placement.body_position, p.state_2508, p.state_2504, p.effective_192});
    ob::ground_feet::enter_feet(o.feet, c.foot_ik->state, p.state_2504, p.state_2508); // 82D30B44
    request_collision(o, c, 4);                                                       // 82D30B54
    o.grab.enter_reset();                                                              // 82D30B5C..B64
    ++o.enters;
}
// biped_ground.rs exit 82D30CC0.
inline void exit_ground(Owner& o) {
    o.toolkit.reset_history();
    o.geometry.reset();
}

// The grab scene world: no registered grab objects in the viewer (empty registry), so the swept
// grab validation lines cannot change any output; they report no hit.
struct NoGrabWorld {
    std::optional<ob::grab_scene_game::SweepHit> grab_line_sweep(const ob::grab_scene::Line&, const Vector&) const { return std::nullopt; }
};
inline ob::grab_scene_game::Scene<NoGrabWorld> grab_scene(const Owner& o, const NoGrabWorld& world) { return {world, o.grab_registry}; }
inline ob::ground_query::QueryContext query_context(const Processed& p) {
    return {p.actor_query_2948, static_cast<std::int32_t>(p.actor_query_2952)};
}

// ---- shared input extraction of the off-board air owners (biped_air/input.rs, biped_ground/services.rs,
// offboard/landing_deck/input.rs, air_feet.rs input)
// biped_air/input.rs context: processed actor query 2948 / 2952, 544, 192[2].
inline ob::air_selector::Context air_context(const Processed& p) {
    return ob::biped_air_game::context(p.actor_query_2948, p.actor_query_2952, p.up_544, p.effective_192[2]);
}
// BoardToolkit effective[2] (82C01BF8): the deck forward, negated while the board is flipped (2468 bit 20).
inline Vector effective_forward(const Processed& p) {
    Vector z = p.toolkit_deck_64[2];
    if ((p.flags_2468 & 0x0010'0000u) != 0)
        for (float& v : z) v = -v;
    return z;
}
// The feet sources: processed line tests 960 / 1008, the CURRENT (pre-skeleton) roots, the animation
// record's local feet 15 / 16 / 19 / 20, 592 / 608, flags and state 2508.
inline ob::air_feet::Sources feet_sources(const Context& c) {
    const auto& p = c.p;
    ob::air_feet::Sources src;
    for (std::size_t i = 0; i < 2; ++i) src.lines[i] = {p.lines[i].position, p.lines[i].normal, p.lines[i].surface, p.lines[i].valid};
    src.root = c.roots->animation_to_world;
    src.inverse_root = c.roots->world_to_animation;
    const std::array<std::size_t, 4> parts{15, 16, 19, 20};
    for (std::size_t i = 0; i < 4; ++i) src.pose_15_16_19_20[i] = frame_of((*c.parts)[parts[i]]);
    src.position_592 = p.position_592;
    src.velocity_608 = p.velocity_608;
    src.flags_2476 = p.flags_2476;
    src.flags_2480 = p.flags_2480;
    src.flags_2484 = p.flags_2484;
    src.state_2508 = p.state_2508;
    return src;
}
// The Biped launch snapshot (services.rs launch_input / biped_air/input.rs launch_packet). Ground has no
// departure geometry; BipedAir always passes Processed1120 / 1136.
inline ob::air_launch::Processed launch_processed(const Processed& p, std::optional<ob::air_launch::DepartureGeometry> departure) {
    ob::air_launch::Processed lp;
    lp.board_position_112 = p.toolkit_deck_64[3];
    lp.forward_224 = p.effective_192[2];
    lp.up_544 = p.up_544;
    lp.position_592 = p.position_592;
    lp.velocity_608 = p.velocity_608;
    lp.velocity_912 = p.velocity_912;
    lp.departure_geometry = departure;
    lp.flags_2472 = p.flags_2472;
    lp.flags_2476 = p.flags_2476;
    lp.flags_2480 = p.flags_2480;
    lp.previous_state_2504 = p.state_2504;
    lp.current_state_2508 = p.state_2508;
    lp.current_category_2512 = p.category_2512;
    lp.previous_category_2516 = p.category_2516;
    lp.raw_x_2692 = p.attributes.biped_world_x_2692;
    lp.raw_z_2688 = p.attributes.biped_world_z_2688;
    return lp;
}
// biped_air/input.rs height: world bones 15 / 19 of the animation record through the current root,
// bone 1 of the mapped drive frames 12624 (82BE3170, NOT the record 6480).
inline ob::biped_air::recovered::height::HeightInput height_input(const Owner& o, const Context& c) {
    const Frame& root = c.roots->animation_to_world;
    return {rf::compose_affine(root, frame_of((*c.parts)[15]))[3], rf::compose_affine(root, frame_of((*c.parts)[19]))[3],
            rf::compose_affine(root, o.drive_frames[1])[3], c.p.up_544, c.p.velocity_608};
}
// offboard/landing_deck/input.rs: the completed toolkit deck[1] / deck[3], 400, 544, 2480, 2540, 2556,
// 592 / 608, the query filter 2952, 2488 and 928.y.
inline ob::landing_deck_game::Sources landing_sources(const Processed& p) {
    ob::landing_deck_game::Sources s;
    s.processed.board_up_80 = p.toolkit_deck_64[1];
    s.processed.board_position_112 = p.toolkit_deck_64[3];
    s.processed.board_velocity_400 = p.direction_400;
    s.processed.up_544 = p.up_544;
    s.processed.support_1776 = 0;  // HOST: external physics 1616 flags (no external-path owner; value-initialized 0)
    s.processed.flags_2480 = p.flags_2480;
    s.processed.mode_2540 = p.surface_mode_2540; // ==== surfaces ==== Processed2540 (82D86018 normalizes it to 1..5, so the 6 / 9 / 12 landing gate cannot fire)
    s.processed.wheel_contacts_2556 = p.wheel_count_2556;
    s.position_592 = p.position_592;
    s.velocity_608 = p.velocity_608;
    s.actor_query_2952 = p.actor_query_2952;
    s.flags_2488 = p.flags_2488;
    s.vector_928_y = 0.f;          // Processed928 = Player1280 queued vector: the reference only ever resets it (publication.rs 82DB4xxx)
    return s;
}
inline rf::wipeout::Requests& requests_of(Owner& o, Context& c) { return c.wipeout ? c.wipeout->requests : o.host_requests; }
// GeneralUpdate's root derivative 82BDCA50..CAB8 (Skeleton16352 / 16336).
inline void root_derivative(Owner& o, const Frame& root, float dt) {
    float inverse = ob::reciprocal_estimate(dt);
    for (int i = 0; i < 2; ++i) inverse = std::fma(inverse, std::fma(-inverse, dt, 1.f), inverse);
    for (std::size_t i = 0; i < 4; ++i) o.root_velocity[i] = (root[3][i] - o.previous_root_position[i]) * inverse;
    o.previous_root_position = root[3];
}

// offboard skeleton_ground/frames.rs prepare_pose after its skate root (82BDE310 with the OLD root,
// then prepare: the world frame mirrored under 2476 bit 2, reset_initial_alignment, the retained board
// 16016 = the mapped drive frame 0 unless 2484 bit 0, 2468 |= 0x80000, target = world x retained).
// Returns board_frames.animation_target. The skate root 82BDEE08 (old root x the animation record
// board) is rebuilt by biped_targets from the same old root.
inline Frame prepare_pose(rf::SkeletonRootFrames& roots, wipeout_owner::ComLift& com_lift, const Frame& mapped, Frame& retained,
                          const Frame& world_frame, const Vector& centre_of_mass_1056, std::uint32_t flags_2476, std::uint32_t flags_2484,
                          std::uint32_t& flags_2468) {
    com_lift.update(roots.animation_to_world, centre_of_mass_1056, rf::bits(0x3E75C28Fu)); // 82BDE310: state 1056 COM, .24
    Frame world = world_frame;
    if ((flags_2476 & 4u) != 0)
        for (const std::size_t axis : {std::size_t{0}, std::size_t{2}})
            for (float& v : world[axis]) v = v * -1.f;
    roots.initialize_heading = true;
    roots.animation_to_world = world; // reset_initial_alignment
    roots.world_to_animation = rf::inverse_rigid(world);
    if ((flags_2484 & 1u) == 0) retained = mapped;
    flags_2468 |= 0x80000u;
    return rf::compose_affine(world, retained);
}

// What the BipedGround update hands back to main.cpp.
struct GroundUpdate {
    Frame animation_frame = ob::IDENTITY;          // Sync's skeleton frame (world)
    Frame target = ob::IDENTITY;                   // board_frames.animation_target
    std::optional<Frame> applied_board;            // skeleton_air apply_board (2480 bit 15 / 2484 bit 0): the effective hook target
    graph_skater::BipedReckoningCall reckoning;    // 82D8E3E0 for the next graph tick
    std::optional<ob::air_launch::Packet> launch;  // 82D32338's packet (submitted to the AirSelector)
};

// biped_ground.rs update (Ground 82D31xxx .. Sync 82D32164) through the skeleton's frame
// preparation; main.cpp then runs GeneralUpdate's IK / drives / targets with `place`.
// `apply_board(target)` = skeleton_air apply_board (the BoardAnimation fast blend + hook).
template <class ApplyBoard>
GroundUpdate update_ground(Owner& o, Context& c, std::uint32_t& flags_2468, ApplyBoard&& apply_board) {
    const auto& p = c.p;
    const auto& a = p.attributes;
    GroundUpdate out;
    // ---- ground_input::calculate
    const Frame frame = o.ground.frame_80;
    ob::ground_input::GroundInput gi;
    gi.processed_flags_2472 = p.flags_2472;
    gi.processed_direct_2684 = a.offboard_magnitude_2684;
    gi.processed_direct_2680 = a.offboard_turn_2680;
    gi.processed_stick_2692 = a.biped_world_x_2692;
    gi.processed_stick_2688 = a.biped_world_z_2688;
    gi.processed_scale_2912 = a.magnitude_scale_2912;
    gi.processed_scale_2908 = a.turn_scale_2908;
    gi.frame_forward_112 = {frame[2][0], frame[2][1], frame[2][2]};
    const auto prepared = ob::ground_input::calculate(gi, o.settings.movement_vs_stick_angle, o.settings.turn_vs_stick_angle);
    // ---- ground_job::prepare with the toolkit snapshot and the preceding geometry submission
    ob::ground_job::Input ji;
    ji.contact = {static_cast<std::int32_t>(o.toolkit.readiness()), o.toolkit.prefix()};
    ji.frame = frame;
    ji.previous_state = p.state_2504;
    if (p.lines[2].valid) ji.third_line_position = p.lines[2].position;
    ji.frames_since_teleport = p.frames_since_teleport_2584;
    ji.processed_position = p.position_592;
    ji.processed_velocity = p.velocity_608;
    ji.controls = prepared;
    if (c.wipeout) ji.collision_displacements = c.wipeout->collision_extra_errors; // Skeleton16288 / 16304
    ji.animation_motion = a.animation_translation_2864;
    ji.animation_velocity = p.skeleton_motion_velocity;
    ji.requested_duration = a.animation_time_2896;
    ji.requested_phase = a.cadence_end_percent_2900;
    ji.override_duration = a.animation_physics_blend_seconds_2904;
    ji.flags_2472 = p.flags_2472;
    ji.flags_2476 = p.flags_2476;
    ji.flags_2480 = p.flags_2480;
    ji.flags_2484 = p.flags_2484;
    ji.flags_2488 = p.flags_2488;
    const auto job = ob::ground_job::prepare(o.contact, o.ground.distance_164, ji,
                                             [&](const ob::ground_query::ConsumeInput& in) { return o.geometry.consume(in); });
    o.geometry_adjustment = job.geometry;
    o.result = o.controller.step_ground(job.job);
    // solid_contacts::constrain_ground: single player has no solid proxies (no-op).
    ++o.ground_updates;
    // ---- 82D31CE8..D04 Ground FeetIK (the line tests, the OLD root, the animation record feet)
    ob::ground_feet::update(o.feet, ob::ground_feet::feet_input(feet_sources(c)), c.foot_ik->state);
    // 82D31D14: the board steering owner with zero input (graph skater's non-ground truck update).
    // ---- 82D31D1C..DB0 ground_board::update_possession
    {
        LabBoard board{*c.lab};
        auto e = effects(o, c, board);
        if (ob::ground_board::update_possession(p.flags_2484, o.fields, o.possession,
                                                [&] { return ob::board_manager::runtime::observe(observe_input(o, c)); }, e))
            publish_board(o, *c.lab);
    }
    // ---- 82D32338 launch: the packet goes to the ONE persistent off-board AirSelector (82D6CA58), whose
    // results BipedAir consumes (consume_selector 82DB3C78 at the next fixed step)
    {
        ob::ground_air::LaunchInput li;
        li.processed = launch_processed(p, std::nullopt);
        li.elapsed_2664 = p.state_timer_2664;
        li.skeleton_point_10960 = p.animation_com_10960;
        out.launch = ob::ground_air::prepare_air(o.ground, o.result, o.contact, o.controller.state,
                                                 o.settings.controller.movement_velocity.turn_vs_speed, o.settings.air_launch, li);
        if (out.launch) {
            ob::ground_air::submit_air(o.selector, *o.world, *out.launch, o.gravity, air_context(p));
            ++o.ground_launches;
        }
    }
    o.ground.flags_144_to_150[0] = false;
    // ---- Sync 82D31E64..82D32070
    out.animation_frame = ob::ground_job::sync_frames(o.ground, o.contact, *o.result);
    // ---- Skeleton 82BDE060 frame preparation (offboard skeleton_ground/frames.rs prepare_pose)
    auto& roots = *c.roots;
    // ==== mount-stance ==== RECOVERED (TU3 82BDE060): unless Processed2484 bit 0, the retained board Skeleton16016 <- Skeleton12624,
    // the skeleton's drive frame 0 as ProcessData 82BD8918 left it: AFTER UpdateSkateboardOffsetTransform has applied the
    // off-board hand adjust (UpdateOffboardAdjust 82BD8F10, the IK hand to animation hand mapping, state 500). That is
    // o.drive_frames[0] (main.cpp writes it from drive_part_0 after board_offset.update()), the frame BipedAir / LandingOnDeck
    // and the possession hand drives already use. The mapped record board ((*c.parts)[0], the argument until now) is that
    // frame only while no board offset is armed: once the carried board sits in an IK hand (dismount into run, the drop) the
    // hook target left the hand and the held deck followed the hook instead. --host-ground-record-board restores the old input.
    out.target = prepare_pose(roots, o.com_lift, o.host_ground_record_board ? frame_of((*c.parts)[0]) : o.drive_frames[0], o.retained_board,
                              out.animation_frame, o.result->position, p.flags_2476, p.flags_2484, flags_2468);
    const Frame world = roots.animation_to_world;
    o.animation_target = out.target;
    if ((p.flags_2480 & 0x8000u) != 0 || (p.flags_2484 & 1u) != 0) out.applied_board = apply_board(out.target);
    root_derivative(o, roots.animation_to_world, p.timestep_2604); // GeneralUpdate's root derivative (82BDCA50..CAB8)
    o.next_trajectory = ob::IDENTITY; // finish_ground 82BDF778
    // 82D8E3E0 through 82BDE2CC: up / forward of the new root, blend .5, 2468 bit 20 stance.
    out.reckoning.up = world[1];
    out.reckoning.forward = world[2];
    out.reckoning.blend = 0.5f;
    out.reckoning.reverse_stance = (flags_2468 & 0x0010'0000u) != 0;
    out.reckoning.physical_body_spin = p.physical_body_spin_2812;
    return out;
}
// skeleton_body/target_update.rs UpdateHookPositions 82BE1618 + UpdateExtraTargets 82BE18B8 for
// the Biped update: hips = root x animation hips, board target = the skate root (82BDEE08: the OLD
// root x the animation record board), extra COM targets from the lift.
// The same writes for every skeleton update with an explicit board_frames.skate_root (501: the OLD root x
// the record board, 503: skeleton_landing_on_board::skate_root).
inline std::array<research::PoseWords, 4> hook_targets(const Owner& o, const Frame& root, const Frame& animation_hips, const Frame& skate_root) {
    const auto words = [](const board_pose::M& m) { return wipeout_owner::words_of(Frame{m[0], m[1], m[2], m[3]}); };
    const Frame hips = rf::compose_affine(root, animation_hips);
    return {words(board_pose::orthonormalize_rotation({hips[0], hips[1], hips[2], hips[3]})),
            words(board_pose::orthonormalize_rotation({skate_root[0], skate_root[1], skate_root[2], skate_root[3]})),
            wipeout_owner::words_of(o.com_lift.lifted_com_frame), wipeout_owner::words_of(o.com_lift.com_frame)};
}
inline std::array<research::PoseWords, 4> biped_targets(const Owner& o, const Frame& root, const Frame& old_root, const Frame& animation_hips,
                                                        const Frame& animation_board) {
    return hook_targets(o, root, animation_hips, rf::compose_affine(old_root, animation_board));
}
// 82D32088..32164 after the skeleton: grab sync, the toolkit and Ground geometry submissions
// (visible at the next consume).
inline void finish_ground(Owner& o, Context& c, const Frame& animation_frame) {
    const auto& p = c.p;
    // services::sync_grab
    ob::grab::Input gi;
    gi.frame = p.effective_192;
    gi.position = p.position_592;
    // grab.rs bone: compose_affine(animation_to_world, record.pose[23])[3] with the ANIMATION record (local parts). The physical
    // record pose is already world space, so composing it again put the bone ~2x away and no grab spline could qualify.
    gi.bone = c.parts ? rf::compose_affine(c.roots->animation_to_world, frame_of((*c.parts)[23]))[3] : frame_of(c.actor->record.pose[23])[3];
    gi.flags_2476 = p.flags_2476;
    gi.flags_2480 = p.flags_2480;
    gi.flags_2484 = p.flags_2484;
    gi.elapsed = p.state_timer_2664;
    gi.timer_2852 = p.secondary_ground_timer_2852;
    gi.context = query_context(p);
    static const bool grab_debug = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_PUSH_TRACE") == 0 && v != nullptr; std::free(v); return on; }(); // HOST diagnostic
    {const ::skate3::viewer::frame_profile::Scope profile_grab(::skate3::viewer::frame_profile::fg_grab);ob::grab::sync(o.ground, o.grab, o.settings.board, gi, grab_debug);}
    const auto& result = *o.result;
    ob::contact_toolkit::Input ti{o.ground.frame_80[3], result.surface_frame[2], result.surface_frame[1], result.surface_frame[0],
                                  result.velocity, animation_frame[1], animation_frame[0]};
    {const ::skate3::viewer::frame_profile::Scope profile_toolkit(::skate3::viewer::frame_profile::fg_toolkit);o.toolkit.submit(ti, static_cast<std::int32_t>(p.actor_query_2952), ob::contact_toolkit::StaticScene(*o.world));}
    {const ::skate3::viewer::frame_profile::Scope profile_geometry(::skate3::viewer::frame_profile::fg_geometry);o.geometry.submit(*o.world, o.ground.frame_80, result.velocity, query_context(p), p.flags_2488);}
}

// 82DB6150..61B0 after the selected state's update (every state, system on).
inline void update_possession(Owner& o, Context& c) {
    if (!o.fields.system_on_452) return;
    LabBoard board{*c.lab};
    auto e = effects(o, c, board);
    const auto before = o.fields.state_448;
    o.possession.update(o.fields, ob::board_manager::runtime::observe(observe_input(o, c)), e);
    publish_board(o, *c.lab);
    if (o.fields.state_448 == 1 && before != 1) ++o.holds;
    if (o.fields.state_448 != 1 && before == 1) ++o.let_gos;
}

// ============================================================ BipedAir 501 (skate-game physics/biped_air.rs)
// 82DB3C78 at the early fixed step, before this tick's queries / ProcessInput / selection, with the
// RETAINED processed input of the preceding tick.
inline void consume_selector(Owner& o, const Processed& retained) {
    ob::biped_air_game::consume_selector(o.selector, *o.world, air_context(retained));
}
// ==== run-outs ==== RECOVERED (TU3) 82DB6E18 (Player slot 3, SkaterManager::UpdateAnimation1 82596AF0, ahead of the graphs): the
// selector's validity (+8497), time (+8392) and launch velocity (+8160) go to OffBoard 331 / 120 / 128. Its 240 / 156 (apex) are
// written too in the original; no viewer consumer reads them before the next Fill.
inline void publish_selector(const Owner& o, graph_skater::OffboardPublication& out) {
    const auto& core = o.selector.core;
    out.trajectory_valid_331 = core.just_changed_8497;
    out.trajectory_time_120 = core.sampling.selection.scalar_8392;
    if (core.just_changed_8497) out.vector_128 = core.sampling.selection.trajectory_8144.velocity;
}
// RECOVERED (TU3) Update5 82DB7298..72E8: a run-out asked for on the board (Processed2508 neither 500 nor 501) launches the off-board
// selector from the CURRENT state (82D7BA78 with 1, 82D6CA58). 82DB3C78 completes it at the next tick's start, so the MotionGraph can
// pick Dismount.Air.Jumpout (OBTrajTime above 0.32 s) over Dismount.Ground.Runout, and a BipedAir entered then takes it over.
inline void launch_runout(Owner& o, const Processed& p) {
    if (p.state_2508 == 500u || p.state_2508 == 501u) return;
    ob::air_launch::Packet packet = ob::air_launch::Packet::initialized(0.f);
    ob::air_launch::produce(packet, o.controller.state, o.settings.controller.movement_velocity.turn_vs_speed, o.settings.air_launch,
                            launch_processed(p, p.grind_1120), true);
    ob::ground_air::submit_air(o.selector, *o.world, packet, o.gravity, air_context(p));
}
// biped_air.rs enter 82D2E5C0: Air reset, landing manager reset, begin_enter_after_reset, air feet
// ConsiderReset, the skeleton request 4, the launch only while the selector is not preinitialized (8494),
// the common Biped placement 82D7B7A0 and finish_enter. The request runs before the slice's enter: it
// only selects the skeleton collision policy, which no other enter step reads.
inline void enter_air(Owner& o, Context& c) {
    const auto& p = c.p;
    ob::biped_air::recovered::EnterInput entry;
    entry.animation_frame = ob::biped_air_game::effective_frame(c.roots->animation_to_world, p.flags_2476); // 82BE3650
    entry.body_position_15872 = o.com_lift.com_frame[3];
    entry.body_position_15936 = o.com_lift.lifted_com_frame[3];
    entry.position_592 = p.position_592;
    entry.up_544 = p.up_544;
    entry.flags_2484 = p.flags_2484;
    ob::biped_air_game::EnterSources src;
    src.entry = entry;
    src.state_2504 = p.state_2504;
    src.state_2508 = p.state_2508;
    src.launch = launch_processed(p, p.grind_1120);
    src.gravity = o.gravity;
    src.context = air_context(p);
    src.velocity_608 = p.velocity_608;
    src.previous_frame_192 = p.effective_192;
    request_collision(o, c, 4);
    ob::biped_air_game::enter(o.biped_air, o.landing, o.feet, c.foot_ik->state, o.selector, *o.world, o.controller.state,
                              o.settings.controller.movement_velocity.turn_vs_speed, o.settings.air_launch, src);
    ++o.air_enters;
}
inline void exit_air(Owner& o) { ob::biped_air_game::exit(o.biped_air, o.selector); }

// What a 501 / 503 skeleton update hands back to main.cpp (it then runs GeneralUpdate's IK / drives /
// targets, the finish and the reckoning call).
struct AirUpdate {
    Frame target = ob::IDENTITY;                // board_frames.animation_target
    Frame skate_root = ob::IDENTITY;            // board_frames.skate_root
    std::optional<Frame> applied_board;         // skeleton_air apply_board (2480 bit 15): the effective hook target
    graph_skater::BipedReckoningCall reckoning; // 82D8E3E0 for the next graph tick
    // LandingOnDeck only: the manager update and the advance inputs advance_finish reads.
    ob::landing_deck::UpdateOutput landing{};
    ob::landing_on_deck::AdvanceSources advance{};
};
inline graph_skater::BipedReckoningCall reckoning_call(const Frame& root, const Processed& p, std::uint32_t flags_2468) {
    graph_skater::BipedReckoningCall r;
    r.up = root[1];
    r.forward = p.toolkit_deck_64[2]; // the actual processed board forward 96 (toolkit deck[2]), NOT 224
    r.blend = 0.5f;
    r.reverse_stance = (flags_2468 & 0x0010'0000u) != 0;
    r.physical_body_spin = p.physical_body_spin_2812;
    return r;
}
// biped_air/update.rs 82D2EF38 up to and including the numerical skeleton 82BDDD70 (offboard/skeleton_air.rs):
// request 7 / 4, update_begin (frame, air feet, animation adjustment, sample, orientation, collision
// response / restart, height, requery), then the skate root and COM lift on the OLD root (body target 416,
// lift 436), the new root, the held-board target and apply_board while 2480 bit 15. HOST: the board
// steering update 82C040F0(0) (the graph skater's non-ground truck update, as in 500).
template <class ApplyBoard>
AirUpdate update_air(Owner& o, Context& c, std::uint32_t& flags_2468, ApplyBoard&& apply_board) {
    const auto& p = c.p;
    const auto& a = p.attributes;
    request_collision(o, c, (p.flags_2484 & 2u) != 0 ? 7u : 4u);
    ob::biped_air_game::UpdateSources src;
    src.flags_2472 = p.flags_2472;
    src.flags_2476 = p.flags_2476;
    src.flags_2488 = p.flags_2488;
    src.animation_end_com = a.animation_end_com_2880;
    src.biped_start_angle = a.biped_start_angle_2936;
    src.up_544 = p.up_544;
    src.position_592 = p.position_592;
    if (c.wipeout) src.collision_extra_errors = c.wipeout->collision_extra_errors; // Skeleton16288 / 16304 (HOST 0 with --host-wipeout)
    src.context = air_context(p);
    src.launch = launch_processed(p, p.grind_1120);
    src.height = height_input(o, c);
    src.effective_frame = ob::biped_air_game::effective_frame(c.roots->animation_to_world, p.flags_2476);
    src.gravity = o.gravity;
    src.board_deck = p.toolkit_deck_64;
    src.feet = feet_sources(c);
    const auto skeleton = ob::biped_air_game::update_begin(o.biped_air, o.selector, o.feet, c.foot_ik->state, *o.world, o.controller.state,
                                                           o.settings.controller.movement_velocity.turn_vs_speed, o.settings.air_launch,
                                                           requests_of(o, c), src);
    auto& roots = *c.roots;
    AirUpdate out;
    o.com_lift.update(roots.animation_to_world, skeleton.body_target_416, skeleton.lift_436); // 82BDE310 on the OLD root
    const auto placement = ob::biped_air_game::skeleton_air_prepare(roots, skeleton, frame_of((*c.parts)[0]), p.animation_com_10960,
                                                                    o.drive_frames[0], p.flags_2476, flags_2468);
    out.skate_root = placement.skate_root;
    out.target = placement.target;
    o.animation_target = placement.target;
    if ((p.flags_2480 & 0x8000u) != 0) out.applied_board = apply_board(placement.target);
    root_derivative(o, roots.animation_to_world, p.timestep_2604);
    out.reckoning = reckoning_call(roots.animation_to_world, p, flags_2468);
    o.next_trajectory = ob::IDENTITY; // finish_ground 82BDF778
    ++o.air_updates;
    return out;
}
// After GeneralUpdate: cadence (the SAME Biped cadence), landing assistance 82D78D30, the landing latch.
inline void finish_air(Owner& o, Context& c) {
    const auto& p = c.p;
    ob::biped_air_game::update_finish(o.biped_air, o.controller.state, o.landing, ob::contact_toolkit::StaticScene(*o.world), landing_sources(p),
                                      p.attributes.cadence_end_percent_2900, p.state_timer_2664);
}
// post.rs 82D2FFF8 after the physical skeleton feedback: the landing manager sync, then the Air checks.
// HOST (--host-wipeout): no observation frame / mode; only the manager is synchronized.
inline void post_air(Owner& o, Context& c, const rf::wipeout::Frame* frame, const rf::wipeout::Mode* mode) {
    const auto& p = c.p;
    if (!frame || !mode || !c.wipeout) {
        o.landing.post_physics(landing_sources(p));
        return;
    }
    const ob::biped_air::recovered::post::PostInput in{p.flags_2484, p.state_timer_2664, p.effective_192[2], p.effective_192[0],
                                                       p.attributes.look_y_2708, p.attributes.look_x_2704};
    ob::biped_air_game::post(o.biped_air, o.landing, landing_sources(p), in, *frame, *mode, o.root_velocity, c.wipeout->requests);
}

// ============================================================ LandingOnDeck 503 (skate-game physics/landing_on_deck.rs)
// The Processed / animated-skeleton view enter reads (also dumped by --hippy-trace, ==== hippy ====).
inline ob::landing_on_deck::EnterSources landing_enter_sources(const Context& c) {
    const auto& p = c.p;
    ob::landing_on_deck::EnterSources src;
    src.category_2516 = p.category_2516;
    src.flags_2468 = p.flags_2468;
    src.flags_2476 = p.flags_2476;
    src.flags_2480 = p.flags_2480;
    src.jump_strength = p.jump_strength;
    src.board_deck = p.toolkit_deck_64;
    src.position_592 = p.position_592;
    src.velocity_608 = p.velocity_608;
    src.board_velocity_400 = p.direction_400;
    src.up_544 = p.up_544;
    src.hips = rf::compose_affine(c.roots->animation_to_world, frame_of((*c.parts)[23]));
    src.animation_right_192 = p.effective_192[0];
    return src;
}
// enter 82D4D418: skeleton request 6, the landing state on the SAME manager, clear IK, the board effects
// (disable animation, standard board, volumes). Returns the hippy wobble to trigger.
inline std::optional<ob::landing_on_deck::Wobble> enter_landing(Owner& o, Context& c) {
    request_collision(o, c, 6);
    const auto src = landing_enter_sources(c);
    const auto wobble = ob::landing_on_deck::enter(o.landing_runtime, o.landing.manager, c.foot_ik->state, src);
    LabBoard board{*c.lab};
    auto e = effects(o, c, board);
    e.disable_animation();
    e.standard_board();
    publish_board(o, *c.lab);
    ++o.landing_enters;
    return wobble;
}
inline void exit_landing(Owner& o) { ob::landing_on_deck::exit(o.landing); }
// advance 82D4D838.. through the numerical skeleton 82BDE428 (landing_on_deck/skeleton.rs): the manager
// update and align, then the skate root and COM lift (physical COM, 0) on the OLD root, the trajectory
// reset, the new root from the manager position and the applied spin, the target from drive frame 0, and
// apply_board while 2480 bit 15; the AirDismounting revert (packet 10932 bit 28, frames AnimOut 10800) is passed
// when the motion graph's AirDismounting operation (82BB93E0 / 82BB94C0) raises it; AnimOut 10880
// (Processed880.y, the skate-root ground clamp under 2480 bit 0) is only reset by the reference (0).
template <class ApplyBoard>
AirUpdate update_landing(Owner& o, Context& c, std::uint32_t& flags_2468, ApplyBoard&& apply_board) {
    const auto& p = c.p;
    AirUpdate out;
    auto& s = out.advance;
    s.landing = landing_sources(p);
    s.toolkit_effective_forward = effective_forward(p);
    s.animation_forward_224 = p.effective_192[2];
    s.state_timer_2664 = p.state_timer_2664;
    s.physical_body_spin = p.physical_body_spin_2812;
    s.flags_2468 = flags_2468; // the tick-start copy (advance's `let p = processed`)
    s.flags_2476 = p.flags_2476;
    s.flags_2484 = p.flags_2484;
    out.landing = ob::landing_on_deck::advance_begin(o.landing_runtime, o.landing, ob::contact_toolkit::StaticScene(*o.world), s);
    auto& roots = *c.roots;
    const Vector physical_com = wipeout_owner::vec_of(c.actor->com.centre_of_mass); // Skeleton record / board_frames COM 16144
    o.com_lift.update(roots.animation_to_world, physical_com, 0.f);                // update_com_lift(OLD root, centre_of_mass, 0)
    o.next_trajectory = ob::IDENTITY;                                               // motion.trajectory = IDENTITY
    const auto placement = ob::landing_on_deck::skeleton_prepare(o.landing_runtime, roots, out.landing.position, physical_com, p.animation_com_10960,
                                                                 p.flags_2476, p.flags_2480, 0.f,
                                                                 (p.attributes.packet_flags_10932 & 0x1000'0000u) != 0u
                                                                     ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(p.attributes.air_dismount_revert_frames_10800))
                                                                     : std::nullopt,
                                                                 o.drive_frames[0], flags_2468);
    out.skate_root = placement.skate_root;
    out.target = placement.target;
    o.animation_target = placement.target;
    if ((p.flags_2480 & 0x8000u) != 0) out.applied_board = apply_board(placement.target);
    root_derivative(o, roots.animation_to_world, p.timestep_2604);
    out.reckoning = reckoning_call(roots.animation_to_world, p, flags_2468);
    o.next_trajectory = ob::IDENTITY; // finish_ground 82BDF778
    ++o.landing_updates;
    return out;
}
// advance 82D4DB10..DD58 after the skeleton: spin, accurate landing time / IK offset, the feet gate,
// finish. Returns the near-deck wobble to trigger.
inline std::optional<ob::landing_on_deck::Wobble> finish_landing(Owner& o, Context& c, const AirUpdate& u) {
    ob::landing_on_deck::FinishSources f;
    f.physical_toe_y = {frame_of(c.actor->record.pose[15])[3][1], frame_of(c.actor->record.pose[19])[3][1]};
    f.animation_to_world = c.roots->animation_to_world;
    f.animation_com_10960 = c.p.animation_com_10960;
    f.unadjusted_board = frame_of((*c.parts)[0]); // the mapped record board before any board offset (the viewer applies none)
    return ob::landing_on_deck::advance_finish(o.landing_runtime, o.landing, c.foot_ik->state, u.landing, u.advance, f);
}
// 82D4DF08: the manager sync, rejection 24 / danger 27, then the shared air collision check 82D8FEE8.
// HOST (--host-wipeout): only the manager is synchronized.
inline void post_landing(Owner& o, Context& c, const rf::wipeout::Frame* frame, const rf::wipeout::Mode* mode) {
    if (!frame || !mode || !c.wipeout) {
        o.landing.post_physics(landing_sources(c.p));
        return;
    }
    ob::landing_on_deck::post(o.landing_runtime, o.landing, landing_sources(c.p), c.wipeout->requests);
    rf::wipeout::check_air_collision(c.wipeout->requests, c.wipeout->s.requests, *mode, *frame);
}

// The completed tick's off-board PhysOut (player_state/publication.rs: board_manager::runtime::publish,
// the common 82DB7218..7258 Biped fields, BipedGround Fill / publish_fields and the state flags).
inline graph_skater::OffboardPublication publish(Owner& o, Context& c, rf::PhysicalStateId state) {
    graph_skater::OffboardPublication out;
    out.owner = true;
    // runtime::publish (the alignment test publishes the release bit 872, then Fill 82D76D20).
    std::array<ob::board_manager::runtime::PartContact, 7> parts{};
    if (c.wipeout)
        for (std::size_t i = 0; i < 7; ++i) {
            const auto& part = c.wipeout->board_ground.parts[i];
            parts[i] = {part.in_contact, {part.normal[0], part.normal[1], part.normal[2]}};
        }
    else {
        // HOST (--host-wipeout): the lab's contact rows stand in for BoardGround's part contacts.
        for (const auto& contact : c.lab->last_contacts())
            if (contact.body_a < 7) parts[contact.body_a] = {true, {contact.normal.x, contact.normal.y, contact.normal.z}};
    }
    std::uint32_t& flags_872 = c.wipeout ? c.wipeout->board_ground.collision_flags : o.alignment_flags_872;
    if (!c.wipeout) o.alignment_flags_872 &= 0x01FF'FFFFu; // BoardGround 82C07D20 clears the high bits each post-physics
    ob::board_manager::runtime::OffBoardPublication fill{};
    (void)ob::board_manager::runtime::publish(o.live, flags_872, parts, o.fields, o.possession, observe_input(o, c), o.drive_frames[11], fill);
    out.angle_36 = fill.angle_36;
    out.angle_40 = fill.angle_40;
    out.flag_311 = fill.flag_311 != 0;
    out.free_board_312 = fill.free_board_312 != 0;
    out.returning_board_313 = fill.returning_board_313 != 0;
    out.hiding_board_321 = fill.hiding_board_321 != 0;
    out.dropping_board_322 = fill.dropping_board_322 != 0;
    out.retrieving_board_323 = fill.retrieving_board_323 != 0;
    out.flag_324 = fill.flag_324 != 0;
    // 82DB7218..7258: every state, from the shared Biped controller.
    const auto& biped = o.controller.state;
    out.vector_64 = biped.frame_output.velocity;
    out.cadence_phase_80 = biped.cadence.phase.phase;
    out.locomotion_state_84 = biped.cadence.locomotion_index;
    if (state == rf::PhysicalStateId::OffBoardPushing) {
        // ==== retail object moving ==== PhysState_OffBoard_Pushing's Fill 82D46FD0 runs no Ground Fill (its own OffBoard +0..+1C /
        // 304 come from main.cpp's pushing hook); its FeetIK publication 82D785F8 (called at 82D470EC) writes the feet bytes.
        ob::OffBoardFields feet{};
        ob::air_feet::publish(o.feet, feet);
        out.flags_306_307 = {feet.flags_306_307[0] != 0, feet.flags_306_307[1] != 0};
    }
    if (state == rf::PhysicalStateId::BipedGround) {
        if (!o.result) throw std::runtime_error("Ground Fill requires completed Ground motion");
        if (!o.geometry_adjustment) throw std::runtime_error("Ground Fill requires this tick's real geometry consumption");
        const auto& motion = *o.result;
        const auto& geometry = *o.geometry_adjustment;
        ob::ground_lifecycle::PublicationInput pi;
        pi.ground_flags_752_to_754 = {geometry.state_752, geometry.state_753, geometry.state_754};
        pi.contact_flags_368 = o.contact.flags_176;
        pi.contact_position_192 = o.contact.position;
        const auto& position = geometry.frame_768.position;
        pi.query_position_816 = {position.x, position.y, position.z, 0.f};
        pi.processed_flags_2476 = c.p.flags_2476;
        pi.ground_kind_356 = o.contact.kind_164;
        pi.ground_scalar_360 = o.contact.distance_168;
        pi.motion_vector_1040 = motion.velocity;
        pi.motion_up_864 = motion.physical_frame[1];
        for (std::size_t i = 0; i < 2; ++i)
            pi.hand_flags[i] = {o.feet.hands[i].flags_104_to_107[1], o.feet.hands[i].flags_104_to_107[2], o.feet.hands[i].flags_104_to_107[3]};
        const auto f = ob::ground_lifecycle::publish(o.ground, pi);
        out.flag_304 = f.offboard_flag_304;
        out.kind_88 = f.offboard_kind_88;
        out.scalar_112 = f.offboard_scalar_112;
        out.flag_329 = f.offboard_flag_329;
        out.flag_330 = f.offboard_flag_330;
        out.distance_116 = f.offboard_distance_116;
        out.flag_334 = f.offboard_flag_334;
        out.scalar_32 = f.offboard_scalar_32;
        out.flag_328 = f.offboard_flag_328;
        out.state_86 = f.physics_flag_86;
        out.walking_velocity_144 = f.animation_vector_144;
        out.walking_velocity_valid_164 = f.animation_flag_164;
        out.flags_306_307 = f.offboard_hand_flags_306_307; // ==== surfaces ==== the feet bytes, read by 82DB8120 (500 / 502)
    }
    // BipedAir Fill 82D30300 (+ the feet 82D785F8 and landing manager 82D79420 publications) / LandingOnDeck
    // Fill 82D4DFC8: only the fields each Fill writes (the rest keep the ProcessOutput reset, all zero for
    // OffBoard). The vectors 160..240 / scalars 152..156, the Ground 312 / 322 / 323 and the collision 48 /
    // 3482 writes are computed but read by no viewer consumer (==== surfaces ====: 144 / 148 / 306 / 307 feed 82DB8120).
    if (state == rf::PhysicalStateId::BipedAir || state == rf::PhysicalStateId::LandingOnDeck) {
        ob::OffBoardFields f{};
        ob::GroundFields ground{};
        ob::RawVector collision_48{};
        std::uint8_t collision_3482{};
        const auto vec = [](const ob::RawVector& w) { return std::array<float, 4>{ob::from_bits(w[0]), ob::from_bits(w[1]), ob::from_bits(w[2]), ob::from_bits(w[3])}; };
        if (state == rf::PhysicalStateId::BipedAir) {
            ob::biped_air_game::fill(o.biped_air, o.feet, o.landing, f, collision_48, collision_3482);
            out.vector_64 = vec(f.vector_64); // overwrites the common 82DB7218 velocity with the sampled trajectory velocity
            out.vector_96 = vec(f.vector_96);
            out.flag_320 = f.flag_320 != 0;
            out.flag_328 = f.flag_328 != 0;
        } else {
            ob::landing_on_deck::fill(o.landing_runtime, o.landing, f, ground, collision_48, collision_3482);
            out.flag_315 = f.flag_315 != 0;
            out.flag_318 = f.flag_318 != 0;
        }
        out.scalar_32 = f.scalar_32;
        out.scalar_92 = f.scalar_92;
        out.vector_192 = vec(f.vector_192);
        // ==== camera ==== the rest of the trajectory the camera subject reads (publication.rs CameraOffboardOutput)
        out.time_152 = f.scalar_152;
        out.apex_time_156 = f.scalar_156;
        out.vector_160 = vec(f.vector_160);
        out.vector_176 = vec(f.vector_176);
        out.vector_208 = vec(f.vector_208);
        out.vector_224 = vec(f.vector_224);
        out.vector_240 = vec(f.vector_240);
        out.hippy_jumping_ground_322 = ground.hippy_jumping_322 != 0;
        // ==== end camera ====
        out.trajectory_valid_331 = f.trajectory_valid_331 != 0;
        // ==== surfaces ==== read by 82DB8120: the feet bytes 306 / 307, BipedAir's landing surface 144 / height 148
        out.flags_306_307 = {f.flags_306_307[0] != 0, f.flags_306_307[1] != 0};
        out.word_144 = f.word_144;
        out.scalar_148 = f.scalar_148;
        out.flag_316 = f.flag_316 != 0;
        out.hippy_hurdling_317 = f.hippy_hurdling_317 != 0;
    }
    // Common ProcessOutput 82DB76E0..76F4 / state flags.
    out.flag_308 = (c.p.flags_2480 & (1u << 19)) != 0;
    out.state_87 = (c.p.flags_2484 & (1u << 10)) != 0;
    out.state_77 = false; // REF: only the teleport's next state 500 (Processed2496) requests it: main.cpp's ==== respawn ==== block publishes it
    const auto& contact = o.controller.state.contact;
    if (contact.active) out.biped_correction = contact.direction; // OffBoard 288 iff 333
    return out;
}

} // namespace skate3::viewer::offboard_owner
