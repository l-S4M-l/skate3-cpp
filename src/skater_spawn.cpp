#include "skate3/skater_spawn.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/rotation_probe.hpp"
#include "listing_machine.hpp"
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace skate3::research {
namespace {
using listing::compare_signed; using listing::compare_unsigned; using listing::rotate_mask; using listing::record_cr6;
using listing::ldv; using listing::ldw; using listing::lvlx; using listing::stv; using listing::stw; using listing::stb;
using listing::V;
using PartBlock = std::array<std::uint32_t, 24>; // Part bytes 0..95

void run_82BD4318(listing::Machine& m, PartBlock& part, const PoseWords& requested, const PoseWords& local, BodyWords& body,
                  const InertiaWords& inertia) {
    auto& v = m.v; auto& r = m.r; (void)m.f; // no FPU use
#include "part_set_transform_82BD4318.inc"
}
listing::Machine machine(const SkaterSpawnOps& ops) {
    const auto& o = ops.vector.feature;
    if (!o.vector.multiply || !o.vector.fused_multiply_add || !o.vector.add || !o.negative_multiply_subtract || !o.dot3 ||
        !o.reciprocal_sqrt_estimate || !o.equal || !o.greater || !ops.dot4)
        throw std::invalid_argument("Incomplete skater spawn numerical backend");
    listing::Machine m{ops.vector};
    m.dot4_policy = ops.dot4;
    return m;
}
V row(const PoseWords& p, unsigned k) { return {p[4 * k], p[4 * k + 1], p[4 * k + 2], p[4 * k + 3]}; }
void set_row(PoseWords& p, unsigned k, const V& x) { std::copy(x.begin(), x.end(), p.begin() + 4 * k); }
// Row-vector affine product with the native FMA order (82BD98D8..9970,
// 82BD9A48..9AC4, 82BD9B90..9BF8): out_r = ((L_r.x*R0 + L_r.y*R1) + L_r.z*R2),
// translation starts from R3.
PoseWords multiply(const listing::Machine& m, const PoseWords& l, const PoseWords& r) {
    PoseWords out{};
    const V r0 = row(r, 0), r1 = row(r, 1), r2 = row(r, 2), r3 = row(r, 3);
    for (unsigned k = 0; k < 4; ++k) {
        const V a = row(l, k);
        const V x = k < 3 ? m.mul(m.spltw(a, 0), r0) : m.madd(m.spltw(a, 0), r0, r3);
        set_row(out, k, m.madd(m.spltw(a, 2), r2, m.madd(m.spltw(a, 1), r1, x)));
    }
    return out;
}
// Rigid inverse by merges and 0 - translation (82BD99E8..9A84, 82BD9AD4..9B34).
PoseWords inverse(const listing::Machine& m, const PoseWords& p) {
    const V zero = m.spltisw(0), r0 = row(p, 0), r1 = row(p, 1), r2 = row(p, 2);
    const V lo02 = m.mrglw(r0, r2), lo1 = m.mrglw(r1, zero), hi02 = m.mrghw(r0, r2), hi1 = m.mrghw(r1, zero);
    const V x = m.mrghw(hi02, hi1), y = m.mrglw(hi02, hi1), z = m.mrghw(lo02, lo1);
    const V neg = m.sub(zero, row(p, 3));
    PoseWords out{};
    set_row(out, 0, x); set_row(out, 1, y); set_row(out, 2, z);
    set_row(out, 3, m.madd(m.spltw(neg, 0), x, m.madd(m.spltw(neg, 1), y, m.mul(m.spltw(neg, 2), z))));
    return out;
}
std::uint32_t rust_dot4(const VectorWords& a, const VectorWords& b) {
    const auto f = [](std::uint32_t w) { return std::bit_cast<float>(w); };
    float sum = f(a[0]) * f(b[0]);
    for (unsigned i = 1; i < 4; ++i) sum = sum + f(a[i]) * f(b[i]);
    return std::bit_cast<std::uint32_t>(sum);
}
} // namespace

SkaterSpawnOps reference_skater_spawn_candidate() { return {reference_joint_build_candidate(), reference_rotation_candidate().dot4}; }
SkaterSpawnOps rust_policy_skater_spawn_candidate() { return {rust_policy_joint_build_candidate(), rust_dot4}; }

SkaterRigPose SkaterRigPose::read(const std::filesystem::path& path) {
    skate3::io::ifstream in(path);
    std::string line;
    if (!std::getline(in, line) || line != "S3RIG01") throw std::runtime_error("Bad skater rig header");
    if (!std::getline(in, line) || line != "REFERENCE RIG_TPOSE") throw std::runtime_error("Skater rig must be RIG_TPOSE");
    SkaterRigPose p;
    if (!std::getline(in, line) || line.rfind("SOURCE ", 0) != 0) throw std::runtime_error("Skater rig needs a SOURCE line");
    p.source_sha256 = line.substr(7);
    std::array<bool, 24> seen{};
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string kind, name; unsigned part{}, index{};
        if (!(s >> kind >> part >> name >> index) || kind != "PART" || part >= 24 || seen[part]) throw std::runtime_error("Bad skater rig line");
        for (auto& w : p.parts[part]) { std::string h; if (!(s >> h)) throw std::runtime_error("Short skater rig line"); w = static_cast<std::uint32_t>(std::stoul(h, nullptr, 16)); }
        std::string extra; if (s >> extra) throw std::runtime_error("Trailing skater rig field");
        seen[part] = true;
    }
    for (bool b : seen) if (!b) throw std::runtime_error("Skater rig is missing a part");
    return p;
}

PoseWords physics_bone_frame(const PhysicsBoneRecord& bone, const SkaterSpawnOps& ops) {
    const auto m = machine(ops);
    const V q{bone.words[12], bone.words[13], bone.words[14], bone.words[15]};
    const V half = m.csxwfp(m.spltisw(1), 1);
    const V s = m.mul(V{0x3fb504f3, 0x3fb504f3, 0x3fb504f3, 0x3fb504f3}, q); // 82139A00
    const V products = m.mul(s, m.permwi(s, 96)), w_products = m.mul(m.spltw(s, 3), m.permwi(s, 132));
    const V d0 = m.nmsub(s, s, half), d = m.add(d0, m.permwi(d0, 96));
    const V p = m.add(products, w_products), n = m.sub(products, w_products);
    return {d[1], p[0], n[2], d[0],  // 82BD6E70/7C (mask 822FB8A0 + vrlimi), +3072
            n[0], d[2], p[1], n[0],  // 82BD6E6C/78 (822FB8B0), +3088
            p[2], n[1], d[0], p[0],  // 82BD6E68/74 (822FB8C0), +3104
            bone.words[16], bone.words[17], bone.words[18], bone.words[19]}; // record +64 -> +3120
}

PoseWords part_frame(const PoseWords& physics, const PoseWords& animation, const SkaterSpawnOps& ops) {
    const auto m = machine(ops);
    const PoseWords product = multiply(m, physics, animation);
    PoseWords out{};
    m.part_basis(out, 0, product, 0);
    return out;
}

void set_part_transform(SkaterPart& p, const PoseWords& requested, const SkaterSpawnOps& ops) {
    auto m = machine(ops);
    PartBlock part{};
    std::copy(p.requested.begin(), p.requested.end(), part.begin());
    run_82BD4318(m, part, requested, p.local_mass_frame, p.body, p.inertia);
    std::copy_n(part.begin(), 16, p.requested.begin());
}

SkaterSpawn spawn_skater(const SkaterProfile& profile, const SkaterBody& body, const SkaterRigPose& rig, const PoseWords& spawn,
                         const SimulationWords& simulation, const SkaterSpawnOps& ops) {
    const auto m = machine(ops);
    SkaterSpawn result;
    std::array<PoseWords, 24> frames{};
    for (unsigned i = 0; i < 24; ++i) frames[i] = part_frame(physics_bone_frame(profile.bones[i], ops), rig.parts[i], ops);
    result.animation_to_world = multiply(m, inverse(m, frames[0]), spawn);
    result.world_to_animation = inverse(m, result.animation_to_world);
    constexpr std::uint32_t one = 0x3f800000;
    for (unsigned i = 0; i < 26; ++i) {
        auto& part = result.parts[i];
        part.local_mass_frame = {one, 0, 0, 0, 0, one, 0, 0, 0, 0, one, 0, 0, 0, 0, 0};
        part.inertia = body.parts[i].inertia;
        part.body.fill(0); // HOST fresh body (DeckLab convention)
        part.body[7] = i; part.body[35] = 4;
        std::copy_n(simulation.begin() + 36, 4, part.body.begin() + 36);
        set_part_transform(part, i < 24 ? multiply(m, frames[i], result.animation_to_world) : spawn, ops);
        if (i >= 24) { // 82BD9C74..9CD0: velocities cleared, +144 from the simulation record
            for (unsigned k = 0; k < 3; ++k) {
                part.body[8 + k] = part.body[12 + k] = part.body[40 + k] = 0;
                part.body[36 + k] = simulation[36 + k];
            }
        }
    }
    return result;
}
}
