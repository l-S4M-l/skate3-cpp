#include "skate3/render/visibility.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <execution>

namespace skate3::render {

ViewFrustum view_frustum(const Mat4& m, Vec3 camera_position) {
    // Row r of the column-major matrix: (m[r], m[4 + r], m[8 + r], m[12 + r]); clip = M p.
    const auto row = [&](int r) { return std::array<float, 4>{m[r], m[4 + r], m[8 + r], m[12 + r]}; };
    const auto r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    ViewFrustum f;
    for (int k = 0; k < 4; ++k) {
        f.planes[0][k] = r3[k] + r0[k];
        f.planes[1][k] = r3[k] - r0[k];
        f.planes[2][k] = r3[k] - r1[k];
        f.planes[3][k] = r3[k] + r1[k];
        f.planes[4][k] = r3[k] - r2[k];
        f.planes[5][k] = r2[k];
    }
    for (auto& p : f.planes) {
        const float length = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        if (!(length > 1e-20f)) { p = {0.f, 0.f, 0.f, 1.f}; continue; }
        for (float& v : p) v /= length;
    }
    f.position = camera_position;
    f.direction = {f.planes[4][0], f.planes[4][1], f.planes[4][2]};
    return f;
}

bool box_in_frustum(const ViewFrustum& f, Vec3 lo, Vec3 hi, float guard) {
    const Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const Vec3 e{hi.x - c.x, hi.y - c.y, hi.z - c.z};
    for (const auto& p : f.planes) {
        const float d = p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] + std::abs(p[0]) * e.x + std::abs(p[1]) * e.y + std::abs(p[2]) * e.z;
        if (d < -guard) return false;
    }
    return true;
}

bool island_area_visible(const ViewFrustum& f, const DetailCullParams& params, Vec3 lo, Vec3 hi, const std::array<float, 4>& area) {
    const auto& n = f.planes[4];
    const float x = n[0] >= 0.f ? lo.x : hi.x, y = n[1] >= 0.f ? lo.y : hi.y, z = n[2] >= 0.f ? lo.z : hi.z;
    const float d = std::max(n[0] * x + n[1] * y + n[2] * z + n[3], 1.f);
    if (!(d >= params.min_dist)) return true;
    const float projected = area[0] * std::abs(f.direction.x) + area[1] * std::abs(f.direction.y) + area[2] * std::abs(f.direction.z);
    return projected * params.optimal_dist / (d * d) >= params.min_area;
}

namespace {
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 unit(Vec3 a) { const float l = std::sqrt(dot3(a, a)); return l > 0.f ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{}; }
std::array<float, 4> plane_through(Vec3 n, Vec3 p) { return {n.x, n.y, n.z, -dot3(n, p)}; }
} // namespace

void select_anti_frustums(std::span<const CurtainQuad> quads, const ViewFrustum& f, float radius, std::vector<AntiFrustum>& out,
                          std::span<const std::uint8_t> drawn) {
    out.clear();
    if (!(radius > 0.f)) return;
    const Vec3 eye = f.position;
    struct Candidate { float distance; std::size_t quad; };
    std::vector<Candidate> near;
    for (std::size_t i = 0; i < quads.size() && out.size() < 32;) {
        // One tree: the quads of one stream asset (consecutive in the sidecar).
        std::size_t end = i;
        near.clear();
        for (; end < quads.size() && quads[end].tree == quads[i].tree; ++end) {
            const std::uint16_t s = quads[end].residency;
            if (!drawn.empty() && s && (s >= drawn.size() || !drawn[s])) continue; // its asset is not resident
            const auto& q = quads[end].v;
            const Vec3 centre{(q[0].x + q[2].x) * 0.5f, (q[0].y + q[2].y) * 0.5f, (q[0].z + q[2].z) * 0.5f};
            const Vec3 d = sub(centre, eye);
            const float distance = std::sqrt(dot3(d, d));
            if (distance <= radius) near.push_back({distance, end});
        }
        std::stable_sort(near.begin(), near.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
        if (near.size() > 32) near.resize(32);
        for (const Candidate& c : near) {
            if (out.size() >= 32) break;
            const auto& q = quads[c.quad].v;
            // Frustum::TestQuad: dropped only when all four vertices are outside one plane.
            bool outside = false;
            for (const auto& p : f.planes) {
                bool all = true;
                for (const Vec3& v : q) all = all && p[0] * v.x + p[1] * v.y + p[2] * v.z + p[3] < 0.f;
                if (all) { outside = true; break; }
            }
            if (outside) continue;
            const Vec3 n0 = unit(cross3(sub(q[2], q[1]), sub(q[1], q[0])));
            const float s = dot3(sub(q[3], eye), n0) >= 0.f ? -1.f : 1.f;
            AntiFrustum a;
            for (int k = 0; k < 4; ++k) {
                const Vec3 e = sub(q[(k + 1) % 4], q[k]);
                const Vec3 n = unit(cross3(e, sub(q[k], eye)));
                a.planes[k] = plane_through({s * n.x, s * n.y, s * n.z}, q[k]);
            }
            a.planes[4] = plane_through({s * n0.x, s * n0.y, s * n0.z}, q[0]);
            out.push_back(a);
        }
        i = end;
    }
}

bool box_behind_anti_frustum(const AntiFrustum& a, Vec3 lo, Vec3 hi) {
    const Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const Vec3 e{hi.x - c.x, hi.y - c.y, hi.z - c.z};
    // The quad plane (index 4) first: most boxes lie in front of it. Same result in any order (all five must hold).
    for (const int k : {4, 0, 1, 2, 3}) {
        const auto& p = a.planes[static_cast<std::size_t>(k)];
        if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] + std::abs(p[0]) * e.x + std::abs(p[1]) * e.y + std::abs(p[2]) * e.z > 0.f) return false;
    }
    return true;
}


std::vector<ClusterGroup> group_clusters(std::span<DrawCluster> clusters) {
    const auto centre_extent = [](Vec3 lo, Vec3 hi, Vec3& c, Vec3& e) {
        c = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        e = {hi.x - c.x, hi.y - c.y, hi.z - c.z};
    };
    std::vector<ClusterGroup> out;
    for (std::uint32_t i = 0; i < clusters.size(); ++i) {
        DrawCluster& c = clusters[i];
        centre_extent(c.minimum, c.maximum, c.centre, c.extent);
        if (!out.empty() && c.group != DrawCluster::no_group && clusters[out.back().first].group == c.group) {
            ClusterGroup& g = out.back();
            ++g.count;
            if (g.residency != c.residency) g.residency = ClusterGroup::mixed_residency;
            g.minimum = {std::min(g.minimum.x, c.minimum.x), std::min(g.minimum.y, c.minimum.y), std::min(g.minimum.z, c.minimum.z)};
            g.maximum = {std::max(g.maximum.x, c.maximum.x), std::max(g.maximum.y, c.maximum.y), std::max(g.maximum.z, c.maximum.z)};
        } else {
            out.push_back({i, 1, c.minimum, c.maximum});
            out.back().residency = c.residency;
        }
    }
    for (ClusterGroup& g : out) centre_extent(g.minimum, g.maximum, g.centre, g.extent);
    return out;
}

namespace {
// A plane with its normal's absolute values, for the centre / extent box tests (same arithmetic as box_in_frustum /
// box_behind_anti_frustum, without recomputing |n| and the box centre per test).
struct FastPlane { float a, b, c, d, aa, ab, ac; };
FastPlane fast(const std::array<float, 4>& p) { return {p[0], p[1], p[2], p[3], std::abs(p[0]), std::abs(p[1]), std::abs(p[2])}; }
float centre_distance(const FastPlane& p, Vec3 c) { return p.a * c.x + p.b * c.y + p.c * c.z + p.d; }
float radius(const FastPlane& p, Vec3 e) { return p.aa * e.x + p.ab * e.y + p.ac * e.z; }
// -1 wholly outside one plane (beyond the guard), 1 wholly inside every plane, 0 in between.
int classify_box(const std::array<FastPlane, 6>& planes, Vec3 c, Vec3 e, float guard) {
    bool inside = true;
    for (const auto& p : planes) {
        const float d = centre_distance(p, c), r = radius(p, e);
        if (d + r < -guard) return -1;
        if (d - r < 0.f) inside = false;
    }
    return inside ? 1 : 0;
}
bool in_frustum(const std::array<FastPlane, 6>& planes, Vec3 c, Vec3 e, float guard) {
    for (const auto& p : planes)
        if (centre_distance(p, c) + radius(p, e) < -guard) return false;
    return true;
}
// The anti-frustum planes in test order: the quad plane (index 4) first, most boxes lie in front of it.
using FastAnti = std::array<FastPlane, 5>;
FastAnti fast(const AntiFrustum& a) { return {fast(a.planes[4]), fast(a.planes[0]), fast(a.planes[1]), fast(a.planes[2]), fast(a.planes[3])}; }
bool behind(const FastAnti& a, Vec3 c, Vec3 e) {
    for (const auto& p : a)
        if (centre_distance(p, c) + radius(p, e) > 0.f) return false;
    return true;
}
bool outside(const FastAnti& a, Vec3 c, Vec3 e) {
    for (const auto& p : a)
        if (centre_distance(p, c) - radius(p, e) > 0.f) return true;
    return false;
}
} // namespace

namespace {
// The groups [group_begin, group_end) into `out` (cleared first). cull_clusters runs it once over every group, or over fixed
// contiguous group chunks in parallel and joins them in order (cull_join): the same ranges and counts either way.
void cull_group_range(std::span<const DrawCluster> clusters, std::span<const ClusterGroup> all_groups, std::size_t group_begin, std::size_t group_end,
                      const ViewFrustum& f, const ClusterCullOptions& o, CulledRanges& out) {
    const auto groups = all_groups.subspan(group_begin, group_end - group_begin);
    out.ranges.clear();
    out.visible_clusters = out.area_culled = out.curtain_culled = out.triangles = out.residency_hidden = 0;
    // A cluster of a set that is not drawn this frame (its cells are not resident, or it is a proxy whose cell is): not in the scene.
    const auto hidden = [&](std::uint16_t s) { return !o.resident.empty() && s && (s >= o.resident.size() || !o.resident[s]); };
    std::array<FastPlane, 6> planes{};
    for (std::size_t k = 0; k < 6; ++k) planes[k] = fast(f.planes[k]);
    std::array<FastAnti, 32> anti{};
    const std::size_t anti_count = std::min<std::size_t>(o.anti_frustums.size(), anti.size());
    for (std::size_t k = 0; k < anti_count; ++k) anti[k] = fast(o.anti_frustums[k]);
    // HOST pruning (same result as testing every pair): per model group, only the anti-frustums its box reaches into are tried on its
    // islands (an island box lies inside its group box).
    std::array<std::uint8_t, 32> reach{};
    std::size_t reach_count = 0;
    const auto behind_curtain = [&](Vec3 c, Vec3 e) {
        for (std::size_t k = 0; k < reach_count; ++k)
            if (behind(anti[reach[k]], c, e)) return true;
        return false;
    };
    const auto keep = [&](const DrawCluster& c) {
        ++out.visible_clusters;
        out.triangles += c.count / 3;
        if (!out.ranges.empty() && out.ranges.back().first + out.ranges.back().count == c.first && out.ranges.back().cull_back == c.cull_back)
            out.ranges.back().count += c.count;
        else out.ranges.push_back({c.first, c.count, c.cull_back});
    };
    for (const ClusterGroup& g : groups) {
        if (g.residency != ClusterGroup::mixed_residency && hidden(g.residency)) {
            out.residency_hidden += g.count;
            continue;
        }
        int group_side = o.frustum ? classify_box(planes, g.centre, g.extent, o.guard) : 1;
        // The entity cull runs the anti-frustums too (827FA630 shares the camera FrustumParams): a model wholly behind one quad goes.
        reach_count = 0;
        if (group_side >= 0 && o.frustum)
            for (std::size_t k = 0; k < anti_count; ++k)
                if (!outside(anti[k], g.centre, g.extent)) reach[reach_count++] = static_cast<std::uint8_t>(k);
        if (group_side >= 0 && o.frustum && reach_count && behind_curtain(g.centre, g.extent)) {
            for (std::uint32_t i = g.first; i < g.first + g.count; ++i) out.curtain_culled += !clusters[i].never_cull;
            group_side = -1;
        }
        if (group_side < 0) {
            // Only never-culled clusters (the sky) survive a culled group.
            for (std::uint32_t i = g.first; i < g.first + g.count; ++i)
                if (clusters[i].never_cull && !hidden(clusters[i].residency)) keep(clusters[i]);
            continue;
        }
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i) {
            const DrawCluster& c = clusters[i];
            if (hidden(c.residency)) { ++out.residency_hidden; continue; }
            const bool test = o.frustum && !c.never_cull;
            if (test && group_side == 0 && !in_frustum(planes, c.centre, c.extent, o.guard)) continue;
            if (test && reach_count && behind_curtain(c.centre, c.extent)) {
                ++out.curtain_culled;
                continue;
            }
            if (test && o.detail && c.has_area && !island_area_visible(f, o.detail_params, c.minimum, c.maximum, c.area)) {
                ++out.area_culled;
                continue;
            }
            keep(c);
        }
    }
}

// Appends `part` (the next groups' result) to `out`: the counts add; the first range joins the last one when keep() would have joined
// them in one pass (contiguous indices, same cull_back).
void cull_join(CulledRanges& out, const CulledRanges& part) {
    out.visible_clusters += part.visible_clusters;
    out.area_culled += part.area_culled;
    out.curtain_culled += part.curtain_culled;
    out.triangles += part.triangles;
    out.residency_hidden += part.residency_hidden;
    std::size_t k = 0;
    if (!part.ranges.empty() && !out.ranges.empty() && out.ranges.back().first + out.ranges.back().count == part.ranges.front().first &&
        out.ranges.back().cull_back == part.ranges.front().cull_back) {
        out.ranges.back().count += part.ranges.front().count;
        k = 1;
    }
    out.ranges.insert(out.ranges.end(), part.ranges.begin() + static_cast<std::ptrdiff_t>(k), part.ranges.end());
}
} // namespace

void cull_clusters(std::span<const DrawCluster> clusters, std::span<const ClusterGroup> groups, const ViewFrustum& f, const ClusterCullOptions& o,
                   CulledRanges& out) {
    // HOST performance (research/PERFORMANCE.md): fixed contiguous chunks of groups in parallel, joined in chunk order.
    // SKATE3_CULL_THREADS=1 culls on the calling thread only (A / B).
    static const std::size_t chunks = [] {
        char* v = nullptr;
        std::size_t n = 0;
        std::size_t c = 8;
        if (_dupenv_s(&v, &n, "SKATE3_CULL_THREADS") == 0 && v) c = static_cast<std::size_t>(std::max(1, std::atoi(v)));
        std::free(v);
        return std::min<std::size_t>(c, 32);
    }();
    if (chunks <= 1 || groups.size() < 2048) {
        cull_group_range(clusters, groups, 0, groups.size(), f, o, out);
        return;
    }
    thread_local std::array<CulledRanges, 32> parts;
    std::array<std::size_t, 32> index{};
    for (std::size_t k = 0; k < chunks; ++k) index[k] = k;
    auto* part = parts.data();
    std::for_each(std::execution::par, index.begin(), index.begin() + static_cast<std::ptrdiff_t>(chunks), [&](std::size_t k) {
        cull_group_range(clusters, groups, groups.size() * k / chunks, groups.size() * (k + 1) / chunks, f, o, part[k]);
    });
    out.ranges.clear();
    out.visible_clusters = out.area_culled = out.curtain_culled = out.triangles = out.residency_hidden = 0;
    for (std::size_t k = 0; k < chunks; ++k) cull_join(out, parts[k]);
    static const bool verify = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_VERIFY_CULL") == 0 && v && *v == '1'; std::free(v); return on; }();
    if (verify) { // HOST check: the one-pass cull must give the same ranges and counts
        CulledRanges serial;
        cull_group_range(clusters, groups, 0, groups.size(), f, o, serial);
        bool same = serial.ranges.size() == out.ranges.size() && serial.visible_clusters == out.visible_clusters && serial.area_culled == out.area_culled &&
                    serial.curtain_culled == out.curtain_culled && serial.triangles == out.triangles && serial.residency_hidden == out.residency_hidden;
        for (std::size_t k = 0; same && k < serial.ranges.size(); ++k)
            same = serial.ranges[k].first == out.ranges[k].first && serial.ranges[k].count == out.ranges[k].count && serial.ranges[k].cull_back == out.ranges[k].cull_back;
        if (!same) std::printf("CULL_MISMATCH ranges %zu vs %zu clusters %u vs %u\n", serial.ranges.size(), out.ranges.size(), serial.visible_clusters, out.visible_clusters);
    }
}

StreamCell residency_focus_cell(const MapResidency& m, Vec3 focus) {
    if (m.cells.empty()) return {};
    const float s = m.cell_size, half = s * 0.5f;
    const float first_min = std::isnan(m.origin_x) ? m.cells.front().x - half : m.origin_x;
    const float o = half - std::fmod(std::fabs(first_min), s);
    const auto centre = [&](float p) { return std::floor((p - (o - half)) / s) * s + o; };
    const float x = centre(focus.x), z = centre(focus.z);
    return {x, z, x, z, x, z};
}

void residency_wanted_cells(const MapResidency& m, Vec3 focus, float reach, std::vector<std::uint8_t>& out,
                            std::optional<Vec3> second_focus) {
    out.assign(m.cells.size(), 0);
    if (m.cells.empty()) return;
    const StreamCell f = residency_focus_cell(m, focus);
    const StreamCell second = second_focus ? residency_focus_cell(m, *second_focus) : f;
    const bool two_cells = second.x != f.x || second.z != f.z;
    const float half = m.cell_size * 0.5f;
    for (std::size_t c = 0; c < m.cells.size(); ++c) {
        const StreamCell& cell = m.cells[c];
        const bool boxed = cell.max_x > cell.min_x && cell.max_z > cell.min_z;
        const float x0 = boxed ? cell.min_x : cell.x - half, x1 = boxed ? cell.max_x : cell.x + half;
        const float z0 = boxed ? cell.min_z : cell.z - half, z1 = boxed ? cell.max_z : cell.z + half;
        const auto overlaps = [&](const StreamCell& centre) {
            return x0 <= centre.x + reach && x1 >= centre.x - reach && z0 <= centre.z + reach && z1 >= centre.z - reach;
        };
        out[c] = overlaps(f) || (two_cells && overlaps(second)) ? 1 : 0;
    }
}

void select_residency(const MapResidency& m, Vec3 focus, bool proxy_world, ResidencyFrame& out) {
    std::vector<std::uint8_t> wanted;
    residency_wanted_cells(m, focus, m.reach, wanted);
    out.focus_cell = residency_focus_cell(m, focus);
    select_residency_sets(m, wanted, proxy_world, out);
}

void select_residency_sets(const MapResidency& m, std::span<const std::uint8_t> cell_resident, bool proxy_world, ResidencyFrame& out) {
    out.cell_resident.assign(cell_resident.begin(), cell_resident.end());
    out.cell_resident.resize(m.cells.size(), 0);
    out.set_drawn.assign(m.sets.size(), 1);
    out.resident_cells = out.full_sets_drawn = out.proxy_sets_drawn = 0;
    for (const auto r : out.cell_resident) out.resident_cells += r ? 1 : 0;
    for (std::size_t k = 1; k < m.sets.size(); ++k) {
        const ResidencySet& set = m.sets[k];
        bool any = false;
        for (const std::uint32_t c : set.cells) any = any || (c < out.cell_resident.size() && out.cell_resident[c]);
        bool drawn = true;
        if (set.kind == ResidencySet::full) drawn = !proxy_world || any;
        else if (set.kind == ResidencySet::proxy) drawn = proxy_world && !any;
        out.set_drawn[k] = drawn ? 1 : 0;
        if (drawn && set.kind == ResidencySet::full) ++out.full_sets_drawn;
        if (drawn && set.kind == ResidencySet::proxy) ++out.proxy_sets_drawn;
    }
}

void pump_cells(const MapResidency& m, Vec3 focus, CellStreamPump& p) {
    p.requests = p.pending = 0;
    p.teleported = false;
    const std::size_t n = m.cells.size();
    if (!n) return;
    std::vector<std::uint8_t> want_pres, want_sim;
    residency_wanted_cells(m, focus, m.reach, want_pres);
    residency_wanted_cells(m, focus, m.sim_reach, want_sim);
    const bool jump = p.primed && std::hypot(focus.x - p.last_focus.x, focus.z - p.last_focus.z) > m.cell_size;
    p.last_focus = focus;
    if (!p.primed || jump || p.pres.size() != n || p.sim.size() != n) {
        p.pres = std::move(want_pres);
        p.sim = std::move(want_sim);
        p.primed = true;
        p.teleported = true;
        return;
    }
    // streamOrder (sub_8247C888 record +96): z / 10 + 10000 x of the cell's name coordinates, C integer division
    const auto order = [&](std::size_t c) {
        return static_cast<long long>(static_cast<int>(std::floor(m.cells[c].z)) / 10) + 10000LL * static_cast<int>(std::floor(m.cells[c].x));
    };
    const auto distance = [&](std::size_t c) {
        const float dx = m.cells[c].x - focus.x, dz = m.cells[c].z - focus.z;
        return dx * dx + dz * dz;
    };
    std::size_t waiting = 0;
    for (std::size_t c = 0; c < n; ++c) waiting += (p.pres[c] != want_pres[c]) + (p.sim[c] != want_sim[c]);
    const auto unload = [&](std::vector<std::uint8_t>& loaded, const std::vector<std::uint8_t>& want) {
        std::size_t best = n;
        for (std::size_t c = 0; c < n; ++c)
            if (loaded[c] && !want[c] && (best == n || order(c) < order(best))) best = c;
        if (best == n) return false;
        loaded[best] = 0;
        return true;
    };
    const auto load = [&](std::vector<std::uint8_t>& loaded, const std::vector<std::uint8_t>& want) {
        std::size_t best = n;
        for (std::size_t c = 0; c < n; ++c)
            if (!loaded[c] && want[c] && (best == n || distance(c) < distance(best))) best = c;
        if (best == n) return false;
        loaded[best] = 1;
        return true;
    };
    if (unload(p.pres, want_pres) || unload(p.sim, want_sim) || load(p.sim, want_sim) || load(p.pres, want_pres)) p.requests = 1;
    p.pending = static_cast<std::uint32_t>(waiting - p.requests);
}

} // namespace skate3::render
