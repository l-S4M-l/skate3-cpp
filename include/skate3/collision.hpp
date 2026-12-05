#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace skate3 {
struct Vec3 { float x{}, y{}, z{}; };
static_assert(sizeof(Vec3) == 12);
struct Triangle {
    std::array<Vec3, 3> points{};
    std::array<std::uint8_t, 3> edges{};
    std::uint16_t surface{}, group{};
    bool has_edges{}, has_surface{}, one_sided{};
    std::uint32_t mesh{}, cluster{}, unit{};
};
struct CollisionAsset {
    std::string name;
    Vec3 spawn{};
    float heading{};
    std::vector<Triangle> triangles;
    std::vector<std::string> mesh_names;
    std::uint64_t filtered_meshes{};
};
// This filter reproduces the Rust asset bridge policy, not a recovered Xbox
// broadphase/filter routine. Keeping every mesh is useful for auditing it.
struct DecodeOptions { bool include_surfaceless_meshes = false; };
CollisionAsset decode_rwcmset(std::span<const std::uint8_t> bytes, DecodeOptions = {});
CollisionAsset load_collision_asset(const std::filesystem::path&, DecodeOptions = {});
std::uint64_t collision_fingerprint(std::span<const Triangle>);
// Decodes VMX unsigned halfword offsets, signed saturating add, float
// conversion, then granularity multiplication. Never reinterpret the offset
// as a signed 16-bit value or weld/rotate the authored vertices.
float decode_offset_vertex(std::int32_t base, std::uint16_t offset, float granularity);

struct RayHit {
    float distance{};
    Vec3 point{}, normal{};
    std::uint32_t triangle{};
};
// Debug/inspection query ONLY. Not the retail wheel/contact/TOI solver.
// Direction must be normalized; max_distance and result are world distances.
class CollisionWorld {
public:
    explicit CollisionWorld(CollisionAsset asset);
    const CollisionAsset& asset() const { return asset_; }
    std::optional<RayHit> debug_raycast(Vec3 origin, Vec3 direction, float max_distance, bool respect_one_sided = true) const;
    // A sphere of `radius` swept from `origin` along unit `direction` up to `max_distance`: the first distance at which it touches a
    // triangle (face, edge or corner; both sides), or nullopt. Used by the park editor camera (TU3 sweeps 0.4 m, 0x82886500).
    // `include_bodies` false leaves the set_dynamic body ranges (the DMOPool) out: a GroundPool-only line batch (82764AB0 flag 1).
    std::optional<float> sphere_cast(Vec3 origin, Vec3 direction, float max_distance, float radius, bool include_bodies = true) const;
    // Host broadphase only. Inclusive candidates in original triangle order.
    std::vector<std::uint32_t> query_bounds(Vec3 minimum, Vec3 maximum) const;
    // Object dropper / skate.Park (HOST): replaces the dynamic triangles appended after the static ones (indices static_count()..).
    // They get their own bounding-volume tree (rebuilt on every call), so a whole fused park fits. Copies taken from asset()
    // earlier (off-board BoardWorld, respawn) do not see them. `bodies` = [begin, end) ranges of `triangles` (indices into it,
    // disjoint) that belong to rigid bodies (the placed DMO props): they stay out of the tree, each with its own box, so that
    // move_dynamic() can put one at its current pose every step without a rebuild (TU3's line batches see the DMOPool where each
    // body is, Island::AcquireLineBatch 82764AB0 flag 2: research/park_editor/entry_exit.md 5.14). Every query tests them too.
    void set_dynamic(std::vector<Triangle> triangles, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies = {});
private:
    struct Bounds { Vec3 minimum, maximum; };
    struct Node { Bounds bounds; std::uint32_t first{}, count{}, left{}, right{}; };
    struct Tree { std::vector<std::uint32_t> order; std::vector<Node> nodes; };
public:
    // A dynamic tree built away from the world (HOST frame rate, object-dropper 2026-12-04: the park editor's fuser job builds the fused
    // park's tree on its worker, as TU3's fuserJob builds the volume it then swaps in): the tree over `triangles` placed at the absolute
    // indices first..first + n. The same tree set_dynamic would build over them there: the build reads only the corner points, and its
    // one tie-break compares indices, whose order a common offset keeps. set_dynamic takes it when its tree triangles are exactly those
    // indices with the same points (checked), else builds as before.
    struct PrebuiltTree { std::uint32_t first{}; std::vector<std::array<Vec3, 3>> points; Tree tree; };
    static PrebuiltTree build_dynamic_tree(std::vector<Triangle> triangles, std::uint32_t first);
    void set_dynamic(std::vector<Triangle> triangles, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies, const PrebuiltTree* prebuilt);
    // Replaces the triangles of the body range that starts at index `first` (static_count() + its begin) with `triangles` (the same
    // count, in the same order) and refits that body's box. False, and nothing changed, when no body range starts there or the
    // count differs.
    bool move_dynamic(std::uint32_t first, std::span<const Triangle> triangles);
    std::size_t static_count() const { return static_count_; }
    // HOST check (research/PERFORMANCE.md): rebuilds the static tree with the one-thread recursive build and compares every node and
    // the triangle order with the tree the constructor built (in parallel when large). True when identical.
    bool static_tree_matches_serial_build() const;
    // Counts set_dynamic / move_dynamic calls: a copy of asset() taken on another thread is still current while it is unchanged.
    std::uint64_t generation() const { return generation_; }
private:
    std::uint64_t generation_ = 0;
    struct Body { std::uint32_t first{}, end{}; Bounds bounds; }; // a set_dynamic body range (absolute indices) and its box
    CollisionAsset asset_;
    Tree static_tree_, dynamic_tree_;
    // The absolute indices (ascending) dynamic_tree_ was built over: a set_dynamic whose tree triangles are the same indices with the
    // same corner points keeps the tree (the build depends on nothing else), so an edit that only changes bodies (a DMO placed, picked
    // up or moved) does not rebuild a whole fused park's tree (HOST frame rate, object-dropper 2026-12-04).
    std::vector<std::uint32_t> dynamic_tree_input_;
    std::vector<Body> bodies_;
    std::size_t static_count_{};
    Bounds bounds_of(std::uint32_t first, std::uint32_t end) const;
    std::uint32_t build(Tree&, std::uint32_t begin, std::uint32_t end); // the one-thread recursive build (node order = pre-order)
    // The same tree, written into nodes pre-sized for it (node_index = this subtree's root); large subtrees run on other threads.
    void build_into(Tree&, std::uint32_t begin, std::uint32_t end, std::uint32_t node_index, unsigned depth,
                    const std::map<std::uint32_t, std::uint32_t>& subtree_nodes) const;
    void build_tree(Tree&);
    void query(const Tree&, Vec3 low, Vec3 high, std::vector<std::uint32_t>& out) const;
};
} // namespace skate3
