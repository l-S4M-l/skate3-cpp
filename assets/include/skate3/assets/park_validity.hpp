// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== skate.Park editor: placement validity ==== When may the held piece / prop / group be placed. TU3 (Xbox 360, title update 3):
// the item providers' vt+56 tests that GodHand TestPlacement 0x82889940 calls (the cursor tick 0x82887568 colours the held item
// with the result, Place 0x828897E8 refuses on false):
//   terrain piece  0x8287CF00 = context 0x82878BF8/C80/D58 -> pre-test vt+60 0x8287C400 -> batches run -> test vt+64 0x8287CAC8
//                  -> (collision option off) overlap graph vt+96 0x8287DB88 + clique test 0x828784A0 (Bron-Kerbosch 0x82878698, > 3)
//   DMO            0x82883180 = context -> vt+60 0x82882E68 -> vt+64 0x82883068 (ILWDynamicObjectMan vt+48 0x82C4C948)
//   group          0x82879838 = every member's vt+60, then every member's vt+64 (one shared context), then the graph test
// The leash line-of-sight part of TestPlacement is GodHand::test_placement (park_godhand.cpp).
// The queries run against Physics::World's pools (World ctor 0x8275D4B0): the GroundPool (World+44, static world + the fused park
// mesh), the TerrainPool (World+48, capacity 750: every committed piece's own ClusteredMesh, entry {owner piece, id -1, flags fl},
// SkateParkView Add 0x82776238 -> 0x82775F58) and the physics assemblies (DMO bodies, skater). The TerrainPool queries are ported
// here as pure functions over the pieces' collision triangles; the GroundPool / assembly / dynamic-object queries are host
// callbacks. Spec: research/park_editor/validity.md. Labels per item: RECOVERED (read in TU3 code/data), INFERRED, PROVISIONAL.
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/park.hpp"
#include "skate3/assets/park_godhand.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <vector>

namespace skate3::assets {

class BigArchive;
using ParkVec3 = std::array<float, 3>;

// ---- model data (the piece's modelData, piece+0x90) ----
struct ParkValidityTriangle {
    std::array<ParkVec3, 3> v{};       // local space, RenderWare winding: face normal = (v1 - v0) x (v2 - v0)
    std::uint32_t surface = 0;         // the ClusteredMesh unit's 16-bit surface id (physics category = (surface >> 7) & 31)
};
struct ParkValidityModel {
    // modelData+0x40 / +0x50: the local AABB (piece ctor 0x82865108: +0xA0 = max - min, +0xB0 = (min + max) * 0.5). In the RX2 it is
    // the pegasus object 0x00EB000D (+0x60 min, +0x70 max; the object's +0x20 is modelData): INFERRED by layout (identity matrix at
    // +0x20, AABB = union of the model's meshes on every piece checked, 2x3 spawn grid inside the spawner's box).
    ParkVec3 bounds_min{}, bounds_max{};
    // The model's collision: its rw::collision::ClusteredMesh (RX2 0x00080006, found by 0x82866F30), decoded by the host
    // (skate3::decode_rwcmset of wrap_clustered_mesh_as_rwcmset) into local triangles.
    std::vector<ParkValidityTriangle> triangles;
    // The local box of `triangles` (the placement tests' broad phase), when the host filled it with the triangles; else every test
    // walks the triangles again (each held-item tick tests every pool piece).
    bool triangle_box = false;
    ParkVec3 triangles_min{}, triangles_max{};
};
ParkVec3 park_model_centre(const ParkValidityModel&); // piece+0xB0 / item vt+16 (0x8287E1A0)
// The AABB of 0x<arena_id>.rx2 from the first archive holding it (pegasus object 0x00EB000D +0x60 / +0x70). nullopt when no archive
// has the model or it has no such object.
std::optional<std::array<ParkVec3, 2>> load_park_model_bounds(std::span<const BigArchive* const> archives, std::uint64_t arena_id);

// ---- piece flags fl (piece+0xE8, AddPiece 0x828662B8 step 4, RECOVERED) ----
inline constexpr std::uint32_t kParkPieceAllowCollision = 1; // recipe cap.AllowCollision set
inline constexpr std::uint32_t kParkPieceNoFuse = 2;         // cap.IgnoreFuser set, or the id has a locator (a marker piece)
inline constexpr std::uint32_t kParkPieceNoLocator = 8;      // not AllowCollision and no locator (sub_828667C8 == -1)
// has_locator: the terrain manager's locator hash (terrain+0x3B2C, sub_828667C8) knows the id. RECOVERED (2026-11-13): 0x82865CF0
// fills it from the terrain_vi collections (class 0x0BA7323C), keyed by each one's recipe id (attribute BCFAA75D7A7A5918): the
// marker pieces, i.e. the teleporter starts / ends and the start marker (it was read as a "DMO locator" before). The fuse
// already follows it (park_session::no_fuse). The validity hosts still pass false (PROVISIONAL): with the flag a held marker is
// also tested against the GroundPool (locator_batch) and a placed marker stops being an obstacle; not adopted until a
// teleporter's placement is tested with it.
std::uint32_t park_piece_flags(const DropperCatalogItem& recipe, bool has_locator);

// One terrain piece: a committed TerrainPool entry or the held (ghost) piece.
struct ParkValidityPiece {
    std::uint32_t serial = 0;          // piece+0x94 (the overlap graph's key; the held ghost has its own)
    std::uint64_t id = 0;              // static recipe <mod id> (piece+0x88)
    ParkRows rows{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    std::uint32_t flags = 0;           // fl
    const ParkValidityModel* model = nullptr;
};
// One DMO (Editor::SelectableObject, 0x828827C0).
struct ParkValidityObject {
    std::uint64_t handle = 0;          // the live object (item+8), handed to the dynamic-object callback
    std::uint64_t id = 0;              // dynamic recipe <mod id>
    ParkRows rows{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    const ParkValidityModel* model = nullptr; // bounds centre = item vt+16 (prop vt+60: INFERRED to be the model AABB centre)
    bool create_flag = false;          // item+24 = the provider Create's last argument; selects mask 116 instead of 127 (meaning NOT FOUND)
};
// A group member (GroupItemProvider list, 80-byte entries: item + matrix relative to the group frame).
struct ParkValidityItem {
    bool object = false;               // false: `piece`, true: `dmo`
    ParkValidityPiece piece;
    ParkValidityObject dmo;
};

// ---- the TerrainPool queries (pure) ----
// Line test facing (ClusteredMeshLineBatch AddTest 0x8276DA88 arg 4 -> test byte bits 7 / 6; hit functor 0x8276D510): a hit counts
// when d = dot(to - from, face normal) < 0 and bit 1 is set (a front face), or d >= 0 and bit 2 (a back face); 3 = every hit.
inline constexpr int kParkFacingFront = 1, kParkFacingBack = 2, kParkFacingBoth = 3;
struct ParkLineHit {
    float t = 0.f;                     // VolumeLineResult +96: fraction along from -> to (nearest accepted hit wins)
    std::uint32_t surface = 0;         // +100
    std::uint32_t serial = 0;          // the piece hit (TerrainPool); 0 for host hits
};
// The nearest TerrainPool hit (pool filter 0x82770650: skip entries with flags & exclude_flags). The 0.05 "fatness" TU3 passes only
// widens the octree / cluster broadphase (0x82AD6EF0, 0x8276CE90); triangles are hit by the segment (INFERRED). Two-sided, edges
// inclusive (INFERRED).
std::optional<ParkLineHit> park_line_test(std::span<const ParkValidityPiece> pool, const ParkVec3& from, const ParkVec3& to, int facing,
                                          std::uint32_t exclude_flags);
// Mesh-vs-pool overlap (ClusteredMeshClusteredMeshBatch, job 0x8276E3F8 -> 0x827712E0 -> 0x827721D0): every pool piece other than
// `self_serial` and without (flags & exclude_flags) whose triangles overlap `model` at `rows`. The first 50 owners are kept
// (0x8276E7B0 index < 0x32); more sets `overflow` (result +204, 0x8276E7E0). `all` = AddTest byte 1 (keep going after a hit).
struct ParkOverlap {
    std::vector<std::uint32_t> serials;
    std::uint32_t count = 0;
    bool overflow = false;
};
ParkOverlap park_mesh_overlap(std::span<const ParkValidityPiece> pool, const ParkValidityModel& model, const ParkRows& rows,
                              std::uint32_t self_serial, std::uint32_t exclude_flags, bool all = true);
// rw::collision::Overlap(triangle, triangle, padding 0) 0x82AD4768: separated only when the best separating axis shows a positive
// gap; touching triangles overlap (INFERRED: the feature-prism step 0x82ACE190 is not traced). Separating-axis test.
bool park_triangles_overlap(const std::array<ParkVec3, 3>& a, const std::array<ParkVec3, 3>& b);
// The held piece's matrix with the collision option on (0x8287C400 VMX, 8287C6C4..8287C758): axis rows * 0.97, position moved by
// 0.03 * (local centre rotated) so the bounds centre stays put.
ParkRows park_shrunk_rows(const ParkRows& rows, const ParkVec3& local_centre, float scale = 0.97f);
// Point inside any park volume, |local| <= extent + margin per axis (0x82885C90); no volumes = inside.
bool park_point_in_volumes(std::span<const GodHandVolume> volumes, const ParkVec3& p, const ParkVec3& margin);
// The overlap graph (key serial -> overlapping serials, sub_82878210 inserts both ways) and its test 0x828784A0: true when some
// clique has more than `limit` pieces (Bron-Kerbosch with pivot 0x82878698, limit 3).
using ParkOverlapGraph = std::map<std::uint32_t, std::set<std::uint32_t>>;
bool park_overlap_clique_exceeds(const ParkOverlapGraph&, std::size_t limit = 3);

// The six "skatepark_spawnpoint" marker positions (workspace +0x30 + 0x40 i; set up by 0x8286DE08, run concretely: RECOVERED).
inline constexpr std::array<ParkVec3, 6> kParkSpawnMarkers{{{3.f, 0.f, -1.5f}, {1.f, 0.f, -1.5f}, {5.f, 0.f, -1.5f},
                                                             {3.f, 0.f, -4.5f}, {1.f, 0.f, -4.5f}, {5.f, 0.f, -4.5f}}};

// ---- the world the held item is tested in ----
struct ParkValidityWorld {
    std::span<const ParkValidityPiece> terrain; // TerrainPool: the committed pieces (the host leaves out the held originals: PROVISIONAL)
    std::span<const GodHandVolume> volumes;     // the park volumes (GodHand+32 list); empty = everywhere is inside
    // S+0x110+0xD0: the static recipe item whose component name is "Spawner" (catalogue build 0x82880708, RECOVERED; retail:
    // SkatePark_Spawner 0x2C70170300030210). Its placement casts the six spawn-marker rays.
    std::optional<std::uint64_t> spawner_id;
    // GroundPool line test (Island::AcquireLineBatch flag 1): nearest hit from -> to with the facing filter, or nullopt.
    std::function<std::optional<ParkLineHit>(const ParkVec3& from, const ParkVec3& to, float radius, int facing)> ground_line;
    // GroundPool mesh overlap (Island vt+88 flag 1); TU3 asks it only for pieces with (fl & 9) == 0. Missing = no overlap.
    std::function<bool(const ParkValidityModel&, const ParkRows&)> ground_overlap;
    // AssemblyClusteredMeshBatch (Island vt+92 flag 2, 0x82764F08 / 0x8276E868): the piece mesh against the physics assemblies (DMO
    // bodies, the skater). Missing = no overlap.
    std::function<bool(const ParkValidityModel&, const ParkRows&)> assembly_overlap;
    // ILWDynamicObjectMan vt+48 (0x82C4C948): does the DMO at `rows` overlap something; mask bits 1 rigid DMOs (LivingWorldView
    // VolumeTestAgainstDynamicObjects), 2 / 4 other DMOs by their vt+108 kind (BuildOverlapIDList, tolerance 0.001), 8 vehicles,
    // 0x10 the local player, 0x20 / 0x40 the view's next two tests. Missing = no overlap.
    std::function<bool(const ParkValidityObject&, const ParkRows&, std::uint32_t mask)> dynamic_overlap;
};

enum class ParkPlacementReason : std::uint8_t {
    Ok = 0,
    OutsideParkVolume,   // vt+60: the bounds centre is outside every park volume
    PieceOverlap,        // vt+64 r9: the mesh overlaps a piece it may not overlap
    AssemblyOverlap,     // vt+64 r20: the mesh overlaps a physics assembly
    OverlapListFull,     // vt+64 (collision off): more than 50 overlapping pieces; or vt+96 for a committed piece
    InsidePiece,         // vt+64 r24 (collision on): the bounds centre is inside a piece it does not touch
    SpawnSurface,        // vt+64: a spawn marker lands on surface category 6 or 9
    OverlapStack,        // 0x828784A0: more than 3 pieces overlap each other
    ObjectInsidePiece,   // DMO vt+64: its bounds centre is inside a piece
    ObjectOverlap,       // DMO vt+64: ILWDynamicObjectMan reports an overlap
};
std::string_view park_placement_reason_name(ParkPlacementReason);
struct ParkPlacementResult {
    bool ok = true;                    // what TU3 returns (RECOVERED)
    ParkPlacementReason reason = ParkPlacementReason::Ok; // the first failing check (HOST order: TU3 only returns a bool)
    std::uint32_t serial = 0;          // a piece involved, when known
    explicit operator bool() const { return ok; }
};

// Provider vt+56 for one terrain piece (0x8287CF00). `collision` = the cursor's collision option (cursor+492 = option bit 6).
ParkPlacementResult park_test_piece(const ParkValidityPiece& held, bool collision, const ParkValidityWorld&);
// Provider vt+56 for one DMO (0x82883180).
ParkPlacementResult park_test_object(const ParkValidityObject& held, const ParkValidityWorld&);
// Provider vt+56 for a group (0x82879838): members in list order at their world transforms (TU3 orthonormalises member x group).
ParkPlacementResult park_test_group(std::span<const ParkValidityItem> members, bool collision, const ParkValidityWorld&);

} // namespace skate3::assets
