// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== feet on the board for a kinematic skater (the follow leader).
//
// Retail's AI skater is a physical skater: its deck is the physics deck and Skeleton IK (TU3 foot IK: UpdateStatus
// 82BEDCF8, BlendTransforms 82BEEEB8, _TwoBoneIKSolve 8296F8C0, CheckFootAgainstBoard 82BF0D70; the player's port is
// foot_ik.hpp) puts the feet on that deck whatever the animation's own deck bone does. The port's leader replays a
// recorded line: his deck is drawn at the recorded orientation and his body is the stock graph's pose, whose feet
// stand on the pose's OWN deck bone. Measured on Shingo's Turn (SKATE3_LW_DIAG board_gap=1): the two decks are 5
// degrees apart in plain riding, 8 to 16 in the grinds, 20 and more through an ollie, so the feet cut through the
// drawn deck.
//
// HOST model of that IK (not a port of the physical solve, which needs the physics parts): a foot that stands on the
// pose's deck keeps its place ON THE DECK. It is carried by the rotation that takes the pose's deck to the drawn
// deck (about the deck joint), and the leg is bent to reach it with a two-bone solve that keeps the knee's side.
// A foot that is off the pose's deck (a push foot on the ground, feet tucked in a flip) is left to the animation.
#pragma once
#include "skate3/anim/sqt.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace skate3::viewer::npc_feet {

using Mat4 = std::array<float, 16>; // column major: m[c * 4 + r], translation in 12..14
using V3 = std::array<float, 3>;
using M3 = std::array<float, 9>;    // row major: m[r * 3 + c]

inline V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline V3 mul(const V3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline float length(const V3& a) { return std::sqrt(dot(a, a)); }
inline V3 unit(const V3& a) { const float l = length(a); return l > 1e-9f ? mul(a, 1.f / l) : V3{0.f, 0.f, 0.f}; }

inline M3 rotation(const Mat4& m) { // the 3 x 3 part, columns made unit (a scaled joint keeps its direction)
    M3 r{};
    for (int c = 0; c < 3; ++c) {
        const V3 axis = unit({m[c * 4], m[c * 4 + 1], m[c * 4 + 2]});
        for (int row = 0; row < 3; ++row) r[row * 3 + c] = axis[static_cast<std::size_t>(row)];
    }
    return r;
}
inline V3 position(const Mat4& m) { return {m[12], m[13], m[14]}; }
inline M3 identity() { return {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f}; }
inline M3 mul(const M3& a, const M3& b) {
    M3 out{};
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) for (int k = 0; k < 3; ++k) out[r * 3 + c] += a[r * 3 + k] * b[k * 3 + c];
    return out;
}
inline M3 transposed(const M3& a) { return {a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8]}; }
inline V3 turned(const M3& a, const V3& v) {
    return {a[0] * v[0] + a[1] * v[1] + a[2] * v[2], a[3] * v[0] + a[4] * v[1] + a[5] * v[2], a[6] * v[0] + a[7] * v[1] + a[8] * v[2]};
}
// The rotation by `angle` about the unit `axis` (Rodrigues).
inline M3 about(const V3& axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle), t = 1.f - c;
    const float x = axis[0], y = axis[1], z = axis[2];
    return {t * x * x + c, t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c, t * y * z - s * x, t * x * z - s * y, t * y * z + s * x, t * z * z + c};
}
// The shortest rotation taking the unit `from` to the unit `to` (opposite vectors: no rotation, the caller's case is small).
inline M3 arc(const V3& from, const V3& to) {
    const V3 axis = cross(from, to);
    const float s = length(axis), c = std::clamp(dot(from, to), -1.f, 1.f);
    if (s < 1e-6f) return identity();
    return about(mul(axis, 1.f / s), std::atan2(s, c));
}
// `weight` of the rotation `r` (its angle scaled, the same axis).
inline M3 part(const M3& r, float weight) {
    const float angle = std::acos(std::clamp((r[0] + r[4] + r[8] - 1.f) * 0.5f, -1.f, 1.f));
    const V3 axis{r[7] - r[5], r[2] - r[6], r[3] - r[1]};
    const float s = length(axis);
    if (angle < 1e-5f || s < 1e-6f) return identity();
    return about(mul(axis, 1.f / s), angle * weight);
}
// A unit quaternion (x, y, z, w) of a rotation matrix, in the convention of anim::sqt_to_matrix (as living_world.hpp).
inline std::array<float, 4> quaternion(const M3& r) {
    // Mat4 column-major entries: m0 = r[0], m1 = r[3], m2 = r[6], m4 = r[1], m5 = r[4], m6 = r[7], m8 = r[2], m9 = r[5], m10 = r[8]
    const float m0 = r[0], m1 = r[3], m2 = r[6], m4 = r[1], m5 = r[4], m6 = r[7], m8 = r[2], m9 = r[5], m10 = r[8];
    std::array<float, 4> q{};
    const float trace = m0 + m5 + m10;
    if (trace > 0.f) { const float s = std::sqrt(trace + 1.f) * 2.f; q = {(m6 - m9) / s, (m8 - m2) / s, (m1 - m4) / s, 0.25f * s}; }
    else if (m0 > m5 && m0 > m10) { const float s = std::sqrt(1.f + m0 - m5 - m10) * 2.f; q = {0.25f * s, (m4 + m1) / s, (m8 + m2) / s, (m6 - m9) / s}; }
    else if (m5 > m10) { const float s = std::sqrt(1.f + m5 - m0 - m10) * 2.f; q = {(m4 + m1) / s, 0.25f * s, (m9 + m6) / s, (m8 - m2) / s}; }
    else { const float s = std::sqrt(1.f + m10 - m0 - m5) * 2.f; q = {(m8 + m2) / s, (m9 + m6) / s, 0.25f * s, (m1 - m4) / s}; }
    float len = 0.f;
    for (const float v : q) len += v * v;
    len = std::sqrt(std::max(len, 1e-12f));
    for (auto& v : q) v /= len;
    return q;
}

struct Leg { int thigh = -1, shin = -1, foot = -1; };
// The joints, and the deck joint's axes: which local axis is the deck's long axis, its width and its up (0 / 1 / 2 with a
// sign), read once from a riding pose (deck_axes).
struct Rig {
    Leg left, right;
    int deck = -1;
    std::array<int, 3> axis{2, 0, 1};       // long, wide, up
    std::array<float, 3> sign{1.f, 1.f, 1.f};
    bool valid() const { return deck >= 0 && left.foot >= 0 && right.foot >= 0; }
};
// The deck joint's long / wide / up axes from a pose where the skater rides straight: the local axes nearest the model's
// +Z (forward), +X and +Y.
inline void deck_axes(Rig& rig, const Mat4& deck_model) {
    const M3 r = rotation(deck_model);
    const std::array<V3, 3> world{V3{0.f, 0.f, 1.f}, V3{1.f, 0.f, 0.f}, V3{0.f, 1.f, 0.f}};
    std::array<bool, 3> used{};
    for (const std::size_t want : {std::size_t{2}, std::size_t{0}, std::size_t{1}}) { // up first: the clearest
        int best = -1; float best_dot = 0.f;
        for (int c = 0; c < 3; ++c) {
            if (used[static_cast<std::size_t>(c)]) continue;
            const float d = dot({r[c], r[3 + c], r[6 + c]}, world[want]);
            if (best < 0 || std::fabs(d) > std::fabs(best_dot)) { best = c; best_dot = d; }
        }
        used[static_cast<std::size_t>(best)] = true;
        rig.axis[want] = best;
        rig.sign[want] = best_dot < 0.f ? -1.f : 1.f;
    }
}

// How much a foot stands on the pose's deck: 1 inside the deck's outline and near its top, fading to 0 beside it, below
// it and above it. `p` is the ankle from the deck joint in the deck's (long, wide, up) axes, metres. HOST thresholds: a
// deck is 0.8 m by 0.2 m, a standing ankle about 0.1 m over it.
inline float on_deck(const V3& p) {
    const auto fade = [](float v, float from, float to) { const float t = std::clamp((v - from) / (to - from), 0.f, 1.f); return 1.f - t * t * (3.f - 2.f * t); };
    return fade(std::fabs(p[0]), 0.50f, 0.70f) * fade(std::fabs(p[1]), 0.16f, 0.26f) * fade(p[2], 0.24f, 0.42f) * fade(-p[2], 0.03f, 0.10f);
}

struct Result { int feet = 0; float moved = 0.f; }; // feet planted, and the largest ankle correction (metres)

// Edits the local `pose` so that each foot standing on the pose's deck stands on the drawn deck.
// `globals`: the model-space matrices of `pose`; `drawn`: the drawn deck's rotation in model space; `amount` 0..1
// scales the whole correction (eased out in the air).
inline Result plant(std::vector<anim::Sqt>& pose, const std::vector<Mat4>& globals, const std::vector<std::int32_t>& parents, const Rig& rig,
                    const M3& drawn, float amount) {
    Result result;
    if (!rig.valid() || amount <= 0.f || static_cast<std::size_t>(rig.deck) >= globals.size()) return result;
    const M3 deck = rotation(globals[static_cast<std::size_t>(rig.deck)]);
    const V3 pivot = position(globals[static_cast<std::size_t>(rig.deck)]);
    const M3 delta = mul(drawn, transposed(deck)); // the pose's deck -> the drawn deck, about the deck joint
    const auto column = [&](int c) { return V3{deck[static_cast<std::size_t>(c)], deck[static_cast<std::size_t>(3 + c)], deck[static_cast<std::size_t>(6 + c)]}; };
    const std::array<V3, 3> axes{mul(column(rig.axis[0]), rig.sign[0]), mul(column(rig.axis[1]), rig.sign[1]), mul(column(rig.axis[2]), rig.sign[2])};
    for (const Leg& leg : {rig.left, rig.right}) {
        if (leg.thigh < 0 || leg.shin < 0 || leg.foot < 0) continue;
        const auto thigh = static_cast<std::size_t>(leg.thigh), shin = static_cast<std::size_t>(leg.shin), foot = static_cast<std::size_t>(leg.foot);
        if (foot >= globals.size() || foot >= pose.size() || parents[shin] != leg.thigh || parents[foot] != leg.shin || parents[thigh] < 0) continue;
        const V3 hip = position(globals[thigh]), knee = position(globals[shin]), ankle = position(globals[foot]);
        const V3 from_deck = sub(ankle, pivot);
        const float weight = amount * on_deck({dot(from_deck, axes[0]), dot(from_deck, axes[1]), dot(from_deck, axes[2])});
        if (weight <= 1e-3f) continue;
        const M3 carry = part(delta, weight);
        V3 target = add(pivot, turned(carry, from_deck));
        const float upper = length(sub(knee, hip)), lower = length(sub(ankle, knee));
        if (upper < 1e-4f || lower < 1e-4f) continue;
        // within the leg's reach
        V3 reach = sub(target, hip);
        const float distance = std::clamp(length(reach), std::fabs(upper - lower) + 1e-3f, upper + lower - 1e-3f);
        reach = mul(unit(reach), distance);
        target = add(hip, reach);
        // the knee: on the side it was, turned with the leg's swing
        const V3 before = unit(sub(ankle, hip)), after = unit(reach);
        const V3 thigh_before = sub(knee, hip);
        V3 pole = sub(thigh_before, mul(before, dot(thigh_before, before)));
        pole = length(pole) > 1e-4f ? turned(arc(before, after), unit(pole)) : V3{0.f, 0.f, 0.f};
        const float along = (upper * upper - lower * lower + distance * distance) / (2.f * distance);
        const float out = std::sqrt(std::max(upper * upper - along * along, 0.f));
        const V3 new_knee = add(hip, add(mul(after, along), mul(pole, out)));
        // the three joints' new model rotations
        const M3 thigh_turn = arc(unit(thigh_before), unit(sub(new_knee, hip)));
        const V3 swung_ankle = add(hip, turned(thigh_turn, sub(ankle, hip)));
        const M3 shin_turn = arc(unit(sub(swung_ankle, new_knee)), unit(sub(target, new_knee)));
        const M3 parent = rotation(globals[static_cast<std::size_t>(parents[thigh])]);
        const M3 new_thigh = mul(thigh_turn, rotation(globals[thigh]));
        const M3 new_shin = mul(shin_turn, mul(thigh_turn, rotation(globals[shin])));
        const M3 new_foot = mul(carry, rotation(globals[foot]));
        pose[thigh].rotation = quaternion(mul(transposed(parent), new_thigh));
        pose[shin].rotation = quaternion(mul(transposed(new_thigh), new_shin));
        pose[foot].rotation = quaternion(mul(transposed(new_shin), new_foot));
        ++result.feet;
        result.moved = std::max(result.moved, length(sub(target, ankle)));
    }
    return result;
}

} // namespace skate3::viewer::npc_feet
