#include "skate3/hook_drive.hpp"
#include "listing_machine.hpp"

namespace skate3::research {
namespace {
using listing::compare_signed; using listing::compare_unsigned; using listing::rotate_mask; using listing::record_cr6;
using listing::ldv; using listing::ldw; using listing::lvlx; using listing::stv; using listing::stw; using listing::stb;
using listing::zero_line; using listing::V;
using BoardBlock = std::array<std::uint32_t, 252>;      // SkateboardBody bytes 0..1007 (hook block only)
using ControllerBlock = std::array<std::uint32_t, 76>;  // controller bytes 0..303 (+290 animated)

void run_82C0D5C0(listing::Machine& m, BoardBlock& board) {
    auto& v = m.v; auto& r = m.r; auto& f = m.f;
#include "hook_angular_soft_82C0D5C0.inc"
}
void run_82C04708(listing::Machine& m, ControllerBlock& controller, BoardBlock& board) {
    auto& v = m.v; auto& r = m.r; auto& f = m.f;
#include "hook_animation_soft_82C04708.inc"
}
void run_82C05658(listing::Machine& m, ControllerBlock& controller, BoardBlock& board) {
    auto& v = m.v; auto& r = m.r; auto& f = m.f;
#include "hook_angular_only_82C05658.inc"
}
void run_82C00940(listing::Machine& m, std::array<std::uint32_t, 16>& frames, const std::array<std::uint32_t, 12>& basis) {
    auto& v = m.v; auto& r = m.r; (void)m.f; // no FPU use
#include "hook_frame_82C00940.inc"
}
void run_82C00AF0(listing::Machine& m, std::array<std::uint32_t, 16>& frames, const std::array<std::uint32_t, 12>& basis) {
    auto& v = m.v; auto& r = m.r; (void)m.f; // no FPU use
#include "hook_frame_82C00AF0.inc"
}
BoardBlock to_board(const HookDrive& h) {
    BoardBlock b{};
    std::copy(h.frames.begin(), h.frames.end(), b.begin() + 896 / 4);
    std::copy(h.dynamics.begin(), h.dynamics.end(), b.begin() + 960 / 4);
    return b;
}
void from_board(HookDrive& h, const BoardBlock& b) {
    std::copy_n(b.begin() + 896 / 4, 16, h.frames.begin());
    std::copy_n(b.begin() + 960 / 4, 8, h.dynamics.begin());
}
ControllerBlock to_controller(const HookDrive& h) { ControllerBlock c{}; stb(c, 290, h.animated ? 1u : 0u); return c; }
bool animated_of(const ControllerBlock& c) { return ((c[290 / 4] >> 8) & 0xFFu) != 0; } // BE byte 2 of word 72
void validate(const JointBuildOps& o) {
    if (!o.feature.vector.multiply || !o.feature.vector.fused_multiply_add || !o.feature.negative_multiply_subtract ||
        !o.feature.reciprocal_sqrt_estimate || !o.feature.equal || !o.feature.vector.add)
        throw std::invalid_argument("Incomplete hook drive numerical backend");
}
} // namespace

void set_hook_child_frame(HookDrive& h, const std::array<std::uint32_t, 12>& rows, JointBuildOps ops) {
    validate(ops); listing::Machine m{ops}; run_82C00940(m, h.frames, rows);
}
void set_hook_parent_frame(HookDrive& h, const std::array<std::uint32_t, 12>& rows, JointBuildOps ops) {
    validate(ops); listing::Machine m{ops};
    // 82C00AF0 addresses the parent quaternion at frames+32 through its r3.
    run_82C00AF0(m, h.frames, rows);
}
HookDrive create_hook_drive(JointBuildOps ops) {
    constexpr std::uint32_t one = 0x3F800000u;
    const std::array<std::uint32_t, 12> identity{one, 0, 0, 0, 0, one, 0, 0, 0, 0, one, 0}; // .rdata 82139A10/20/30
    HookDrive h;
    set_hook_child_frame(h, identity, ops);
    set_hook_parent_frame(h, identity, ops);
    for (unsigned i : {4u, 5u, 6u, 7u, 12u, 13u, 14u, 15u}) h.frames[i] = 0; // +912 / +944 vspltisw 0
    h.dynamics = {0, 0, 0, 2, 0, 0, 0, 2};                                     // 82C0D3F0..82C0D438
    h.animated = false;
    return h;
}
void hook_enable_angular_soft(HookDrive& h, JointBuildOps ops) {
    validate(ops); listing::Machine m{ops}; auto b = to_board(h); run_82C0D5C0(m, b); from_board(h, b);
}
void hook_enable_animation_soft(HookDrive& h, JointBuildOps ops) {
    validate(ops); listing::Machine m{ops}; auto b = to_board(h); auto c = to_controller(h);
    run_82C04708(m, c, b); from_board(h, b); h.animated = animated_of(c);
}
void hook_enable_angular_only(HookDrive& h, JointBuildOps ops) {
    validate(ops); listing::Machine m{ops}; auto b = to_board(h); auto c = to_controller(h);
    run_82C05658(m, c, b); from_board(h, b); h.animated = animated_of(c);
}
void hook_disable_animation(HookDrive& h) {
    h.animated = false;
    h.dynamics = {0, 0, 0, 2, 0, 0, 0, 2};
}
}
