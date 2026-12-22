#pragma once
#include "skate3/assets/skate_map.hpp"
#include "skate3/assets/skater_model.hpp"
#include "skate3/render/collision_mesh.hpp"
#include "skate3/render/camera.hpp"
#include "skate3/render/visibility.hpp"
#include "skate3/assets/world_cull.hpp"
#include <filesystem>
#include <optional>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// CPU-side preparation of visual map geometry for the GPU. Positions, UVs and
// indices are passed through untouched (authored space, see COORDINATES.md).
namespace skate3::render {

// One entry per material, index = the vertex's one-based material id; entry 0
// is an unused default. Texture ids are the package's one-based ids, which the
// renderer uses directly as descriptor indices (slot 0 = 1x1 white).
struct VisualMaterial {
    std::uint32_t albedo{};
    std::uint32_t lightmap{};    // "indirect" slot, sampled with abs(lightmap_uv)
    std::uint32_t alpha_mode{};  // 0 opaque, 1 alpha test, 2 alpha blend
    float alpha_cutoff = 0.5f;
    // From the retail block's original role bindings (0 = absent).
    std::uint32_t decal{};       // sampled with the vertex decal UV set
    std::uint32_t normal{};
    std::uint32_t specular{};
    std::uint32_t flags{};       // VisualMaterialFlags
    // Glass response (docs/rendering/GLASS.md). family is the retail block's
    // INFERRED classification; 16 also covers exact legacy environment.transparent.
    std::uint32_t family{};
    std::uint32_t environment{}; // one-based index into environment_textures, 0 absent
    std::uint32_t reserved[2]{};
};
static_assert(sizeof(VisualMaterial) == 48);

namespace visual_material_flags {
inline constexpr std::uint32_t decal_clamp = 1u << 0;   // INFERRED by the Rust writer (non-tileable decals)
inline constexpr std::uint32_t decal_shader = 1u << 1;  // Attribulator name starts with "environment.decal"
inline constexpr std::uint32_t two_sided = 1u << 2;     // retail render flag 4 (INFERRED by the Rust writer)
inline constexpr std::uint32_t dynamic_lit = 1u << 3;   // HOST: skater/board sun + ambient + normal map path (map.frag)
// An environment.decal2 world material (SkateMaterial::host_decal2_uv, research/WORLD_MATERIALS_DECAL2.md): its vertices carry both
// decal coordinates as packed halves in decal_uv's bits; map.vert unpacks them (decal_uv = i_decal's, decal2_uv = i_decal2's).
// Bit 22 is in the look-slot byte too, which only colorize materials (actors) use: set only on world materials.
inline constexpr std::uint32_t decal2_uv = 1u << 22;
inline constexpr std::uint32_t hair_passes = 1u << 4;   // strand alpha blend, never a fixed alpha cutoff
inline constexpr std::uint32_t native_world = 1u << 6; // original world PS input bank
inline constexpr std::uint32_t native_frame = 1u << 5; // full-float authored T/B packed in S3SKTR05/06 vertex
// Living world actors (map.frag): the material takes the i_colorize_red / i_colorize_blue mask of livingworld_stamp /
// vehicle _defaultPS; bits 16..23 hold its look slot (FrameParams::actor_looks, 1-based; 0 none).
inline constexpr std::uint32_t colorize = 1u << 9;
// TU3 draws the material's effect with back faces culled (RECOVERED, research/CULLING.md: Xenos cullmode raw 5 in its default
// technique = VK_CULL_MODE_BACK_BIT here). Opaque ranges are drawn in cull runs; the sorted blend draw drops those back faces in map.frag.
inline constexpr std::uint32_t culls_back = 1u << 10;
// The material's effect scrolls its first UV set in the vertex shader (TU3 scrollincandescent_defaultVS: uv + g_fAnimationTime.x x
// (i_uAnimationSpeed.x, i_vAnimationSpeed.x)); reserved[1] = the world bank holding the speeds (words 28 / 29), map.vert.
// research/UV_SCROLL_TICKER.md.
inline constexpr std::uint32_t uv_scroll = 1u << 11;
// TU3 treeanimate_defaultVS's sway (research/TREE_ANIMATION.md): map.vert moves the vertex by the three sine terms of m_params[0..2] (world
// bank words 0, 48, 52), g_fAnimationTime and the TEXCOORD1.zw weights the vertex carries in decal_uv; o2 (the noise uv) goes to map.frag.
inline constexpr std::uint32_t tree_animate = 1u << 12;
// TU3 cac_alpha (the Create-A-Skater Glasses): its default pass blends SrcAlpha / InvSrcAlpha (8307DE98) with depth test and WRITE
// (8307DDAC), unlike every other blend the actor range holds (hair, vehicle glass: 8307DDD8, no write). Those triangles lead the
// actor blend range (actor_blend_depth_count) and draw with the char blend pipeline that writes depth (research/CHARACTER_BLEND.md).
inline constexpr std::uint32_t blend_depth_write = 1u << 13;
inline constexpr std::uint32_t actor_slot_shift = 16;
} // namespace visual_material_flags

struct VisualMapData {
    std::vector<assets::SkateVertex> vertices;
    std::vector<std::uint32_t> opaque_indices;     // alpha modes 0 and 1, original order
    std::vector<std::uint32_t> blend_indices;      // alpha mode 2, original order
    std::vector<std::uint32_t> hair_indices;       // kept in mesh order for the two opposite-cull passes
    std::vector<VisualMaterial> materials;
    std::vector<std::uint32_t> environment_textures; // original texture ids; complete six-face cubes only
    Bounds bounds;
    std::uint32_t map_opaque_count{}, map_blend_count{};
    std::uint32_t actor_opaque_first{}, actor_opaque_count{};
    std::uint32_t actor_blend_first{}, actor_blend_count{};
    std::uint32_t actor_blend_depth_count{}; // the leading part of the actor blend range drawn with depth write (blend_depth_write)
    // The leading part of each actor range that casts dynamic shadows: the hat (Retail_Hat) is drawn last and casts none, as TU3
    // never submits the Create-A-Skater hat to its shadow passes (a casting brim paints a hard band across the face).
    std::uint32_t actor_opaque_caster_count{}, actor_blend_caster_count{};
    std::uint32_t actor_hair_first{}, actor_hair_count{};
    std::uint32_t board_opaque_first{}, board_opaque_count{};
    std::uint32_t board_blend_first{}, board_blend_count{};
    std::uint32_t model_vertex_first{}, model_vertex_count{};
    // Map vertices at or after this index belong to skate.Park objects merged after the district (assets::SkateMap::
    // unmerged_geometry; HOST bookkeeping). In TU3 they are TerrianPresEntity / DMO entities (type 0x42) of the shadow view
    // (research/SHADOWS.md 9). UINT32_MAX: none.
    std::uint32_t park_vertex_first = 0xFFFFFFFFu;
    // Where each source triangle of the map (SkateMap::geometry.indices / 3) went: its triangle position in opaque_indices
    // (tag 0 << 30) or in blend_indices (tag 2 << 30). attach_island_clusters reads it, then frees it.
    std::vector<std::uint32_t> source_triangle_slot;
    // Frustum-cull clusters over the map's opaque range (positions in opaque_indices) and blended range (positions in blend_indices),
    // in index order. Filled by attach_island_clusters (TU3 islands + HOST blocks for what no island covers); empty: the renderer
    // makes HOST blocks of the whole map at upload.
    std::vector<DrawCluster> opaque_clusters, blend_clusters;
    std::uint32_t island_clusters{};
    // The district's anti-frustum quads (TU3 viz curtains; from the island sidecar), culled against each frame.
    std::vector<CurtainQuad> curtains;
    // Per skater-model source triangle (skater->indices / 3), the position of its first index in the uploaded index buffer (opaque, then
    // blended, then hair lists). attach_actor_instances reads it, then frees it.
    std::vector<std::uint32_t> skater_triangle_position;
    // Per extra actor instance (the living world's pedestrians, vehicles, AI skaters and their boards, in instance order): its index runs
    // in the uploaded buffer (sorted, merged), across the actor / hat / board / blended / hair lists. The renderer leaves out the runs of
    // instances that are hidden or outside a view (TU3's per-entity cull: the scene view 827FA630, the CSM cascades 827FC0E0).
    std::vector<std::vector<IndexRun>> actor_instances;
    // ==== proxy world ==== the map's Pres cell residency (visibility.hpp, research/RENDER_CULL_LOD.md 1.6): per material its set of
    // full-detail cells (or the proxy cell it belongs to). Empty (not active): every material is always drawn.
    MapResidency residency;
};

VisualMapData build_visual_map(const assets::SkateMap&, const assets::SkaterModel* = nullptr);

// One TU3 Optimesh island of a district (research/RENDER_CULL_LOD.md): a contiguous run of the converted map's source triangles with
// the retail island box (tRModelData +0x38) and area float4 (+0x3C), from the sidecar tools/maps/prepare_world_islands.py writes.
struct RetailIsland {
    std::uint32_t first_triangle{}, triangle_count{};
    std::uint32_t model{}; // the retail model asset (WorldPresEntityOptimesh) in stream order
    // TU3 runs the island area test on this island: DoFrustumCulling 82817034 skips it for a group of 4 islands whose area.w are all 0,
    // and retail area.w is 0 everywhere, so only a model's last, padded group can be tested (its padding lanes read the bytes after the
    // area array; assets::parse_world_cull_asset works out which). False: frustum test only.
    bool area_tested = false;
    Vec3 minimum{}, maximum{};
    std::array<float, 4> area{};
};
// A map's TU3 cull data in the converted package's terms: its islands as runs of the map's source triangles, its anti-frustum quads.
struct MapCullData {
    std::vector<RetailIsland> islands; // by first_triangle
    std::vector<CurtainQuad> curtains;
    std::size_t meshes_matched{}, meshes_unmatched{}; // retail meshes found / not usable in the package (diagnostics)
};
// Maps the retail cull data (assets::read_world_cull_data, read from the district's Pres stream at load) onto `map`: each .skate material
// carries its retail mesh as provenance {asset_id, mesh_index} and holds that mesh's whole index buffer in order as one run of triangles
// (tools/vendor/utt map_writer.py), so island i of the mesh is triangles [run + start / 3, run + (start + count) / 3). A mesh whose
// material is missing, split into several runs, or whose run length differs from the converter's index count / 3 (a dropped triangle)
// keeps no islands (HOST blocks). Geometry appended after the district (the retail sky, merged skate.Park objects) has no provenance in
// this stream and stays unmatched.
MapCullData map_cull_from_world(const assets::SkateMap&, const assets::WorldCullData&);
// Fills data.opaque_clusters / blend_clusters: one cluster per island (has_area, its retail box and area), HOST blocks
// (host_draw_clusters, 256 triangles / 32 m) for the triangles no island covers (the sky, merged skate.Park objects). Returns the island
// count; throws when an island is not one run of a list or its box misses one of its vertices (data that does not fit the package).
std::uint32_t attach_island_clusters(VisualMapData&, std::span<const RetailIsland>);
// Fills data.actor_instances: instance i owns the skater-model vertices [vertex_first[i], vertex_first[i] + vertex_count[i]) and every
// triangle whose first corner is among them. Frees skater_triangle_position.
void attach_actor_instances(VisualMapData&, const assets::SkaterModel&, std::span<const std::uint32_t> vertex_first,
                            std::span<const std::uint32_t> vertex_count);
// HOST blocks for the whole map (what the renderer uses without island data): opaque / blended map ranges.
void make_host_clusters(const VisualMapData&, std::vector<DrawCluster>& opaque, std::vector<DrawCluster>& blend);
// ==== proxy world ==== Each cluster's residency = its first triangle's material set (VisualMapData::residency.material_set); clusters
// are one material each (islands: one retail mesh; HOST blocks cut at material changes). No-op without an active residency.
void tag_cluster_residency(const VisualMapData&, std::span<DrawCluster> opaque, std::span<DrawCluster> blend);
// RECOVERED (research/CULLING.md): whether TU3 culls back faces for this Attribulator material ("environment.default"), i.e. whether
// its effect's default technique, pass 0 uses the cull-CW rasterizer state. False for the two-sided effects (tree, treeanimate,
// vertexanimate, trafficlight, park / dynamic-object alpha test, glare, godray) and for names with no recovered effect (model_default).
bool retail_material_culls_back(std::string_view attribulator_material);
// One draw of an opaque index range: [first, first + count) of the uploaded index buffer, all with the same culls_back flag.
struct CullRun { std::uint32_t first{}, count{}; bool cull_back{}; };
// Splits opaque_indices[first, first + count) into runs where the triangles' culls_back flag changes; draw order is unchanged.
std::vector<CullRun> cull_runs(const VisualMapData&, std::uint32_t first, std::uint32_t count);
// Presentation-only rigid skinning. Transforms map board-root bind space into
// world space. Normals follow rotations; original UVs/topology/materials survive.
std::vector<assets::SkateVertex> skin_rigid_vertices(const assets::SkaterModel&, std::span<const Mat4>);
// S3SKTR04 linear blend skinning: one bind-space -> world matrix per skin joint.
// hand_curl_radians is a HOST presentation fallback for the current CAS export,
// whose hand geometry has no finger joints. Zero preserves the authored mesh.
std::vector<assets::SkateVertex> skin_character_vertices(const assets::SkaterModel&, std::span<const Mat4> joints,
                                                         float hand_curl_radians = 0.f);
// The same two skinnings written into `out` (out.size() == model.vertices.size()), no allocation; bit-identical to the vector
// versions (the same IEEE operations in the same order per component; SSE lanes only run the four matrix rows side by side).
// research/PERFORMANCE.md.
void skin_rigid_vertices_into(const assets::SkaterModel&, std::span<const Mat4>, std::span<assets::SkateVertex> out);
void skin_character_vertices_into(const assets::SkaterModel&, std::span<const Mat4> joints, std::span<assets::SkateVertex> out,
                                  float hand_curl_radians = 0.f);
// Only vertices [first, first + count) of `out` (still the whole model's span): independent vertices, so ranges can run in parallel.
void skin_rigid_vertices_range(const assets::SkaterModel&, std::span<const Mat4>, std::span<assets::SkateVertex> out, std::size_t first,
                               std::size_t count);
void skin_character_vertices_range(const assets::SkaterModel&, std::span<const Mat4> joints, std::span<assets::SkateVertex> out,
                                   std::size_t first, std::size_t count, float hand_curl_radians = 0.f);
// Board-only pose adapter based on TU3 worker 82DB993C..A55C. Uses the native
// common -X axle reference with opposite front/rear wheel subtraction order.
// Host float policy; full animated carrier/wobble controller remains separate.
// at_rest (HOST, 2026-12-07): the trucks as built (no lean from the wheel bodies, no compression): a board held in a hand
// (the skater sets: Edit Skater, Swap Skater, the Free Play / Call Skater pickers), whose wheel bodies are a physics snapshot.
std::array<Mat4, 7> board_skin_poses(const assets::SkaterModel::BoardRig&,
    const std::array<Mat4, 7>& bodies, const std::array<Mat4, 2>& truck_frames,
    float truck_rest_height, std::array<float, 2> steering,
    float wobble_tilt = 0.f, float wobble_squish = 0.f, bool at_rest = false);

// Map (not actor) blended triangles with their centres, for per-frame sorting. `reach`: the farthest corner from the centre.
struct BlendTriangle { std::array<std::uint32_t, 3> indices; Vec3 centre; float reach = 0.f; };
std::vector<BlendTriangle> build_blend_triangles(const VisualMapData&);
// Presentation approximation: stable far-to-near clip-W order, never a native scheduler claim. The triangles wholly nearer than the
// skater (`skater_w`, his clip W) come last; `behind`: the index count before them.
std::vector<std::uint32_t> sort_blend_triangles(std::span<const BlendTriangle>, const std::array<float, 16>& view_projection,
                                                std::size_t* behind = nullptr, float skater_w = -INFINITY);

} // namespace skate3::render
