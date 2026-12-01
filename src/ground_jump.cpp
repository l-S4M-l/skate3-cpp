#include "skate3/ground_jump.hpp"
#include "listing_machine.hpp"

namespace skate3::research {
namespace {
using listing::compare_signed; using listing::compare_unsigned; using listing::rotate_mask; using listing::record_cr6;
using listing::ldv; using listing::ldw; using listing::lvlx; using listing::stv; using listing::stw; using listing::stb;
using listing::zero_line; using listing::V;

void run_82D93618(listing::Machine& m, const GroundJumpInputs& in, GroundJumpWords& out) {
    auto& v = m.v; auto& r = m.r; auto& f = m.f;
#include "ground_jump_82D93618.inc"
}
void copy_bytes(std::array<std::uint32_t, 425>& to, unsigned to_byte, const PhysicsJumpLayout& from, unsigned from_byte, unsigned bytes) {
    for (unsigned i = 0; i < bytes / 4; ++i) to.at(to_byte / 4 + i) = from.at(from_byte / 4 + i);
}
} // namespace

GroundJumpWords ground_jump_candidate(const GroundJumpInputs& in, JointBuildOps ops) {
    const auto& x = ops.feature;
    if (!x.vector.add || !x.vector.multiply || !x.vector.fused_multiply_add || !x.negative_multiply_subtract || !x.dot3 ||
        !x.reciprocal_sqrt_estimate || !x.reciprocal_estimate || !x.greater || !x.greater_equal || !x.equal ||
        !x.scalar.add || !x.scalar.multiply || !x.scalar.fused_multiply_add || !x.scalar_divide || !ops.vector_min || !ops.vector_max)
        throw std::invalid_argument("Incomplete ground jump numerical backend");
    listing::Machine m{ops};
    GroundJumpWords out{};
    run_82D93618(m, in, out);
    return out;
}

void place_physics_jump(std::array<std::uint32_t, 425>& s, const PhysicsJumpLayout& j) {
    copy_bytes(s, 1260, j, 0x80, 80);
    copy_bytes(s, 1340, j, 0xD0, 80);
    copy_bytes(s, 1420, j, 420, 4);
    copy_bytes(s, 1424, j, 288, 64);
    copy_bytes(s, 1488, j, 352, 64);
    copy_bytes(s, 1552, j, 456, 4);
    copy_bytes(s, 1556, j, 0, 128);
    copy_bytes(s, 1684, j, 424, 4);
    copy_bytes(s, 1688, j, 428, 4);
    copy_bytes(s, 1692, j, 436, 4);
    copy_bytes(s, 1696, j, 432, 4);
}

void set_board_linear_velocity(std::span<BodyWords> parts, const VectorWords& velocity) {
    for (auto& body : parts) for (unsigned i = 0; i < 3; ++i) body[8 + i] = velocity[i]; // vrlimi keeps +44 (W)
}
}
