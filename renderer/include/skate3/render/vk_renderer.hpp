#pragma once
#include "skate3/render/camera.hpp"
#include "skate3/render/collision_mesh.hpp"
#include "skate3/render/gizmos.hpp"
#include "skate3/render/render_resolution.hpp"
#include "skate3/render/shadows.hpp"
#include "skate3/render/visual_map.hpp"
#include "skate3/render/ui.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <string>
#include <vector>

// Vulkan 1.3 presentation backend for the diagnostic viewer. Owns every GPU
// resource. It receives plain vertex copies and matrices; it never sees
// mutable physics state or guest pointers.
namespace skate3::render {

struct NativeWindow {
    void* hinstance{}; // HINSTANCE
    void* hwnd{};      // HWND
};

enum class ColourMode : std::uint32_t { shaded, surface, group, mesh, sidedness, edges };
enum class WireMode : std::uint32_t { off, overlay, only };
enum class FilterKind : std::uint32_t { none, surface, group, mesh };
// Visual map debug views. `lit` is a BASIC approximation (albedo x lightmap x exposure).
enum class MapView : std::uint32_t { lit, albedo, lightmap, material, decal };
inline constexpr std::uint32_t no_pick = 0xffffffffu;
inline constexpr std::size_t max_actor_looks = 154; // FrameParams::actor_looks (map.frag ShadowFrame actor_look)

// skate.Park editor item-state techniques of the dynamic props (0x82869008 / 0x827C1188 -> 0x827A5A78, research/park_editor/remaining.md
// 6.2): index ranges after the default ones, each up to the next: [highlight_first, outline_first) `highlight` (no culling),
// [outline_first, foreground_first) 0x14D5E4F4 `selectededges` (no culling, stencil 128), [foreground_first, foreground_stencil_first)
// `foreground` and [foreground_stencil_first, end) 0x1202B885 (= `foreground` + stencil 128): pass 0 depth ALWAYS + write, pass 1 the
// usual depth test, drawn after the world. The stencil-128 ranges mark the silhouette read by the edge pass and the masked FE blur.
// [ghost_first, highlight_first) `ghost` 0xEFCD14BE (an open-world DMO fading with distance, 0x827C1188; research/park_editor/
// remaining.md 6.2.5): pass 0 depth only (8307DDA0 / 8307DE88), pass 1 SrcAlpha / InvSrcAlpha over the scene with the usual depth
// test and write (8307DDD0 / 8307DE9C), drawn after the world (multi-pass keys, 0x827FAF50). The default range ends at ghost_first.
// Past the end = empty.
struct DynamicPropRanges {
    std::uint32_t highlight_first = ~0u, outline_first = ~0u, foreground_first = ~0u, foreground_stencil_first = ~0u;
    std::uint32_t ghost_first = ~0u;
};

// Full-screen FE blur applied to the 3D scene before the UI (retail render manager
// blur: radius in i_BlurRadius units, tint multiplied in by each of the two passes).
// masked (RenderMan+0xDDE, PostFX 0x827F7270 +0xCDE): `hBlurMasked` (blur_hBlurMaskedPS: the stencil-128 pixels keep the unblurred,
// untinted source) and `vBlurMasked` (blur_vBlurMaskedPS: a copy), i.e. one tinted horizontal pass outside the marked items.
struct ScreenBlur {
    bool enabled = false;
    float radius[2]{};
    float tint[4]{1.f, 1.f, 1.f, 1.f};
    bool masked = false;
    // The session-marker TV static (TU3 postfx_basictex_fisheye_noisePS, research/SESSION_MARKER.md "The noise pass"), applied in
    // the last (vertical) pass: out = scene * noise_fade[0] + grain * noise_fade[1]; the f_NoiseDotP1 / P2 channel weights and the
    // f_NoiseScroll offsets come from PostFX::SetNoiseParameters 827EDE58 (PauseMenuHost::marker_noise). Not with `masked`.
    bool noise = false;
    float noise_fade[2]{1.f, 0.f};
    float noise_p1[4]{}, noise_p2[4]{}, noise_scroll[4]{};
};

struct ShadowParams {
    bool enabled = false;
    std::array<Mat4, 3> caster_view_projection{};      // Vulkan transform per 512x512 atlas tile
    std::array<std::array<float, 4>, 3> csm_row0{};    // CSM_Mat_Row0[0..2]
    std::array<float, 4> csm_row1{}, csm_row2{};       // CSM_Mat_Row1 / CSM_Mat_Row2
    std::array<float, 4> self_bias{}, blur_bias{};     // g_CSMSelfBias / g_CSMBlurBias
    std::array<float, 4> weights_5{}, weights_3{};     // i_blurWeights for cascades 0 and 1
};
struct DeckOcclusionParams {
    bool enabled = false;
    // f_Deck_Matrix_row1..3 rebased to world space: board-space x, y, z = dot(row, (p, 1)).
    std::array<std::array<float, 4>, 3> rows{};
    std::array<float, 4> params{}, colour{};           // f_DeckAO_Params / f_DeckAO_Colour
};
// Static world-shadow map, shadowWorld (research/SHADOWS.md 8): fitted and culled by the renderer over the uploaded map
// (fit_world_shadow, WorldShadowView 827FCC60) and drawn in the shadow pass after the cascades (827F82F8 827F92CC..827F9470).
// pass: 827F82F8 runs the block only while 827FFFB0 left S+0 = 0 (RenderMan+0x20 override null: S+0 = the world's
// IsSkatePark, so a park world skips it). draw: render_locations use_world_onto_object_shadow (RenderMan+0xA0 layout +1) and
// RenderMan+0x34784 clear. Either off: the map stays cleared (depth 1.0) and the rows zero, so every shadowWorld tap is lit.
struct WorldShadowParams {
    bool pass = false, draw = false;
    WorldShadowSettings settings;
    Vec3 sun{}, camera_row2{}, camera_position{}; // as for the cascades (827FFFB0 S+16..S+48, S+336 / S+352)
};
// Park-world shadow set (research/SHADOWS.md 9). park: 827FFFB0's S+0 = 1 (the world's IsSkatePark outside Create-A-Skater):
// csm_park_edit + the world collection's values reach the receivers (g_CSMExpBias, the three shadow colours) and the near cascades
// 0 / 1 draw only the character-type casters (827FC4D0: entity type & 0x2F80), cascade 2 none. draw: the far exponential set is
// rendered (fitted by the renderer over its park caster blocks + the dropper props, fit_park_shadows) into shadowAtlasExponential.
// Off (an open world): g_CSMExpBias 0 (cascade_shadowmap authors none), the colours (0.2, 0.2, 0.2, 1) (827FFFB0's S+0 != 1 store),
// the exponential atlas cleared and its rows zero.
struct ParkShadowParams {
    bool park = false, draw = false;
    ParkShadowSettings settings;
    Vec3 centre_mask{1.f, 1.f, 1.f};                  // S+64 (the near set's field, 827FBDC8)
    Vec3 sun{}, camera_row2{}, camera_position{};     // as for the cascades
    float character_top = -INFINITY;                  // the highest point of the host's character casters (827FC4D0's scan)
    // The characters' `skatepark` programs (research/SHADOWS.md 10): the world's projected lightmap (TheProjectedLightMapManager,
    // its map texture id; 0 = none) and g_skateparkProjectedTransform[0..1] (828101C0). Read while park_items.skatepark is set.
    std::uint32_t projected_texture = 0;
    std::array<std::array<float, 4>, 2> projected_rows{};
};

struct BloomParams {bool enabled=false;bool native_output=false;bool colour_grade=false;float threshold{},saturation{},medium{},fine{};
    float wide=1.f;}; // the wide glow's second factor, in the combine: TU3 takes `medium` once more (0x827F6AB0). HOST: 1 in play, the look its players know

// TU3 post-effect set 286 (research/park_editor/remaining.md 6.2.4): PostFX 0x827F4D28 picks it while RenderMan+0x34786
// (park_items.skatepark, the world's IsSkatePark) is set and then clears its 0x10 bit at 0x827F4FFC: bloom (4), effect 0x100
// (`postfx_visualfxPS` into the offscreen target), effect 8 (`motion_blur_dof_downsample`, `tap9dofMotionBlur`, 0x699192F3: the
// half-size DOF target), the edge pass (0x200) on the offscreen target and the full uber (`postfx_uberPS`) instead of the fast uber.
// The frame-independent constants (from db.big and TU3's code, filled by the host); the renderer adds the per-frame camera terms
// (f_DOFCameraInfoX / Y, the blur matrices XXX / YYY / ZZZ / WWW from this and the previous frame's view_projection) and the 9-tap
// weights (InitWeights_DirBlur9Quadratic 0x827EB278 over its DOF target). loaded = false keeps the fast uber.
struct ParkPostFxParams {
    bool loaded = false;
    std::array<std::array<float, 4>, 17> visualfx{}; // postfx_visualfxPS c0..c16 (c3 / c4 / c6: per frame, ignored here)
    std::array<std::array<float, 4>, 6> uber{};      // postfx_uberPS c0..c5
    float near_plane = 0.1f;   // the depth encoding's near plane (SetParameters: 0.1 without a manual / ICE camera, RECOVERED)
    float far_plane = 10000.f; // HOST: TU3's far plane (camera layout +0x74) NOT FOUND; only the depth encoding uses it
};

// ==== Hall of Meat ==== one skinned world-space vertex of the bones x-ray (FrameParams::bones)
struct BoneVertex { float position[3], normal[3], uv[2], colour[3]; };

struct FrameParams {
    Mat4 view_projection{};
    Vec3 camera_position{};
    ColourMode colour = ColourMode::shaded;
    WireMode wire = WireMode::off;
    std::uint32_t picked_triangle = no_pick;
    FilterKind filter = FilterKind::none;
    std::uint32_t filter_value{};
    bool show_collision = true, show_gizmos = true, gizmos_on_top = true;
    bool show_map = true;
    // View-frustum culling of the static map (research/RENDER_CULL_LOD.md): only the clusters whose world box meets the view frustum
    // are drawn (frustum_cull false: the whole map, the pre-culling path). detail_cull: TU3's island area test (DoFrustumCulling
    // 82817048) for clusters that carry retail island areas; renderview's parameters.
    bool frustum_cull = true;
    bool detail_cull = true;
    // Anti-frustum (viz curtain) selection radius: rendering/viz_curtains 0x26E595493AC54662 (300 m; AntiFrustumManager::
    // Select_Antifrustums 827FD548 reads it). 0: no occluder culling.
    float curtain_radius = 0.f;
    // ==== proxy world ==== TU3's Pres cell residency (VisualMapData::residency, research/RENDER_CULL_LOD.md 1.6): full-detail cells in
    // the 5 x 5 block around the stream focus, the district's proxy world for the cells outside it. The focus is the local skater
    // (Pres_LocalPlayerStreamerController 8272AA88; the camera in ICE / replay scenes); without one the camera position is used.
    // proxy_world false: every full-detail cell and no proxy (the draw before streaming, for comparisons).
    bool proxy_world = true;
    bool has_stream_focus = false;
    Vec3 stream_focus{};
    // The loaded full-detail cells (CellStreamPump::pres, MapResidency::cells order): TU3's one-request-per-update timing. Empty: the
    // cells around stream_focus, all at once.
    std::span<const std::uint8_t> resident_cells{};
    bool show_skater = true;
    bool glass_response = true; // false: previous diffuse-only family 13/16 response (comparison)
    Mat4 skater_view_projection{};
    bool show_board = false;
    Mat4 board_view_projection{};
    // Optional complete replacement of the uploaded model vertices for the board
    // pass. Already in world space, material ids already rebased. Copied into the
    // current frame's host-coherent buffer after its fence; no simulation writes.
    std::span<const assets::SkateVertex> board_vertices;
    // Optional (research/PERFORMANCE.md): the ranges [first, count) of board_vertices written since the host's previous draw call
    // that took them. With board_vertex_changes_known the renderer copies only those ranges (plus what changed while the frame
    // slot's buffer was in flight) instead of all of board_vertices; the buffer contents are the same either way.
    std::span<const std::pair<std::uint32_t, std::uint32_t>> board_vertex_changes;
    bool board_vertex_changes_known = false;
    // Per extra actor instance of the stream (VisualMapData::actor_instances order): whether it is posed this frame (a hidden one's slice
    // holds collapsed vertices) and the world box of its posed vertices. The renderer leaves out hidden instances and those outside the
    // view (scene: the camera frustum + anti-frustums) or a cascade tile (x / y planes): TU3's per-entity scene / CSM culls
    // (research/RENDER_CULL_LOD.md 1.1). Empty: every instance is drawn as before.
    struct ActorView { bool shown = false; Vec3 minimum{}, maximum{}; };
    std::span<const ActorView> actor_instances;
    // board_vertices also covers the character (actor) ranges of the model:
    // draw them from the same dynamic stream with board_view_projection.
    bool board_stream_includes_actor = false;
    // HOST: the posed player's middle (world; w 1 = known): the map's blended triangles in front of him draw after his see-through parts.
    std::array<float, 4> skater_middle{};
    // Skate 3 cascade shadow map (research/SHADOWS.md; fit_cascade_shadows in
    // shadows.hpp). Casters are the dynamic board stream (board + actor ranges).
    // Disabled: the atlas stays cleared, so every receiver is lit.
    ShadowParams shadows;
    WorldShadowParams world_shadow;
    ParkShadowParams park_shadow;
    std::array<std::array<float,4>,7> water_pca{};
    std::array<float,4> water_time{};
    std::array<float,4> view_light{}; // original g_ViewDotLight input
    // Living world look slots (visual_material_flags::actor_slot_shift; slot s = actor_looks[s - 1], at most
    // max_actor_looks): i_colorize_red rgb + 0, i_colorize_blue rgb + 0, opacity (i_params.x) + 3 reserved.
    // Slots past the span draw unchanged (red / blue identity, opaque).
    std::span<const std::array<float, 12>> actor_looks;
    // Create-A-Skater live stamp placement (i_customGraphic, research/CREATE_A_SKATER.md "Stamps"): per zone slot (0 shirt,
    // 1 upper, 2 lower, 3 board, 4 hat) the 2 x 3 map from the part's second UV to the stamp, rows (a, b, c) and (d, e, f).
    // A zone with live = false draws with the placement its bank was built with.
    struct CasGraphic { std::array<float, 6> map{}; bool live = false; };
    std::array<CasGraphic, 5> cas_graphics{};
    // skate.Park editor item states (0x82869008, research/park_editor/remaining.md 6.2): `highlight` is i_params[1] of the
    // `highlight` technique (selection[1], added to the program's output for props marked technique 1); the stencil edge pass
    // (postfx_edgedetectstencilPS, PostFX 0x827F7928, on while GodHand cursor+12 is set) draws around the props in the
    // DynamicPropRanges outline range in `outline_colour` (RenderMan+0xE00) with an edge offset of `edge_pixels` 720-line pixels.
    // skatepark: RenderMan+0x34786 = the world's IsSkatePark (8279EBA0, DebugViewer::set_world_skatepark): DMOs use `skatepark`
    // (dynamicobject*_skateparkPS) and its item techniques; clear, `default` (dynamicobject*_defaultPS).
    // blur: the editor's FE blur (FE manager +461 requested by 0x8288DB00 = GodHand +6048, masked by 0x8288DF10 from mailbox +300),
    // used instead of FrameParams::screen_blur while enabled.
    struct ParkItems {
        std::array<float, 4> highlight{}; bool outline = false; std::array<float, 4> outline_colour{}; float edge_pixels = 0.f;
        bool skatepark = false; ScreenBlur blur;
    };
    ParkItems park_items;
    // postfx_deck_AO, the retail board shadow, applied to world (non-character) pixels.
    DeckOcclusionParams deck_occlusion;
    MapView map_view = MapView::lit;
    float world_exposure = 1.f; // explicit frame scale, independent of character baseline
    float exposure = 1.f;                              // basic-lit lightmap scale (approximation)
    // HOST user exposure (the deck viewer's config.ini exposure_ev / --exposure-ev / Up and Down in play; not a TU3 setting): a
    // linear scale, 2^EV, on the frame exposure the game feeds its lit programs (g_envattributes[2].x = world_exposure x exposure:
    // every native world program incl. the sky, and the native character), so the brighter or darker scene still runs through the
    // game's own tone chain, bloom threshold and colour grade. The stand-in shaders without that input take the same scale
    // (map.frag host_exposure). 1 = the retail image, bit for bit.
    float user_exposure = 1.f;
    bool meter = false; // measure this frame's brightness (VulkanRenderer::scene_luminance; needs the bloom passes)
    std::array<float, 3> clear_colour{0.075f, 0.08f, 0.095f}; // diagnostic background, not the sky
    // Per-frame debug geometry (e.g. DebugDraw::tested()/on_top()); copied during draw_frame.
    std::span<const LineVertex> debug_tested, debug_on_top;
    BloomParams bloom;
    // ==== Killed It effect ==== (Effects.StartKilledItEffect 82D5B8B8 -> cMsgKilledItEffect 0xD9F0E119 -> 82727E50 -> PostFX+0xD46..0xD58;
    // VisualFX_Animation 827F607C, RECOVERED): while on, the FxMatrix is lerped from the default rows to ApplyFX_NEW 827F13D8 of the
    // challenge's tKilledItEffect (saturation, add, contrast, frames) by min(frames since on / its frame count, 1). killed_it_rows are
    // ApplyFX_NEW's three rows (r, g, b, offset) for (rgb, 1); killed_it_mix 0 = off. Park worlds lerp their visualfx FxMatrix rows; the
    // open world's fast uber applies lerp(identity, rows) to its scene x 1.41 + bloom (HOST: TU3 switches to set 4414 there).
    float killed_it_mix = 0.f;
    std::array<std::array<float, 4>, 3> killed_it_rows{};
    // Used while park_items.skatepark (or ice_postfx) is set, bloom runs (enabled or native_output) and map_view is lit; otherwise
    // the fast uber.
    ParkPostFxParams park_postfx;
    // ==== replay-camera-menu ==== the ICE editor's post-effect set: PostFX 0x827F4D28 picks 4414 (0x113E) while
    // ICELITEManager::IsEditorOn (the Replay Editor) and clears 0x10; 827F50B0 runs the same passes as park set 286 (bloom 4, visualfx
    // 0x100, effect 8, full uber 2; bits 0x20 / 0x1000 have no branch there). The park post effects run with park_postfx's constants
    // (the host overrides the colour matrix rows from the take). Green Screen: (set & ~0x17) | 2 = no bloom (bloom.enabled false).
    bool ice_postfx = false;
    // SetParameters_MotionBlur 0x827F3418's previous camera (research/park_editor/remaining.md 6.2.5, R): GetMatrixPrevious 827E1E30
    // returns the interpolated CameraFrame's mMatrixPrevious, i.e. the camera one camera-sim tick earlier at this frame's
    // interpolation phase (DoSimRestore 827A0080 lerps mMatrix and mMatrixPrevious with the same t, 828E1588), and the current matrix
    // itself with PostFX effect 0x400 or the ghost camera. The host's view_projection of that camera; equal to view_projection on a
    // cut. has_motion_previous false: the previous drawn frame's view_projection (HOST fallback for hosts without a camera sim).
    bool has_motion_previous = false;
    Mat4 motion_previous_view_projection{};
    ScreenBlur screen_blur; // applied after the scene, before `ui`
    // TU3's fisheye final pass (postfx_basictex_fisheyePS, fisheye.frag): PostFX sub_827EE180 picks it while PostFX+3420 has 0x20 /
    // 0x1000 (an NIS / ICE camera; research/PARTY_PLAY.md section 13). Drawn after the scene, before screen_blur and `ui`; needs
    // VulkanRenderer::set_vignette_texture (f_vignette_texture). The constants are the shader's.
    struct Lens {
        bool enabled = false;
        float vignette_uv_offset[4]{}; // f_VignetteUVOffset
        float warp[4]{0.f, 1.f, 0.f, 0.f}; // f_Fisheye_Warp (x * rr^2 + y, z the vignette radius scale)
        float tint[4]{0.f, 1.f, 0.f, 0.f}; // f_bTint (y: the vignette's weight)
    } lens;
    UiFrame ui; // original APT frontend geometry, composited after the 3D scene
    std::span<const RibbonVertex> ribbons; // visual-indicator ribbons (world space), needs upload_ui_textures
    std::span<const RibbonBatch> ribbon_batches;
    // The skate.Park axis gizmo (TU3 render thread 0x8277F838, called by RenderMan 0x827FF7D0 after SceneRenderView::Render, i.e. in
    // the scene render target that "PostFX::End" 827EDDB8 begins, before the post effects 827F53B0; research/park_editor/remaining.md
    // 6.4): Sk8::Render::SimpleDraw::Draw_QuadList as a world-space triangle list (two triangles per quad, the white UI texture id
    // 0xFFFFFFFF), drawn at the end of the scene pass, with depth state 0x83067B48 (z test LESSEQUAL = reverse-Z GREATER_OR_EQUAL,
    // z write), the FE alpha blend 0x83068094 and no culling (simpledraw's 830782DC). Needs upload_ui_textures.
    std::span<const RibbonVertex> park_gizmo;
    // ==== replay-camera-menu ==== CLIP-space triangles (x, y in -1..1; drawn with an identity matrix) blended over the scene at the
    // end of the scene pass, after the park gizmo: the Replay Editor's tint quad (RenderMan 0x827FF7D0 -> 0x827FE770 draws it there,
    // after 0x8277F838 and before RenderTarget::End and the post effects: Draw_QuadList full screen, blend 0x83068094 = SRC_ALPHA /
    // ONE_MINUS_SRC_ALPHA, no depth test and no depth write (so the post passes keep the scene depth). The white texture 0xFFFFFFFF.
    std::span<const RibbonVertex> scene_overlay;
    // ==== Hall of Meat ==== the bones x-ray (TU3 0x827873B0, called by RenderMan 0x827FF7D0 after PostFX::End and before the front end):
    // an indexed triangle list over the finished picture on a depth buffer of its own, cleared first, so the bones show through the
    // skater and the world and hide only each other. bone_texture: their diffuse in upload_ui_textures' table.
    std::span<const BoneVertex> bones;
    std::span<const std::uint32_t> bone_indices;
    std::uint32_t bone_texture = ~0u;
    // ==== skater photo ==== (research/CAS_SKATER_PHOTO.md) world-space triangles with UI textures drawn FIRST in the scene pass
    // (before the map and the characters) with the park gizmo's pipeline: the photo's background behind the skater.
    // Needs upload_ui_textures.
    std::span<const RibbonVertex> backdrop;
    // The constant blocks of the RibbonBatch::spline_block batches (spline_defaultVS run on the GPU, ribbon_spline.vert).
    std::span<const SplineBlock> ribbon_splines;
    // The skate.Park ribbon labels (0x82869488, after the gizmo in 0x8277F838: the scene target, before the post effects): glyph quads as
    // triangle lists, font technique 0x77D60133 (depth 8307DDA8 LESSEQUAL + z write, blend 8307DEBC SRC_ALPHA / INV_SRC_ALPHA, raster
    // 830782E4 none, font_FontVS / font_FontPS). Needs upload_ui_textures.
    std::span<const LabelVertex> park_labels;
};

struct VisualMapStats {
    std::uint32_t textures{}, materials{};
    std::uint64_t vertices{}, opaque_triangles{}, blend_triangles{};
    std::uint64_t texture_bytes{}; // GPU bytes incl. generated mips
    std::uint32_t environment_cubes{}; // complete six-face environment textures bound as cubes
};

struct Capture {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> rgba;
    // In: read back the presented window image (swapchain size, after the upscale and the
    // bars) instead of the internal one. Needs transfer-source swapchain support.
    bool window = false;
};

// Presentation only: how the internal image is enlarged into a larger window.
// nearest shows the raw internal pixels (debugging); linear is a bilinear blit, like the
// console's video-output scaler; bicubic is a Catmull-Rom pass (shaders/present.frag)
// clamped to the source neighbourhood. Reducing (supersampled fixed mode) is always
// linear, and equal sizes are a plain copy.
enum class UpscaleFilter : std::uint8_t { nearest, linear, bicubic };

class VulkanRenderer {
public:
    struct Options {
        bool validation = false; // VK_LAYER_KHRONOS_validation + debug messenger
        bool vsync = true;
        RenderResolution resolution{}; // default: native (the output size)
        // Scene MSAA sample count (1 = off). Clamped down to what the device supports;
        // the FE blur and UI run single-sampled on the resolved image.
        std::uint32_t msaa_samples = 1;
        UpscaleFilter upscale = UpscaleFilter::bicubic; // presentation only
        // HOST (loading times): build the map pipelines on worker threads from the renderer's start, on one fixed descriptor layout
        // shared by every visual map that fits it, so no later map load compiles or waits for them (research/LOADING_TIMES.md).
        bool prepare_map_pipelines = false;
    };
    VulkanRenderer(NativeWindow, std::uint32_t width, std::uint32_t height, Options);
    ~VulkanRenderer();
    // HOST (loading times): start compiling the fixed layout's map pipelines on worker threads now (Options::prepare_map_pipelines;
    // once; without this call the first map that uses the layout starts it).
    void prepare_map_pipelines();
    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void upload_collision(std::span<const CollisionVertex>, const std::function<void()>& progress = {});
    void upload_lines(std::span<const LineVertex>);
    // Object dropper: extra opaque world geometry drawn with the map pipeline after the map (same SkateVertex layout; material ids
    // index the current visual map's materials). Replaced whole on each call; cleared with the visual map. Not a shadow caster.
    // caster_indices: how many of the first indices also cast into the dynamic shadow maps (default: all).
    void upload_dynamic_props(std::span<const assets::SkateVertex>, std::span<const std::uint32_t> indices, std::size_t caster_indices = ~std::size_t{0},
                              DynamicPropRanges ranges = {});
    // Rewrites vertices [first, first + n) of the last upload_dynamic_props in place (same indices, ranges and casters), copied at the
    // start of the next frame's command buffer behind pipeline barriers: no device wait, no reallocation (the skate.Park editor's held
    // items moving). False (nothing queued) when the range is outside that upload or too much is queued: upload again instead.
    bool update_dynamic_prop_vertices(std::uint32_t first, std::span<const assets::SkateVertex>);
    // Uploads visual map geometry, materials and RGBA8 mip-0 textures; mips are
    // generated on the GPU with a box filter (approximation: original mips are
    // not in the .skate intermediate). Texture ids are one-based; slot 0 = white.
    // Progress runs on the render thread between completed transfer batches.
    // It may present UI-only frames; it must not start another scene upload.
    VisualMapStats upload_visual_map(const VisualMapData&, std::span<const assets::SkateTexture>, const std::function<void()>& progress = {});
    // ---- world texture streaming (research/WORLD_STREAMING_TEXTURES.md)
    // Shows `texture` (the original stored format and mips) for map texture `id` (one-based, as the materials use it) instead of
    // the copy upload_visual_map uploaded; nullptr returns to that copy. The upload runs inside the next frames' command buffers
    // (a per-frame byte budget) and the descriptor follows each frame in flight, so nothing waits for the GPU. No-op without a map.
    void stream_map_texture(std::uint32_t id, std::shared_ptr<const assets::GpuTexture> texture);
    // Uploads every queued stream texture now (one blocking submit): before the first frame, after a teleport.
    void flush_streamed_textures();
    struct StreamedTextureStats {
        std::uint64_t map_texture_bytes{};  // upload_visual_map's images (GPU allocation sizes)
        std::uint64_t streamed_bytes{};     // swapped-in stream images now
        std::size_t streamed{}, queued{};
        std::uint64_t uploaded_last_frame{}; // bytes copied in the last frame
        std::uint64_t uploaded_total{};
    };
    StreamedTextureStats streamed_texture_stats() const;
    // The retail deck occlusion sprite (globaltextures.rx2 board_occlusion.Texture).
    // Until set, a white texture is bound (no occlusion).
    void set_board_occlusion_texture(const assets::SkateTexture&);
    // The fisheye pass's f_vignette_texture (miscboot.big globaltextures.rx2 `vignette_gradient`, FrameParams::lens).
    void set_vignette_texture(const assets::SkateTexture&);
    void set_colour_lut_texture(const assets::SkateTexture&);
    // Uploads decoded RX2 UI textures in the same order used by UiVertex::texture.
    void upload_ui_textures(std::span<const assets::SkateTexture>);
    // Replace pixels in an existing zero-based UI source slot (e.g. original FMV).
    // Dimensions must remain unchanged; descriptors and pipelines are retained.
    void update_ui_texture(std::uint32_t slot, const assets::SkateTexture&);
    bool has_visual_map() const;
    // Marks the swapchain for recreation; zero size pauses drawing (minimised).
    void resize(std::uint32_t width, std::uint32_t height);
    // Takes effect on the next frame; render targets are rebuilt as needed.
    void set_resolution(const RenderResolution&);
    void set_upscale(UpscaleFilter); // next frame
    UpscaleFilter upscale() const;
    // Returns false when nothing was presented (zero-size or out-of-date
    // swapchain). With `capture`, the INTERNAL render image (unscaled, before
    // presentation) is read back as RGBA8.
    bool draw_frame(const FrameParams&, Capture* capture = nullptr);
    // ==== skater photo ==== Draws the frame's scene into the renderer's own off-screen target of `size` (colour + depth, the
    // scene's MSAA) and reads it back into `capture` (RGBA8, `size`). Nothing is acquired from, drawn into or presented to the
    // swapchain: the window keeps its last presented frame. No bloom, FE blur, park post effects or UI (TU3 renders the
    // Edit Skaters photo into RenderMan +664 this way, research/CAS_SKATER_PHOTO.md 3). The target is released afterwards.
    bool draw_offscreen(const FrameParams&, Extent size, Capture& capture);
    void wait_idle();

    const std::string& device_name() const;
    std::uint32_t width() const;  // output (swapchain) size
    std::uint32_t height() const;
    const RenderResolution& resolution() const;
    // Internal size every pass renders at. Before the first swapchain exists it
    // is computed from the requested window size.
    Extent render_extent() const;
    // Where the internal image is shown inside the output (aspect preserved).
    Rect presented_rect() const;
    std::uint64_t validation_messages() const; // warnings + errors reported by layers
    std::uint64_t swapchain_recreations() const;
    std::uint32_t msaa_samples() const; // effective scene sample count
    // The brightness LiveExposure goes by, of the newest finished frame drawn with FrameParams::meter; below 0: none.
    float scene_luminance() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace skate3::render
