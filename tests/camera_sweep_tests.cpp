// Camera fat-line triangle query vs the unchanged Rust triangle_segment on seeded random cases.
// Usage: skate3_camera_sweep_tests SWEEP_RUST.txt
#include "skate3/camera_sweep.hpp"
#include <bit>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using namespace skate3;
using namespace skate3::research;
// ==== water ==== the camera positioner's surface mask {0, 0, 0, 0x1000} (research/WATER.md): a water sheet (type 12) over a type-1
// floor; the masked line passes the water and stops on the floor, the plain query (drop predictor, avoidance) stops on the water.
int water_mask_check() {
    const auto tri = [](float y, std::uint16_t surface) { Triangle t; t.points = {Vec3{-5, y, -5}, Vec3{-5, y, 5}, Vec3{5, y, -5}}; t.surface = surface; t.has_surface = true; return t; };
    CollisionAsset asset;
    asset.triangles = {tri(0.f, static_cast<std::uint16_t>((12u << 7) | 0x37u)), tri(-1.f, static_cast<std::uint16_t>((1u << 7) | 0x04u))};
    const CollisionWorld world(std::move(asset));
    const auto plain = fat_line_query(world, {-1, 2, -1}, {-1, -3, -1}, 0.1f);
    const auto masked = fat_line_query(world, {-1, 2, -1}, {-1, -3, -1}, 0.1f, &kCameraPositionerSurfaceMask);
    int fail = 0;
    if (!plain || plain->triangle != 0) { std::puts("water mask: the plain query must stop on the water"); ++fail; }
    if (!masked || masked->triangle != 1) { std::puts("water mask: the camera positioner query must pass the water"); ++fail; }
    for (std::uint32_t type = 0; type < 32; ++type)
        if (line_surface_masked(kCameraPositionerSurfaceMask, static_cast<std::uint16_t>((type << 7) | 0x04u)) != (type == 12u)) { std::printf("water mask: type %u\n", type); ++fail; }
    std::printf("camera water mask: %s\n", fail ? "FAILED" : "ok");
    return fail;
}

int main(int argc, char** argv) {
    if (water_mask_check() != 0) return 1;
    if (argc < 2) { std::puts("need SWEEP_RUST.txt for the Rust comparison"); return 0; }
    std::ifstream in(argv[1]);
    std::string line;
    std::size_t cases = 0, hit_cases = 0, flag_mismatch = 0, value_mismatch = 0;
    double max_fraction = 0, max_position = 0, max_normal = 0;
    const auto f = [](const std::string& h) { return std::bit_cast<float>(static_cast<std::uint32_t>(std::stoul(h, nullptr, 16))); };
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string flag, frac, bar, w[3 + 3 + 3 + 3 + 3 + 3 + 3 + 3 + 3 + 3 + 3 + 3], radius;
        s >> flag >> frac;
        std::string pos[3], nrm[3];
        for (auto& x : pos) s >> x;
        for (auto& x : nrm) s >> x;
        s >> bar;
        std::string tri[9], st[3], dir[3];
        for (auto& x : tri) s >> x;
        for (auto& x : st) s >> x;
        for (auto& x : dir) s >> x;
        s >> radius;
        const auto v = [&](const std::string* p) { return Vec3{f(p[0]), f(p[1]), f(p[2])}; };
        const std::array<Vec3, 3> verts{v(tri), v(tri + 3), v(tri + 6)};
        FatLineHit hit;
        const bool got = triangle_segment(hit, v(st), v(dir), verts, f(radius), 0.f);
        ++cases;
        const bool want = flag == "1";
        if (got != want) { ++flag_mismatch; continue; }
        if (!want) continue;
        ++hit_cases;
        const double df = std::fabs(hit.fraction - f(frac));
        const Vec3 wp = v(pos), wn = v(nrm);
        const double dp = std::sqrt(std::pow(hit.position.x - wp.x, 2) + std::pow(hit.position.y - wp.y, 2) + std::pow(hit.position.z - wp.z, 2));
        const double dn = std::sqrt(std::pow(hit.normal.x - wn.x, 2) + std::pow(hit.normal.y - wn.y, 2) + std::pow(hit.normal.z - wn.z, 2));
        max_fraction = std::max(max_fraction, df); max_position = std::max(max_position, dp); max_normal = std::max(max_normal, dn);
        if (df > 2e-3 || dp > 2e-3 || dn > 2e-3) ++value_mismatch;
    }
    std::printf("CAMERA_SWEEP cases=%zu hits=%zu flag_mismatch=%zu value_mismatch=%zu max_fraction_err=%.2e max_position_err=%.2e max_normal_err=%.2e\n", cases, hit_cases, flag_mismatch, value_mismatch, max_fraction, max_position, max_normal);
    return (flag_mismatch || value_mismatch || !hit_cases) ? 1 : 0;
}
