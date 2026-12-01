// board_world::split_query_runs (HOST, frame rate, dmo-frame-drops 2026-11-17): the query meshes of a world copy whose appended
// DMO / park triangles keep their models' local ids are cut into compact runs. The order of the triangles is kept, so every query must
// return exactly what it returned over the merged meshes: the toolkit's line candidates and the ground geometry search's line hits
// (SceneService::query_lines, 82C20BF0's batch). Data-free: a synthetic static grid plus copies of one box model scattered over 400 m.
#include "offboard_contacts.hpp"
#include <cstdio>
#include <random>
#include <vector>

namespace bw = skate3::viewer::reference::offboard::board_world;
namespace gq = skate3::viewer::reference::offboard::ground_query;
namespace gqs = skate3::viewer::reference::offboard::ground_query_scene;
using skate3::Triangle;
using skate3::Vec3;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what); }
}
Triangle tri(Vec3 a, Vec3 b, Vec3 c, std::uint32_t mesh, std::uint32_t cluster, std::uint16_t surface) {
    Triangle t;
    t.points = {a, b, c};
    t.mesh = mesh; t.cluster = cluster; t.surface = surface; t.has_surface = true;
    return t;
}
// A 1 m box (12 triangles), model ids mesh 0 / cluster 0 like a decoded DMO ClusteredMesh, at `o` with height h.
void add_box(std::vector<Triangle>& out, Vec3 o, float w, float h, float d, std::uint16_t surface) {
    const Vec3 p[8]{{o.x, o.y, o.z}, {o.x + w, o.y, o.z}, {o.x + w, o.y, o.z + d}, {o.x, o.y, o.z + d},
                    {o.x, o.y + h, o.z}, {o.x + w, o.y + h, o.z}, {o.x + w, o.y + h, o.z + d}, {o.x, o.y + h, o.z + d}};
    const int f[12][3]{{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    for (const auto& q : f) out.push_back(tri(p[q[0]], p[q[1]], p[q[2]], 0, 0, surface));
}

// HOST performance (research/PERFORMANCE.md): the parallel build (chunked per-triangle tables, the triangle hierarchy's top halves
// on their own threads) must build exactly the serial build's world: every table, both hierarchies and their orders.
void parallel_build_identical() {
    skate3::CollisionAsset big;
    big.name = "parallel";
    std::mt19937 rng(77);
    std::uniform_real_distribution<float> where(-900.f, 900.f), lift(-5.f, 40.f), size(0.05f, 6.f);
    for (int k = 0; k < 300000; ++k) {
        const Vec3 o{where(rng), lift(rng), where(rng)};
        const Vec3 b{o.x + size(rng), o.y + size(rng) - 3.f, o.z + size(rng)}, c{o.x - size(rng), o.y + size(rng), o.z + size(rng)};
        // runs of 1..40 triangles per (mesh, cluster); every 997th a degenerate one (left out and counted)
        const auto cluster = static_cast<std::uint32_t>(k / (1 + k % 40));
        if (k % 997 == 0) big.triangles.push_back(tri(o, o, o, 0, cluster, 3));
        else big.triangles.push_back(tri(o, b, c, 0, cluster, static_cast<std::uint16_t>(1 + k % 7)));
    }
    std::size_t invalid_parallel = 0, invalid_serial = 0;
    bw::BoardWorld::set_parallel_build(true);
    const bw::BoardWorld parallel = bw::retail_collision_world(big, &invalid_parallel);
    bw::BoardWorld::set_parallel_build(false);
    const bw::BoardWorld serial = bw::retail_collision_world(big, &invalid_serial);
    bw::BoardWorld::set_parallel_build(true);
    check(invalid_parallel == invalid_serial && invalid_serial > 0, "parallel build: the same invalid triangles left out");
    check(parallel.triangles().size() == serial.triangles().size(), "parallel build: the same triangle count");
    check(parallel.structure_fingerprint() == serial.structure_fingerprint(), "parallel build: identical tables and hierarchies");
    std::uniform_real_distribution<float> probe(-950.f, 950.f), len(-30.f, 30.f);
    for (int q = 0; q < 2000; ++q) {
        const skate3::viewer::reference::offboard::Vector3 a{probe(rng), probe(rng) * 0.05f, probe(rng)};
        const skate3::viewer::reference::offboard::Vector3 e{a.x + len(rng), a.y + len(rng), a.z + len(rng)};
        if (parallel.line_candidates(a, e, 0.3f) != serial.line_candidates(a, e, 0.3f)) { check(false, "parallel build: line candidates"); break; }
    }
    std::printf("parallel build: %zu triangles (%zu left out), fingerprint %016llx\n", parallel.triangles().size(), invalid_parallel,
                static_cast<unsigned long long>(parallel.structure_fingerprint()));
}
} // namespace

int main() {
    parallel_build_identical();
    skate3::CollisionAsset asset;
    asset.name = "split";
    // the static part: a 400 x 400 m ground of 10 m cells, one retail-like cluster per 4 x 4 cells
    for (int x = 0; x < 40; ++x)
        for (int z = 0; z < 40; ++z) {
            const float x0 = -200.f + 10.f * x, z0 = -200.f + 10.f * z;
            const std::uint32_t cluster = static_cast<std::uint32_t>((x / 4) * 10 + z / 4);
            asset.triangles.push_back(tri({x0, 0.f, z0}, {x0, 0.f, z0 + 10.f}, {x0 + 10.f, 0.f, z0}, 0, cluster, 1));
            asset.triangles.push_back(tri({x0 + 10.f, 0.f, z0}, {x0, 0.f, z0 + 10.f}, {x0 + 10.f, 0.f, z0 + 10.f}, 0, cluster, 1));
        }
    const std::size_t static_count = asset.triangles.size();
    // the appended part: 300 boxes of a few sizes scattered over the map (DMO instances, all mesh 0 / cluster 0), then a 30 m long
    // strip of 600 triangles (a fused park: one mesh 0 / cluster 0)
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> where(-190.f, 190.f), size(0.4f, 3.f);
    for (int k = 0; k < 300; ++k) add_box(asset.triangles, {where(rng), 0.f, where(rng)}, size(rng), size(rng), size(rng) * 3.f, static_cast<std::uint16_t>(2 + k % 5));
    for (int k = 0; k < 300; ++k) {
        const float x0 = 20.f + 0.1f * k;
        asset.triangles.push_back(tri({x0, 0.5f, 20.f}, {x0, 0.5f, 22.f}, {x0 + 0.1f, 0.6f, 20.f}, 0, 0, 9));
        asset.triangles.push_back(tri({x0 + 0.1f, 0.6f, 20.f}, {x0, 0.5f, 22.f}, {x0 + 0.1f, 0.6f, 22.f}, 0, 0, 9));
    }
    const bw::BoardWorld merged = bw::retail_collision_world(asset);
    skate3::CollisionAsset split_asset = asset;
    bw::split_query_runs(split_asset.triangles, static_count, 64, 8.f);
    const bw::BoardWorld split = bw::retail_collision_world(split_asset);
    std::printf("query meshes: merged %zu, split %zu (static %zu triangles, appended %zu)\n", merged.query_metadata().meshes.size(),
                split.query_metadata().meshes.size(), static_count, asset.triangles.size() - static_count);
    check(split.triangles().size() == merged.triangles().size(), "same triangle count");
    check(split.query_metadata().meshes.size() > merged.query_metadata().meshes.size() + 300, "the appended part is split per instance");
    for (std::size_t i = 0; i < static_count; ++i)
        check(split_asset.triangles[i].mesh == asset.triangles[i].mesh && split_asset.triangles[i].cluster == asset.triangles[i].cluster,
              "static triangles untouched");
    std::size_t largest = 0;
    for (const auto& m : split.query_metadata().meshes)
        if (m.triangle_range.start >= static_count) {
            largest = std::max(largest, m.triangle_range.end - m.triangle_range.start);
            const auto& b = m.local_bounds;
            check(b.max.x - b.min.x <= 8.f + 3.f && b.max.z - b.min.z <= 9.f + 3.f, "appended runs are compact (extent cap; one triangle may exceed it)");
        }
    check(largest <= 64, "appended runs hold at most 64 triangles");

    // the same queries over both worlds
    std::uniform_real_distribution<float> along(-1.f, 1.f), radius(0.f, 0.3f), height(0.05f, 2.5f);
    std::size_t hits = 0, candidates = 0;
    for (int q = 0; q < 1500; ++q) {
        // half near the boxes / strip, half anywhere
        const Vec3 c = q % 2 ? Vec3{where(rng), height(rng), where(rng)}
                             : [&] { const auto& t = asset.triangles[static_count + static_cast<std::size_t>(rng() % (asset.triangles.size() - static_count))];
                                     return Vec3{t.points[0].x + along(rng), height(rng), t.points[0].z + along(rng)}; }();
        const skate3::viewer::reference::offboard::Vector3 start{c.x, c.y + 1.f, c.z}, end{c.x + along(rng) * 2.f, c.y - 2.f, c.z + along(rng) * 2.f};
        const float r = radius(rng);
        const auto a = merged.line_candidates(start, end, r), b = split.line_candidates(start, end, r);
        check(a == b, "line_candidates identical");
        candidates += a.size();
        gq::GroundQueryPacket packet;
        packet.context.matching_id_2952 = -1;
        for (std::size_t l = 0; l < packet.lines.size(); ++l) {
            const float s = static_cast<float>(l) * 0.15f;
            packet.lines[l] = gq::Line{{start.x + s, start.y, start.z - s}, {end.x + s, end.y, end.z - s}, r};
        }
        const auto ha = gqs::SceneService{&merged}.query_lines(packet), hb = gqs::SceneService{&split}.query_lines(packet);
        for (std::size_t l = 0; l < ha.size(); ++l) {
            check(ha[l].has_value() == hb[l].has_value(), "query_lines hit / miss identical");
            if (ha[l] && hb[l]) {
                ++hits;
                check(ha[l]->fraction == hb[l]->fraction && ha[l]->packed_surface == hb[l]->packed_surface && ha[l]->position.x == hb[l]->position.x &&
                          ha[l]->position.y == hb[l]->position.y && ha[l]->position.z == hb[l]->position.z && ha[l]->face_normal.y == hb[l]->face_normal.y,
                      "query_lines hits identical");
            }
        }
    }
    std::printf("1500 queries: %zu line candidates, %zu line hits compared\n", candidates, hits);
    check(hits > 1000, "the queries hit something");
    if (failures) { std::printf("board_world_split: %d failures\n", failures); return 1; }
    std::printf("board_world_split: ok\n");
    return 0;
}
