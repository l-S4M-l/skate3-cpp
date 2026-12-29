#pragma once
// ==== helpers ==== TU3's presentation twist / helper joints (research/HAND_ANIMATION.md, "Helper joints").
//
// RECOVERED (TU3 listing): SkaterPresentation::InitAnimation 82787EA8 loads
// data/anim/SkaterPresentationDB.abin (the 131-bone presentation skeleton and its RIG_TPOSE),
// extracts that bind pose and looks up 20 bones (82788640..887D0): per side Arm, ArmTwist,
// Shoulder, ShoulderHlp, ForeArm, ForeArmTwist, ForeArmTwist1, UpLeg, UpLegTwist, UpLegHlp.
// Every frame 8278CBA0 hands {bind SQTs, the skater's local SQTs, those 20 indices} to
// 82474A80 before the pose becomes skinning matrices (PoseWithMatMult). 82474A80 runs
// 82475080 (twist) eight times with the animation/twistbones ratios (GlobalAttributeCollection
// animation_twistbones layout +432 arm, +364 forearm, +368 forearm1, +328 up-leg), then the
// shoulder helper 82475298 per side and the up-leg helper 824756E0 per side. Only rotations
// (and the shoulder helper's uniform scale) are written; translations stay as the pose holds them.
// A cutscene's skaters go through the same pass (SceneCharacterAnim::EvalCurrAnim 8282EDB8, set up in Init 8282E138), with the
// pose of the clip's own file as the bind: their clips leave these joints out.
//
// HOST arithmetic: std::acos / std::atan / std::sin / std::cos / sqrt stand in for
// XMVectorACos 82453298, XMVectorATan 82473B98, XMVectorSinCos 82473A08, XMVectorSin
// 824531C8, XMVectorCos 82473930 and the vrefp / vrsqrtefp Newton refinements; the vector
// products follow the listing's operation order (fused where it fuses).
#include "skate3/anim/sqt.hpp"
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::helpers {

using Q = std::array<float, 4>; // x, y, z, w (also used for 3-vectors with w ignored)

// Lane-wise a x b as the listing builds it: a * perm(b) - perm(a) * b (vnmsubfp), then perm.
inline Q cross(const Q& a, const Q& b) {
    return {std::fma(-a[2], b[1], a[1] * b[2]), std::fma(-a[0], b[2], a[2] * b[0]), std::fma(-a[1], b[0], a[0] * b[1]), 0.f};
}
inline float dot3(const Q& a, const Q& b) { return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]; }

// Hamilton product a (x) b (82475120..514C pattern): xyz = a.xyz b.w + (b.xyz a.w + a x b), w = a.w b.w - a.b.
inline Q mul(const Q& a, const Q& b) {
    const Q c = cross(a, b);
    Q r{};
    for (int i = 0; i < 3; ++i) r[i] = std::fma(a[i], b[3], std::fma(b[i], a[3], c[i]));
    r[3] = a[3] * b[3] - dot3(a, b);
    return r;
}

// conj(q) / |q|^2 (82475100..511C; the vrefp pair of Newton steps is HOST 1/x here).
inline Q inverse(const Q& q) {
    const float n = ((q[0] * q[0] + q[1] * q[1]) + q[2] * q[2]) + q[3] * q[3];
    const float r = 1.f / n;
    return {-q[0] * r, -q[1] * r, -q[2] * r, q[3] * r};
}

// 82474DA8: the swing taking q's image of `axis` back onto `axis`: angle = acos of the clamped
// cosine between the twice-normalised rotated axis and the normalised axis; the swing axis is
// the once-normalised rotated axis x axis, NOT normalised (its length is sin(angle)).
struct Swing { float angle{}; Q axis{}; };
inline Swing swing(const Q& q, const Q& axis) {
    const Q u = [&] { Q c = cross(q, axis); Q r{}; for (int i = 0; i < 3; ++i) r[i] = std::fma(q[3], axis[i], c[i]); return r; }();
    const Q c2 = cross(q, u);
    Q v{};
    for (int i = 0; i < 3; ++i) v[i] = std::fma(2.f, c2[i], axis[i]);
    const auto scaled = [](const Q& x) { const float s = 1.f / std::sqrt(dot3(x, x)); return Q{x[0] * s, x[1] * s, x[2] * s, 0.f}; };
    const Q n1 = scaled(v), n2 = scaled(n1), an = scaled(axis);
    float c = dot3(n2, an);
    c = std::fmin(std::fmax(c, -1.f), 1.f); // vmaxfp -1, vminfp 1
    return {std::acos(c), cross(n1, axis)};
}

// Rotation about the scaled axis: {axis sin(h), cos(h)}.
inline Q axis_angle(const Q& axis, float half) {
    const float s = std::sin(half), c = std::cos(half);
    return {axis[0] * s, axis[1] * s, axis[2] * s, c};
}

inline constexpr Q kX{1.f, 0.f, 0.f, 0.f}, kY{0.f, 1.f, 0.f, 0.f}, kZ{0.f, 0.f, 1.f, 0.f}; // 82139A10 / A20 / A30

// 82475080: the destination keeps `ratio` of the source's twist about its x axis, relative to
// both binds: dst = bind_dst (x) (sin(phi), 0, 0, cos(phi)), phi = ratio x atan(qt.x / qt.w).
inline Q twist(const Q& bind_src, const Q& src, const Q& bind_dst, float ratio) {
    const Q rel = mul(inverse(bind_src), src);
    const Swing s = swing(rel, kX);
    const Q qt = mul(axis_angle(s.axis, s.angle * 0.5f), rel);
    // 82474ED0: atan(x / w), +-pi/2 with x's sign when w == 0 (its quadrant selects collapse to this).
    const float half = qt[3] == 0.f ? std::copysign(std::bit_cast<float>(0x3FC90FDBu), qt[0]) : std::atan(qt[0] * (1.f / qt[3]));
    const float phi = half * ratio;
    return mul(bind_dst, Q{std::sin(phi), 0.f, 0.f, std::cos(phi)});
}

inline constexpr float kDegrees = std::bit_cast<float>(0x42652EE1u); // 57.29578, 82084620
inline constexpr float kRadians = std::bit_cast<float>(0x3C8EFA35u); // 0.017453292, 8206D110

// 82475298: the shoulder helper follows the shoulder's swing of y (past 9.343 deg, at half rate)
// and of z (plus 5.843 deg), y and z parts only, and shrinks uniformly once
// |swing(arm bind relative to itself) + swing_y| passes 9.343 deg (constants 822F9340..9350).
// The arm term is TU3's: it measures the arm's BIND against itself (inv(BP arm) x BP arm), so it is
// ~0 and the shrink follows the shoulder alone.
struct ShoulderResult { Q rotation; float scale{1.f}; };
inline ShoulderResult shoulder_helper(const Q& bind_arm, const Q& bind_shoulder, const Q& shoulder, const Q& bind_helper) {
    const Q a = mul(inverse(bind_shoulder), shoulder);
    const Q b = mul(inverse(bind_arm), bind_arm);
    const Swing y = swing(a, kY), z = swing(a, kZ), arm = swing(b, kY);
    const float d1 = y.angle * kDegrees, d2 = z.angle * kDegrees, d3 = arm.angle * kDegrees;
    const float t1 = std::bit_cast<float>(0x41157CEEu); // 9.343
    float angle1 = 0.f;
    if (d1 >= t1) angle1 = std::fma(d1, 0.5f, -std::bit_cast<float>(0x409578D5u)) * kRadians; // 4.671
    const Q q1 = axis_angle(y.axis, angle1 * 0.5f);
    float scale = 1.f;
    if (std::fabs(d3 + d1) > t1) {
        const float value = -std::fma(std::fma(d1, 2.f, d3), std::bit_cast<float>(0x3B449BA6u), -std::bit_cast<float>(0x3F71A9FCu)); // 0.003, 0.944
        if (value < 1.f) scale = value;
    }
    const float angle2 = (d2 + std::bit_cast<float>(0x40BAF9DBu)) * kRadians; // 5.843
    const Q q2 = axis_angle(z.axis, angle2 * 0.5f);
    const Q qy{0.f, q1[1], 0.f, q1[3]}, qz{0.f, 0.f, q2[2], q2[3]};
    return {mul(mul(bind_helper, qy), qz), scale};
}

// 824756E0: the up-leg helper takes the leg's rotation relative to its bind with part of the
// x-axis swing's z component removed: 0.6 of it past 0.673 deg (821EE79C, 822F933C), else all.
inline Q upleg_helper(const Q& bind_leg, const Q& leg, const Q& bind_helper) {
    const Q rel = mul(inverse(bind_leg), leg);
    const Swing s = swing(rel, kX);
    const float k = std::fabs(s.angle * kDegrees) > std::bit_cast<float>(0x3F2C49BAu) ? std::bit_cast<float>(0x3F19999Au) : 1.f;
    const Q q = axis_angle(s.axis, (s.angle * k) * 0.5f);
    return mul(bind_helper, mul(Q{0.f, 0.f, q[2], q[3]}, rel));
}

// HOST: the rotation of an affine matrix (column-major, column c = the image of axis c, as
// anim::sqt_to_matrix's rows) as a unit quaternion, columns normalised first, Shepperd's method,
// w >= 0. The viewer recomposes the render pose as matrices, so the driver bones' local SQT
// rotations are recovered from them here; TU3 holds them as SQTs already (827876D8 stores w >= 0).
inline Q rotation_of(const std::array<float, 16>& m) {
    std::array<float, 9> r{};
    for (unsigned c = 0; c < 3; ++c) {
        const float l = std::sqrt(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
        for (unsigned k = 0; k < 3; ++k) r[c * 3 + k] = m[c * 4 + k] / l;
    }
    const auto R = [&](unsigned row, unsigned col) { return r[col * 3 + row]; };
    Q q{};
    const float t = R(0, 0) + R(1, 1) + R(2, 2);
    if (t > 0.f) {
        const float s = std::sqrt(t + 1.f) * 2.f;
        q = {(R(2, 1) - R(1, 2)) / s, (R(0, 2) - R(2, 0)) / s, (R(1, 0) - R(0, 1)) / s, .25f * s};
    } else if (R(0, 0) > R(1, 1) && R(0, 0) > R(2, 2)) {
        const float s = std::sqrt(1.f + R(0, 0) - R(1, 1) - R(2, 2)) * 2.f;
        q = {.25f * s, (R(0, 1) + R(1, 0)) / s, (R(0, 2) + R(2, 0)) / s, (R(2, 1) - R(1, 2)) / s};
    } else if (R(1, 1) > R(2, 2)) {
        const float s = std::sqrt(1.f + R(1, 1) - R(0, 0) - R(2, 2)) * 2.f;
        q = {(R(0, 1) + R(1, 0)) / s, .25f * s, (R(1, 2) + R(2, 1)) / s, (R(0, 2) - R(2, 0)) / s};
    } else {
        const float s = std::sqrt(1.f + R(2, 2) - R(0, 0) - R(1, 1)) * 2.f;
        q = {(R(0, 2) + R(2, 0)) / s, (R(1, 2) + R(2, 1)) / s, .25f * s, (R(1, 0) - R(0, 1)) / s};
    }
    if (q[3] < 0.f)
        for (auto& v : q) v = -v;
    return q;
}

// The 20 bone slots of the presentation struct (+8..+27), in its order.
enum Slot : std::size_t {
    LeftArm, LeftArmTwist, LeftShoulder, LeftShoulderHlp, LeftForeArm, LeftForeArmTwist, LeftForeArmTwist1,
    LeftUpLeg, LeftUpLegTwist, LeftUpLegHlp, RightArm, RightArmTwist, RightShoulder, RightShoulderHlp, RightForeArm,
    RightForeArmTwist, RightForeArmTwist1, RightUpLeg, RightUpLegTwist, RightUpLegHlp, SlotCount
};
inline constexpr std::array<const char*, SlotCount> kSlotNames{
    "LEFTARM", "LEFTARMTWIST", "LEFTSHOULDER", "LEFTSHOULDERHLP", "LEFTFOREARM", "LEFTFOREARMTWIST", "LEFTFOREARMTWIST1",
    "LEFTUPLEG", "LEFTUPLEGTWIST", "LEFTUPLEGHLP", "RIGHTARM", "RIGHTARMTWIST", "RIGHTSHOULDER", "RIGHTSHOULDERHLP",
    "RIGHTFOREARM", "RIGHTFOREARMTWIST", "RIGHTFOREARMTWIST1", "RIGHTUPLEG", "RIGHTUPLEGTWIST", "RIGHTUPLEGHLP"};

// The slots in a hierarchy, by bone name; none for a rig without them (a pedestrian, a prop).
inline std::optional<std::array<std::size_t, SlotCount>> find_slots(const std::vector<std::string>& bone_names) {
    std::array<std::size_t, SlotCount> slots{};
    for (std::size_t s = 0; s < SlotCount; ++s) {
        std::size_t b = 0;
        const auto same = [&](std::string name) { for (auto& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return name == kSlotNames[s]; };
        while (b < bone_names.size() && !same(bone_names[b])) ++b;
        if (b == bone_names.size()) return std::nullopt;
        slots[s] = b;
    }
    return slots;
}

// animation/twistbones (layout +432, +364, +368, +328).
struct TwistRatios { float arm{}, forearm{}, forearm1{}, upleg{}; };

// 82474A80 on the pose (bind and pose indexed by `slots`, both presentation-skeleton local SQTs).
inline void update(std::span<const anim::Sqt> bind, std::span<anim::Sqt> pose, const std::array<std::size_t, SlotCount>& slots,
                   const TwistRatios& ratios) {
    const auto rot = [&](std::span<const anim::Sqt> p, Slot s) { const auto& r = p[slots[s]].rotation; return Q{r[0], r[1], r[2], r[3]}; };
    const auto set = [&](Slot s, const Q& q) { auto& r = pose[slots[s]].rotation; r = {q[0], q[1], q[2], q[3]}; };
    const auto spose = std::span<const anim::Sqt>(pose.data(), pose.size());
    const auto do_twist = [&](Slot src, Slot dst, float ratio) { set(dst, twist(rot(bind, src), rot(spose, src), rot(bind, dst), ratio)); };
    do_twist(LeftArm, LeftArmTwist, ratios.arm);
    do_twist(LeftForeArm, LeftForeArmTwist, ratios.forearm);
    do_twist(LeftForeArm, LeftForeArmTwist1, ratios.forearm1);
    do_twist(LeftUpLeg, LeftUpLegTwist, ratios.upleg);
    do_twist(RightArm, RightArmTwist, ratios.arm);
    do_twist(RightForeArm, RightForeArmTwist, ratios.forearm);
    do_twist(RightForeArm, RightForeArmTwist1, ratios.forearm1);
    do_twist(RightUpLeg, RightUpLegTwist, ratios.upleg);
    for (const auto [arm, shoulder, helper] : {std::array<Slot, 3>{LeftArm, LeftShoulder, LeftShoulderHlp},
                                               std::array<Slot, 3>{RightArm, RightShoulder, RightShoulderHlp}}) {
        const auto r = shoulder_helper(rot(bind, arm), rot(bind, shoulder), rot(spose, shoulder), rot(bind, helper));
        set(helper, r.rotation);
        pose[slots[helper]].scale = {r.scale, r.scale, r.scale, r.scale}; // stvx v127 at the SQT's scale slot
    }
    for (const auto [leg, helper] : {std::array<Slot, 2>{LeftUpLeg, LeftUpLegHlp}, std::array<Slot, 2>{RightUpLeg, RightUpLegHlp}})
        set(helper, upleg_helper(rot(bind, leg), rot(spose, leg), rot(bind, helper)));
}

// ==== skin ancestry ==== TU3 poses the skater's whole presentation skeleton (SkaterPresentation::InitAnimation 82787EA8:
// data/anim/SkaterPresentationDB.abin, 131 bones; 8278CBA0 -> PoseWithMatMult) and a model's skin palette only picks
// bones of it, so a skin needs no parents of its own. The S3SKTR06 bundles store a palette joint's parent only when that
// parent is in the palette too: 27 of the 35 Free Play skaters' palettes lack Face and Offset_Jaw, so their jaw,
// eye, lip, cheek, nose and brow joints come out as roots (parent -1) and fall off the head (the picker's "spike").
// This gives each such root the nearest presentation-skeleton ancestor the skin has (Face / Offset_Jaw -> Head), which
// is where TU3 carries it while its local stays at bind (the FACE blend-pose stream is not ported). Joints with a stored
// parent, names the skeleton lacks, and the skeleton's own roots (Hips) are left alone; a repair that would close a
// cycle is dropped. Names match case-insensitively. `repaired` counts the joints that got a parent.
inline std::vector<std::int32_t> presentation_skin_parents(const std::vector<std::string>& skin_names, const std::vector<std::int32_t>& skin_parents,
                                                           const std::vector<std::string>& skeleton_names,
                                                           const std::vector<std::int32_t>& skeleton_parents, std::size_t* repaired = nullptr) {
    std::vector<std::int32_t> out = skin_parents;
    if (repaired) *repaired = 0;
    if (skin_parents.size() != skin_names.size() || skeleton_parents.size() != skeleton_names.size()) return out;
    const auto lower = [](std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
    std::vector<std::string> skin(skin_names.size()), skeleton(skeleton_names.size());
    for (std::size_t j = 0; j < skin.size(); ++j) skin[j] = lower(skin_names[j]);
    for (std::size_t b = 0; b < skeleton.size(); ++b) skeleton[b] = lower(skeleton_names[b]);
    const auto skin_joint = [&](const std::string& n) -> std::int32_t {
        for (std::size_t j = 0; j < skin.size(); ++j) if (skin[j] == n) return static_cast<std::int32_t>(j);
        return -1;
    };
    const auto cyclic = [&](std::size_t from) {
        std::int32_t p = out[from];
        for (std::size_t hop = 0; p >= 0; ++hop) { if (static_cast<std::size_t>(p) == from || hop > out.size()) return true; p = out[static_cast<std::size_t>(p)]; }
        return false;
    };
    for (std::size_t j = 0; j < skin.size(); ++j) {
        if (skin_parents[j] >= 0) continue;
        std::int32_t b = -1;
        for (std::size_t k = 0; k < skeleton.size(); ++k) if (skeleton[k] == skin[j]) { b = static_cast<std::int32_t>(k); break; }
        if (b < 0) continue;
        for (std::size_t hop = 0; hop <= skeleton.size(); ++hop) {
            b = skeleton_parents[static_cast<std::size_t>(b)];
            if (b < 0 || static_cast<std::size_t>(b) >= skeleton.size()) break;
            const auto k = skin_joint(skeleton[static_cast<std::size_t>(b)]);
            if (k >= 0 && static_cast<std::size_t>(k) != j) { out[j] = k; break; }
        }
        if (out[j] >= 0 && cyclic(j)) out[j] = -1;
        else if (out[j] >= 0 && repaired) ++*repaired;
    }
    return out;
}

} // namespace skate3::viewer::helpers
