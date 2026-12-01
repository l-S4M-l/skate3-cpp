#pragma once
#include "skate3/contact_builder.hpp"
#include "skate3/world_query.hpp"
#include <functional>
#include <optional>

namespace skate3::research {
// TU3 TempContactBuffer candidates. Settings are caller inputs, not Easy defaults.
using ContactSink = std::function<void(std::span<const UncompiledContact>)>;
struct TempContactBuffer {
    std::uint32_t count{}, flushed{}, capacity{}, dropped{}, distance_squared_threshold{};
    std::uint8_t allow_flush{}, deferred_reduction{}, full{};
    std::array<UncompiledContact, 50> records{};
    std::optional<std::size_t> allocate(const ContactSink&, FeatureOps);
    bool last_is_duplicate(FeatureOps); // caller decrements count on true
    void reduce(FeatureOps);
    void flush(const ContactSink&, FeatureOps);
};
bool coplanar_contacts_candidate(const UncompiledContact&, const UncompiledContact&, FeatureOps);
std::uint32_t select_contact_points_candidate(std::span<const VectorWords> a, std::span<const VectorWords> b,
                                              const VectorWords& normal, std::array<std::uint32_t, 4>& output, FeatureOps);

// Body+16..+160 is supplied without reconstructing guest pointers. contact_id
// is queue-entry+4, distinct from body+28's reaction identity.
struct ContactBodyInput { BodyWords words{}; std::uint32_t contact_id{}; };
struct ContactMaterialWords { std::uint32_t static_friction{}, dynamic_friction{}, restitution{}; };
UncompiledContact generate_world_contact_candidate(const VectorWords& a, const VectorWords& b,
    const VectorWords& normal_b_to_a, const ContactBodyInput&, const ContactBodyInput&,
    ContactMaterialWords, std::uint32_t tag, FeatureOps);

// The native table stores stride at +4 and bit words at +12. Indices use
// wrapping 32-bit multiply/add. Missing host storage throws instead of reading
// beyond the table. A null pointer at the dispatch call disables that table.
struct WorldExclusionTable { std::uint32_t stride{}; std::span<const std::uint32_t> words; };
// ==== water ==== TU3's surface culling table (research/WATER.md, RECOVERED): Island sub_82767D60 builds the
// BitTable "surfcull%d" (rw::BitTable::Initialize 21 rows = collision groups x 14 columns = physics surface types,
// all clear), sets (group 7, surface 12) and (group 16, surface 12) and stores it at +0x3A8 of the SkaterGround
// (Island +0x559C) and DmoGround (+0x5598) AssemblyGroundCollisionPipelines; Run 827771E8 copies it to job +0x40 and
// the worker 8277C5D8 to tester +0x2C, where 8277BD80..BDC4 culls a (volume, triangle) pair on the bit
// (stride * part group (entry +0xD4) + ((triangle +0x88 >> 7) & 31)). Surface 12 is water; group 7 is the released
// board (wipeout / off board) and the water ragdoll (wipeout request 10 -> SkeletonController state 9): those fall through water, every other body lands on it.
inline constexpr std::uint32_t kSurfaceCullGroups = 21, kSurfaceCullSurfaces = 14, kWaterSurface = 12;
const WorldExclusionTable& native_surface_culling_table();
struct WorldQueryBox { VectorWords minimum{}, maximum{}; };
struct WorldMovingVolume {
    GpInstance gp; // already transformed, explicit provider boundary
    GpFeatureScratch scratch;
    WorldQueryBox query_box;
    std::size_t body{};
    std::uint32_t native_type{}, group{}, tag{}, padding{};
    ContactMaterialWords material;
    std::uint8_t skip{}, eligible{};
};
struct WorldTriangleInput { GpInstance gp; std::uint16_t packed_surface{}; };
struct WorldDispatchSettings {
    ContactBodyInput world_body;
    ContactMaterialWords world_material;
    std::uint32_t world_group_column{}, maximum_separating_distance{}, normal_threshold{};
    FixupSettings fixup;
    const WorldExclusionTable* group_exclusions{};
    const WorldExclusionTable* surface_exclusions{};
};
struct WorldDispatchResult {
    std::uint64_t visited{}, filtered{}, box_rejected{}, queried{}, accepted_pairs{}, published{}, duplicate{};
    bool buffer_exhausted{};
};
// 8277BC58 triangle-major order, native gates/combines, 8277B720 pair query,
// full uncompiled records and native retention. No implicit end-of-call flush.
// Only the existing sphere/triangle kernels are supported; other live GP types
// throw. This does not identify the board's actual primitives or Easy settings.
WorldDispatchResult dispatch_world_triangles_candidate(std::span<const WorldTriangleInput>,
    std::span<const WorldMovingVolume>, std::span<const ContactBodyInput>, const WorldDispatchSettings&,
    TempContactBuffer&, const ContactSink&, QueryOps);
} // namespace skate3::research
