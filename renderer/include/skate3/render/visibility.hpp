#pragma once
#include "skate3/collision.hpp"
#include "skate3/render/camera.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

// View-frustum culling of the static map (research/RENDER_CULL_LOD.md). TU3 culls every renderable entity's world AABB, and inside a
// WorldPresEntityOptimesh every island AABB, with DoFrustumCulling 82816A40 (run by Sk8::VectorizedCullingJob 82817138) against the
// six planes Frustum::ComputeFrustum 82809600 builds from the camera's combined matrix; a visible island is one DrawIndexed of its own
// (WorldPresEntityOptimesh::FillMtlSrtKeyListWithCulledKeys 82792300 compacts the visible island indices per mesh).
namespace skate3::render {

// Six normalised planes (a, b, c, d), inside where a x + b y + c z + d >= 0, in TU3's ComputeFrustum order: left (col3 + col0),
// right (col3 - col0), top (col3 - col1), bottom (col3 + col1), near, far.
struct ViewFrustum {
    std::array<std::array<float, 4>, 6> planes{};
    Vec3 position{};  // the camera position (FrustumParams mViewPosition)
    Vec3 direction{}; // the view axis in world space (FrustumParams mViewDirection = column 2 of the camera matrix, 82809F04..24)
};

// The port's frustum from the exact matrix the scene is drawn with (camera.hpp: column-major, clip = M p, Vulkan clip space
// -w <= x, y <= w, 0 <= z <= w), so a box that fails is wholly outside what the GPU rasterises. HOST mapping of TU3's planes: x / y
// as 82809600 (rows 3 +- 0, 3 +- 1); near = row 3 - row 2 (reverse-Z: z <= w at the near plane); far = row 2 (z >= 0; the port's
// projection has no far plane, so this one only rejects what lies behind the camera's eye plane). Planes are normalised
// (Frustum::NormalizePlane 82809538), so plane values are metres; a plane with no normal (the infinite far plane) becomes (0, 0, 0, 1).
// `direction` is the near plane's normal (the camera's forward axis).
ViewFrustum view_frustum(const Mat4& view_projection, Vec3 camera_position);

// DoFrustumCulling 82816A40 82816D20..82816E30 (RECOVERED): centre c = (min + max) 0.5, extent e = max - c; the box is visible when
// for every plane n . c + d + |n| . e >= 0 (no guard band in TU3). `guard` (metres) widens that test: HOST, a margin against the
// float rounding between this test and the GPU's clipper (the port passes 0.01).
bool box_in_frustum(const ViewFrustum&, Vec3 minimum, Vec3 maximum, float guard = 0.f);

// The renderview collection's detail-cull fields that Frustum::UpdateCullParams 82809E00 copies into FrustumParams (rendering class
// layout offsets; RECOVERED values of rendering/renderview 0x51416546B54F421D, the collection SceneRenderView's ctor 827FA190 binds).
struct DetailCullParams {
    float optimal_dist = 900.f; // layout +0x20 (0x0DFF1563C7D13EEC) -> FrustumParams mOptimalDist
    float min_dist = 120.f;     // layout +0x30 (0xD8A8025BE6C733D3) -> mMinDist
    float min_area = 0.2f;      // layout +0x34 (0xB406EA48DB1CEDF2) -> mMinArea
};

// DoFrustumCulling 82817048..828170D4 (RECOVERED), run for a box that passed the planes when its list carries island areas
// (IslandCullingParams +4: the Optimesh scene cull; entity and shadow culls pass none): the box corner nearest along the near plane's
// normal (n.k >= 0 ? min.k : max.k), its distance d = max(near . corner, 1); beyond min_dist the box stays only while
// (area.x |dir.x| + area.y |dir.y| + area.z |dir.z|) optimal_dist / d^2 >= min_area. TU3 takes the reciprocal with vrefp plus one
// Newton step; this divides exactly (HOST).
bool island_area_visible(const ViewFrustum&, const DetailCullParams&, Vec3 minimum, Vec3 maximum, const std::array<float, 4>& area);

// One cullable range of a map index list: [first, first + count) indices, all of one cull mode, with the world box of its vertices.
// From a TU3 island (has_area: its retail area float4) or, without island data, a HOST block of consecutive triangles.
struct DrawCluster {
    std::uint32_t first{}, count{};
    Vec3 minimum{}, maximum{};
    std::array<float, 4> area{};
    bool has_area = false; // island_area_visible applies (a TU3 island whose lane group TU3 area-tests)
    bool cull_back = false;
    // Never culled: the sky (family 40), whose vertex program moves it with the camera (map.vert), so its stored box means nothing
    // (TU3 draws it as a SkyPresEntity of its own, not through the Optimesh island cull).
    bool never_cull = false;
    // The retail model (WorldPresEntityOptimesh) the island belongs to; clusters with one group value in a row form a ClusterGroup.
    // no_group: a cluster of its own (HOST blocks).
    static constexpr std::uint32_t no_group = 0xFFFFFFFFu;
    std::uint32_t group = no_group;
    // The box as centre / half extent (DoFrustumCulling's form), filled by group_clusters for the per-frame tests.
    Vec3 centre{}, extent{};
    // The cluster's MapResidency set (its material's): drawn only while that set is resident (ClusterCullOptions::resident). 0: always.
    std::uint16_t residency = 0;
};

// A run of consecutive clusters of one retail model with the union of their boxes: TU3 tests the entity's AABB first (the scene
// view's entity cull, 827FA630) and runs the island cull only for visible entities (827FA7F0 vt+48). A group wholly inside every
// plane needs no island plane tests (each island box lies in the model's box); one wholly outside drops all its islands.
struct ClusterGroup {
    std::uint32_t first{}, count{}; // clusters [first, first + count)
    Vec3 minimum{}, maximum{};
    Vec3 centre{}, extent{};
    // The residency set all its clusters share (a retail model is one asset: one set), mixed_residency when they differ.
    static constexpr std::uint16_t mixed_residency = 0xFFFFu;
    std::uint16_t residency = 0;
};
// Also fills each cluster's centre / extent.
std::vector<ClusterGroup> group_clusters(std::span<DrawCluster>);

// HOST stand-in for TU3's islands: consecutive triangles of [first, first + count) of `indices`, cut where `cull_back(t)` changes, where
// the vertex material changes, at `max_triangles`, or when the box would grow past `max_extent` metres on any axis.
// `positions` is the vertex array with `stride_floats` floats per vertex; `material(t)` / `cull_back(t)` take the triangle's first index
// position in `indices`.
template <class Material, class Cull>
std::vector<DrawCluster> host_draw_clusters(std::span<const float> positions, std::size_t stride_floats, std::span<const std::uint32_t> indices,
                                            std::uint32_t first, std::uint32_t count, std::uint32_t max_triangles, float max_extent,
                                            Material material, Cull cull_back) {
    std::vector<DrawCluster> out;
    DrawCluster c{};
    std::uint32_t current_material = 0;
    const auto flush = [&] { if (c.count) out.push_back(c); c = {}; };
    for (std::uint32_t t = first; t + 2 < first + count; t += 3) {
        const std::uint32_t m = material(t);
        const bool cull = cull_back(t);
        Vec3 lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
        for (std::uint32_t k = 0; k < 3; ++k) {
            const float* p = positions.data() + std::size_t{indices[t + k]} * stride_floats;
            lo = {std::min(lo.x, p[0]), std::min(lo.y, p[1]), std::min(lo.z, p[2])};
            hi = {std::max(hi.x, p[0]), std::max(hi.y, p[1]), std::max(hi.z, p[2])};
        }
        if (c.count) {
            const Vec3 nlo{std::min(c.minimum.x, lo.x), std::min(c.minimum.y, lo.y), std::min(c.minimum.z, lo.z)};
            const Vec3 nhi{std::max(c.maximum.x, hi.x), std::max(c.maximum.y, hi.y), std::max(c.maximum.z, hi.z)};
            const bool too_big = nhi.x - nlo.x > max_extent || nhi.y - nlo.y > max_extent || nhi.z - nlo.z > max_extent;
            if (m != current_material || cull != c.cull_back || c.count >= 3 * max_triangles || too_big) flush();
        }
        if (!c.count) { c.first = t; c.minimum = lo; c.maximum = hi; c.cull_back = cull; current_material = m; }
        else {
            c.minimum = {std::min(c.minimum.x, lo.x), std::min(c.minimum.y, lo.y), std::min(c.minimum.z, lo.z)};
            c.maximum = {std::max(c.maximum.x, hi.x), std::max(c.maximum.y, hi.y), std::max(c.maximum.z, hi.z)};
        }
        c.count += 3;
    }
    flush();
    return out;
}

// ---- Anti-frustums ("viz curtains": TU3's occluders) ----
// A retail anti-frustum quad (TOC 0x00EB0025, tAntiFrustumData: 4 world-space vertices, convex and planar), from the map's sidecar;
// `tree` is the stream asset holding it (AntiFrustumManager::AddAntiFustums 827FD2B8 builds one KD tree per asset, keyed by the quad
// centre 0.5 (v0 + v2)).
struct CurtainQuad {
    std::array<Vec3, 4> v{};
    std::uint32_t tree{};
    std::uint64_t asset{};      // the stream asset holding it
    std::uint16_t residency = 0; // its asset's MapResidency set: an asset that is not resident has no tree (0: always)
};
// The five planes (a, b, c, d) of one selected quad, "behind" where a x + b y + c z + d <= 0 (DoFrustumCulling 82816EC4..82817014:
// a box is culled when all 8 corners are behind all 5 planes of one anti-frustum).
struct AntiFrustum { std::array<std::array<float, 4>, 5> planes{}; };
// AntiFrustumManager::Select_Antifrustums 827FD548 + GetAntiFrustumPlanes 827FD730 (RECOVERED; research/RENDER_CULL_LOD.md 1.5):
// per tree, the quads whose centre lies within `radius` of the eye (KDTree::FindNear: up to 32, nearest first), each kept unless its 4
// vertices are all outside one view plane (Frustum::TestQuad 82809950), until 32 are kept. Planes: n0 = normalize((v2 - v1) x (v1 - v0)),
// s = (v3 - eye) . n0 >= 0 ? -1 : 1; near = (s n0, through v0); side i = (s normalize(e_i x (v_i - eye)), through v_i), e_i = v_(i+1) - v_i:
// the pyramid behind the quad as seen from the eye. TU3 walks the trees in its hash map's bucket order; here sidecar (stream) order
// (INFERRED stand-in: it only changes which quads fill the 32 slots when more qualify).
// `drawn` (ResidencyFrame::set_drawn; empty: all): the quads of an asset whose cells are not resident are left out (TU3 has no tree
// for an asset that is not loaded).
void select_anti_frustums(std::span<const CurtainQuad>, const ViewFrustum&, float radius, std::vector<AntiFrustum>& out,
                          std::span<const std::uint8_t> drawn = {});
bool box_behind_anti_frustum(const AntiFrustum&, Vec3 minimum, Vec3 maximum);

// A run of the uploaded index buffer: [first, first + count) index positions.
struct IndexRun { std::uint32_t first{}, count{}; };
// Draws [first, first + count) without the parts covered by `excluded` (sorted, non-overlapping runs): calls draw(first, count) for each
// remaining piece, in order.
template <class Draw>
void for_each_unexcluded(std::uint32_t first, std::uint32_t count, std::span<const IndexRun> excluded, Draw draw) {
    std::uint32_t at = first;
    const std::uint32_t end = first + count;
    for (const IndexRun& e : excluded) {
        if (e.first + e.count <= at) continue;
        if (e.first >= end) break;
        if (e.first > at) draw(at, e.first - at);
        at = std::max(at, e.first + e.count);
        if (at >= end) return;
    }
    if (at < end) draw(at, end - at);
}

// Per-frame result of culling a cluster list: the visible clusters merged into draw ranges (adjacent visible clusters of one cull
// mode become one range; order unchanged, so the depth-test ties resolve as before), plus counters for the RENDER_STATS line.
struct CulledRanges {
    struct Range { std::uint32_t first{}, count{}; bool cull_back{}; };
    std::vector<Range> ranges;
    std::uint32_t visible_clusters{}, area_culled{}, curtain_culled{}, triangles{};
    std::uint32_t residency_hidden{}; // clusters left out because their cells are not resident (or their proxy is not drawn)
};
struct ClusterCullOptions {
    bool frustum = true;     // false: every cluster (the pre-culling draw, for comparisons)
    bool detail = true;      // island_area_visible for clusters with has_area
    float guard = 0.01f;     // HOST margin (box_in_frustum)
    DetailCullParams detail_params{};
    std::span<const AntiFrustum> anti_frustums{}; // this frame's selection (select_anti_frustums); empty: none
    // Per MapResidency set, nonzero when drawn this frame (ResidencyFrame::set_drawn); empty: every cluster is resident. Applies with
    // `frustum` false too (an unloaded cell is not drawn at all).
    std::span<const std::uint8_t> resident{};
};
void cull_clusters(std::span<const DrawCluster>, std::span<const ClusterGroup>, const ViewFrustum&, const ClusterCullOptions&, CulledRanges& out);

// ---- Pres cell residency and the proxy world (research/RENDER_CULL_LOD.md 1.6) ----
// TU3 streams full-detail Pres cells around the focus (the local skater's presentation entity, Pres_LocalPlayerStreamerController
// 8272AA88; the camera for ICE / replay scenes): tStreamFocus::FindCollections 8247DF98 takes the focus cell's neighbour list, built
// once per stream by sub_8247CB80 = every cell whose square overlaps the cell centre +- (R - 5) m in x / z, R = 200 for Pres
// (image 0x8225185C): a 5 x 5 block. A cell outside it is unloaded and not drawn. The district's proxy world
// (proxy<D>_100_Proxy.big) is loaded whole; cAssetStreamSystem::LoadComplete 8247BB50 looks the loaded cell's proxy up
// (cProxyWorldManager map +0x44, filled by sub_8247EF40 with "cPres_%d_%d_high_proxy" from the cell's name coordinates; lookup
// sub_8247F158) and NotifyCollectionPresReg 82C985A8 registers the cell, then deregisters its proxy; UnloadComplete 8247BD28 ->
// NotifyCollectionPresDReg 82C98850 deregisters the cell and re-registers the proxy. So a proxy is drawn exactly while its full cell
// is not resident (RECOVERED). HOST: residency follows the focus at once (TU3 loads one collection per update, nearest first).
// A full-detail Pres cell: its square's centre (the cell name's coordinates) and its box from the stream's .xss (the record's first
// box, the octree box sub_8247C888 tests; min == max: centre +- cell_size / 2).
struct StreamCell { float x{}, z{}; float min_x{}, min_z{}, max_x{}, max_z{}; };
struct ResidencySet {
    enum Kind : std::uint8_t { always, full, proxy };
    Kind kind = always;
    // full: drawn while any of these cells is resident (an asset is in every cell that holds a copy of it). proxy: the full cell it
    // stands in for, drawn while that cell is not resident (none: a proxy without a full cell, never deregistered).
    std::vector<std::uint32_t> cells;
};
struct MapResidency {
    float cell_size = 100.f; // the Pres grid (the first .xss record's cell width; 100 m squares)
    // The first .xss record's cell min x (sub_8247D9B0: O = S / 2 - |first min x| % S); NaN: the first cell's centre - S / 2.
    float origin_x = std::numeric_limits<float>::quiet_NaN();
    float reach = 195.f;     // R - 5, R = 200 (Pres)
    float sim_reach = 95.f;  // R - 5, R = 100 (Sim: the 3 x 3 collision block; CellStreamPump only)
    std::vector<StreamCell> cells;
    std::vector<ResidencySet> sets;          // [0] = always
    std::vector<std::uint16_t> material_set; // per visual-map material id (0: always)
    bool active() const { return !cells.empty() && sets.size() > 1; }
};
struct ResidencyFrame {
    std::vector<std::uint8_t> cell_resident, set_drawn;
    StreamCell focus_cell{};
    std::uint32_t resident_cells{}, full_sets_drawn{}, proxy_sets_drawn{};
};
// The cell of the focus (sub_8247D9B0: S the cell size, O = S / 2 - |first min x| % S, idx = floor((p - (O - S / 2)) / S), centre
// idx S + O, from the .xss's first record) and the resident cells (those whose box overlaps the focus cell's centre +- reach in x / z,
// sub_8247CB80). `proxy_world` false: every full set drawn and no proxy (the
// pre-streaming draw, for comparisons).
void select_residency(const MapResidency&, Vec3 focus, bool proxy_world, ResidencyFrame& out);
// The focus cell's centre (sub_8247D9B0, as select_residency) and the cells whose square overlaps it +- `reach` (sub_8247CB80).
StreamCell residency_focus_cell(const MapResidency&, Vec3 focus);
void residency_wanted_cells(const MapResidency&, Vec3 focus, float reach, std::vector<std::uint8_t>& out,
                            std::optional<Vec3> second_focus = {});
// The drawn sets for a given resident cell set (MapResidency::cells order); `out.focus_cell` is left as it is.
void select_residency_sets(const MapResidency&, std::span<const std::uint8_t> cell_resident, bool proxy_world, ResidencyFrame& out);

// ---- TU3's request pump: cells load over several updates ----
// cAssetStreamSystem (RECOVERED, research/WORLD_STREAMING_TEXTURES.md 3 on world-streaming): each update UpdateAssetStreamManager
// 82479C30 issues at most ONE collection request, and only when none is in flight; unloads go first (Pres, then Sim, then Tex: the
// front of the stream-ordered request vector, streamOrder = z / 10 + 10000 x of the cell's name coordinates), then loads (Sim, then
// Pres, then Tex; LoadBestCollection 824798C8: the nearest first). A load's completion (LoadComplete 8247BB50) swaps the cell's proxy
// out, an unload's (UnloadComplete 8247BD28) swaps it back in. A teleport (StateLoading::DoTeleport 82706F50 -> sub_828A3708) pumps
// until every wanted cell is loaded before the game resumes. HOST: a request completes in the update that issues it (the port's data
// is resident; TU3 waits for the read, so its swaps land later still); Sim's cells are the Pres grid with Sim's reach (the two streams
// share the 100 m grid); the Tex stream's requests (which also take update slots) are not counted; a focus jump of more than one cell
// in one update, or the first update, is a teleport (every wanted cell at once).
struct CellStreamPump {
    std::vector<std::uint8_t> pres, sim; // loaded cells, MapResidency::cells order
    bool primed = false;
    Vec3 last_focus{};
    std::uint32_t requests = 0; // issued this update (0 or 1)
    std::uint32_t pending = 0;  // requests still waiting after this update
    bool teleported = false;    // this update snapped to the wanted set
};
void pump_cells(const MapResidency&, Vec3 focus, CellStreamPump&);

} // namespace skate3::render
