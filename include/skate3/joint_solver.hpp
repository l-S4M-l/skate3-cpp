#pragma once
#include "skate3/physics_probe.hpp"
#include <span>

// TU3 candidate Horus joint pass 82AE2BC8..82AE2E44 (inside HorusPipeline
// 82AE27D0, after the contact loop and before the drive loop). Compiled joint
// records are 384 bytes (96 host-order words); see research/JOINTS.md for the
// row layout. Guest reaction pointers (+12, +28) stay opaque host metadata.
// Nothing here is hardware-verified Xbox arithmetic.
namespace skate3::research {
using JointWords = std::array<std::uint32_t, 96>;

// Vector backend: VMX lanes plus vminfp/vmaxfp (limit projection). The
// reference candidate follows ReXGlue's lowering: software-FTZ lanes, SSE
// min/max (second operand on unordered/equal). Not hardware-verified.
struct JointOps {
    Binary32Ops vector;
    float (*negative_multiply_subtract)(float, float, float); // -(a*b - c)
    std::uint32_t (*vector_min)(std::uint32_t, std::uint32_t);
    std::uint32_t (*vector_max)(std::uint32_t, std::uint32_t);
};
JointOps reference_joint_candidate();
// DIAGNOSTIC ONLY: Rust reference arithmetic (fma(-a,b,c), host min/max).
JointOps rust_policy_joint_candidate();

struct JointTrace {
    VectorWords point_a{}, point_b{}, relative_point{}, relative_angular{};
    VectorWords linear_candidate{}, angular_candidate{};
    VectorWords linear_impulse{}, angular_impulse{}, linear_change{}, angular_change{};
    VectorWords linear_world{}, angular_world{}, torque_a{}, torque_b{};
};
// One joint row. Writes only the accumulators (+32 linear, +48 angular) and
// reaction words +0 (linear) and +32 (angular) of each body, in native order.
JointTrace joint_iteration_candidate(JointWords&, ReactionWords& a, ReactionWords& b, JointOps);

// TU3 candidate Horus drive pass 82AE2E78..82AE30D8. Same 384-byte layout and
// impulse application as joints; candidate = response * old.w + target (+160
// linear, +176 angular), symmetric clamp max(min(c, lim), -lim) with limits in
// the W lanes, and accumulators keep their old W (softness) lane (vsel mask
// 8212BCA0).
using DriveWords = JointWords;
JointTrace drive_iteration_candidate(DriveWords&, ReactionWords& a, ReactionWords& b, JointOps);

struct JointConstraint {
    JointWords words{};
    std::size_t reaction_a{}, reaction_b{};
};
// Exactly ONE joint pass in row order (later rows see earlier writes). The
// caller interleaves contact -> joint -> drive passes per iteration.
void solve_joint_pass(std::span<JointConstraint>, std::span<ReactionWords>, JointOps);
using DriveConstraint = JointConstraint;
void solve_drive_pass(std::span<DriveConstraint>, std::span<ReactionWords>, JointOps);

// HOST performance (research/PERFORMANCE.md): with the reference backend the joint / drive / contact passes run inline SSE
// forms of its lane operations, with FMA3 where the CPU has it (bit-identical; a NaN operand takes the backend's own functions).
// false = always the per-lane backend calls (A / B, tests); SKATE3_SOLVER_FAST=0 starts the game with it off.
void set_reference_fast_path(bool enabled);
bool reference_fast_path_active();
}
