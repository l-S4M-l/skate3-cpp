#include "skate3/collision.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string_view>

namespace skate3 {
namespace {
Vec3 subtract(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
float dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
float axis(Vec3 v, std::size_t i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }
Vec3 minimum(Vec3 a, Vec3 b) { return {std::min(a.x,b.x), std::min(a.y,b.y), std::min(a.z,b.z)}; }
Vec3 maximum(Vec3 a, Vec3 b) { return {std::max(a.x,b.x), std::max(a.y,b.y), std::max(a.z,b.z)}; }
bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool box_hit(Vec3 lo, Vec3 hi, Vec3 origin, Vec3 direction, float distance) {
    float near_distance = 0, far_distance = distance;
    for (std::size_t a = 0; a < 3; ++a) {
        const float d = axis(direction,a), o = axis(origin,a), low = axis(lo,a), high = axis(hi,a);
        if (d == 0) { if (o < low || o > high) return false; continue; }
        float first = (low-o)/d, last = (high-o)/d;
        if (first > last) std::swap(first,last);
        near_distance = std::max(near_distance,first); far_distance = std::min(far_distance,last);
        if (near_distance > far_distance) return false;
    }
    return true;
}
std::optional<RayHit> triangle_hit(const Triangle& triangle, std::uint32_t index, Vec3 origin, Vec3 direction, float distance, bool one_sided) {
    const auto edge1 = subtract(triangle.points[1],triangle.points[0]);
    const auto edge2 = subtract(triangle.points[2],triangle.points[0]);
    const auto p = cross(direction,edge2); const float determinant = dot(edge1,p);
    constexpr float epsilon = 1e-8f; // debug-query tolerance, not a retail contact constant
    if (one_sided && triangle.one_sided ? determinant <= epsilon : std::abs(determinant) <= epsilon) return {};
    const float inverse = 1.f/determinant;
    const auto relative = subtract(origin,triangle.points[0]);
    const float u = dot(relative,p)*inverse;
    if (u < 0 || u > 1) return {};
    const auto q = cross(relative,edge1); const float v = dot(direction,q)*inverse;
    if (v < 0 || u+v > 1) return {};
    const float t = dot(edge2,q)*inverse;
    if (t < 0 || t > distance) return {};
    const auto n = cross(edge1,edge2); const float length = std::sqrt(dot(n,n));
    if (!(length > 0)) return {};
    return RayHit{t, {origin.x+direction.x*t,origin.y+direction.y*t,origin.z+direction.z*t}, {n.x/length,n.y/length,n.z/length}, index};
}
}
void CollisionWorld::query(const Tree& tree, Vec3 low, Vec3 high, std::vector<std::uint32_t>& result) const {
    std::vector<std::uint32_t> stack;
    if(!tree.nodes.empty())stack.push_back(0);
    while(!stack.empty()) {
        const auto index=stack.back();stack.pop_back();const auto& n=tree.nodes[index];
        if(n.bounds.minimum.x>high.x||n.bounds.minimum.y>high.y||n.bounds.minimum.z>high.z||
           low.x>n.bounds.maximum.x||low.y>n.bounds.maximum.y||low.z>n.bounds.maximum.z)continue;
        if(!n.count){stack.push_back(n.right);stack.push_back(n.left);}
        else for(unsigned i=0;i<n.count;++i)result.push_back(tree.order[n.first+i]);
    }
}
std::vector<std::uint32_t> CollisionWorld::query_bounds(Vec3 low, Vec3 high) const {
    if(!finite(low)||!finite(high)||low.x>high.x||low.y>high.y||low.z>high.z)
        throw std::invalid_argument("Invalid broadphase bounds");
    std::vector<std::uint32_t> result;
    query(static_tree_,low,high,result);
    query(dynamic_tree_,low,high,result); // dynamic (object dropper / skate.Park) triangles: their own tree
    for(const auto& b:bodies_){ // the dynamic bodies (DMO props) where they are now: the body's box, then each triangle's
        if(b.bounds.minimum.x>high.x||b.bounds.minimum.y>high.y||b.bounds.minimum.z>high.z||
           low.x>b.bounds.maximum.x||low.y>b.bounds.maximum.y||low.z>b.bounds.maximum.z)continue;
        for(auto i=b.first;i<b.end;++i){
            const auto& p=asset_.triangles[i].points;
            const auto lo=minimum(minimum(p[0],p[1]),p[2]),hi=maximum(maximum(p[0],p[1]),p[2]);
            if(lo.x>high.x||lo.y>high.y||lo.z>high.z||low.x>hi.x||low.y>hi.y||low.z>hi.z)continue;
            result.push_back(i);
        }
    }
    std::sort(result.begin(),result.end());return result;
}
CollisionWorld::CollisionWorld(CollisionAsset asset) : asset_(std::move(asset)) {
    if (asset_.triangles.size() > std::numeric_limits<std::uint32_t>::max()/2) throw std::runtime_error("Too many collision triangles");
    for (const auto& triangle : asset_.triangles) for (const auto point : triangle.points)
        if (!finite(point)) throw std::runtime_error("Nonfinite collision world");
    static_tree_.order.resize(asset_.triangles.size()); std::iota(static_tree_.order.begin(),static_tree_.order.end(),0u);
    if (!static_tree_.order.empty()) build_tree(static_tree_);
    static_count_ = asset_.triangles.size();
    static const bool verify = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_VERIFY_COLLISION_TREE") == 0 && v && *v == '1'; std::free(v); return on; }();
    if (verify) std::printf("COLLISION_TREE %s (%zu triangles)\n", static_tree_matches_serial_build() ? "matches the serial build" : "MISMATCH with the serial build", static_count_);
}
namespace {
// The nodes build() makes for n triangles: a leaf up to 8, else the node and its two halves (n / 2 left, the rest right).
std::uint32_t tree_nodes(std::uint32_t n, std::map<std::uint32_t, std::uint32_t>& memo) {
    if (n <= 8) return 1;
    if (const auto it = memo.find(n); it != memo.end()) return it->second;
    const std::uint32_t c = 1 + tree_nodes(n / 2, memo) + tree_nodes(n - n / 2, memo);
    memo.emplace(n, c);
    return c;
}
bool serial_tree_build() { // SKATE3_COLLISION_BUILD=serial: the old recursive build (A / B)
    static const bool serial = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_COLLISION_BUILD") == 0 && v && std::string_view(v) == "serial"; std::free(v); return on; }();
    return serial;
}
} // namespace
// HOST performance (research/PERFORMANCE.md): build()'s tree without push_back order: every subtree's node count is known from its
// triangle count, so the root of the right half sits at node_index + 1 + (nodes of the left half), as in build()'s pre-order. Each
// node runs build()'s own steps on its own [begin, end) of `order` (bounds, split axis, nth_element on the same total order, the
// centroids precomputed with the same expression), and subtrees of 32k+ triangles near the top run on other threads; disjoint ranges.
void CollisionWorld::build_tree(Tree& tree) {
    const auto n = static_cast<std::uint32_t>(tree.order.size());
    if (serial_tree_build()) { tree.nodes.clear(); build(tree, 0, n); return; }
    // Every subtree size is floor or ceil of n / 2^k: the memo holds them all, read-only below.
    std::map<std::uint32_t, std::uint32_t> counts;
    tree.nodes.assign(tree_nodes(n, counts), Node{});
    build_into(tree, 0, n, 0, 0, counts);
}
void CollisionWorld::build_into(Tree& tree, std::uint32_t begin, std::uint32_t end, std::uint32_t node_index, unsigned depth,
                                const std::map<std::uint32_t, std::uint32_t>& counts) const {
    const float infinity = std::numeric_limits<float>::infinity();
    Bounds bounds{{infinity,infinity,infinity},{-infinity,-infinity,-infinity}};
    for (auto i = begin; i < end; ++i) for (auto point : asset_.triangles[tree.order[i]].points) {
        bounds.minimum = minimum(bounds.minimum,point); bounds.maximum = maximum(bounds.maximum,point);
    }
    tree.nodes[node_index] = {bounds,begin,end-begin,0,0};
    if (end-begin <= 8) return;
    const auto extent = subtract(bounds.maximum,bounds.minimum);
    const std::size_t split_axis = extent.x >= extent.y && extent.x >= extent.z ? 0 : extent.y >= extent.z ? 1 : 2;
    const auto middle = begin+(end-begin)/2;
    { // build()'s nth_element: the same comparisons on (centroid, index) pairs, so the same permutation of `order`
        std::vector<std::pair<float, std::uint32_t>> keyed(end - begin);
        for (auto i = begin; i < end; ++i) {
            const auto& p = asset_.triangles[tree.order[i]].points;
            keyed[i - begin] = {(axis(p[0],split_axis)+axis(p[1],split_axis)+axis(p[2],split_axis))/3.f, tree.order[i]};
        }
        std::nth_element(keyed.begin(), keyed.begin() + (middle - begin), keyed.end(), [](const auto& a, const auto& b) {
            return a.first == b.first ? a.second < b.second : a.first < b.first;
        });
        for (auto i = begin; i < end; ++i) tree.order[i] = keyed[i - begin].second;
    }
    const std::uint32_t half = middle - begin;
    const std::uint32_t left = node_index + 1, right = left + (half <= 8 ? 1u : counts.at(half));
    if (depth < 5 && end - begin >= 32768) {
        auto other = std::async(std::launch::async, [&] { build_into(tree, begin, middle, left, depth + 1, counts); });
        build_into(tree, middle, end, right, depth + 1, counts);
        other.get();
    } else {
        build_into(tree, begin, middle, left, depth + 1, counts);
        build_into(tree, middle, end, right, depth + 1, counts);
    }
    tree.nodes[node_index].left = left; tree.nodes[node_index].right = right; tree.nodes[node_index].count = 0;
}
bool CollisionWorld::static_tree_matches_serial_build() const {
    Tree serial;
    serial.order.resize(static_count_); std::iota(serial.order.begin(), serial.order.end(), 0u);
    if (!serial.order.empty()) const_cast<CollisionWorld*>(this)->build(serial, 0, static_cast<std::uint32_t>(serial.order.size()));
    if (serial.order != static_tree_.order || serial.nodes.size() != static_tree_.nodes.size()) return false;
    for (std::size_t i = 0; i < serial.nodes.size(); ++i) {
        const auto& a = serial.nodes[i]; const auto& b = static_tree_.nodes[i];
        const auto same = [](Vec3 x, Vec3 y) { return std::bit_cast<std::uint32_t>(x.x) == std::bit_cast<std::uint32_t>(y.x) &&
            std::bit_cast<std::uint32_t>(x.y) == std::bit_cast<std::uint32_t>(y.y) && std::bit_cast<std::uint32_t>(x.z) == std::bit_cast<std::uint32_t>(y.z); };
        if (!same(a.bounds.minimum, b.bounds.minimum) || !same(a.bounds.maximum, b.bounds.maximum) || a.first != b.first || a.count != b.count ||
            a.left != b.left || a.right != b.right) return false;
    }
    return true;
}
CollisionWorld::PrebuiltTree CollisionWorld::build_dynamic_tree(std::vector<Triangle> triangles, std::uint32_t first) {
    PrebuiltTree out;
    out.first = first;
    out.points.reserve(triangles.size());
    for (const auto& t : triangles) out.points.push_back(t.points);
    CollisionAsset asset; asset.triangles = std::move(triangles);
    CollisionWorld scratch(std::move(asset)); // its static tree: build_tree over indices 0..n-1
    out.tree = std::move(scratch.static_tree_);
    for (auto& index : out.tree.order) index += first;
    return out;
}
void CollisionWorld::set_dynamic(std::vector<Triangle> triangles, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies) {
    set_dynamic(std::move(triangles), std::move(bodies), nullptr);
}
void CollisionWorld::set_dynamic(std::vector<Triangle> triangles, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies, const PrebuiltTree* prebuilt) {
    ++generation_;
    for (const auto& t : triangles) for (const auto point : t.points)
        if (!finite(point)) throw std::runtime_error("Nonfinite dynamic collision triangle");
    std::sort(bodies.begin(), bodies.end());
    for (std::size_t i = 0; i < bodies.size(); ++i)
        if (bodies[i].first > bodies[i].second || bodies[i].second > triangles.size() || (i > 0 && bodies[i].first < bodies[i - 1].second))
            throw std::invalid_argument("Invalid dynamic body range");
    const auto base = static_cast<std::uint32_t>(static_count_);
    std::vector<bool> in_body(triangles.size(), false);
    for (const auto& [first, end] : bodies) for (auto i = first; i < end; ++i) in_body[i] = true;
    std::vector<std::uint32_t> input;
    input.reserve(triangles.size());
    for (std::uint32_t i = 0; i < triangles.size(); ++i) if (!in_body[i]) input.push_back(base + i);
    // The tree is a function of its input indices and their corner points only (build / build_into read nothing else): the same
    // indices holding the same points (bit for bit) give the same tree, so the built one is kept.
    bool keep_tree = !input.empty() && input == dynamic_tree_input_ && asset_.triangles.size() >= static_count_ + triangles.size();
    for (std::size_t k = 0; keep_tree && k < input.size(); ++k) {
        const auto& was = asset_.triangles[input[k]].points; const auto& now = triangles[input[k] - base].points;
        for (std::size_t c = 0; c < 3 && keep_tree; ++c)
            keep_tree = std::bit_cast<std::uint32_t>(was[c].x) == std::bit_cast<std::uint32_t>(now[c].x) &&
                        std::bit_cast<std::uint32_t>(was[c].y) == std::bit_cast<std::uint32_t>(now[c].y) &&
                        std::bit_cast<std::uint32_t>(was[c].z) == std::bit_cast<std::uint32_t>(now[c].z);
    }
    asset_.triangles.resize(static_count_);
    asset_.triangles.insert(asset_.triangles.end(), triangles.begin(), triangles.end());
    bodies_.clear();
    for (const auto& [first, end] : bodies) {
        if (first == end) continue;
        bodies_.push_back({base + first, base + end, bounds_of(base + first, base + end)});
    }
    static const bool trace = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_DYNAMIC_TREE_TRACE") == 0 && v && *v == '1'; std::free(v); return on; }(); // HOST diagnostic
    if (trace) std::printf("DYNAMIC_TREE %s: %zu tree triangles (%zu before), %zu body ranges\n", keep_tree ? "kept" : "rebuilt", input.size(), dynamic_tree_input_.size(), bodies_.size());
    if (keep_tree) return;
    // A prebuilt tree over exactly these indices (contiguous from its `first`) with the same points is the tree the build would make.
    bool take = prebuilt && !input.empty() && input.size() == prebuilt->points.size() && input.front() == prebuilt->first &&
                input.back() == prebuilt->first + static_cast<std::uint32_t>(input.size() - 1);
    for (std::size_t k = 0; take && k < input.size(); ++k) {
        const auto& was = prebuilt->points[k]; const auto& now = asset_.triangles[input[k]].points;
        for (std::size_t c = 0; c < 3 && take; ++c)
            take = std::bit_cast<std::uint32_t>(was[c].x) == std::bit_cast<std::uint32_t>(now[c].x) &&
                   std::bit_cast<std::uint32_t>(was[c].y) == std::bit_cast<std::uint32_t>(now[c].y) &&
                   std::bit_cast<std::uint32_t>(was[c].z) == std::bit_cast<std::uint32_t>(now[c].z);
    }
    if (trace && prebuilt) std::printf("DYNAMIC_TREE prebuilt tree %s\n", take ? "taken" : "not matching (built here)");
    dynamic_tree_ = {};
    dynamic_tree_input_ = std::move(input);
    if (take) { dynamic_tree_ = prebuilt->tree; return; }
    dynamic_tree_.order = dynamic_tree_input_;
    if (!dynamic_tree_.order.empty()) build_tree(dynamic_tree_);
}
bool CollisionWorld::move_dynamic(std::uint32_t first, std::span<const Triangle> triangles) {
    const auto it = std::lower_bound(bodies_.begin(), bodies_.end(), first, [](const Body& b, std::uint32_t f) { return b.first < f; });
    if (it == bodies_.end() || it->first != first || it->end - it->first != triangles.size()) return false;
    for (const auto& t : triangles) for (const auto point : t.points)
        if (!finite(point)) throw std::runtime_error("Nonfinite dynamic collision triangle");
    ++generation_;
    std::copy(triangles.begin(), triangles.end(), asset_.triangles.begin() + static_cast<std::ptrdiff_t>(first));
    it->bounds = bounds_of(it->first, it->end);
    return true;
}
CollisionWorld::Bounds CollisionWorld::bounds_of(std::uint32_t first, std::uint32_t end) const {
    const float infinity = std::numeric_limits<float>::infinity();
    Bounds bounds{{infinity,infinity,infinity},{-infinity,-infinity,-infinity}};
    for (auto i = first; i < end; ++i) for (const auto point : asset_.triangles[i].points) {
        bounds.minimum = minimum(bounds.minimum,point); bounds.maximum = maximum(bounds.maximum,point);
    }
    return bounds;
}
std::uint32_t CollisionWorld::build(Tree& tree, std::uint32_t begin, std::uint32_t end) {
    const float infinity = std::numeric_limits<float>::infinity();
    Bounds bounds{{infinity,infinity,infinity},{-infinity,-infinity,-infinity}};
    for (auto i = begin; i < end; ++i) for (auto point : asset_.triangles[tree.order[i]].points) {
        bounds.minimum = minimum(bounds.minimum,point); bounds.maximum = maximum(bounds.maximum,point);
    }
    const auto node_index = static_cast<std::uint32_t>(tree.nodes.size());
    tree.nodes.push_back({bounds,begin,end-begin,0,0});
    if (end-begin <= 8) return node_index;
    const auto extent = subtract(bounds.maximum,bounds.minimum);
    const std::size_t split_axis = extent.x >= extent.y && extent.x >= extent.z ? 0 : extent.y >= extent.z ? 1 : 2;
    const auto middle = begin+(end-begin)/2;
    auto centroid = [&](std::uint32_t i) {
        const auto& p = asset_.triangles[i].points;
        return (axis(p[0],split_axis)+axis(p[1],split_axis)+axis(p[2],split_axis))/3.f;
    };
    std::nth_element(tree.order.begin()+begin,tree.order.begin()+middle,tree.order.begin()+end,[&](auto a, auto b) {
        const auto ca = centroid(a), cb = centroid(b); return ca == cb ? a < b : ca < cb;
    });
    const auto left = build(tree,begin,middle), right = build(tree,middle,end);
    tree.nodes[node_index].left = left; tree.nodes[node_index].right = right; tree.nodes[node_index].count = 0;
    return node_index;
}
std::optional<float> CollisionWorld::sphere_cast(Vec3 o, Vec3 d, float max_distance, float r, bool include_bodies) const {
    if (!finite(o) || !finite(d) || !(max_distance >= 0) || !(r >= 0)) return std::nullopt;
    const auto in_body = [this](std::uint32_t index) { // bodies_ are sorted by first and disjoint
        const auto it = std::upper_bound(bodies_.begin(), bodies_.end(), index, [](std::uint32_t i, const Body& b) { return i < b.first; });
        return it != bodies_.begin() && index < std::prev(it)->end;
    };
    const Vec3 end{o.x + d.x * max_distance, o.y + d.y * max_distance, o.z + d.z * max_distance};
    const Vec3 lo{std::min(o.x, end.x) - r, std::min(o.y, end.y) - r, std::min(o.z, end.z) - r};
    const Vec3 hi{std::max(o.x, end.x) + r, std::max(o.y, end.y) + r, std::max(o.z, end.z) + r};
    float best = max_distance;
    bool hit = false;
    const auto take = [&](float t) { if (t >= 0.f && t < best) { best = t; hit = true; } };
    // ray (o + t d) against a sphere of radius r at c: the smaller root
    const auto sphere = [&](Vec3 c) {
        const Vec3 m = subtract(o, c);
        const float b = dot(m, d), cc = dot(m, m) - r * r;
        if (cc <= 0.f) { take(0.f); return; }
        const float disc = b * b - cc;
        if (disc < 0.f || b > 0.f) return;
        take(-b - std::sqrt(disc));
    };
    // ray against the cylinder of radius r around segment a-b (between its end caps)
    const auto capsule = [&](Vec3 a, Vec3 b) {
        const Vec3 ab = subtract(b, a), ao = subtract(o, a);
        const float ab2 = dot(ab, ab);
        if (!(ab2 > 0.f)) return;
        const Vec3 dp{d.x - ab.x * dot(d, ab) / ab2, d.y - ab.y * dot(d, ab) / ab2, d.z - ab.z * dot(d, ab) / ab2};
        const Vec3 op{ao.x - ab.x * dot(ao, ab) / ab2, ao.y - ab.y * dot(ao, ab) / ab2, ao.z - ab.z * dot(ao, ab) / ab2};
        const float qa = dot(dp, dp), qb = 2.f * dot(dp, op), qc = dot(op, op) - r * r;
        if (!(qa > 1e-12f)) return;
        const float disc = qb * qb - 4.f * qa * qc;
        if (disc < 0.f) return;
        const float t = (-qb - std::sqrt(disc)) / (2.f * qa);
        const float s = dot(Vec3{ao.x + d.x * t, ao.y + d.y * t, ao.z + d.z * t}, ab) / ab2;
        if (s >= 0.f && s <= 1.f) take(std::max(t, 0.f));
    };
    for (const auto index : query_bounds(lo, hi)) {
        if (!include_bodies && in_body(index)) continue;
        const auto& p = asset_.triangles[index].points;
        const Vec3 e1 = subtract(p[1], p[0]), e2 = subtract(p[2], p[0]);
        Vec3 n = cross(e1, e2);
        const float len = std::sqrt(dot(n, n));
        if (!(len > 0.f)) continue;
        n = {n.x / len, n.y / len, n.z / len};
        // the face, offset by r toward the side the sphere starts on
        const float side = dot(subtract(o, p[0]), n) >= 0.f ? 1.f : -1.f;
        const float dn = dot(d, n) * side;
        if (dn < 0.f) {
            const float t = (dot(subtract(p[0], o), n) * side + r) / dn;
            const Vec3 c{o.x + d.x * t - n.x * side * r, o.y + d.y * t - n.y * side * r, o.z + d.z * t - n.z * side * r};
            const Vec3 cp = subtract(c, p[0]);
            const float d00 = dot(e1, e1), d01 = dot(e1, e2), d11 = dot(e2, e2), d20 = dot(cp, e1), d21 = dot(cp, e2);
            const float den = d00 * d11 - d01 * d01;
            if (den != 0.f) {
                const float v = (d11 * d20 - d01 * d21) / den, w = (d00 * d21 - d01 * d20) / den;
                if (v >= 0.f && w >= 0.f && v + w <= 1.f) { take(std::max(t, 0.f)); continue; }
            }
        }
        capsule(p[0], p[1]); capsule(p[1], p[2]); capsule(p[2], p[0]);
        sphere(p[0]); sphere(p[1]); sphere(p[2]);
    }
    return hit ? std::optional<float>(best) : std::nullopt;
}
std::optional<RayHit> CollisionWorld::debug_raycast(Vec3 origin, Vec3 direction, float max_distance, bool respect_one_sided) const {
    if (!finite(origin) || !finite(direction) || !std::isfinite(max_distance) || max_distance < 0 || std::abs(dot(direction,direction)-1.f) > 1e-4f)
        throw std::runtime_error("Debug ray requires finite origin, unit direction, and nonnegative range");
    std::optional<RayHit> best;
    float limit = max_distance;
    for (const Tree* tree : {&static_tree_, &dynamic_tree_}) { // dynamic (object dropper / skate.Park) triangles after the static ones
        std::vector<std::uint32_t> stack;
        if (!tree->nodes.empty()) stack.push_back(0);
        while (!stack.empty()) {
            const auto index = stack.back(); stack.pop_back(); const auto& node = tree->nodes[index];
            if (!box_hit(node.bounds.minimum,node.bounds.maximum,origin,direction,limit)) continue;
            if (node.count == 0) { stack.push_back(node.right); stack.push_back(node.left); continue; }
            for (std::uint32_t i = 0; i < node.count; ++i) {
                const auto tri = tree->order[node.first+i];
                auto hit = triangle_hit(asset_.triangles[tri],tri,origin,direction,limit,respect_one_sided);
                if (hit && (!best || hit->distance < best->distance || (hit->distance == best->distance && tri < best->triangle))) {
                    best = hit; limit = hit->distance;
                }
            }
        }
    }
    for (const auto& b : bodies_) { // the dynamic bodies (DMO props) where they are now
        if (!box_hit(b.bounds.minimum,b.bounds.maximum,origin,direction,limit)) continue;
        for (auto tri = b.first; tri < b.end; ++tri) {
            auto hit = triangle_hit(asset_.triangles[tri],tri,origin,direction,limit,respect_one_sided);
            if (hit && (!best || hit->distance < best->distance || (hit->distance == best->distance && tri < best->triangle))) {
                best = hit; limit = hit->distance;
            }
        }
    }
    return best;
}
}
