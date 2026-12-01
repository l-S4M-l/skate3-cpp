#include "skate3/joint_builder.hpp"
#include "listing_machine.hpp"

namespace skate3::research {
namespace {
using listing::compare_signed; using listing::compare_unsigned; using listing::rotate_mask; using listing::record_cr6;
using listing::ldv; using listing::ldw; using listing::lvlx; using listing::stv; using listing::stw; using listing::zero_line; using listing::V;

void run_82AE1AE8(listing::Machine& m, const DriveBuildInputs& in, DriveWords& out) {
    auto& v = m.v; auto& r = m.r; auto& f = m.f;
#include "drive_build_82AE1AE8.inc"
}
} // namespace

DriveWords build_drive_row_candidate(const DriveBuildInputs& in, JointBuildOps ops) {
    if (!ops.feature.vector.add || !ops.feature.vector.multiply || !ops.feature.vector.fused_multiply_add ||
        !ops.feature.negative_multiply_subtract || !ops.feature.dot3 || !ops.feature.reciprocal_sqrt_estimate ||
        !ops.feature.reciprocal_estimate || !ops.feature.greater || !ops.feature.greater_equal || !ops.feature.equal ||
        !ops.feature.scalar.add || !ops.vector_min || !ops.vector_max)
        throw std::invalid_argument("Incomplete drive build numerical backend");
    listing::Machine m{ops};
    DriveWords out{};
    run_82AE1AE8(m, in, out);
    return out;
}
}
