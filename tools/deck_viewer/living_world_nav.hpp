#pragma once
// ==== living world ==== The district's NavPower navmesh (Sim arena record 0x00EB0027; research/LIVING_WORLD.md "Pedestrian
// navmesh"), packed by tools/livingworld/pack_population.py as <District>.s3navmesh: convex polygons with a class (the A* cost
// per metre: 1 walkable, 10 road bed, 15 steep) joined through portals (the stored in-tile links and the derived cross-tile
// links). TU3's pedestrians path-find on it with a NavRig (NoRoadWander); this is the query side the port needs: locating a
// point on the mesh, the straight mesh raycast, A* and the path corners.
//
// RECOVERED: the data, the class cost multiplier (sub_829327C8: cost = class x distance), the 0.65 m snap (0.5 x world scale
// 1.3, sub_82C46348). HOST: the grid point location (TU3 uses the tile's bounding-volume tree), the A* node positions (portal
// midpoints) and the funnel smoothing of the polygon corridor (NavPower's path smoothing is not decoded).
// DERIVED: the tiles (one per 100 m cell) are not stitched in the file: their border polygons stop 0.2..0.35 m apart and
// NavPower links the facing border edges at runtime (sub_82932258, not decoded). The loader closes each such gap with a
// bridge quad between the two facing edge parts (a cross-tile link's portal projected onto both edges), linked to both
// polygons and to the bridges beside it, so a walker crossing a tile border stays on the mesh (before 2026-11-12 the gap
// was off the mesh: a walker reaching it was put back on the polygon it came from every update and walked in place).
#include <algorithm>
#include "skate3/io/long_path.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <queue>
#include <stdexcept>
#include <vector>

namespace skate3::viewer::living_world {

struct NavMesh {
    using Vec = std::array<float, 3>;
    struct Polygon {
        std::uint32_t first = 0, count = 0;
        float cost = 1.f;              // class: A* cost per metre
        Vec centre{}, normal{0.f, 1.f, 0.f};
        float min_x = 0.f, min_z = 0.f, max_x = 0.f, max_z = 0.f;
        float winding = 1.f;           // sign of the signed x/z area
    };
    struct Link { std::uint32_t to = 0; Vec a{}, b{}; }; // a neighbour and the portal segment shared with it
    struct Point { std::uint32_t polygon = 0; Vec position{}; };

    std::vector<Polygon> polygons;
    std::vector<Vec> vertices;
    std::vector<std::vector<Link>> links;
    std::uint32_t bridges = 0; // the bridge quads over the tile-border gaps (the last `bridges` polygons)

    static NavMesh load(const std::filesystem::path& file) {
        skate3::io::ifstream in(file, std::ios::binary);
        char magic[8]{};
        in.read(magic, 8);
        if (!in || std::string_view(magic, 8) != "S3NAVM01") throw std::runtime_error("living world: bad navmesh file " + file.string());
        const auto u32 = [&] { std::uint32_t v{}; in.read(reinterpret_cast<char*>(&v), 4); return v; };
        const auto f32 = [&] { float v{}; in.read(reinterpret_cast<char*>(&v), 4); return v; };
        NavMesh m;
        m.polygons.resize(u32());
        m.vertices.resize(u32());
        const auto link_count = u32();
        for (auto& p : m.polygons) {
            p.first = u32();
            const auto packed = u32();
            p.count = packed & 0xFF;
            p.cost = static_cast<float>(packed >> 8);
        }
        for (auto& v : m.vertices) v = {f32(), f32(), f32()};
        m.links.resize(m.polygons.size());
        const auto stored = static_cast<std::uint32_t>(m.polygons.size());
        for (std::uint32_t k = 0; k < link_count; ++k) {
            const auto a = u32(), b = u32();
            const Vec p0{f32(), f32(), f32()}, p1{f32(), f32(), f32()};
            if (a >= stored || b >= stored) continue;
            if (m.bridge(a, b, p0, p1)) continue; // a cross-tile link: through a bridge quad over the gap
            m.links[a].push_back({b, p0, p1});
            m.links[b].push_back({a, p0, p1});
        }
        if (!in) throw std::runtime_error("living world: truncated navmesh file " + file.string());
        m.bridges = static_cast<std::uint32_t>(m.polygons.size()) - stored;
        m.link_bridges(stored);
        for (auto& p : m.polygons) {
            Vec c{}, n{};
            float area = 0.f;
            p.min_x = p.min_z = std::numeric_limits<float>::max();
            p.max_x = p.max_z = -std::numeric_limits<float>::max();
            const auto& o = m.vertices[p.first]; // sums relative to the first vertex: a 10 cm polygon at x = -181 m keeps its sign
            for (std::uint32_t i = 0; i < p.count; ++i) {
                const auto& vv = m.vertices[p.first + i];
                const auto& ww = m.vertices[p.first + (i + 1) % p.count];
                const Vec v{vv[0] - o[0], vv[1] - o[1], vv[2] - o[2]}, w{ww[0] - o[0], ww[1] - o[1], ww[2] - o[2]};
                for (unsigned k = 0; k < 3; ++k) c[k] += vv[k] / static_cast<float>(p.count);
                n[0] += (v[1] - w[1]) * (v[2] + w[2]); // Newell
                n[1] += (v[2] - w[2]) * (v[0] + w[0]);
                n[2] += (v[0] - w[0]) * (v[1] + w[1]);
                area += v[0] * w[2] - w[0] * v[2];
                p.min_x = std::min(p.min_x, vv[0]); p.max_x = std::max(p.max_x, vv[0]);
                p.min_z = std::min(p.min_z, vv[2]); p.max_z = std::max(p.max_z, vv[2]);
            }
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 0.f && std::abs(n[1]) > 1e-4f) p.normal = {n[0] / len, n[1] / len, n[2] / len};
            p.centre = c;
            p.winding = area < 0.f ? -1.f : 1.f;
        }
        m.build_grid();
        return m;
    }

    bool linked(std::uint32_t a, std::uint32_t b) const {
        for (const auto& l : links[a]) if (l.to == b) return true;
        return false;
    }
    // Two mesh points a walker may step between: the same polygon, polygons sharing a portal, or a clear mesh raycast.
    bool connected(const Point& a, const Point& b) const { return a.polygon == b.polygon || linked(a.polygon, b.polygon) || raycast(a, b); }
    // The mesh height of polygon p at (x, z) (its plane).
    float height(std::uint32_t p, float x, float z) const {
        const auto& g = polygons[p];
        return g.centre[1] - (g.normal[0] * (x - g.centre[0]) + g.normal[2] * (z - g.centre[2])) / g.normal[1];
    }
    bool inside(std::uint32_t p, float x, float z, float eps = 1e-4f) const {
        const auto& g = polygons[p];
        for (std::uint32_t i = 0; i < g.count; ++i) {
            const auto& a = vertices[g.first + i];
            const auto& b = vertices[g.first + (i + 1) % g.count];
            if (g.winding * ((b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0])) < -eps) return false;
        }
        return true;
    }
    // The mesh point nearest (x, y, z): inside a polygon whose height is within `vertical`, else the nearest polygon border
    // point within `horizontal` (x / z) and `vertical`.
    std::optional<Point> locate(float x, float y, float z, float horizontal = 0.65f, float vertical = 2.5f) const {
        std::optional<Point> best;
        float best_score = std::numeric_limits<float>::max();
        visit(x - horizontal, z - horizontal, x + horizontal, z + horizontal, [&](std::uint32_t p) {
            const auto& g = polygons[p];
            if (x < g.min_x - horizontal || x > g.max_x + horizontal || z < g.min_z - horizontal || z > g.max_z + horizontal) return;
            if (inside(p, x, z)) {
                const float h = height(p, x, z), dy = std::abs(h - y);
                if (dy <= vertical && dy < best_score) { best_score = dy; best = Point{p, {x, h, z}}; }
                return;
            }
            float bx = x, bz = z, bd = std::numeric_limits<float>::max();
            for (std::uint32_t i = 0; i < g.count; ++i) {
                const auto& a = vertices[g.first + i];
                const auto& b = vertices[g.first + (i + 1) % g.count];
                const float ex = b[0] - a[0], ez = b[2] - a[2], l2 = ex * ex + ez * ez;
                const float t = l2 > 0.f ? std::clamp(((x - a[0]) * ex + (z - a[2]) * ez) / l2, 0.f, 1.f) : 0.f;
                const float px = a[0] + ex * t, pz = a[2] + ez * t, d = (px - x) * (px - x) + (pz - z) * (pz - z);
                if (d < bd) { bd = d; bx = px; bz = pz; }
            }
            if (bd > horizontal * horizontal) return;
            const float h = height(p, bx, bz), dy = std::abs(h - y);
            const float score = 100.f + std::sqrt(bd) + dy; // inside a polygon always wins
            if (dy <= vertical && score < best_score) { best_score = score; best = Point{p, {bx, h, bz}}; }
        });
        return best;
    }
    // The point moved `by` metres toward its polygon's centre (off the border and its corners, where several polygons meet).
    Point inset(Point p, float by = 0.05f) const {
        const auto& c = polygons[p.polygon].centre;
        const float dx = c[0] - p.position[0], dz = c[2] - p.position[2], d = std::hypot(dx, dz);
        if (d > by) { p.position[0] += dx / d * by; p.position[2] += dz / d * by; p.position[1] = height(p.polygon, p.position[0], p.position[2]); }
        return p;
    }
    // The straight walk over the mesh from `from` to `to` (x / z): true when it reaches the polygon holding `to` without
    // leaving the mesh (an edge without a link stops it). TU3: sub_82C464F0 -> sub_82926BA8.
    bool raycast(const Point& from, const Point& to) const {
        const float x0 = from.position[0], z0 = from.position[2], dx = to.position[0] - x0, dz = to.position[2] - z0;
        std::uint32_t p = from.polygon;
        float t = 0.f;
        for (int guard = 0; guard < 2048; ++guard) {
            if (p == to.polygon) return true;
            const auto& g = polygons[p];
            // Cyrus-Beck: where the segment leaves this convex polygon.
            float t_out = 1.f;
            std::uint32_t exit_edge = g.count;
            for (std::uint32_t i = 0; i < g.count; ++i) {
                const auto& a = vertices[g.first + i];
                const auto& b = vertices[g.first + (i + 1) % g.count];
                const float nx = -(b[2] - a[2]) * g.winding, nz = (b[0] - a[0]) * g.winding; // inward normal
                const float denom = nx * dx + nz * dz, num = nx * (x0 - a[0]) + nz * (z0 - a[2]);
                if (denom < 0.f) { const float te = -num / denom; if (te < t_out) { t_out = te; exit_edge = i; } }
            }
            if (exit_edge == g.count || t_out >= 1.f) return inside(to.polygon, to.position[0], to.position[2], 0.05f) && p == to.polygon;
            if (t_out < t - 1e-4f) return false;
            t = std::max(t, t_out);
            const float ex = x0 + dx * t, ez = z0 + dz * t;
            const auto* next = across(p, exit_edge, ex, ez);
            if (!next) return false; // a wall or the mesh border
            p = next->to;
            t += 1e-4f;
        }
        return false;
    }
    // A* over the polygons (cost = distance x the class of the polygon crossed, sub_829327C8), then the corners of the
    // funnel through the portals. Empty when there is no path within `max_expanded` polygons.
    std::vector<Vec> path(const Point& from, const Point& to, float margin = 0.3f, std::size_t max_expanded = 6000) const {
        if (from.polygon == to.polygon) return {to.position};
        struct Node { float f; std::uint32_t p; bool operator<(const Node& o) const { return f > o.f; } };
        const auto n = polygons.size();
        std::vector<float> g(n, std::numeric_limits<float>::max());
        std::vector<std::uint32_t> parent(n, std::numeric_limits<std::uint32_t>::max());
        std::vector<Vec> entry(n);
        std::priority_queue<Node> open;
        const auto distance = [](const Vec& a, const Vec& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); };
        g[from.polygon] = 0.f;
        entry[from.polygon] = from.position;
        open.push({distance(from.position, to.position), from.polygon});
        std::size_t expanded = 0;
        bool found = false;
        while (!open.empty() && expanded < max_expanded) {
            const auto [f, p] = open.top();
            open.pop();
            if (p == to.polygon) { found = true; break; }
            if (f - distance(entry[p], to.position) > g[p] + 1e-3f) continue; // stale
            ++expanded;
            for (const auto& l : links[p]) {
                const Vec mid{(l.a[0] + l.b[0]) * 0.5f, (l.a[1] + l.b[1]) * 0.5f, (l.a[2] + l.b[2]) * 0.5f};
                const float cost = g[p] + distance(entry[p], mid) * polygons[p].cost;
                if (cost >= g[l.to]) continue;
                g[l.to] = cost;
                parent[l.to] = p;
                entry[l.to] = mid;
                open.push({cost + distance(mid, to.position), l.to});
            }
        }
        if (!found) return {};
        std::vector<std::uint32_t> corridor{to.polygon};
        while (corridor.back() != from.polygon) corridor.push_back(parent[corridor.back()]);
        std::reverse(corridor.begin(), corridor.end());
        // Portals (left, right) along the corridor, seen along the travel from polygon to polygon: the travel direction is the
        // portal's normal pointing away from the polygon left, and each portal is narrowed by `margin` at both ends (HOST: keeps
        // the corners off the mesh border so a walker turning round them stays on the mesh).
        std::vector<std::pair<Vec, Vec>> portals;
        for (std::size_t k = 0; k + 1 < corridor.size(); ++k) {
            const Link* link = nullptr;
            for (const auto& l : links[corridor[k]]) if (l.to == corridor[k + 1]) { link = &l; break; }
            if (!link) return {};
            const auto& c0 = polygons[corridor[k]].centre;
            const float mx = (link->a[0] + link->b[0]) * 0.5f, mz = (link->a[2] + link->b[2]) * 0.5f;
            const float ex = link->b[0] - link->a[0], ez = link->b[2] - link->a[2];
            float nx = ez, nz = -ex; // a normal of the portal, turned to point away from this polygon
            if (nx * (mx - c0[0]) + nz * (mz - c0[2]) < 0.f) { nx = -nx; nz = -nz; }
            const bool a_left = cross(nx, nz, link->a[0] - mx, link->a[2] - mz) > 0.f;
            auto left = a_left ? link->a : link->b, right = a_left ? link->b : link->a;
            const float length = std::hypot(ex, ez), shrink = std::min(margin, length * 0.5f - 0.01f);
            if (shrink > 0.f)
                for (unsigned c = 0; c < 3; ++c) {
                    const float l = left[c], r = right[c];
                    left[c] = l + (r - l) * (shrink / length);
                    right[c] = r + (l - r) * (shrink / length);
                }
            portals.push_back({left, right});
        }
        portals.push_back({to.position, to.position});
        return funnel(from.position, portals);
    }

private:
    static float cross(float ux, float uz, float vx, float vz) { return ux * vz - uz * vx; }
    // A cross-tile link (its portal p0-p1 lies in the gap between polygon a's and polygon b's border edges, not on them):
    // adds the quad between the portal's projections onto the two edges as a polygon linked to both. False for an in-tile
    // link (the portal is the shared edge) or when no quad can be made (the caller keeps the direct link).
    bool bridge(std::uint32_t a, std::uint32_t b, const Vec& p0, const Vec& p1) {
        // the edge of polygon p the portal runs along: the one both portal ends are nearest to; their projections onto it
        const auto along = [&](std::uint32_t p, Vec& q0, Vec& q1) {
            const auto& g = polygons[p];
            float best = std::numeric_limits<float>::max();
            for (std::uint32_t i = 0; i < g.count; ++i) {
                const auto& ea = vertices[g.first + i];
                const auto& eb = vertices[g.first + (i + 1) % g.count];
                const float ex = eb[0] - ea[0], ez = eb[2] - ea[2], l2 = ex * ex + ez * ez;
                if (l2 < 1e-10f) continue;
                const auto project = [&](const Vec& v, Vec& out) {
                    const float t = std::clamp(((v[0] - ea[0]) * ex + (v[2] - ea[2]) * ez) / l2, 0.f, 1.f);
                    out = {ea[0] + ex * t, ea[1] + (eb[1] - ea[1]) * t, ea[2] + ez * t};
                    return std::hypot(out[0] - v[0], out[2] - v[2]);
                };
                Vec c0{}, c1{};
                const float d = std::max(project(p0, c0), project(p1, c1));
                if (d < best) { best = d; q0 = c0; q1 = c1; }
            }
            return best;
        };
        Vec a0{}, a1{}, b0{}, b1{};
        const float da = along(a, a0, a1), db = along(b, b0, b1);
        if (std::max(da, db) < 0.01f || da > 0.6f || db > 0.6f) return false;
        const float area = cross(a1[0] - a0[0], a1[2] - a0[2], b1[0] - a0[0], b1[2] - a0[2]) + cross(b1[0] - a0[0], b1[2] - a0[2], b0[0] - a0[0], b0[2] - a0[2]);
        if (std::abs(area) < 2e-3f) return false; // no width or no length
        // a simple quad needs both triangles wound the same way (the two edges run alongside each other)
        if (cross(a1[0] - a0[0], a1[2] - a0[2], b1[0] - a0[0], b1[2] - a0[2]) * cross(b1[0] - a0[0], b1[2] - a0[2], b0[0] - a0[0], b0[2] - a0[2]) < 0.f) return false;
        const auto q = static_cast<std::uint32_t>(polygons.size());
        Polygon g;
        g.first = static_cast<std::uint32_t>(vertices.size());
        g.count = 4;
        g.cost = std::max(polygons[a].cost, polygons[b].cost);
        for (const auto& v : {a0, a1, b1, b0}) vertices.push_back(v);
        polygons.push_back(g);
        links.emplace_back();
        links[a].push_back({q, a0, a1});
        links[q].push_back({a, a0, a1});
        links[b].push_back({q, b0, b1});
        links[q].push_back({b, b0, b1});
        return true;
    }
    // Bridges beside each other along a tile border share a side (the gap's cross-section where two border polygons meet):
    // linked, so a walker crossing the border at a slant passes from one to the next.
    void link_bridges(std::uint32_t first) {
        const auto close_to = [](const Vec& u, const Vec& v) { return std::abs(u[0] - v[0]) < 0.1f && std::abs(u[2] - v[2]) < 0.1f && std::abs(u[1] - v[1]) < 0.5f; };
        const auto n = static_cast<std::uint32_t>(polygons.size());
        for (std::uint32_t i = first; i < n; ++i)
            for (std::uint32_t j = i + 1; j < n; ++j) {
                const auto* u = &vertices[polygons[i].first]; // a0, a1, b1, b0: the sides are (a1, b1) and (b0, a0)
                const auto* v = &vertices[polygons[j].first];
                if (std::abs(u[0][0] - v[0][0]) > 60.f || std::abs(u[0][2] - v[0][2]) > 60.f) continue;
                for (const auto& [s0, s1] : {std::pair{1u, 2u}, std::pair{3u, 0u}})
                    for (const auto& [t0, t1] : {std::pair{1u, 2u}, std::pair{3u, 0u}})
                        if ((close_to(u[s0], v[t0]) && close_to(u[s1], v[t1])) || (close_to(u[s0], v[t1]) && close_to(u[s1], v[t0]))) {
                            links[i].push_back({j, u[s0], u[s1]});
                            links[j].push_back({i, u[s0], u[s1]});
                        }
            }
    }
    // The link of polygon p through its edge `edge` nearest the exit point (x, z): its portal lies along that edge (the edge
    // itself for an in-tile link, parallel within the gap for a cross-tile one) and passes within reach of the point.
    const Link* across(std::uint32_t p, std::uint32_t edge, float x, float z) const {
        const auto& g = polygons[p];
        const auto& ea = vertices[g.first + edge];
        const auto& eb = vertices[g.first + (edge + 1) % g.count];
        const float ux = eb[0] - ea[0], uz = eb[2] - ea[2], ul = std::hypot(ux, uz);
        const auto off_line = [&](const Vec& v) { return ul > 0.f ? std::abs(cross(ux, uz, v[0] - ea[0], v[2] - ea[2])) / ul : 0.f; };
        const Link* best = nullptr;
        float best_d = 0.45f * 0.45f; // cross-tile portals lie on the midline of a 0.2..0.35 m gap
        for (const auto& l : links[p]) {
            if (off_line(l.a) > 0.45f || off_line(l.b) > 0.45f) continue; // a portal along another edge
            const float ex = l.b[0] - l.a[0], ez = l.b[2] - l.a[2], l2 = ex * ex + ez * ez;
            const float t = l2 > 0.f ? std::clamp(((x - l.a[0]) * ex + (z - l.a[2]) * ez) / l2, 0.f, 1.f) : 0.f;
            const float px = l.a[0] + ex * t - x, pz = l.a[2] + ez * t - z, d = px * px + pz * pz;
            if (d < best_d) { best_d = d; best = &l; }
        }
        return best;
    }
    // The simple stupid funnel: the corners of the shortest line through the portals (x / z; heights from the portals).
    static std::vector<Vec> funnel(const Vec& start, const std::vector<std::pair<Vec, Vec>>& portals) {
        std::vector<Vec> out;
        Vec apex = start, left = portals.front().first, right = portals.front().second;
        std::size_t apex_i = 0, left_i = 0, right_i = 0;
        const auto side = [](const Vec& o, const Vec& a, const Vec& b) { return cross(a[0] - o[0], a[2] - o[2], b[0] - o[0], b[2] - o[2]); };
        const auto same = [](const Vec& a, const Vec& b) { return std::abs(a[0] - b[0]) < 1e-4f && std::abs(a[2] - b[2]) < 1e-4f; };
        for (std::size_t i = 1; i < portals.size() && out.size() < 512; ++i) {
            const auto& [l, r] = portals[i];
            if (side(apex, right, r) >= 0.f) { // the new right does not widen the funnel
                if (same(apex, right) || side(apex, left, r) < 0.f) { right = r; right_i = i; }
                else { // it crossed the left side: the left point is a corner
                    out.push_back(left);
                    apex = left; apex_i = left_i;
                    left = right = apex; left_i = right_i = apex_i;
                    i = apex_i;
                    continue;
                }
            }
            if (side(apex, left, l) <= 0.f) { // the new left does not widen the funnel
                if (same(apex, left) || side(apex, right, l) > 0.f) { left = l; left_i = i; }
                else {
                    out.push_back(right);
                    apex = right; apex_i = right_i;
                    left = right = apex; left_i = right_i = apex_i;
                    i = apex_i;
                    continue;
                }
            }
        }
        out.push_back(portals.back().first);
        return out;
    }
    // A uniform grid over the polygons' x / z bounds for point location (HOST: TU3 walks each tile's bounding-volume tree).
    static constexpr float cell_ = 5.f;
    float grid_x_ = 0.f, grid_z_ = 0.f;
    int grid_w_ = 0, grid_h_ = 0;
    std::vector<std::vector<std::uint32_t>> grid_;
    void build_grid() {
        if (polygons.empty()) return;
        float x0 = std::numeric_limits<float>::max(), z0 = x0, x1 = -x0, z1 = -x0;
        for (const auto& p : polygons) { x0 = std::min(x0, p.min_x); z0 = std::min(z0, p.min_z); x1 = std::max(x1, p.max_x); z1 = std::max(z1, p.max_z); }
        grid_x_ = x0; grid_z_ = z0;
        grid_w_ = static_cast<int>((x1 - x0) / cell_) + 1;
        grid_h_ = static_cast<int>((z1 - z0) / cell_) + 1;
        grid_.assign(static_cast<std::size_t>(grid_w_) * static_cast<std::size_t>(grid_h_), {});
        for (std::uint32_t i = 0; i < polygons.size(); ++i) {
            const auto& p = polygons[i];
            for (int cz = cell_z(p.min_z); cz <= cell_z(p.max_z); ++cz)
                for (int cx = cell_x(p.min_x); cx <= cell_x(p.max_x); ++cx) grid_[static_cast<std::size_t>(cz) * static_cast<std::size_t>(grid_w_) + static_cast<std::size_t>(cx)].push_back(i);
        }
    }
    int cell_x(float x) const { return std::clamp(static_cast<int>((x - grid_x_) / cell_), 0, grid_w_ - 1); }
    int cell_z(float z) const { return std::clamp(static_cast<int>((z - grid_z_) / cell_), 0, grid_h_ - 1); }
    template <class F> void visit(float x0, float z0, float x1, float z1, F&& f) const {
        if (grid_.empty()) return;
        std::vector<std::uint32_t> seen;
        for (int cz = cell_z(z0); cz <= cell_z(z1); ++cz)
            for (int cx = cell_x(x0); cx <= cell_x(x1); ++cx)
                for (const auto p : grid_[static_cast<std::size_t>(cz) * static_cast<std::size_t>(grid_w_) + static_cast<std::size_t>(cx)]) {
                    if (std::find(seen.begin(), seen.end(), p) != seen.end()) continue;
                    seen.push_back(p);
                    f(p);
                }
    }
};

} // namespace skate3::viewer::living_world
