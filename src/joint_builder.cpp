#include "skate3/joint_builder.hpp"
#include "listing_machine.hpp"
#include <cmath>

namespace skate3::research {
namespace {
using listing::compare_signed; using listing::compare_unsigned; using listing::rotate_mask; using listing::record_cr6;
using listing::ldv; using listing::ldw; using listing::stv; using listing::stw; using listing::zero_line; using listing::V;

void validate(const JointBuildOps& o) {
    const auto& x = o.feature;
    if (!x.vector.add || !x.vector.multiply || !x.vector.fused_multiply_add || !x.negative_multiply_subtract || !x.dot3 ||
        !x.reciprocal_sqrt_estimate || !x.reciprocal_estimate || !x.greater || !x.greater_equal || !x.equal ||
        !x.scalar.add || !o.vector_min || !o.vector_max)
        throw std::invalid_argument("Incomplete joint build numerical backend");
}

// Rust's f32::min/max (NaN-ignoring), for the diagnostic policy only.
std::uint32_t rust_min(std::uint32_t a, std::uint32_t b) { return listing::w32(std::fmin(listing::f32(a), listing::f32(b))); }
std::uint32_t rust_max(std::uint32_t a, std::uint32_t b) { return listing::w32(std::fmax(listing::f32(a), listing::f32(b))); }

void run_82AE3BC8(listing::Machine& m, const JointBuildInputs& in, JointWords& out) {
    auto& v = m.v; auto& r = m.r; auto& f = m.f;
#include "joint_build_82AE3BC8.inc"
}
} // namespace

JointBuildOps reference_joint_build_candidate() {
    const auto j = reference_joint_candidate();
    return {reference_feature_candidate(), j.vector_min, j.vector_max};
}
JointBuildOps rust_policy_joint_build_candidate() {
    return {rust_policy_feature_candidate(), rust_min, rust_max};
}

JointWords build_joint_row_candidate(const JointBuildInputs& in, JointBuildOps ops) {
    validate(ops);
    listing::Machine m{ops};
    JointWords out{};
    run_82AE3BC8(m, in, out);
    return out;
}
}
