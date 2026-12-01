// The world adapters of the off-board contact port (see offboard_contacts.hpp): the BoardWorld
// query subset (skate-core physics/board_world), skate_world.rs retail_collision_world, the
// skate-game StaticScene (physics/offboard/contact_toolkit/world.rs), the Ground geometry
// scene (physics/offboard/ground_query.rs + ground_query/*.rs, ground_sync.rs SceneService)
// and ground_geometry.rs State.
#include "../../viewer/examples/frame_profile.hpp" // HOST diagnostic (SKATE3_FRAME_PROFILE)
#include "offboard_contacts.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace skate3::viewer::reference::offboard {
namespace {
constexpr float f32(std::uint32_t w) { return std::bit_cast<float>(w); }
using contact_toolkit::detail::max_rs;
using contact_toolkit::detail::min_rs;
bool finite(const Vector3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
std::array<float, 3> arr(const Vector3& v) { return {v.x, v.y, v.z}; }
Vector3 vec3(const Vector& v) { return {v[0], v[1], v[2]}; }
Vector3 vec3(const std::array<float, 3>& v) { return {v[0], v[1], v[2]}; }
Vector lanes(const Vector3& v) { return {v.x, v.y, v.z, 0.f}; }
// broadphase.rs THIN_MARGIN: positive magnitude of thin_triangle's 0xb727_c5ac tolerance.
const float kThinMargin = f32(0x3727c5acu);
const float kEightEpsilon = 8.f * std::numeric_limits<float>::epsilon();
// HOST performance (research/PERFORMANCE.md): BoardWorld::set_parallel_build / SKATE3_BOARD_BUILD=serial.
std::atomic<bool>& parallel_board_build() {
    static std::atomic<bool> on{[] {
        char* v = nullptr; std::size_t n = 0;
        const bool serial = _dupenv_s(&v, &n, "SKATE3_BOARD_BUILD") == 0 && v && std::string_view(v) == "serial";
        std::free(v);
        return !serial;
    }()};
    return on;
}
// [0, n) in fixed contiguous chunks over up to 8 threads. Each index is written by one chunk only, so the results do not depend on
// the split. `f` must not throw.
template <class F> void for_chunks(std::size_t n, F&& f) {
    const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 8);
    if (n < 16384 || threads == 1 || !parallel_board_build()) { f(std::size_t{0}, n); return; }
    const std::size_t chunk = (n + threads - 1) / threads;
    std::vector<std::jthread> pool;
    for (std::size_t t = 1; t < threads; ++t) {
        const std::size_t b = t * chunk, e = std::min(n, b + chunk);
        if (b < e) pool.emplace_back([&f, b, e] { f(b, e); });
    }
    f(std::size_t{0}, std::min(n, chunk));
}
// Nodes of a build_triangles subtree over `n` triangles (a leaf at 8 or fewer, else halves at n / 2): the serial build's count.
std::size_t triangle_tree_nodes(std::size_t n) {
    static thread_local std::unordered_map<std::size_t, std::size_t> memo;
    if (n <= 8) return 1;
    if (const auto it = memo.find(n); it != memo.end()) return it->second;
    const std::size_t count = 1 + triangle_tree_nodes(n / 2) + triangle_tree_nodes(n - n / 2);
    memo.emplace(n, count);
    return count;
}
} // namespace

// ================================================================ board_world
namespace board_world {
Bounds Bounds::expanded(float padding) const {
    return Bounds{{min.x - padding, min.y - padding, min.z - padding}, {max.x + padding, max.y + padding, max.z + padding}};
}
bool Bounds::overlaps(const Bounds& other) const {
    return !(max.x < other.min.x || min.x > other.max.x || max.y < other.min.y || min.y > other.max.y || max.z < other.min.z ||
             min.z > other.max.z);
}
std::optional<Bounds> Bounds::from_points(std::span<const Vector3> points) {
    if (points.empty() || !finite(points[0])) return std::nullopt;
    Bounds b{points[0], points[0]};
    for (std::size_t i = 1; i < points.size(); ++i) {
        const Vector3& p = points[i];
        if (!finite(p)) return std::nullopt;
        b.min = {min_rs(b.min.x, p.x), min_rs(b.min.y, p.y), min_rs(b.min.z, p.z)};
        b.max = {max_rs(b.max.x, p.x), max_rs(b.max.y, p.y), max_rs(b.max.z, p.z)};
    }
    return b;
}
bool Bounds::contains(const Vector3& p) const {
    return finite(p) && p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
}
bool Bounds::valid() const { return finite(min) && finite(max) && min.x <= max.x && min.y <= max.y && min.z <= max.z; }

namespace {
// broadphase.rs conservative_bounds.
Bounds conservative_bounds(const Bounds& b, float padding) {
    float scale = 1.f;
    for (const float v : {b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z}) scale = max_rs(scale, std::fabs(v));
    return b.expanded(padding + scale * kEightEpsilon);
}
// world_contact/prism_math.rs helpers over native points (lane 3 = 1 for vertices).
using P4 = std::array<float, 4>;
P4 sub4(const P4& a, const P4& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]}; }
P4 cross4(const P4& a, const P4& b) {
    return {std::fma(-a[2], b[1], a[1] * b[2]), std::fma(-a[0], b[2], a[2] * b[0]), std::fma(-a[1], b[0], a[0] * b[1]),
            std::fma(-a[3], b[3], a[3] * b[3])};
}
float dot3p(const P4& a, const P4& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float refined_inverse(float squared) { // primitive_geometry.rs
    const float seed = rsqrt_estimate(squared);
    return std::fma(seed * 0.5f, std::fma(-squared, seed * seed, 1.f), seed);
}
float prism_reciprocal(float value) {
    float r = reciprocal_estimate(value);
    for (int i = 0; i < 2; ++i) r = std::fma(r, std::fma(-r, value, 1.f), r);
    return r;
}
} // namespace

std::optional<WorldTriangle> WorldTriangle::from_vertices(const std::array<Vector3, 3>& vertices, std::uint32_t tag) {
    for (const Vector3& v : vertices)
        if (!finite(v)) return std::nullopt;
    // triangle_from_volume (82AC75B8): points carry lane 3 = 1.
    const P4 p0{vertices[0].x, vertices[0].y, vertices[0].z, 1.f};
    const P4 p1{vertices[1].x, vertices[1].y, vertices[1].z, 1.f};
    const P4 p2{vertices[2].x, vertices[2].y, vertices[2].z, 1.f};
    const P4 raw = cross4(sub4(p1, p0), sub4(p2, p0));
    const float squared = dot3p(raw, raw);
    P4 normal = raw;
    if (squared > f32(0x34000000u)) {
        const float inverse = refined_inverse(squared);
        normal = {raw[0] * inverse, raw[1] * inverse, raw[2] * inverse, raw[3] * inverse};
    }
    const std::array<P4, 3> edges{sub4(p2, p0), sub4(p1, p2), sub4(p0, p1)};
    for (const P4& e : edges) {
        const float length = prism_reciprocal(refined_inverse(dot3p(e, e)));
        if (!std::isfinite(length) || length <= 0.f) return std::nullopt;
    }
    if (!std::isfinite(normal[0]) || !std::isfinite(normal[1]) || !std::isfinite(normal[2])) return std::nullopt;
    if (normal[0] == 0.f && normal[1] == 0.f && normal[2] == 0.f) return std::nullopt;
    return WorldTriangle{vertices, tag};
}

BoardWorld::BoardWorld(std::vector<WorldTriangle> triangles, QueryMetadata metadata)
    : triangles_(std::move(triangles)), metadata_(std::move(metadata)) {
    // QueryMetadata::validate.
    if (metadata_.packed_surfaces.size() != triangles_.size())
        throw std::runtime_error("Query surface count must equal canonical triangle count");
    std::size_t next = 0;
    for (const QueryMesh& mesh : metadata_.meshes) {
        if (mesh.triangle_range.start != next || mesh.triangle_range.end <= next || mesh.triangle_range.end > triangles_.size())
            throw std::runtime_error("Query meshes must partition canonical triangles in supplied order");
        if (!(mesh.local_to_world == AFFINE_IDENTITY) || !(mesh.world_to_local == AFFINE_IDENTITY))
            throw std::runtime_error("BoardWorld static query meshes require identity transforms");
        if (!mesh.local_bounds.valid()) throw std::runtime_error("Invalid query mesh bounds");
        for (std::size_t i = mesh.triangle_range.start; i < mesh.triangle_range.end; ++i)
            for (const Vector3& p : triangles_[i].vertices)
                if (!mesh.local_bounds.contains(p)) throw std::runtime_error("Query mesh bounds exclude canonical triangle geometry");
        next = mesh.triangle_range.end;
    }
    if (next != triangles_.size()) throw std::runtime_error("Query metadata leaves canonical triangles unassigned");
    for (const EdgeSegment& edge : metadata_.static_edges)
        if (!edge.local_bounds.valid() || !edge.local_bounds.contains(edge.start) || !edge.local_bounds.contains(edge.end))
            throw std::runtime_error("Invalid authored query edge");
    // BoardWorld::new.
    const float inf = std::numeric_limits<float>::infinity();
    triangle_bounds_.resize(triangles_.size());
    for_chunks(triangles_.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const auto b = Bounds::from_points(triangles_[i].vertices);
            triangle_bounds_[i] = b ? *b : Bounds{{-inf, -inf, -inf}, {inf, inf, inf}};
        }
    });
    maximum_fatness_ = 0.f;
    maximum_triangle_margin_ = 0.f;
    for (const Bounds& b : triangle_bounds_) {
        const float span = max_rs(max_rs(b.max.x - b.min.x, b.max.y - b.min.y), b.max.z - b.min.z);
        maximum_triangle_margin_ = max_rs(maximum_triangle_margin_, span * (2.f * kThinMargin));
    }
    // query_index.rs QueryIndex::new: any hierarchy over the exact mesh bounds returns the
    // same sorted set (node bounds are exact unions, so a pruned node holds no overlapping mesh).
    order_.resize(metadata_.meshes.size());
    for (std::size_t i = 0; i < order_.size(); ++i) order_[i] = i;
    if (!order_.empty()) build(0, order_.size());
    triangle_mesh_.resize(triangles_.size());
    for (std::size_t m = 0; m < metadata_.meshes.size(); ++m)
        for (std::size_t i = metadata_.meshes[m].triangle_range.start; i < metadata_.meshes[m].triangle_range.end; ++i)
            triangle_mesh_[i] = static_cast<std::uint32_t>(m);
    triangle_order_.resize(triangles_.size());
    for (std::size_t i = 0; i < triangle_order_.size(); ++i) triangle_order_[i] = static_cast<std::uint32_t>(i);
    std::vector<float> centres(triangles_.size() * 3);
    for_chunks(triangles_.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const auto& v = triangles_[i].vertices;
            centres[3 * i] = (v[0].x + v[1].x + v[2].x) / 3.f;
            centres[3 * i + 1] = (v[0].y + v[1].y + v[2].y) / 3.f;
            centres[3 * i + 2] = (v[0].z + v[1].z + v[2].z) / 3.f;
        }
    });
    if (!triangle_order_.empty()) {
        triangle_nodes_.resize(triangle_tree_nodes(triangle_order_.size()));
        build_triangles(0, 0, triangle_order_.size(), centres, 0);
    }
}
void BoardWorld::build_triangles(std::size_t id, std::size_t begin, std::size_t end, const std::vector<float>& centres, int depth) {
    Bounds bounds = triangle_bounds_[triangle_order_[begin]];
    float lo[3] = {centres[3 * triangle_order_[begin]], centres[3 * triangle_order_[begin] + 1], centres[3 * triangle_order_[begin] + 2]};
    float hi[3] = {lo[0], lo[1], lo[2]};
    for (std::size_t k = begin; k < end; ++k) {
        const Bounds& b = triangle_bounds_[triangle_order_[k]];
        bounds.min = {std::min(bounds.min.x, b.min.x), std::min(bounds.min.y, b.min.y), std::min(bounds.min.z, b.min.z)};
        bounds.max = {std::max(bounds.max.x, b.max.x), std::max(bounds.max.y, b.max.y), std::max(bounds.max.z, b.max.z)};
        for (int a = 0; a < 3; ++a) {
            lo[a] = std::min(lo[a], centres[3 * triangle_order_[k] + a]);
            hi[a] = std::max(hi[a], centres[3 * triangle_order_[k] + a]);
        }
    }
    triangle_nodes_[id] = Node{bounds, 0, 0, true, begin, end};
    if (end - begin > 8) {
        const int axis = hi[0] - lo[0] >= hi[1] - lo[1] && hi[0] - lo[0] >= hi[2] - lo[2] ? 0 : hi[1] - lo[1] >= hi[2] - lo[2] ? 1 : 2;
        const std::size_t mid = begin + (end - begin) / 2;
        std::nth_element(triangle_order_.begin() + static_cast<std::ptrdiff_t>(begin), triangle_order_.begin() + static_cast<std::ptrdiff_t>(mid),
                         triangle_order_.begin() + static_cast<std::ptrdiff_t>(end),
                         [&](std::uint32_t a, std::uint32_t b) { return centres[3 * a + axis] < centres[3 * b + axis]; });
        const std::size_t left = id + 1, right = id + 1 + triangle_tree_nodes(mid - begin);
        if (depth < 4 && end - begin >= 65536 && parallel_board_build()) { // disjoint ranges of triangle_order_ and of triangle_nodes_
            std::jthread left_half([&, left, begin, mid, depth] { build_triangles(left, begin, mid, centres, depth + 1); });
            build_triangles(right, mid, end, centres, depth + 1);
        } else {
            build_triangles(left, begin, mid, centres, depth + 1);
            build_triangles(right, mid, end, centres, depth + 1);
        }
        triangle_nodes_[id].leaf = false;
        triangle_nodes_[id].left = left;
        triangle_nodes_[id].right = right;
    }
}
void BoardWorld::set_parallel_build(bool on) { parallel_board_build() = on; }
std::uint64_t BoardWorld::structure_fingerprint() const {
    std::uint64_t h = 0xcbf29ce484222325ull;
    const auto bytes = [&h](const void* data, std::size_t size) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    };
    const auto value = [&](const auto& v) { bytes(&v, sizeof v); };
    const auto box = [&](const Bounds& b) { for (const float f : {b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z}) value(f); };
    const auto nodes = [&](const std::vector<Node>& list) {
        value(list.size());
        for (const Node& n : list) { box(n.bounds); value(n.left); value(n.right); value(n.leaf); value(n.begin); value(n.end); }
    };
    value(triangles_.size());
    for (const WorldTriangle& t : triangles_) { for (const Vector3& p : t.vertices) { value(p.x); value(p.y); value(p.z); } value(t.tag); }
    value(triangle_bounds_.size());
    for (const Bounds& b : triangle_bounds_) box(b);
    value(metadata_.meshes.size());
    for (const QueryMesh& m : metadata_.meshes) { value(m.triangle_range.start); value(m.triangle_range.end); box(m.local_bounds); }
    value(metadata_.packed_surfaces.size());
    for (const auto s : metadata_.packed_surfaces) value(s);
    value(maximum_fatness_); value(maximum_triangle_margin_);
    nodes(nodes_);
    value(order_.size());
    for (const auto o : order_) value(o);
    nodes(triangle_nodes_);
    value(triangle_order_.size());
    for (const auto o : triangle_order_) value(o);
    value(triangle_mesh_.size());
    for (const auto m : triangle_mesh_) value(m);
    return h;
}
std::size_t BoardWorld::build(std::size_t begin, std::size_t end) {
    const auto& meshes = metadata_.meshes;
    Bounds bounds = meshes[order_[begin]].local_bounds;
    for (std::size_t k = begin; k < end; ++k) {
        const Bounds& b = meshes[order_[k]].local_bounds;
        bounds.min = {min_rs(bounds.min.x, b.min.x), min_rs(bounds.min.y, b.min.y), min_rs(bounds.min.z, b.min.z)};
        bounds.max = {max_rs(bounds.max.x, b.max.x), max_rs(bounds.max.y, b.max.y), max_rs(bounds.max.z, b.max.z)};
    }
    const std::size_t id = nodes_.size();
    nodes_.push_back(Node{bounds, 0, 0, true, begin, end});
    if (end - begin > 8) {
        const float extents[3] = {bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y, bounds.max.z - bounds.min.z};
        const int axis = extents[0] >= extents[1] && extents[0] >= extents[2] ? 0 : extents[1] >= extents[2] ? 1 : 2;
        const auto center = [&](std::size_t i) {
            const Bounds& b = meshes[i].local_bounds;
            const float lo = axis == 0 ? b.min.x : axis == 1 ? b.min.y : b.min.z;
            const float hi = axis == 0 ? b.max.x : axis == 1 ? b.max.y : b.max.z;
            return lo * 0.5f + hi * 0.5f;
        };
        const std::size_t mid = begin + (end - begin) / 2;
        std::nth_element(order_.begin() + static_cast<std::ptrdiff_t>(begin), order_.begin() + static_cast<std::ptrdiff_t>(mid),
                         order_.begin() + static_cast<std::ptrdiff_t>(end), [&](std::size_t a, std::size_t b) {
                             const float ca = center(a), cb = center(b);
                             return ca < cb || (!(cb < ca) && a < b);
                         });
        const std::size_t left = build(begin, mid);
        const std::size_t right = build(mid, end);
        nodes_[id].leaf = false;
        nodes_[id].left = left;
        nodes_[id].right = right;
    }
    return id;
}
std::vector<std::size_t> BoardWorld::query_index(const Bounds& bounds) const {
    const ::skate3::viewer::frame_profile::Scope profile_mesh(::skate3::viewer::frame_profile::mesh_query); // HOST diagnostic
    std::vector<std::size_t> result;
    if (nodes_.empty()) return result;
    std::vector<std::size_t> stack{0};
    while (!stack.empty()) {
        const Node& node = nodes_[stack.back()];
        stack.pop_back();
        if (!node.bounds.overlaps(bounds)) continue;
        if (!node.leaf) {
            stack.push_back(node.right);
            stack.push_back(node.left);
        } else {
            for (std::size_t k = node.begin; k < node.end; ++k)
                if (metadata_.meshes[order_[k]].local_bounds.overlaps(bounds)) result.push_back(order_[k]);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}
std::optional<Bounds> BoardWorld::line_candidate_bounds(const Vector3& start, const Vector3& end, float radius) const {
    if (!std::isfinite(radius) || radius < 0.f) return std::nullopt;
    const float span = max_rs(max_rs(std::fabs(end.x - start.x), std::fabs(end.y - start.y)), std::fabs(end.z - start.z));
    const std::array<Vector3, 2> points{start, end};
    const auto b = Bounds::from_points(points);
    if (!b) return std::nullopt;
    return conservative_bounds(*b, radius + maximum_fatness_ + maximum_triangle_margin_ + span * kThinMargin);
}
std::vector<std::pair<std::size_t, std::size_t>> BoardWorld::candidate_ranges(const std::optional<Bounds>& bounds) const {
    if (!bounds || !bounds->valid()) return {{0, triangles_.size()}};
    float scale = 1.f;
    for (const float v : {bounds->min.x, bounds->min.y, bounds->min.z, bounds->max.x, bounds->max.y, bounds->max.z})
        scale = max_rs(scale, std::fabs(v));
    const Bounds expanded = bounds->expanded(maximum_fatness_ + maximum_triangle_margin_ + scale * kEightEpsilon);
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    for (const std::size_t i : query_index(expanded))
        ranges.emplace_back(metadata_.meshes[i].triangle_range.start, metadata_.meshes[i].triangle_range.end);
    return ranges;
}
std::vector<std::size_t> BoardWorld::line_candidates(const Vector3& start, const Vector3& end, float radius) const {
    const ::skate3::viewer::frame_profile::Scope profile_lc(::skate3::viewer::frame_profile::line_candidates); // HOST diagnostic
    const std::optional<Bounds> bounds = line_candidate_bounds(start, end, radius);
    std::vector<std::size_t> out;
    if (bounds && bounds->valid() && !triangle_nodes_.empty()) { // the same set as the mesh walk (see triangle_nodes_)
        float scale = 1.f;
        for (const float v : {bounds->min.x, bounds->min.y, bounds->min.z, bounds->max.x, bounds->max.y, bounds->max.z})
            scale = max_rs(scale, std::fabs(v));
        const Bounds expanded = bounds->expanded(maximum_fatness_ + maximum_triangle_margin_ + scale * kEightEpsilon);
        std::size_t stack[128];
        std::size_t top = 0;
        stack[top++] = 0;
        while (top) {
            const Node& node = triangle_nodes_[stack[--top]];
            if (!node.bounds.overlaps(*bounds)) continue;
            if (!node.leaf) {
                stack[top++] = node.right;
                stack[top++] = node.left;
                continue;
            }
            for (std::size_t k = node.begin; k < node.end; ++k) {
                const std::uint32_t i = triangle_order_[k];
                if (triangle_bounds_[i].overlaps(*bounds) && metadata_.meshes[triangle_mesh_[i]].local_bounds.overlaps(expanded)) out.push_back(i);
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    }
    return line_candidates_mesh_walk(start, end, radius);
}
std::vector<std::size_t> BoardWorld::line_candidates_mesh_walk(const Vector3& start, const Vector3& end, float radius) const {
    const std::optional<Bounds> bounds = line_candidate_bounds(start, end, radius);
    std::vector<std::size_t> out;
    for (const auto& [first, last] : candidate_ranges(bounds))
        for (std::size_t i = first; i < last; ++i)
            if (!bounds || triangle_bounds_[i].overlaps(*bounds)) out.push_back(i);
    return out;
}
std::vector<std::size_t> BoardWorld::candidate_mesh_indices(const std::optional<Bounds>& bounds) const {
    if (!bounds || !bounds->valid()) {
        std::vector<std::size_t> all(metadata_.meshes.size());
        for (std::size_t i = 0; i < all.size(); ++i) all[i] = i;
        return all;
    }
    return query_index(conservative_bounds(*bounds, maximum_fatness_ + maximum_triangle_margin_));
}

BoardWorld retail_collision_world(const CollisionAsset& asset, std::size_t* invalid) {
    if (invalid) *invalid = 0;
    std::vector<WorldTriangle> triangles;
    QueryMetadata metadata;
    triangles.reserve(asset.triangles.size());
    metadata.packed_surfaces.reserve(asset.triangles.size());
    const auto& source = asset.triangles;
    const auto points_of = [](const Triangle& t) {
        return std::array<Vector3, 3>{Vector3{t.points[0].x, t.points[0].y, t.points[0].z}, Vector3{t.points[1].x, t.points[1].y, t.points[1].z},
                                      Vector3{t.points[2].x, t.points[2].y, t.points[2].z}};
    };
    // HOST performance (research/PERFORMANCE.md): from_vertices for every source triangle on workers; it returns WorldTriangle{points,
    // surface} when it accepts one, so the loop below builds that from the flag.
    std::vector<std::uint8_t> accepted(source.size());
    for_chunks(source.size(), [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) accepted[i] = WorldTriangle::from_vertices(points_of(source[i]), source[i].surface).has_value();
    });
    std::size_t cursor = 0;
    while (cursor < source.size()) {
        // Preserve cluster order and partition further only for group filters.
        const std::size_t start = triangles.size();
        const Triangle& first = source[cursor];
        while (cursor < source.size() && source[cursor].mesh == first.mesh && source[cursor].cluster == first.cluster &&
               source[cursor].group == first.group) {
            const Triangle& t = source[cursor];
            const bool triangle = accepted[cursor] != 0;
            ++cursor;
            if (!triangle) {
                // The Rust reference errs (retail RWCM never holds one). The port's own triangle soups can: the fused skate.Park
                // (park_fuse keeps slivers 82AC75B8 rejects) took the game down when "Back Lot Park - Full" loaded. With `invalid`
                // such a triangle is left out and counted (HOST; INFERRED: TU3's query builds no volume for it, so it never hits).
                if (!invalid) throw std::runtime_error("Invalid RWCM collision triangle");
                ++*invalid;
                continue;
            }
            triangles.push_back(WorldTriangle{points_of(t), t.surface});
            metadata.packed_surfaces.push_back(t.surface);
        }
        if (triangles.size() == start) continue; // every triangle of the run left out
        // Bounds::from_points over the run's vertices in order, without copying them out (the same fold)
        const auto bounds = [&]() -> std::optional<Bounds> {
            std::optional<Bounds> b;
            for (std::size_t i = start; i < triangles.size(); ++i)
                for (const Vector3& p : triangles[i].vertices) {
                    if (!finite(p)) return std::nullopt;
                    if (!b) { b = Bounds{p, p}; continue; }
                    b->min = {min_rs(b->min.x, p.x), min_rs(b->min.y, p.y), min_rs(b->min.z, p.z)};
                    b->max = {max_rs(b->max.x, p.x), max_rs(b->max.y, p.y), max_rs(b->max.z, p.z)};
                }
            return b;
        }();
        if (!bounds) throw std::runtime_error("Invalid RWCM cluster bounds");
        QueryMesh mesh;
        mesh.triangle_range = {start, triangles.size()};
        mesh.local_bounds = *bounds;
        // Native static registration uses matchingID -1; the unit group only splits
        // clusters and must not filter actor queries.
        mesh.matching_group = -1;
        mesh.pool = QueryPool::Ground;
        metadata.meshes.push_back(mesh);
    }
    metadata.island_flags = 0;
    return BoardWorld(std::move(triangles), std::move(metadata));
}
void split_query_runs(std::vector<Triangle>& triangles, std::size_t first, std::size_t max_triangles, float max_extent) {
    if (first >= triangles.size()) return;
    // New ids from a range no retail mesh index reaches, and never the id just before `first` (runs only compare neighbours).
    std::uint32_t id = 0x40000000u;
    if (first > 0 && triangles[first - 1].mesh >= id) id = triangles[first - 1].mesh + 1u;
    std::size_t count = 0;
    float lo[3]{}, hi[3]{};
    std::uint32_t source_mesh{}, source_cluster{};
    std::uint16_t source_group{};
    for (std::size_t i = first; i < triangles.size(); ++i) {
        Triangle& t = triangles[i];
        float tlo[3], thi[3];
        for (int a = 0; a < 3; ++a) {
            const auto c = [&](const ::skate3::Vec3& p) { return a == 0 ? p.x : a == 1 ? p.y : p.z; };
            tlo[a] = std::min({c(t.points[0]), c(t.points[1]), c(t.points[2])});
            thi[a] = std::max({c(t.points[0]), c(t.points[1]), c(t.points[2])});
        }
        bool start = count == 0 || count >= max_triangles || t.mesh != source_mesh || t.cluster != source_cluster || t.group != source_group;
        for (int a = 0; a < 3 && !start; ++a) start = std::max(hi[a], thi[a]) - std::min(lo[a], tlo[a]) > max_extent;
        if (start) {
            if (count) ++id;
            count = 0;
            source_mesh = t.mesh; source_cluster = t.cluster; source_group = t.group;
            for (int a = 0; a < 3; ++a) { lo[a] = tlo[a]; hi[a] = thi[a]; }
        } else {
            for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], tlo[a]); hi[a] = std::max(hi[a], thi[a]); }
        }
        ++count;
        t.mesh = id;
        t.cluster = 0;
    }
}
} // namespace board_world

// ================================================================ StaticScene (world.rs)
namespace contact_toolkit {
namespace {
using board_world::QueryPool;
bool matches(std::int32_t a, std::int32_t b) { return a == -1 || b == -1 || a == b; }
Vector vector4(const std::array<float, 3>& v) { return {v[0], v[1], v[2], 0.f}; }
float world_dot(const Vector& a, const Vector& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// 82761698: full edge-cross-axis, coordinate-axis, and face-plane separation.
bool triangle_box(const std::array<Vector, 3>& vertices, const Vector& center, float radius) {
    using detail::cross;
    using detail::sub;
    const std::array<Vector, 3> v{sub(vertices[0], center), sub(vertices[1], center), sub(vertices[2], center)};
    const std::array<Vector, 3> edges{sub(v[1], v[0]), sub(v[2], v[1]), sub(v[0], v[2])};
    const std::array<Vector, 3> axes{Vector{1.f, 0.f, 0.f, 0.f}, Vector{0.f, 1.f, 0.f, 0.f}, Vector{0.f, 0.f, 1.f, 0.f}};
    const auto separated = [&](const Vector& axis) {
        const float p0 = world_dot(v[0], axis), p1 = world_dot(v[1], axis), p2 = world_dot(v[2], axis);
        const float extent = std::fma(std::fabs(axis[2]), radius, std::fma(std::fabs(axis[1]), radius, std::fabs(axis[0]) * radius));
        return min_rs(min_rs(p0, p1), p2) > extent || max_rs(max_rs(p0, p1), p2) < -extent;
    };
    for (const Vector& edge : edges)
        for (const Vector& axis : axes)
            if (separated(cross(edge, axis))) return false;
    for (const Vector& axis : axes)
        if (separated(axis)) return false;
    return !separated(cross(edges[0], edges[1]));
}
std::array<std::array<float, 3>, 3> vertex_arrays(const board_world::WorldTriangle& t) {
    return {arr(t.vertices[0]), arr(t.vertices[1]), arr(t.vertices[2])};
}
} // namespace

StaticScene::StaticScene(const board_world::BoardWorld& world) : world_(&world), metadata_(&world.query_metadata()) {}

std::vector<QueryPool> StaticScene::pools() const {
    std::vector<QueryPool> out{QueryPool::Ground, QueryPool::Island};
    if (metadata_->island_flags == 3) out.push_back(QueryPool::Conditional);
    return out;
}

std::vector<std::optional<ground_query::LineHit>> StaticScene::lines(std::span<const ground_query::Line> requests,
                                                                    std::int32_t matching_group) const {
    std::vector<std::optional<ground_query::LineHit>> output(requests.size());
    for (const QueryPool pool : pools()) {
        for (std::size_t k = 0; k < requests.size(); ++k) {
            const ground_query::Line& request = requests[k];
            const LineProbe probe{lanes(request.start), lanes(request.end), request.radius};
            if (const std::optional<LineHit> hit = line(pool, probe, matching_group, 0)) {
                if (!output[k] || hit->fraction < output[k]->fraction)
                    output[k] = ground_query::LineHit{vec3(hit->position), vec3(hit->normal), hit->fraction, hit->surface};
            }
        }
    }
    return output;
}

QueryResult StaticScene::trajectory(const QueryRequest& request, std::int32_t matching_group, std::uint32_t mesh_reject_mask) const {
    const Trajectory& t = request.trajectory;
    bool invalid = !std::isfinite(t.duration) || t.duration <= 0.f || !std::isfinite(request.radius) || request.radius <= 0.f ||
                   !std::isfinite(request.start_error) || request.start_error <= 0.f || !std::isfinite(request.end_error) ||
                   request.end_error <= 0.f;
    for (const Vector* v : {&t.position, &t.velocity, &t.acceleration})
        for (const float x : *v) invalid = invalid || !std::isfinite(x);
    if (invalid) throw std::runtime_error("Invalid offboard accelerated-trajectory request");
    QueryResult nearest = QueryResult::miss();
    for (const QueryPool pool : pools()) {
        const QueryResult result = trajectory::query_trajectory(
            request,
            [&](const Vector& start, const Vector& end, float radius) -> std::optional<trajectory::SurfaceHit> {
                const std::optional<LineHit> hit = line(pool, LineProbe{start, end, radius}, matching_group, mesh_reject_mask);
                if (!hit) return std::nullopt;
                trajectory::SurfaceHit s;
                s.position = hit->position;
                s.normal = hit->normal;
                s.transform = hit->mesh_frame;
                s.surface = hit->surface;
                s.geometry = hit->geometry;
                return s;
            },
            [&](const Vector& center, float radius) { return nearby(pool, center, radius, matching_group); });
        if (result.valid() && (!nearest.valid() || result.contact_time < nearest.contact_time)) nearest = result;
    }
    return nearest;
}

std::optional<LineHit> StaticScene::line(QueryPool pool, const LineProbe& probe, std::int32_t group, std::uint32_t reject) const {
    bool invalid = !std::isfinite(probe.radius) || probe.radius < 0.f;
    // The native packet has four SIMD lanes, but static collision consumes XYZ only.
    for (std::size_t i = 0; i < 3; ++i) invalid = invalid || !std::isfinite(probe.start[i]) || !std::isfinite(probe.end[i]);
    if (invalid) throw std::runtime_error("Invalid offboard swept-line request");
    const Vector delta = detail::sub(probe.end, probe.start);
    const float threshold = f32(0x37800000u);
    if (!(std::fabs(delta[0]) > threshold || std::fabs(delta[1]) > threshold || std::fabs(delta[2]) > threshold)) return std::nullopt;
    const Vector3 start = vec3(probe.start);
    const Vector3 end = vec3(probe.end);
    const std::array<float, 3> origin = arr(start);
    const std::array<float, 3> direction{delta[0], delta[1], delta[2]};
    float nearest = std::numeric_limits<float>::max();
    std::optional<LineHit> output;
    const auto bounds = world_->line_candidate_bounds(start, end, probe.radius);
    const std::vector<std::size_t> candidates = world_->line_candidates(start, end, probe.radius);
    const auto& triangles = world_->triangles();
    for (const std::size_t mesh_index : world_->candidate_mesh_indices(bounds)) {
        const board_world::QueryMesh& mesh = metadata_->meshes[mesh_index];
        if (mesh.pool != pool || !matches(group, mesh.matching_group) || (mesh.rejection_flags & reject) != 0) continue;
        const auto first = std::lower_bound(candidates.begin(), candidates.end(), mesh.triangle_range.start);
        const auto last = std::lower_bound(candidates.begin(), candidates.end(), mesh.triangle_range.end);
        for (auto it = first; it != last; ++it) {
            const std::size_t index = *it;
            const board_world::WorldTriangle& triangle = triangles[index];
            trajectory::TriangleLineHit hit;
            if (!trajectory::triangle_segment(hit, origin, direction, vertex_arrays(triangle), probe.radius, 0.f)) continue;
            // 82771D08 retains the authored packed surface, including water.
            const float lower = -hit.fraction >= 0.f ? 0.f : hit.fraction;
            const float fraction = 1.f - lower >= 0.f ? lower : 1.f;
            if (fraction < nearest) {
                nearest = fraction;
                const board_world::AffineTransform& transform = mesh.local_to_world;
                output = LineHit{lanes(vec3(hit.position)),
                                 triangle_normal({lanes(triangle.vertices[0]), lanes(triangle.vertices[1]), lanes(triangle.vertices[2])}),
                                 fraction,
                                 metadata_->packed_surfaces[index],
                                 Frame{vector4(transform.columns[0]), vector4(transform.columns[1]), vector4(transform.columns[2]),
                                       lanes(transform.translation)},
                                 mesh.geometry};
            }
        }
    }
    // Ground pool: BoardWorld external lines are empty in single player.
    return output;
}

std::vector<std::array<Vector, 3>> StaticScene::nearby(QueryPool pool, const Vector& center, float radius, std::int32_t group) const {
    // Ground pool: BoardWorld external nearby triangles are empty in single player.
    std::vector<std::array<Vector, 3>> output;
    output.reserve(64);
    // 82770E00 does not apply the trajectory mesh rejection mask here.
    const Vector3 c = vec3(center);
    const auto bounds = world_->line_candidate_bounds(c, c, radius);
    const std::vector<std::size_t> candidates = world_->line_candidates(c, c, radius);
    const auto& triangles = world_->triangles();
    for (const std::size_t mesh_index : world_->candidate_mesh_indices(bounds)) {
        const board_world::QueryMesh& mesh = metadata_->meshes[mesh_index];
        if (mesh.pool != pool || !matches(group, mesh.matching_group)) continue;
        const auto first = std::lower_bound(candidates.begin(), candidates.end(), mesh.triangle_range.start);
        const auto last = std::lower_bound(candidates.begin(), candidates.end(), mesh.triangle_range.end);
        for (auto it = first; it != last; ++it) {
            const board_world::WorldTriangle& t = triangles[*it];
            const std::array<Vector, 3> vertices{lanes(t.vertices[0]), lanes(t.vertices[1]), lanes(t.vertices[2])};
            if (triangle_box(vertices, center, radius)) {
                output.push_back(vertices);
                if (output.size() == 64) return output;
            }
        }
    }
    return output;
}

QueryResults StaticScene::execute(const Batch& batch) const {
    QueryResults results;
    results.trajectories = {QueryResult::miss(), QueryResult::miss(), QueryResult::miss()};
    results.lines.assign(batch.lines.size(), std::nullopt);
    for (const QueryPool pool : pools()) {
        // 8276EE88 chooses strict smallest nonnegative time, retaining the first pool on
        // ties. Normal refinement belongs to that same pool.
        for (std::size_t k = 0; k < 3; ++k) {
            const QueryRequest& request = batch.trajectories[k];
            const Vector start = request.trajectory.position;
            Vector end{};
            for (std::size_t i = 0; i < 4; ++i) end[i] = start[i] + request.trajectory.velocity[i];
            const QueryResult result = query_sweep(
                LineProbe{start, end, request.radius},
                [&](const LineProbe& probe) { return line(pool, probe, batch.matching_group, batch.mesh_reject_mask); },
                [&](const Vector& center, float radius) { return nearby(pool, center, radius, batch.matching_group); });
            QueryResult& output = results.trajectories[k];
            if (result.valid() && (!output.valid() || result.contact_time < output.contact_time)) output = result;
        }
        for (std::size_t k = 0; k < batch.lines.size(); ++k) {
            if (const std::optional<LineHit> hit = line(pool, batch.lines[k], batch.matching_group, batch.mesh_reject_mask)) {
                if (!results.lines[k] || hit->fraction < results.lines[k]->fraction) results.lines[k] = hit;
            }
        }
    }
    results.edges = edges(batch);
    return results;
}

// 82D81610 bounds and 82C1EAD8 ordinary static-edge traversal / capacity.
std::vector<std::array<Vector, 2>> StaticScene::edges(const Batch& batch) const {
    const Input& input = batch.input;
    Vector center{}, extent{};
    for (std::size_t i = 0; i < 4; ++i) {
        center[i] = std::fma(input.up[i], 0.29999998f, std::fma(input.forward[i], 0.89999998f, input.position[i]));
        extent[i] = std::fma(std::fabs(input.forward[i]), 0.89999998f, std::fma(std::fabs(input.up[i]), 1.1f, std::fabs(input.right[i]) * 0.037500001f));
    }
    std::vector<std::array<Vector, 2>> out;
    if (const auto& box_test = world_->grind_box_test()) { // ==== drop-in ==== 82D81610's BoxTest 82C1EAD8 over the grind data
        const board_world::Bounds query{{center[0] - extent[0], center[1] - extent[1], center[2] - extent[2]},
                                        {center[0] + extent[0], center[1] + extent[1], center[2] + extent[2]}};
        return box_test(query);
    }
    for (const board_world::EdgeSegment& edge : metadata_->static_edges) {
        if (out.size() == 40) break;
        const Vector min = lanes(edge.local_bounds.min);
        const Vector max = lanes(edge.local_bounds.max);
        bool overlap = true;
        for (std::size_t i = 0; i < 3; ++i) overlap = overlap && center[i] - extent[i] <= max[i] && min[i] <= center[i] + extent[i];
        if (overlap) out.push_back({lanes(edge.start), lanes(edge.end)});
    }
    return out;
}
} // namespace contact_toolkit

// ================================================================ ground_query.rs (skate-game)
namespace ground_query_scene {
namespace transform {
namespace {
Vector3 madd(const Vector3& a, float s, const Vector3& b) { return {std::fma(a.x, s, b.x), std::fma(a.y, s, b.y), std::fma(a.z, s, b.z)}; }
Vector3 abs3(const Vector3& v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
} // namespace
Vector3 add(const Vector3& a, const Vector3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vector3 sub(const Vector3& a, const Vector3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vector3 scale(const Vector3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vector3 point(const ground_query::Frame& f, const Vector3& p) { return madd(f.forward, p.z, madd(f.up, p.y, madd(f.right, p.x, f.position))); }
Bounds bounds(const ground_query::Frame& f, const Bounds& b) {
    const Vector3 c = point(f, scale(add(b.max, b.min), 0.5f));
    const Vector3 half = scale(sub(b.max, b.min), 0.5f);
    const Vector3 e = madd(abs3(f.forward), half.z, madd(abs3(f.up), half.y, scale(abs3(f.right), half.x)));
    return Bounds{sub(c, e), add(c, e)};
}
bool overlaps(const Bounds& a, const Bounds& b) {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y && a.min.z <= b.max.z && a.max.z >= b.min.z;
}
bool matches(std::int32_t a, std::int32_t b) { return a == -1 || b == -1 || a == b; }
// 82ACA4E0..550: face is formed from decoded WORLD vertices and refined twice.
Vector3 face(const std::array<Vector3, 3>& v) {
    const Vector3 u = sub(v[1], v[0]);
    const Vector3 w = sub(v[2], v[0]);
    const Vector3 n{std::fma(-u.z, w.y, u.y * w.z), std::fma(-u.x, w.z, u.z * w.x), std::fma(-u.y, w.x, u.x * w.y)};
    const float q = std::fma(n.z, n.z, std::fma(n.y, n.y, n.x * n.x));
    float r = 1.0f / std::sqrt(q);
    for (int i = 0; i < 2; ++i) r = std::fma(r * 0.5f, std::fma(-q, r * r, 1.0f), r);
    return scale(n, r);
}
} // namespace transform

namespace lines {
namespace {
struct LineCast {
    explicit LineCast(const ground_query::Line& line) : line(line), delta(transform::sub(line.end, line.start)) {
        if (!std::isfinite(line.radius) || line.radius < 0.f) throw std::runtime_error("Invalid Biped line radius");
    }

    bool active() const {
        const float threshold = f32(0x37800000u);
        return std::fabs(delta.x) > threshold || std::fabs(delta.y) > threshold || std::fabs(delta.z) > threshold;
    }

    Bounds bounds() const {
        const auto low = [&](float a, float b) { return min_rs(a, b) - line.radius; };
        const auto high = [&](float a, float b) { return max_rs(a, b) + line.radius; };
        return {{low(line.start.x, line.end.x), low(line.start.y, line.end.y), low(line.start.z, line.end.z)},
                {high(line.start.x, line.end.x), high(line.start.y, line.end.y), high(line.start.z, line.end.z)}};
    }

    void consider(const ground_query::Frame& frame, const board_world::WorldTriangle& triangle, std::uint16_t surface) {
        const auto& source = triangle.vertices;
        const std::array<Vector3, 3> vertices{transform::point(frame, source[0]), transform::point(frame, source[1]),
                                              transform::point(frame, source[2])};
        trajectory::TriangleLineHit hit;
        if (!trajectory::triangle_segment(hit, arr(line.start), arr(delta), {arr(vertices[0]), arr(vertices[1]), arr(vertices[2])},
                                          line.radius, 0.f))
            return;
        // Native outer leaf uses fsel, including its unordered choice.
        const float lower = -hit.fraction >= 0.f ? 0.f : hit.fraction;
        const float fraction = 1.f - lower >= 0.f ? lower : 1.f;
        if (!best || fraction < best->fraction)
            best = ground_query::LineHit{vec3(hit.position), transform::face(vertices), fraction, surface};
    }

    const ground_query::Line& line;
    Vector3 delta;
    std::optional<ground_query::LineHit> best;
};
} // namespace

std::array<std::optional<ground_query::LineHit>, 7> query(const Scene& scene, const ground_query::GroundQueryPacket& packet) {
    return query_pools({scene.ground_pool, scene.island_pool, scene.island_flags == 3 ? scene.conditional_pool : std::span<const Mesh>{}},
                       packet);
}
std::array<std::optional<ground_query::LineHit>, 7> query_pools(const std::array<std::span<const Mesh>, 3>& pools,
                                                                const ground_query::GroundQueryPacket& packet) {
    for (const auto pool : pools)
        for (const Mesh& mesh : pool)
            if (mesh.triangles.size() != mesh.surfaces.size())
                throw std::runtime_error("Biped query mesh lacks exact per-triangle packed surfaces");
    std::array<std::optional<ground_query::LineHit>, 7> output{};
    for (std::size_t index = 0; index < packet.lines.size(); ++index) {
        LineCast cast(packet.lines[index]);
        if (!cast.active()) continue;
        const Bounds bounds = cast.bounds();
        for (const auto pool : pools) {
            for (const Mesh& mesh : pool) {
                if (!transform::matches(packet.context.matching_id_2952, mesh.matching_group) ||
                    !transform::overlaps(transform::bounds(mesh.world_to_local, bounds), mesh.local_bounds))
                    continue;
                for (std::size_t k = 0; k < mesh.triangles.size(); ++k)
                    cast.consider(mesh.local_to_world, mesh.triangles[k], mesh.surfaces[k]);
            }
        }
        output[index] = cast.best;
    }
    return output;
}
} // namespace lines

namespace edges {
namespace {
void append(std::vector<ground_query::Edge>& output, std::span<const Segment> segments, const ground_query::Frame& frame, const Bounds& query) {
    for (const Segment& segment : segments) {
        if (output.size() == 40) break;
        if (transform::overlaps(transform::bounds(frame, segment.local_bounds), query))
            output.push_back(ground_query::Edge{transform::point(frame, segment.edge.start), transform::point(frame, segment.edge.end)});
    }
}
void body(std::vector<ground_query::Edge>& output, const EdgeBody& body, const Bounds& query) {
    if (transform::overlaps(transform::bounds(body.local_to_world, body.local_bounds), query))
        append(output, body.segments, body.local_to_world, query);
}
} // namespace
std::vector<ground_query::Edge> candidates(const Scene& scene, const ground_query::EdgeSearch& search) {
    const Bounds query{search.min, search.max};
    std::vector<ground_query::Edge> output;
    output.reserve(40);
    if (scene.grind_box_test) { // ==== drop-in ==== 82D32808's BoxTest 82C1EAD8 (static grind data, then the placed providers)
        for (const auto& edge : (*scene.grind_box_test)(board_world::Bounds{query.min, query.max}))
            output.push_back(ground_query::Edge{{edge[0][0], edge[0][1], edge[0][2]}, {edge[1][0], edge[1][1], edge[1][2]}});
    } else
        append(output, scene.static_edges, ground_query::IDENTITY, query);
    if (!scene.primary_edges.alternate) {
        const Vector3 center = transform::scale(transform::add(query.min, query.max), 0.5f);
        for (const auto provider : {scene.primary_edges.dynamic, scene.primary_edges.vehicles}) {
            for (const EdgeBody& entry : provider) {
                const Vector3 d = transform::sub(entry.local_to_world.position, center);
                const float squared = std::fma(d.z, d.z, std::fma(d.y, d.y, d.x * d.x));
                if (squared >= 225.f) continue;
                // 82C4C4E0 checks individual segment bounds, no asset bound gate.
                append(output, entry.segments, entry.local_to_world, query);
                if (output.size() == 40) break;
            }
        }
    } else {
        for (const AlternateRecord& record : scene.primary_edges.records) {
            if (!record.enabled) continue;
            const std::size_t choice = (search.context.selection_flags_2948 & 2u) != 0 ? 1 : 0;
            if (const auto& selected = record.choices[choice]) {
                if (transform::matches(search.context.matching_id_2952, selected->second)) body(output, *selected->first, query);
            }
        }
    }
    std::vector<const IndexedEdgeBody*> ordered;
    for (const IndexedEdgeBody& entry : scene.indexed_edges) ordered.push_back(&entry);
    std::stable_sort(ordered.begin(), ordered.end(), [](const IndexedEdgeBody* a, const IndexedEdgeBody* b) { return a->id < b->id; });
    for (const IndexedEdgeBody* entry : ordered)
        if (!entry->disabled) body(output, *entry->body, query);
    return output;
}
} // namespace edges

std::vector<ground_query::Edge> Scene::edge_candidates(const ground_query::EdgeSearch& search) const { return edges::candidates(*this, search); }
std::array<std::optional<ground_query::LineHit>, 7> Scene::query_lines(const ground_query::GroundQueryPacket& packet) const {
    return lines::query(*this, packet);
}

std::array<std::optional<ground_query::LineHit>, 7> WorldScene::query_lines(const ground_query::GroundQueryPacket& packet) const {
    using board_world::QueryPool;
    const auto& metadata = world_->query_metadata();
    const auto& triangles = world_->triangles();
    std::array<std::optional<ground_query::LineHit>, 7> output{};
    for (std::size_t index = 0; index < packet.lines.size(); ++index) {
        const auto& line = packet.lines[index];
        lines::LineCast cast(line);
        if (!cast.active()) continue;
        // BoardWorld validates identity transforms for its static meshes. Keep the exact
        // Biped mesh gate and use the existing conservative triangle index within it.
        const Bounds local = transform::bounds(ground_query::IDENTITY, cast.bounds());
        // The thick sweep can report a face hit outside the line's radius-expanded
        // bounds (the parallel face case). Keep the original mesh walk for that probe.
        const bool thin = line.radius == 0.f;
        const auto candidates = thin ? world_->line_candidates(line.start, line.end, line.radius)
                                     : world_->candidate_mesh_indices(world_->line_candidate_bounds(line.start, line.end, line.radius));
        const auto eligible = [&](const board_world::QueryMesh& mesh, QueryPool pool) {
            return mesh.pool == pool && transform::matches(packet.context.matching_id_2952, mesh.matching_group) &&
                   transform::overlaps(local, {mesh.local_bounds.min, mesh.local_bounds.max});
        };
        const auto consider = [&](std::size_t candidate) {
            cast.consider(ground_query::IDENTITY, triangles[candidate], metadata.packed_surfaces[candidate]);
        };
        // Equal fractions retain the first hit in pool and canonical triangle order.
        for (const QueryPool pool : {QueryPool::Ground, QueryPool::Island, QueryPool::Conditional}) {
            if (pool == QueryPool::Conditional && metadata.island_flags != 3) continue;
            for (const auto candidate : candidates) {
                if (thin) {
                    if (eligible(world_->mesh_for_triangle(candidate), pool)) consider(candidate);
                } else {
                    const auto& mesh = metadata.meshes[candidate];
                    if (!eligible(mesh, pool)) continue;
                    for (std::size_t i = mesh.triangle_range.start; i < mesh.triangle_range.end; ++i)
                        consider(i);
                }
            }
        }
        output[index] = cast.best;
    }
    return output;
}

std::vector<ground_query::Edge> SceneService::edge_candidates(const ground_query::EdgeSearch& search) const {
    return with_world_scene(*world, PrimaryEdges::normal({}, {}), {}, [&](const WorldScene& scene) { return scene.edge_candidates(search); });
}
std::array<std::optional<ground_query::LineHit>, 7> SceneService::query_lines(const ground_query::GroundQueryPacket& packet) const {
    // BoardWorld external lines (network / mod solids) are empty in single player.
    return WorldScene(*world, {}).query_lines(packet);
}
} // namespace ground_query_scene

// ================================================================ ground_geometry.rs
namespace ground_geometry {
State State::load(const anim::StockCollections& data) {
    State s;
    // 82C209E4 and Skate2 GetGeometryCollisionOffset 82CFABD8: physics_grinds layout 636,
    // full key CBFEFFEA12F4CC27.
    s.collision_offset_ = data.real("physics_grinds", "default", "DeckCenterToTruck");
    return s;
}
ground_query::GroundAdjustment State::consume(const ground_query::ConsumeInput& input) {
    std::optional<ground_query::GroundGeometry> geometry;
    if (pending_) geometry = ground_query::interpret_hits(pending_->first, pending_->second, rust_reference_line_4);
    pending_.reset();
    return ground_query::consume_geometry(input, geometry);
}
void State::submit(const board_world::BoardWorld& world, const Frame& frame, const Vector& velocity, const ground_query::QueryContext& context,
                   std::uint32_t flags_2488) {
    const ground_query::Frame f = query_frame(frame);
    const ground_query::EdgeSearch search = ground_query::edge_search(f, context, xyz(velocity), flags_2488);
    const ground_query_scene::SceneService service{&world};
    std::optional<::skate3::viewer::frame_profile::Scope> profile_edges;profile_edges.emplace(::skate3::viewer::frame_profile::geo_edges); // HOST diagnostic
    const std::vector<ground_query::Edge> candidates = service.edge_candidates(search);
    profile_edges.reset();
    if (const auto selection = ground_query::select_edge(search, candidates)) {
        if (const auto packet = ground_query::prepare_packet(f, context, *selection, collision_offset_)) {
            // 82C20BF0 starts the real batch during Sync. Host execution may be synchronous,
            // but interpretation / publication waits for PreUpdate.
            std::optional<::skate3::viewer::frame_profile::Scope> profile_lines;profile_lines.emplace(::skate3::viewer::frame_profile::geo_lines); // HOST diagnostic
            const auto hits = service.query_lines(*packet);
            profile_lines.reset();
            pending_.emplace(*packet, hits);
        }
    }
    // 82D321CC: no selected edge means no submit, not a fabricated query.
}
ground_query::Frame query_frame(const Frame& frame) {
    return ground_query::Frame{xyz(frame[0]), xyz(frame[1]), xyz(frame[2]), xyz(frame[3])};
}
Vector3 xyz(const Vector& v) { return {v[0], v[1], v[2]}; }
Vector lanes(const Vector3& v) { return {v.x, v.y, v.z, 0.f}; }
Frame native_frame(const ground_query::Frame& frame) { return {lanes(frame.right), lanes(frame.up), lanes(frame.forward), lanes(frame.position)}; }
} // namespace ground_geometry

} // namespace skate3::viewer::reference::offboard
