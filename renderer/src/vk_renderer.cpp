#include "skate3/render/vk_renderer.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/render/png_writer.hpp"
#include "skate3/render/live_exposure.hpp"
#include "skate3/render/game_closing.hpp" // ==== closing ====
#include "skate3/assets/xenos_texture.hpp"
#include <windows.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <atomic>
#include <functional>
#include <mutex>
#include <span>
#include <thread>
#include <iostream>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <optional>
#include <map>
#include <unordered_map>
#include <deque>
#include <stdexcept>
#include "skate3/render/visibility.hpp"

namespace skate3::render {
namespace {

// ---- HOST diagnostic: draw-call counters for the RENDER_STATS line (research/RENDER_CULL_LOD.md) ----
// Every vkCmdDraw* this file records goes through these (the macros below), so a frame's API calls and the draws they issue
// (an indirect call counts its drawCount) are known without changing any call site. Counted on the recording thread only.
std::uint64_t g_draw_calls = 0, g_draw_items = 0;
void counted_cmd_draw(VkCommandBuffer c, std::uint32_t v, std::uint32_t i, std::uint32_t fv, std::uint32_t fi) {
    ++g_draw_calls; ++g_draw_items; vkCmdDraw(c, v, i, fv, fi);
}
void counted_cmd_draw_indexed(VkCommandBuffer c, std::uint32_t n, std::uint32_t i, std::uint32_t f, std::int32_t v, std::uint32_t fi) {
    ++g_draw_calls; ++g_draw_items; vkCmdDrawIndexed(c, n, i, f, v, fi);
}
void counted_cmd_draw_indexed_indirect(VkCommandBuffer c, VkBuffer b, VkDeviceSize o, std::uint32_t n, std::uint32_t s) {
    ++g_draw_calls; g_draw_items += n; vkCmdDrawIndexedIndirect(c, b, o, n, s);
}
#define vkCmdDraw counted_cmd_draw
#define vkCmdDrawIndexed counted_cmd_draw_indexed
#define vkCmdDrawIndexedIndirect counted_cmd_draw_indexed_indirect

const std::uint32_t collision_vert_spv[] =
#include "collision.vert.spv.inc"
    ;
const std::uint32_t collision_frag_spv[] =
#include "collision.frag.spv.inc"
    ;
const std::uint32_t lines_vert_spv[] =
#include "lines.vert.spv.inc"
    ;
const std::uint32_t lines_frag_spv[] =
#include "lines.frag.spv.inc"
    ;
const std::uint32_t map_vert_spv[] =
#include "map.vert.spv.inc"
    ;
// Map shader variants (renderer/CMakeLists.txt, docs/rendering/WORLD_MATERIALS.md "Map shader variants"): the world pipelines (the
// district, merged skate.Park objects, dropper props) are map_world.vert + map_world.frag (the translated world programs only), the
// character pipelines (skater, board, living-world actors, hair) map.vert + map_character.frag (the character programs only).
const std::uint32_t map_world_vert_spv[] =
#include "map_world.vert.spv.inc"
    ;
const std::uint32_t map_world_frag_spv[] =
#include "map_world.frag.spv.inc"
    ;
const std::uint32_t map_character_frag_spv[] =
#include "map_character.frag.spv.inc"
    ;
// The same two fragment shaders without the subgroup-vote skip (research/PERFORMANCE.md): for a device whose fragment stage has no
// subgroup vote operations.
const std::uint32_t map_worldplain_frag_spv[] =
#include "map_worldplain.frag.spv.inc"
    ;
const std::uint32_t map_characterplain_frag_spv[] =
#include "map_characterplain.frag.spv.inc"
    ;
const std::uint32_t ui_vert_spv[] =
#include "ui.vert.spv.inc"
    ;
const std::uint32_t ui_frag_spv[] =
#include "ui.frag.spv.inc"
    ;
const std::uint32_t blur_vert_spv[] =
#include "blur.vert.spv.inc"
    ;
const std::uint32_t bloom_frag_spv[] =
#include "bloom.frag.spv.inc"
    ;
const std::uint32_t blur_frag_spv[] =
#include "blur.frag.spv.inc"
    ;
const std::uint32_t ribbon_vert_spv[] =
#include "ribbon.vert.spv.inc"
    ;
const std::uint32_t ribbon_frag_spv[] =
#include "ribbon.frag.spv.inc"
    ;
const std::uint32_t particle_frag_spv[] = // retail particles: lionREC_RenderPS + its alpha test (RibbonProgram::particle)
#include "particle.frag.spv.inc"
    ;
const std::uint32_t ribbon_spline_frag_spv[] = // skate.Park location ribbons: spline_defaultPS / spline_darkenPS + the 0x80 mask
#include "ribbon_spline.frag.spv.inc"
    ;
const std::uint32_t ribbon_mark_frag_spv[] = // skate.Park foreground ribbons' stencil-128 (8307DDB8) into the colour mark
#include "ribbon_mark.frag.spv.inc"
    ;
const std::uint32_t ribbon_spline_vert_spv[] = // skate.Park location ribbons: TU3's spline_defaultVS (RibbonBatch::spline_block)
#include "ribbon_spline.vert.spv.inc"
    ;
const std::uint32_t font_label_vert_spv[] = // skate.Park ribbon labels: 0x82805938's projection + font_FontVS
#include "font_label.vert.spv.inc"
    ;
const std::uint32_t font_label_frag_spv[] = // skate.Park ribbon labels: font_FontPS
#include "font_label.frag.spv.inc"
    ;
const std::uint32_t present_frag_spv[] =
#include "present.frag.spv.inc"
;
const std::uint32_t park_mask_frag_spv[] =
#include "park_mask.frag.spv.inc"
;
const std::uint32_t park_edge_frag_spv[] =
#include "park_edge.frag.spv.inc"
    ;
const std::uint32_t blur_masked_frag_spv[] =
#include "blur_masked.frag.spv.inc"
    ;
const std::uint32_t fisheye_frag_spv[] =
#include "fisheye.frag.spv.inc"
    ;
const std::uint32_t hom_bones_vert_spv[] = // ==== Hall of Meat ====
#include "hom_bones.vert.spv.inc"
    ;
const std::uint32_t hom_bones_frag_spv[] =
#include "hom_bones.frag.spv.inc"
    ;
const std::uint32_t park_postfx_frag_spv[] =
#include "park_postfx.frag.spv.inc"
    ;
const std::uint32_t park_char_mark_frag_spv[] =
#include "park_char_mark.frag.spv.inc"
    ;
const std::uint32_t shadow_caster_vert_spv[] =
#include "shadow_caster.vert.spv.inc"
    ;
const std::uint32_t shadow_caster_alpha_vert_spv[] = // the alpha-tested casters' `shadow` technique (research/SHADOWS.md 10)
#include "shadow_caster_alpha.vert.spv.inc"
    ;
const std::uint32_t shadow_caster_alpha_frag_spv[] =
#include "shadow_caster_alpha.frag.spv.inc"
    ;
const std::uint32_t shadow_quad_vert_spv[] =
#include "shadow_quad.vert.spv.inc"
    ;
const std::uint32_t shadow_alias_frag_spv[] =
#include "shadow_alias.frag.spv.inc"
    ;
const std::uint32_t shadow_post_frag_spv[] =
#include "shadow_post.frag.spv.inc"
    ;

void check(VkResult r, const char* what) {
    if (r != VK_SUCCESS) {
        char message[256];
        std::snprintf(message, sizeof message, "Vulkan: %s failed (VkResult %d)", what, static_cast<int>(r));
        throw std::runtime_error(message);
    }
}

struct PushConstants {
    float view_projection[16];
    float camera_position[4];
    std::uint32_t mode[4];  // colour, wire, picked triangle, filter kind
    std::uint32_t extra[4]; // filter value
};
static_assert(sizeof(PushConstants) == 112);

constexpr std::uint32_t frames_in_flight = 2;
constexpr VkFormat depth_format = VK_FORMAT_D32_SFLOAT;

// Skate 3 shadow targets (827F7CA8, research/SHADOWS.md): a 1536x512 D24S8
// cascade atlas of three 512x512 tiles, a k_16_16 512x512 blur tile and the
// k_16_16 1536x512 blurred atlas.
constexpr std::uint32_t shadow_tile = 512, shadow_atlas_width = 3 * shadow_tile;
constexpr VkFormat shadow_blur_format = VK_FORMAT_R16G16_UNORM;
constexpr VkFormat shadow_raw_format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkDeviceSize shadow_uniform_stride = 8192;

// map.frag ShadowFrame (std140).
struct ShadowUniform {
    float csm_row0[3][4];
    float csm_row1[4], csm_row2[4];
    float self_bias[4], blur_bias[4];
    float deck_row[3][4];
    float deck_params[4], deck_colour[4];
    std::uint32_t flags[4];
    float view_light[4];
    float water_pca[7][4],water_time[4];
    float actor_look[3 * max_actor_looks][4]; // FrameParams::actor_looks, identity looks past its end
    float cas_graphic[10][4]; // FrameParams::cas_graphics: per zone (a, b, c, live) and (d, e, f, 0)
    float park_highlight[4];  // FrameParams::park_items.highlight (skate.Park `highlight` technique i_params[1])
    std::uint32_t park_flags[4]; // x: FrameParams::park_items.skatepark (RenderMan+0x34786: the DMOs' `skatepark` technique)
    float world_row[3][4];       // WorldShadow_MatRow[0..2] (fit_world_shadow; zero while the world-shadow pass is off)
    // Park-world set (research/SHADOWS.md 9): CSM_Mat_Row0_Exp[0..1], CSM_Mat_Row1_Exp, CSM_Mat_Row2_Exp (zero while the far set is
    // off), g_CSMExpBias (S+224), g_DynamicShadowColour / g_ExponentialShadowColour / g_SelfShadowColour (S+256 / S+272 / S+288).
    float exp_row0[2][4], exp_row1[4], exp_row2[4];
    float exp_bias[4], dynamic_shadow_colour[4], exp_shadow_colour[4], self_shadow_colour[4];
    float park_projected[2][4]; // g_skateparkProjectedTransform[0..1] (the characters' `skatepark` programs; texture id: park_flags[1])
    // HOST user exposure (FrameParams::user_exposure) for the stand-in paths that do not read the frame exposure push value:
    // x = the linear scale (before a tone chain), y = its square root (paths whose output is already the gamma-space value).
    float host_exposure[4];
};
static_assert(sizeof(ShadowUniform) <= shadow_uniform_stride);
// map.vert declares only g_fAnimationTime (layout(offset = 336) vec4 water_time): keep the two in step.
static_assert(offsetof(ShadowUniform, water_time) == 336);

// park_postfx.frag ParkPostFx (std140); FrameParams::park_postfx + the per-frame terms (research/park_editor/remaining.md 6.2.4).
struct ParkPostFxUniform {
    float vfx[17][4];
    float blur_xxx[4], blur_yyy[4], blur_www[4];
    float uber[6][4];
    float taps_mb[9][4], taps_dof[9][4];
    float depth_adapter[4], texel[4], misc[4];
};
constexpr VkDeviceSize park_postfx_uniform_stride = 1024;
static_assert(sizeof(ParkPostFxUniform) <= park_postfx_uniform_stride);

struct ShadowPostPush {
    float uv_scale_offset[4];
    float blur_weights[4];
    float exp_bias[4]; // g_CSMExpBias (c1 of the shadow_*blur_exp_* programs)
    std::uint32_t program, pad[3];
};

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    std::uint32_t count = 0;
};

VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                              VkDebugUtilsMessageTypeFlagsEXT,
                                              const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        ++*static_cast<std::uint64_t*>(user);
        std::fprintf(stderr, "[vulkan-validation] %s\n", data->pMessage);
    }
    return VK_FALSE;
}

} // namespace

struct VulkanRenderer::Impl {
    Options options;
    NativeWindow window;
    std::uint32_t requested_width, requested_height;
    std::uint64_t validation_count = 0, recreations = 0;
    std::string device_name;

    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory_properties{};

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat colour_format = VK_FORMAT_UNDEFINED; // swapchain (presentation only)
    VkExtent2D extent{};
    bool swapchain_dirty = false;
    std::vector<VkImage> images;
    std::vector<VkSemaphore> render_finished; // one per swapchain image

    // Internal render targets: every pass renders here at render_size, which
    // follows the resolution policy, never the swapchain unless match_output.
    static constexpr VkFormat render_format = VK_FORMAT_R8G8B8A8_UNORM;
    Extent render_size{};
    VkImage colour_image = VK_NULL_HANDLE;
    VkDeviceMemory colour_memory = VK_NULL_HANDLE;
    VkImageView colour_view = VK_NULL_HANDLE;
    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    // MSAA: the scene renders into msaa_image (and a multisampled depth_image) and
    // resolves into colour_image; blur and UI then work on the resolved image.
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkImage msaa_image = VK_NULL_HANDLE;
    VkDeviceMemory msaa_memory = VK_NULL_HANDLE;
    VkImageView msaa_view = VK_NULL_HANDLE;
    // ==== skater photo ==== draw_offscreen's own scene targets (TU3 renders the photo into RenderMan +664, never the screen):
    // colour, depth and (multisampled) colour at the requested size, swapped in for the internal ones during that draw only.
    struct OffscreenTargets {
        Extent size{};
        VkImage colour = VK_NULL_HANDLE, depth = VK_NULL_HANDLE, msaa = VK_NULL_HANDLE;
        VkDeviceMemory colour_memory = VK_NULL_HANDLE, depth_memory = VK_NULL_HANDLE, msaa_memory = VK_NULL_HANDLE;
        VkImageView colour_view = VK_NULL_HANDLE, depth_view = VK_NULL_HANDLE, msaa_view = VK_NULL_HANDLE;
    } offscreen_targets;
    // FE blur: [0] copy of the scene, [1] horizontal pass; the vertical pass writes colour_image.
    std::array<VkImage, 2> blur_images{};
    std::array<VkDeviceMemory, 2> blur_memory{};
    std::array<VkImageView, 2> blur_views{};
    VkSampler blur_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout blur_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool blur_pool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> blur_sets{};
    VkPipelineLayout blur_layout = VK_NULL_HANDLE;
    VkPipeline blur_pipeline = VK_NULL_HANDLE;
    // The masked FE blur (blur_masked.frag, `hBlurMasked`): binding 0 the scene copy blur_images[0], binding 1 the stencil-128 mark
    // blur_images[1] (park_mask.frag), the blur push constants.
    VkDescriptorSetLayout masked_blur_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool masked_blur_pool = VK_NULL_HANDLE;
    VkDescriptorSet masked_blur_set = VK_NULL_HANDLE;
    VkPipelineLayout masked_blur_layout = VK_NULL_HANDLE;
    VkPipeline masked_blur_pipeline = VK_NULL_HANDLE;
    // TU3's fisheye final pass (fisheye.frag, FrameParams::lens): binding 0 the scene copy blur_images[0], binding 1 the vignette
    // gradient (set_vignette_texture); the pass is skipped until both are written.
    VkDescriptorSetLayout fisheye_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool fisheye_pool = VK_NULL_HANDLE;
    VkDescriptorSet fisheye_set = VK_NULL_HANDLE;
    VkPipelineLayout fisheye_layout = VK_NULL_HANDLE;
    VkPipeline fisheye_pipeline = VK_NULL_HANDLE;
    bool fisheye_scene_written = false; // binding 0 written for the current render targets (vignette_textures: binding 1)
    // Bicubic presentation upscale (Options::upscale): colour_image sampled into the swapchain
    // image through blur_set_layout / blur_layout. The pipeline follows the swapchain format.
    std::vector<VkImageView> image_views; // swapchain colour-attachment views, when supported
    bool swapchain_readable = false;      // transfer-source swapchain: Capture::window
    bool surface_capabilities2 = false;   // VK_KHR_get_surface_capabilities2 enabled (instance)
    bool full_screen_exclusive = false;   // VK_EXT_full_screen_exclusive enabled: swapchains say DISALLOWED
    VkDescriptorSet present_set = VK_NULL_HANDLE; // from blur_pool
    VkPipeline present_pipeline = VK_NULL_HANDLE;
    VkFormat present_format = VK_FORMAT_UNDEFINED;
    const char* present_path = "copy"; // last presentation: copy, reduce, nearest, linear or bicubic
    // SKATE3_GPU_TIMING diagnostic: per frame slot, timestamps at the frame start, the
    // presentation start and the end; averages go to stdout every 120 frames.
    VkQueryPool timing_pool = VK_NULL_HANDLE;
    std::array<bool, frames_in_flight> timing_written{};
    // HOST diagnostic (SKATE3_GPU_PASSES=1, research/PERFORMANCE.md): a timestamp at every draw() checkpoint (0..31, ALL_COMMANDS);
    // GPU_PASSES prints, every 120 frames, the mean GPU milliseconds between each checkpoint and the previous one written.
    static constexpr std::uint32_t pass_marks = 32;
    VkQueryPool passes_pool = VK_NULL_HANDLE;
    std::array<std::array<bool, pass_marks>, frames_in_flight> passes_written{};
    std::array<double, pass_marks> passes_ms{};
    std::array<std::uint32_t, pass_marks> passes_from{};
    std::uint32_t passes_frames = 0;
    void read_passes() {
        if (!passes_pool) return;
        auto& written = passes_written[frame];
        std::int32_t previous = -1;
        std::uint64_t previous_t = 0;
        bool any = false;
        // in the order they were written (the characters' marks sit around the map's blends), so each span is from the mark before it
        std::array<std::pair<std::uint64_t, std::uint32_t>, pass_marks> order{};
        std::size_t marks = 0;
        for (std::uint32_t n = 0; n < pass_marks; ++n) {
            if (!written[n]) continue;
            std::uint64_t t = 0;
            if (vkGetQueryPoolResults(device, passes_pool, frame * pass_marks + n, 1, sizeof t, &t, sizeof t, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) continue;
            order[marks++] = {t, n};
        }
        std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(marks));
        for (std::size_t k = 0; k < marks; ++k) {
            const auto [t, n] = order[k];
            if (previous >= 0) { passes_ms[n] += static_cast<double>(t - previous_t) * static_cast<double>(limits.timestampPeriod) * 1e-6; passes_from[n] = static_cast<std::uint32_t>(previous); }
            previous = static_cast<std::int32_t>(n);
            previous_t = t;
            any = true;
        }
        written.fill(false);
        if (!any || ++passes_frames < 120) return;
        double total = 0.0;
        std::cout << "GPU_PASSES";
        for (std::uint32_t n = 0; n < pass_marks; ++n)
            if (passes_ms[n] > 0.0) { std::cout << ' ' << passes_from[n] << '-' << n << ' ' << passes_ms[n] / passes_frames; total += passes_ms[n]; }
        std::cout << " total " << total / passes_frames << "\n";
        passes_ms.fill(0.0);
        passes_frames = 0;
    }
    double timing_frame_ms = 0.0, timing_present_ms = 0.0;
    std::uint32_t timing_frames = 0;
    // The same print's CPU side: the time between draw calls and the time draw blocks in the
    // frame fence, the image acquire and the present call (the rest of the interval is host work).
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
    std::chrono::steady_clock::time_point timing_last_draw{};
    double timing_interval_ms = 0.0, timing_fence_ms = 0.0, timing_acquire_ms = 0.0, timing_queue_present_ms = 0.0, timing_draw_ms = 0.0;
    std::uint32_t timing_intervals = 0;
    std::array<VkImage,4> bloom_images{};
    std::array<VkDeviceMemory,4> bloom_memory{};
    std::array<VkImageView,4> bloom_views{};
    std::array<Extent,4> bloom_sizes{};
    VkDescriptorSetLayout bloom_set_layout{};VkDescriptorPool bloom_pool{};VkPipelineLayout bloom_layout{};VkPipeline bloom_pipeline{};
    std::array<VkDescriptorSet,6> bloom_sets{};
    std::array<Buffer, frames_in_flight> meter{}; // FrameParams::meter: the coarse bloom image of the slot's frame, read once its fence has passed
    std::array<Extent, frames_in_flight> metered{}; // 0 x 0: that frame was not measured
    float luminance = -1.f;

    VkCommandPool command_pool = VK_NULL_HANDLE;
    std::array<VkCommandBuffer, frames_in_flight> commands{};
    std::array<VkSemaphore, frames_in_flight> image_available{};
    std::array<VkFence, frames_in_flight> in_flight{};
    std::uint32_t frame = 0;

    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline collision_pipeline = VK_NULL_HANDLE, lines_pipeline = VK_NULL_HANDLE;
    Buffer collision, lines, readback;
    VkPhysicalDeviceLimits limits{};
    // Per-frame debug lines: host-visible, persistently mapped, one per frame in flight.
    std::array<Buffer, frames_in_flight> debug_lines{};
    std::array<void*, frames_in_flight> debug_mapped{};
    std::array<Buffer, frames_in_flight> board_vertices{};
    // FrameParams::board_vertex_changes per frame slot (research/PERFORMANCE.md): the ranges written by the host since the slot's buffer
    // was last filled; `board_stale` = fill it whole. Every draw call notes its changes into every slot first, so a slot that is filled
    // gets all changes made while it was in flight.
    std::array<std::vector<std::pair<std::uint32_t, std::uint32_t>>, frames_in_flight> board_pending{};
    std::array<bool, frames_in_flight> board_stale{true, true};
    std::array<std::size_t, frames_in_flight> board_filled_count{};
    void note_board_changes(const FrameParams& p) {
        if (!p.board_vertex_changes_known) {
            board_stale.fill(true);
            for (auto& v : board_pending) v.clear();
            return;
        }
        for (std::size_t k = 0; k < frames_in_flight; ++k) {
            if (board_stale[k]) continue;
            auto& v = board_pending[k];
            v.insert(v.end(), p.board_vertex_changes.begin(), p.board_vertex_changes.end());
            if (v.size() > 8192) { v.clear(); board_stale[k] = true; }
        }
    }
    // Dynamic shadows and deck occlusion (research/SHADOWS.md).
    VkFormat shadow_ds_format = VK_FORMAT_UNDEFINED;
    VkImage shadow_ds = VK_NULL_HANDLE;
    VkDeviceMemory shadow_ds_memory = VK_NULL_HANDLE;
    VkImageView shadow_ds_view = VK_NULL_HANDLE, shadow_depth_view = VK_NULL_HANDLE, shadow_stencil_view = VK_NULL_HANDLE;
    VkImage shadow_raw = VK_NULL_HANDLE, shadow_tile_image = VK_NULL_HANDLE, shadow_blurred = VK_NULL_HANDLE;
    VkDeviceMemory shadow_raw_memory = VK_NULL_HANDLE, shadow_tile_memory = VK_NULL_HANDLE, shadow_blurred_memory = VK_NULL_HANDLE;
    VkImageView shadow_raw_view = VK_NULL_HANDLE, shadow_tile_view = VK_NULL_HANDLE, shadow_blurred_view = VK_NULL_HANDLE;
    VkSampler shadow_point = VK_NULL_HANDLE, shadow_border = VK_NULL_HANDLE, board_sampler = VK_NULL_HANDLE;
    VkSampler shadow_receiver_point = VK_NULL_HANDLE, shadow_exp_sampler = VK_NULL_HANDLE; // TU3 8307E02C / 8307E028 (map bindings 6 / 13)
    VkDescriptorSetLayout shadow_alias_set_layout = VK_NULL_HANDLE, shadow_post_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool shadow_pool = VK_NULL_HANDLE;
    VkDescriptorSet shadow_alias_set = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> shadow_post_sets{}; // [0] raw atlas source, [1] blur tile source
    VkPipelineLayout shadow_alias_layout = VK_NULL_HANDLE, shadow_post_layout = VK_NULL_HANDLE;
    VkPipeline shadow_caster_pipeline = VK_NULL_HANDLE, shadow_alias_pipeline = VK_NULL_HANDLE, shadow_post_pipeline = VK_NULL_HANDLE;
    Buffer shadow_uniforms;
    void* shadow_uniform_mapped = nullptr;
    // Static world-shadow map (shadowWorld: the shadow manager's +36, 512 x 512 D24S8, research/SHADOWS.md 8), its caster
    // pipeline (the `default` pass of the WorldShadow effect) and the map's caster blocks (fit_world_shadow).
    VkImage world_shadow_ds = VK_NULL_HANDLE;
    VkDeviceMemory world_shadow_ds_memory = VK_NULL_HANDLE;
    VkImageView world_shadow_ds_view = VK_NULL_HANDLE, world_shadow_depth_view = VK_NULL_HANDLE;
    VkPipeline world_shadow_caster_pipeline = VK_NULL_HANDLE;
    std::vector<WorldShadowBlock> world_shadow_blocks;
    struct WorldShadowState {
        bool pass = false, draw = false;                 // FrameParams::world_shadow, with a map to fit over
        std::array<std::array<float, 4>, 3> rows{};      // WorldShadow_MatRow[0..2]
        Mat4 caster{};                                   // Vulkan caster transform
        std::vector<CullRun> runs;                       // the visible blocks' index ranges, merged where contiguous
    } world_shadow;
    std::uint32_t world_shadow_fits = 0; // the one-time WORLD_SHADOW log line describes the 120th fit since the map upload
    // HOST performance (research/PERFORMANCE.md 4.15): the map is a pure function of what record_world_shadow_pass draws from (the
    // caster transform, the draw ranges, the map geometry, the pipeline, the image), so a frame whose inputs equal the last recorded
    // pass's bit for bit keeps the image instead of drawing the same depths again (an idle camera: the fit is texel-snapped).
    // SKATE3_WORLD_SHADOW_REUSE=0 draws it every frame.
    struct WorldShadowKept {
        bool valid = false, draw = false;
        Mat4 caster{};
        std::vector<CullRun> runs;
        std::uint64_t geometry = 0;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
    } world_shadow_kept;
    std::uint64_t map_geometry_generation = 0; // bumped by every map vertex / index upload or release
    std::uint64_t world_shadow_reused = 0, world_shadow_recorded = 0;
    // Diagnostic (HOST): SKATE3_WORLD_SHADOW_DUMP=<png> writes the map once, at the SKATE3_WORLD_SHADOW_DUMP_FRAME-th drawn pass
    // (default 300), as grey = 1 - depth (white = highest caster, black = cleared).
    std::string world_shadow_dump_path;
    std::uint32_t world_shadow_dump_at = 300, world_shadow_drawn = 0;
    int world_shadow_dump_slot = -1;
    Buffer world_shadow_dump;
    // Park-world far set (research/SHADOWS.md 9): shadowAtlasExponential = the shadow manager's +128, a 1024 x 512 G16R16 target with
    // a linear filter (827F7F90), two 512 x 512 tiles; the far casters (HOST: the merged skate.Park objects' triangles in blocks,
    // split by the `shadow` technique's cull mode: 830782EC raw 6 = FRONT, the alpha-test park / DMO effects 830782E4 raw 4 = none)
    // and the dropper props; the frame's fit and rows.
    VkImage shadow_exp = VK_NULL_HANDLE;
    VkDeviceMemory shadow_exp_memory = VK_NULL_HANDLE;
    VkImageView shadow_exp_view = VK_NULL_HANDLE;
    VkPipeline shadow_caster_two_sided_pipeline = VK_NULL_HANDLE;
    // The alpha-tested casters' `shadow` pass (research/SHADOWS.md 10): environmentparkalphatest / alphatestdynamicobject_shadowPS kill
    // pixels with diffuse alpha < 0.12. Built against the map pipeline layout (it reads the map's materials and textures), one per
    // layout the renderer has used (map layouts are retained across worlds), destroyed with the shadow resources.
    std::vector<std::pair<VkPipelineLayout, VkPipeline>> shadow_alpha_casters;
    std::vector<CullRun> park_shadow_runs; // HOST caster ranges of the merged park objects (cull_back: FRONT, else two-sided)
    float park_shadow_top = -INFINITY;     // their highest vertex
    // The dynamic props buffer (upload_dynamic_props): the dropper's DMOs, then the live park's pieces / objects / held items, all of
    // them shadow-view entities of type 0x42 in TU3 (TerrianPresEntity, DMO entities): the far set's casters, in cull runs.
    std::vector<CullRun> prop_shadow_runs;
    float prop_top = -INFINITY;            // highest vertex of the dynamic props
    // update_dynamic_prop_vertices: vertex bytes written in place at the start of the next frame's command buffer (offset, bytes),
    // and the uploaded vertices' heights (prop_top kept exact: the max over the vertices the indices reference, as at upload).
    std::vector<std::pair<VkDeviceSize, std::vector<std::uint8_t>>> prop_vertex_updates;
    std::vector<float> prop_heights;
    std::vector<std::uint8_t> prop_referenced;
    std::vector<std::uint8_t> material_culls_back; // per uploaded map material: visual_material_flags::culls_back
    struct ParkShadowState {
        bool park = false, draw = false;
        ParkShadowFrame fit;
        std::array<float, 4> exp_bias{}, colours[3]{};
    } park_shadow;
    std::uint32_t park_shadow_fits = 0; // the one-time PARK_SHADOW log line describes the 120th far fit
    // Diagnostic (HOST): SKATE3_PARK_SHADOW_DUMP=<png> writes shadowAtlasExponential's .x once (grey = 1 - stored depth), at the
    // SKATE3_WORLD_SHADOW_DUMP_FRAME-th drawn far set (default 300).
    std::string park_shadow_dump_path;
    std::uint32_t park_shadow_drawn = 0;
    int park_shadow_dump_slot = -1;
    Buffer park_shadow_dump;
    std::uint32_t model_vertex_first = 0, model_vertex_count = 0;

    // Visual map (converted .skate intermediate).
    struct Texture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        std::shared_ptr<const assets::SkateTexture> original_pixels;
        std::uint64_t allocation_bytes=0;
        std::int32_t pool_block=-1;         // streamed images: sub-allocated from stream_pool (memory is the block's, not owned)
        VkDeviceSize pool_offset=0,pool_size=0;
        std::uint64_t ui_identity=0;        // ==== loading frames ==== UI images: name / size / texel identity (0 = unknown, never reused)
    };
    using TextureCacheKey=std::tuple<std::string,std::uint32_t,std::uint32_t>;
    std::multimap<TextureCacheKey,Texture> retained_textures;
    std::uint64_t retained_texture_bytes=0;
    std::uint64_t retained_texture_limit=1536ull<<20;
    std::vector<Texture> textures; // [0] = 1x1 white
    std::uint32_t video_screen = 0; // ==== big screens ==== the map texture record_video_screen refills (0: the map has no screen)
    Extent video_screen_size{};
    std::vector<Texture> cube_textures; // [0] = 1x1 white cube, then VisualMapData::environment_textures
    std::vector<std::pair<std::uint32_t,std::uint32_t>> ui_sizes;
    std::vector<Texture> ui_textures; // [0] = white, then the original frontend RX2 textures
    std::uint32_t ui_descriptor_count = 0; // ==== loading frames ==== the UI set's image array size (0 = no set; upload_ui_textures)
    std::vector<Texture> colour_lut_textures;
    std::vector<Texture> board_occlusion_textures; // [0] = white, [1] = board_occlusion once set
    std::vector<Texture> vignette_textures;        // the fisheye pass's f_vignette_texture (empty: no fisheye pass)
    std::array<VkSampler, 2> ui_samplers{};
    // 0 base repeat/aniso, 1 lightmap clamp bilinear mip 0, 2 environment cube (see map.frag)
    std::array<VkSampler, 4> samplers{};
    std::vector<BlendTriangle> blend_triangles;           // map blend triangles, sorted per frame
    std::array<Buffer, frames_in_flight> sorted_blend{};  // host-coherent, rewritten after its fence
    Buffer map_vertices, map_indices, map_materials;
    Buffer prop_vertices, prop_indices; // object dropper props (upload_dynamic_props)
    std::uint32_t prop_caster_indices = 0; // the leading prop indices that cast (skate.Park pieces after them do not)
    DynamicPropRanges prop_ranges;         // skate.Park item-state techniques (clamped to the index count at upload)
    std::uint32_t map_opaque_indices = 0, map_blend_indices = 0;
    std::uint32_t map_total_opaque_indices = 0;
    std::uint32_t actor_opaque_first = 0, actor_opaque_indices = 0;
    std::uint32_t actor_blend_first = 0, actor_blend_indices = 0;
    std::uint32_t actor_blend_depth_indices = 0; // the leading cac_alpha part of the actor blend range (VisualMapData::actor_blend_depth_count)
    std::uint32_t actor_opaque_casters = 0, actor_blend_casters = 0; // VisualMapData caster counts (no hat)
    std::uint32_t actor_hair_first = 0, actor_hair_indices = 0;
    std::uint32_t board_opaque_first = 0, board_opaque_indices = 0;
    std::uint32_t board_blend_first = 0, board_blend_indices = 0;
    // The opaque ranges above split where TU3's cull state changes (cull_runs; research/CULLING.md), drawn in order.
    std::vector<CullRun> map_opaque_runs, actor_opaque_runs, board_opaque_runs;
    // ---- View-frustum culling of the static map (research/RENDER_CULL_LOD.md) ----
    // map_opaque_clusters: ranges of the map's opaque indices (positions in map_indices) with their world boxes, in index order;
    // map_blend_clusters: ranges of the map's blended indices (positions in VisualMapData::blend_indices = blend_triangles * 3).
    // Each frame the visible opaque clusters become indirect draws in map_indirect[frame] (host-coherent, persistently mapped,
    // rewritten after the slot's fence) and only the visible blended triangles are sorted.
    std::vector<DrawCluster> map_opaque_clusters, map_blend_clusters;
    std::vector<ClusterGroup> map_opaque_groups, map_blend_groups; // runs of one retail model (group_clusters)
    std::vector<CurtainQuad> map_curtains;   // the district's anti-frustum quads (VisualMapData::curtains)
    // Living-world instances of the board / actor stream (VisualMapData::actor_instances) and, per frame, the index runs left out of
    // the scene pass and of each near cascade tile (hidden instances, instances outside the view / tile).
    std::vector<std::vector<IndexRun>> actor_instance_runs;
    std::vector<IndexRun> actor_excluded_scene;
    std::array<std::vector<IndexRun>, 3> actor_excluded_tile;
    std::uint32_t actor_drawn_scene = 0, actor_hidden = 0, actor_culled_scene = 0, actor_culled_tiles = 0;
    std::vector<AntiFrustum> anti_frustums;  // this frame's selection
    CulledRanges map_opaque_visible, map_blend_visible;
    std::array<Buffer, frames_in_flight> map_indirect{};
    std::array<VkDrawIndexedIndirectCommand*, frames_in_flight> map_indirect_mapped{};
    std::vector<BlendTriangle> visible_blend_scratch;
    std::uint32_t map_blend_drawn = 0;  // indices in this frame's sorted_blend buffer
    std::size_t map_blend_behind = 0;   // of those, the ones not in front of the skater (sort_blend_triangles)
    bool multi_draw_indirect = false;   // VkPhysicalDeviceFeatures::multiDrawIndirect enabled
    VkPhysicalDeviceFeatures physical_features{}; // what the device supports (queried at creation)
    bool map_islands = false;           // the clusters are TU3 islands (island sidecar), else HOST blocks
    // RENDER_STATS (SKATE3_GPU_TIMING / SKATE3_RENDER_STATS): sums over the stats window.
    bool render_stats = false;
    std::uint32_t stats_frames = 0;
    double stats_draw_calls = 0, stats_draw_items = 0, stats_map_triangles = 0, stats_map_ranges = 0, stats_visible_clusters = 0,
           stats_area_culled = 0, stats_blend_triangles = 0, stats_cull_ms = 0, stats_primitives = 0, stats_curtain_culled = 0, stats_anti = 0;
    VkQueryPool stats_pool = VK_NULL_HANDLE; // pipeline statistics: input-assembly primitives over the whole frame
    // Per-frame GPU time (timestamps, read_timing) and CPU recording time (acquire to submit) for the RENDER_STATS windows.
    double last_gpu_ms = 0, last_record_ms = 0, stats_gpu_ms = 0, stats_record_ms = 0;
    std::uint32_t stats_gpu_frames = 0;
    // SKATE3_CULL_AB=1 (HOST measurement): culling alternates off / on every RENDER_STATS window, so both modes share the run's
    // conditions (other GPU users, clocks); each line names its mode.
    bool cull_ab = false, ab_off = false;
    // SKATE3_PROXY_AB=1 (HOST measurement): the proxy world alternates off (every Pres cell in full detail) / on per RENDER_STATS window.
    bool proxy_ab = false;
    bool frame_cull = true; // this frame's effective FrameParams::frustum_cull
    // ==== proxy world ==== the map's Pres cell residency (VisualMapData::residency) and this frame's selection (select_residency).
    // While it is active the map draws through the culled ranges even without frustum culling (an unloaded cell is not drawn).
    MapResidency map_residency;
    ResidencyFrame residency_frame;
    bool map_residency_on = false;
    std::vector<WorldShadowBlock> world_shadow_resident; // this frame's world-shadow blocks of drawn sets
    double stats_resident_cells = 0, stats_proxy_sets = 0, stats_full_sets = 0, stats_residency_hidden = 0;
    std::array<bool, frames_in_flight> stats_written{};
    VkDescriptorSetLayout map_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool map_pool = VK_NULL_HANDLE;
    VkDescriptorSet map_set = VK_NULL_HANDLE; // the set of the frame being recorded (map_sets[frame], swapped in draw)
    std::array<VkDescriptorSet, frames_in_flight> map_sets{}; // one per frame in flight: stream swaps never touch a pending set
    // ==== texture limits ==== (HOST, 2026-12-03: a tester's Intel UHD 620 closed before its first frame, its driver lets a stage see 200
    // sampled images; the user: "make it dynamically work where it knows how much it can handles so a higher end machine doesnt miss
    // out") The map's texture array (set 0 binding 0, cubes binding 3) and the UI's image table (ui_set_layout binding 0) are one
    // descriptor array each. A device whose plain limits hold the map's fixed layout keeps plain sets, as before. A device below that
    // which offers more room for update-after-bind sampled images gets those two sets from update-after-bind pools, whose own limits
    // apply (VkPhysicalDeviceVulkan12Properties). texture_array_limit / texture_array_samplers: what either set may hold on this device.
    // SKATE3_SAMPLED_IMAGE_LIMIT=N (test aid) acts as a device whose plain limit is N.
    bool texture_arrays_uab = false;
    std::uint64_t texture_array_limit = 0, texture_array_samplers = 0;
    // The map's frame block (map.vert / map.frag ShadowFrame, a dynamic uniform buffer: frame / mark / character offsets) is set 1 of
    // map_layout: an update-after-bind set may hold no dynamic buffer. One set for every frame (the offset picks the frame's block).
    VkDescriptorSetLayout map_frame_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool map_frame_pool = VK_NULL_HANDLE;
    VkDescriptorSet map_frame_set = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> map_bind_sets() const { return {map_set, map_frame_set}; } // map_layout's sets 0 and 1
    void ensure_map_frame_set() {
        if (map_frame_set) return;
        const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sl.bindingCount = 1;
        sl.pBindings = &binding;
        check(vkCreateDescriptorSetLayout(device, &sl, nullptr, &map_frame_set_layout), "vkCreateDescriptorSetLayout(map frame block)");
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 1;
        pi.poolSizeCount = 1;
        pi.pPoolSizes = &size;
        check(vkCreateDescriptorPool(device, &pi, nullptr, &map_frame_pool), "vkCreateDescriptorPool(map frame block)");
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = map_frame_pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &map_frame_set_layout;
        check(vkAllocateDescriptorSets(device, &ai, &map_frame_set), "vkAllocateDescriptorSets(map frame block)");
    } // (written by write_map_shadow_descriptors, once the frame block's buffer exists)
    // the layout flags of a set holding one of the big texture arrays (`arrays`: its bindings' flags, update-after-bind on those arrays)
    void texture_array_flags(VkDescriptorSetLayoutCreateInfo& info, VkDescriptorSetLayoutBindingFlagsCreateInfo& flags_info,
                             std::vector<VkDescriptorBindingFlags>& flags, const VkDescriptorSetLayoutBinding* bindings,
                             std::initializer_list<std::uint32_t> arrays) const {
        if (!texture_arrays_uab) return;
        flags.assign(info.bindingCount, 0);
        for (std::uint32_t i = 0; i < info.bindingCount; ++i)
            if (std::find(arrays.begin(), arrays.end(), bindings[i].binding) != arrays.end()) flags[i] = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
        flags_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
        flags_info.bindingCount = info.bindingCount;
        flags_info.pBindingFlags = flags.data();
        info.pNext = &flags_info;
        info.flags |= VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    }
    // the human reason a texture array does not fit this device (thrown: the playtest shows it in its message box)
    std::string texture_limit_problem(const char* what, std::uint64_t needed) const {
        return std::string("This graphics card (") + device_name + ") can use " + std::to_string(texture_array_limit) + " textures at once; " + what + " " +
               std::to_string(needed) + ".\n\nUpdate the graphics driver and try again. If that does not help, this card cannot run the game.";
    }
    bool bc_supported = false;
    std::map<VkFormat, bool> format_usable_cache;
    // ---- world texture streaming (stream_map_texture)
    struct StreamSlot { std::shared_ptr<const assets::GpuTexture> wanted, shown; Texture image; bool queued = false; };
    std::vector<StreamSlot> stream_slots;                       // by map texture id
    std::unordered_map<std::uint32_t, std::uint32_t> stream_cube_of; // map texture id -> environment cube element (binding 3)
    std::deque<std::uint32_t> stream_queue;
    std::array<std::vector<std::uint32_t>, frames_in_flight> stream_dirty; // slots whose binding-0 view changed, per set
    struct RetiredImage { Texture t; std::uint64_t at; };
    std::vector<RetiredImage> stream_retired;
    std::uint64_t stream_frame_counter = 0, stream_uploaded_last = 0, stream_uploaded_total = 0, stream_bytes = 0, map_texture_bytes = 0;
    std::array<Buffer, frames_in_flight> stream_staging{};
    std::array<void*, frames_in_flight> stream_staging_mapped{};
    struct PoolBlock { VkDeviceMemory memory = VK_NULL_HANDLE; VkDeviceSize size = 0; std::uint32_t type = 0; std::map<VkDeviceSize, VkDeviceSize> free; };
    std::vector<PoolBlock> stream_pool;
    // map textures: sub-allocated too (University has 4,169 and drivers cap a program near 4096 allocations; one
    // vkAllocateMemory per texture ran an Intel Arc out of host memory); an emptied block is freed
    std::vector<PoolBlock> map_texture_pool;
    VkPipelineLayout map_layout = VK_NULL_HANDLE;
    VkPipelineCache map_pipeline_cache=VK_NULL_HANDLE;
    std::size_t map_texture_capacity=0,map_cube_capacity=0;
    // ==== loading times ==== The map pipelines' descriptor layout used to be sized by each map (the texture count rounded up to a
    // power of two, the exact environment cube count), and the layout is part of every pipeline: each new size compiled all eleven
    // map pipelines again (~20 s with an empty cache, ~1 s from it) and added another 13.5 MB set to the cache file. One fixed layout
    // (map_fixed_slots textures, map_fixed_cubes cubes; the unused descriptors are white as before) serves every map that fits it, its
    // pipelines are compiled once, started when the renderer is created (prepare_map_pipelines) and kept for the renderer's life.
    // A map that does not fit takes the old per-map layout. HOST: no shader, pipeline state, draw or descriptor content changes.
    static constexpr std::size_t map_fixed_slots_wanted=16384,map_fixed_cubes_wanted=64;
    static constexpr std::size_t map_extra_sampled_images=5; // make_map_set_layout's bindings 4, 5, 8, 11, 12
    std::size_t map_fixed_slots=0,map_fixed_cubes=0; // 0: no fixed layout (the device limits are too small)
    enum MapPipeline : std::size_t {mp_char_opaque,mp_char_blend,mp_hair_back,mp_hair_front,mp_world_opaque,mp_world_blend,mp_foreground,
                                    mp_ghost_depth,mp_ghost_blend,mp_park_mask,mp_park_char_mark,mp_char_blend_depth,mp_count};
    struct PreparedMapPipelines {
        VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        std::future<std::array<VkPipeline, mp_count>> pending;
        std::chrono::steady_clock::time_point started{};
    } prepared_map;
    // ==== closing ==== (render/game_closing.hpp) a per-map layout's compile whose load was given up (the window closed while it
    // ran): kept here so the renderer's end knows of it (compiling) instead of the load's own future waiting in its destructor
    std::future<std::array<VkPipeline, mp_count>> load_compile_left;
    struct RetainedMapPipelines {
        VkPipeline opaque{},blend{},hair_back{},hair_front{};
        VkPipelineLayout layout{};
        VkDescriptorSetLayout descriptors{};
        VkPipeline char_opaque{},char_blend{},char_blend_depth{}; // the character variant's (map shader variants)
        VkPipeline park_foreground{},park_mask{},park_char_mark{},ghost_depth{},ghost_blend{}; // built on the same layout
    };
    std::map<std::pair<std::size_t,std::size_t>,RetainedMapPipelines> retained_map_pipelines;
    void destroy_retained_map_pipelines(RetainedMapPipelines& p){
        for(auto pipeline:{p.opaque,p.blend,p.hair_back,p.hair_front,p.char_opaque,p.char_blend,p.char_blend_depth,p.park_foreground,p.park_mask,p.park_char_mark,p.ghost_depth,p.ghost_blend})
            if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);
        forget_map_layout(p.layout);
        if(p.layout)vkDestroyPipelineLayout(device,p.layout,nullptr);
        if(p.descriptors)vkDestroyDescriptorSetLayout(device,p.descriptors,nullptr);
        p={};
    }
    // Map shader variants: map_opaque / map_blend (and the park / ghost pipelines below) are built from the world variant and draw
    // the map and prop buffers; char_opaque / char_blend and the hair passes from the character variant draw the actor and board ranges.
    VkPipeline map_opaque_pipeline = VK_NULL_HANDLE, map_blend_pipeline = VK_NULL_HANDLE;
    VkPipeline char_opaque_pipeline = VK_NULL_HANDLE, char_blend_pipeline = VK_NULL_HANDLE;
    VkPipeline char_blend_depth_pipeline = VK_NULL_HANDLE; // TU3 cac_alpha: blend 8307DE98 + depth write 8307DDAC
    VkPipeline hair_back_faces = VK_NULL_HANDLE, hair_front_faces = VK_NULL_HANDLE;
    // skate.Park item states: `foreground` pass 0 (depth ALWAYS + write, back faces culled; pass 1 is map_opaque_pipeline) and
    // the 0x14D5E4F4 stencil mark (park_mask.frag, single-sampled into blur_images[1]); park_edge_pipeline is the edge pass.
    VkPipeline park_foreground_pipeline = VK_NULL_HANDLE, park_mask_pipeline = VK_NULL_HANDLE, park_edge_pipeline = VK_NULL_HANDLE;
    // Post-effect set 286 (park worlds; park_postfx.frag, research/park_editor/remaining.md 6.2.4): [0] the offscreen target
    // (PostFX+0xEC, visualfx output, full size), [1] / [2] the DOF target (PostFX+0x1F0 = +0x1F4, half size; Xenos resolves into
    // the texture it reads, the port ping-pongs). park_depth_*: the single-sampled depth the passes read when the scene is
    // multisampled (the scene pass resolves into it); single-sampled scenes read depth_image itself.
    std::array<VkImage, 3> park_post_images{};
    std::array<VkDeviceMemory, 3> park_post_memory{};
    std::array<VkImageView, 3> park_post_views{};
    Extent park_post_half{};
    VkImage park_depth_image = VK_NULL_HANDLE;
    VkDeviceMemory park_depth_memory = VK_NULL_HANDLE;
    VkImageView park_depth_view = VK_NULL_HANDLE;
    VkResolveModeFlagBits park_depth_resolve = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    VkSampler park_point_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout park_post_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool park_post_pool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 5> park_post_sets{}; // per stage: visualfx, downsample, tap9dofMotionBlur, tap9dof, uber
    VkPipelineLayout park_post_layout = VK_NULL_HANDLE;
    VkPipeline park_post_pipeline = VK_NULL_HANDLE;
    VkPipeline park_char_mark_pipeline = VK_NULL_HANDLE; // with the map pipelines (map_layout)
    // ==== DMO ghost ==== `ghost` 0xEFCD14BE of the dynamicobject effect (DynamicPropRanges::ghost_first): pass 0 depth only, pass 1
    // the alpha blend (with the map pipelines, map_layout)
    VkPipeline dmo_ghost_depth_pipeline = VK_NULL_HANDLE, dmo_ghost_blend_pipeline = VK_NULL_HANDLE;
    Buffer park_post_uniforms;
    void* park_post_mapped = nullptr;
    std::array<double, 16> park_prev_view_projection{};
    bool park_prev_valid = false;
    bool park_prev_from_tick = false; // the previous frame drew the host's tick camera (FrameParams::has_motion_previous)
    // HOST diagnostic (SKATE3_GPU_CHECKPOINTS=1): VK_NV_device_diagnostic_checkpoints marks draw()'s passes; on a device loss the
    // queue's last markers are printed (GPU_CHECKPOINT lines) to name the frame and pass that hung or faulted.
    PFN_vkCmdSetCheckpointNV cmd_set_checkpoint = nullptr;
    PFN_vkGetQueueCheckpointDataNV get_checkpoint_data = nullptr;
    std::uint64_t checkpoint_frame = 0;
    VkDescriptorSetLayout ui_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool ui_pool = VK_NULL_HANDLE;
    VkDescriptorSet ui_set = VK_NULL_HANDLE;
    VkPipelineLayout ui_layout = VK_NULL_HANDLE;
    VkPipeline ui_pipeline = VK_NULL_HANDLE;
    std::array<Buffer, frames_in_flight> ui_vertices{};
    VkPipelineLayout ribbon_layout = VK_NULL_HANDLE; // visual-indicator ribbons (set 0 = the APT texture table)
    VkPipeline ribbon_blend = VK_NULL_HANDLE, ribbon_add = VK_NULL_HANDLE;
    VkPipeline particle_pipeline = VK_NULL_HANDLE; // RibbonProgram::particle: lionREC `default` (ribbon layout / vertex shader)
    // skate.Park location ribbons (RibbonProgram::spline_*): set 0 the APT table, set 1 the stencil-128 mark (blur_sets[1]);
    // [program - 1][depth-stencil: 0 = 8307DDE4 / 8307DDF0 (the mask in the push constants), 1 = 8307DDB8]; ribbon_mark_pipeline
    // writes the foreground ones' stencil 128 into the colour mark (single-sampled, ribbon_layout).
    VkPipelineLayout ribbon_spline_layout = VK_NULL_HANDLE;
    VkPipeline ribbon_spline_pipelines[2][2]{};
    VkPipeline ribbon_mark_pipeline = VK_NULL_HANDLE;
    std::array<Buffer, frames_in_flight> ribbon_vertices{};
    VkPipeline gizmo_pipeline = VK_NULL_HANDLE;             // the skate.Park axis gizmo pass (ribbon layout / shaders)
    std::array<Buffer, frames_in_flight> gizmo_vertices{};
    VkPipeline overlay_pipeline = VK_NULL_HANDLE;           // ==== replay-camera-menu ==== FrameParams::scene_overlay
    std::array<Buffer, frames_in_flight> overlay_vertices{};
    VkPipeline bone_pipeline = VK_NULL_HANDLE;              // ==== Hall of Meat ==== FrameParams::bones (ribbon_layout)
    std::array<Buffer, frames_in_flight> bone_buffers{};    // the vertices, then the indices
    VkImage bone_depth_image = VK_NULL_HANDLE;              // made by the first frame with bones, at the render size
    VkDeviceMemory bone_depth_memory = VK_NULL_HANDLE;
    VkImageView bone_depth_view = VK_NULL_HANDLE;
    std::array<Buffer, frames_in_flight> backdrop_vertices{}; // ==== skater photo ==== FrameParams::backdrop
    // TU3's spline_defaultVS (RibbonBatch::spline_block, ribbon_spline.vert): set 2 = the frame's SplineBlock storage buffer;
    // the same [program - 1][foreground] pipelines as above as triangle strips, and the strip version of the stencil-128 mark.
    VkDescriptorSetLayout spline_block_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool spline_block_pool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, frames_in_flight> spline_block_sets{};
    std::array<Buffer, frames_in_flight> spline_blocks{};
    VkPipelineLayout ribbon_spline_vs_layout = VK_NULL_HANDLE;
    VkPipeline ribbon_spline_vs_pipelines[2][2]{};
    VkPipeline ribbon_spline_vs_mark_pipeline = VK_NULL_HANDLE;
    // The skate.Park ribbon labels (FrameParams::park_labels, font_label.vert / .frag, ribbon_layout's set 0 and push range).
    VkPipeline label_pipeline = VK_NULL_HANDLE;
    std::array<Buffer, frames_in_flight> label_vertices{};

    Impl(NativeWindow w, std::uint32_t width, std::uint32_t height, Options o)
        : options(o), window(w), requested_width(width), requested_height(height) {}

    void create_instance() {
        std::vector<const char*> extensions{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
        { // VK_EXT_full_screen_exclusive (device) needs it: the borderless window must not be promoted to exclusive fullscreen
            std::uint32_t n = 0;
            vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
            std::vector<VkExtensionProperties> available(n);
            vkEnumerateInstanceExtensionProperties(nullptr, &n, available.data());
            surface_capabilities2 = std::any_of(available.begin(), available.end(), [](const VkExtensionProperties& e) {
                return std::strcmp(e.extensionName, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) == 0;
            });
            if (surface_capabilities2) extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        }
        std::vector<const char*> layers;
        if (options.validation) {
            std::uint32_t n = 0;
            vkEnumerateInstanceLayerProperties(&n, nullptr);
            std::vector<VkLayerProperties> available(n);
            vkEnumerateInstanceLayerProperties(&n, available.data());
            const bool found = std::any_of(available.begin(), available.end(), [](const VkLayerProperties& p) {
                return std::strcmp(p.layerName, "VK_LAYER_KHRONOS_validation") == 0;
            });
            if (found) {
                layers.push_back("VK_LAYER_KHRONOS_validation");
                extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            } else {
                std::fprintf(stderr, "[viewer] validation requested but VK_LAYER_KHRONOS_validation is not installed\n");
                options.validation = false;
            }
        }
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "skate3_viewer (diagnostic)";
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
        info.ppEnabledLayerNames = layers.data();
        // the playtest's message box shows this: a tester's "vkCreateInstance failed (VkResult -3)" told them nothing (2026-12-13)
        if (const VkResult r = vkCreateInstance(&info, nullptr, &instance); r != VK_SUCCESS)
            throw std::runtime_error("Vulkan could not start on this PC (vkCreateInstance, VkResult " + std::to_string(static_cast<int>(r)) + "). "
                "The game draws with Vulkan, so:\n"
                "- install the latest graphics driver from NVIDIA, AMD or Intel's own site (not the one Windows Update installs);\n"
                "- close overlay and recording programs (RivaTuner / MSI Afterburner, ReShade, screen recorders) and try again;\n"
                "- it does not run over Remote Desktop or in a virtual machine;\n"
                "- a graphics card without Vulkan support (an Intel laptop chip from before about 2015, say) cannot run it.");

        if (options.validation) {
            VkDebugUtilsMessengerCreateInfoEXT m{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
            m.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            m.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            m.pfnUserCallback = debug_callback;
            m.pUserData = &validation_count;
            auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
            if (create) check(create(instance, &m, nullptr, &messenger), "vkCreateDebugUtilsMessengerEXT");
        }

        VkWin32SurfaceCreateInfoKHR s{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        s.hinstance = static_cast<HINSTANCE>(window.hinstance);
        s.hwnd = static_cast<HWND>(window.hwnd);
        check(vkCreateWin32SurfaceKHR(instance, &s, nullptr, &surface), "vkCreateWin32SurfaceKHR");
    }

    void pick_device() {
        std::uint32_t n = 0;
        vkEnumeratePhysicalDevices(instance, &n, nullptr);
        std::vector<VkPhysicalDevice> devices(n);
        vkEnumeratePhysicalDevices(instance, &n, devices.data());
        int best_score = -1;
        for (VkPhysicalDevice d : devices) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(d, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) continue;
            std::uint32_t qn = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, nullptr);
            std::vector<VkQueueFamilyProperties> families(qn);
            vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, families.data());
            std::optional<std::uint32_t> family;
            for (std::uint32_t i = 0; i < qn && !family; ++i) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface, &present);
                if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) family = i;
            }
            if (!family) continue;
            const int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2
                            : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
            if (score > best_score) {
                best_score = score;
                physical = d;
                queue_family = *family;
                device_name = props.deviceName;
            }
        }
        if (!physical) throw std::runtime_error("Vulkan: no Vulkan 1.3 device with graphics+present support");
        vkGetPhysicalDeviceMemoryProperties(physical, &memory_properties);
        VkDeviceSize local_heap=0;
        for(std::uint32_t i=0;i<memory_properties.memoryHeapCount;++i)if(memory_properties.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)local_heap=std::max(local_heap,memory_properties.memoryHeaps[i].size);
        if(local_heap)retained_texture_limit=std::min<std::uint64_t>(retained_texture_limit,local_heap/4);

        const float priority = 1.f;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex = queue_family;
        q.queueCount = 1;
        q.pQueuePriorities = &priority;
        VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        v13.dynamicRendering = VK_TRUE;
        v13.synchronization2 = VK_TRUE;
        v13.shaderDemoteToHelperInvocation = VK_TRUE; // glslc lowers `discard` to demote for vulkan1.3
        // Visual map: one large texture array indexed per material.
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        supported.pNext = &v12;
        vkGetPhysicalDeviceFeatures2(physical, &supported);
        if (!v12.runtimeDescriptorArray || !v12.shaderSampledImageArrayNonUniformIndexing || !supported.features.samplerAnisotropy)
            throw std::runtime_error("Vulkan: device lacks descriptor indexing or sampler anisotropy");
        const bool uab_images = v12.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE; // ==== texture limits ====
        v12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        v12.descriptorIndexing = VK_TRUE;
        v12.runtimeDescriptorArray = VK_TRUE;
        v12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        v12.pNext = &v13;
        VkPhysicalDeviceFeatures2 enabled{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        enabled.features.samplerAnisotropy = VK_TRUE;
        // The culled map's visible ranges go out as one indirect call per cull mode when the device takes several draws per call;
        // otherwise one indirect call per range (research/RENDER_CULL_LOD.md).
        physical_features = supported.features;
        multi_draw_indirect = supported.features.multiDrawIndirect == VK_TRUE;
        enabled.features.multiDrawIndirect = supported.features.multiDrawIndirect;
        enabled.features.pipelineStatisticsQuery = supported.features.pipelineStatisticsQuery; // RENDER_STATS primitives
        // World textures keep the game's BC1/2/3/5 blocks (world_texture_stream.hpp); without the feature they are decoded on the CPU.
        bc_supported = supported.features.textureCompressionBC == VK_TRUE;
        enabled.features.textureCompressionBC = bc_supported ? VK_TRUE : VK_FALSE;
        enabled.pNext = &v12;
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(physical, &props);
        limits = props.limits;
        { // ==== texture limits ==== plain sets while they hold the map's fixed layout, else update-after-bind ones when those hold more
            VkPhysicalDeviceVulkan12Properties p12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
            p2.pNext = &p12;
            vkGetPhysicalDeviceProperties2(physical, &p2);
            std::uint64_t plain = std::min<std::uint64_t>(limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages);
            { char* v = nullptr; std::size_t env_len = 0;
              if (_dupenv_s(&v, &env_len, "SKATE3_SAMPLED_IMAGE_LIMIT") == 0 && v && std::atoll(v) > 0) plain = std::min<std::uint64_t>(plain, static_cast<std::uint64_t>(std::atoll(v)));
              std::free(v); }
            bool uab_allowed = true; // SKATE3_UPDATE_AFTER_BIND=0 (test aid / a driver that misbehaves): plain sets whatever the limits
            { char* v = nullptr; std::size_t env_len = 0; if (_dupenv_s(&v, &env_len, "SKATE3_UPDATE_AFTER_BIND") == 0 && v && *v == '0') uab_allowed = false; std::free(v); }
            // maxPerStageUpdateAfterBindResources counts every descriptor of a stage (the other bindings, the attachments): 64 kept for them
            const std::uint64_t uab = uab_images && uab_allowed ? std::min<std::uint64_t>({p12.maxPerStageDescriptorUpdateAfterBindSampledImages, p12.maxDescriptorSetUpdateAfterBindSampledImages,
                                                                             p12.maxPerStageUpdateAfterBindResources > 64 ? p12.maxPerStageUpdateAfterBindResources - 64u : 0u})
                                                 : 0;
            const std::uint64_t fixed_layout = map_fixed_slots_wanted + map_fixed_cubes_wanted + map_extra_sampled_images;
            texture_arrays_uab = plain < fixed_layout && uab > plain;
            texture_array_limit = texture_arrays_uab ? uab : plain;
            texture_array_samplers = texture_arrays_uab ? std::min(p12.maxPerStageDescriptorUpdateAfterBindSamplers, p12.maxDescriptorSetUpdateAfterBindSamplers)
                                                        : std::min(limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetSamplers);
            v12.descriptorBindingSampledImageUpdateAfterBind = texture_arrays_uab ? VK_TRUE : VK_FALSE; // the device below is made with it
            std::cout << "TEXTURE_LIMITS sampled images a stage: plain " << plain << ", update-after-bind "
                      << (!uab_allowed ? std::string("off (SKATE3_UPDATE_AFTER_BIND=0)") : uab_images ? std::to_string(uab) : std::string("unsupported"))
                      << ": " << (texture_arrays_uab ? "update-after-bind" : "plain") << " texture arrays of up to " << texture_array_limit << '\n';
        }
        if (limits.maxUniformBufferRange < sizeof(ShadowUniform))
            throw std::runtime_error("the GPU's uniform buffers are too small for the frame block (maxUniformBufferRange " +
                                     std::to_string(limits.maxUniformBufferRange) + " < " + std::to_string(sizeof(ShadowUniform)) + ")");
        // Largest supported power of two not above the request, for colour and depth together.
        const VkSampleCountFlags supported_samples = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
        for (std::uint32_t c = std::bit_floor(std::clamp(options.msaa_samples, 1u, 64u)); c > 1; c >>= 1)
            if (supported_samples & c) { samples = static_cast<VkSampleCountFlagBits>(c); break; }
        std::vector<const char*> device_extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        if (surface_capabilities2) {
            std::uint32_t extension_count = 0;
            vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, nullptr);
            std::vector<VkExtensionProperties> available(extension_count);
            vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, available.data());
            full_screen_exclusive = std::any_of(available.begin(), available.end(), [](const VkExtensionProperties& e) {
                return std::strcmp(e.extensionName, VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME) == 0;
            });
            if (full_screen_exclusive) device_extensions.push_back(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
        }
        bool checkpoints = false; // HOST diagnostic: SKATE3_GPU_CHECKPOINTS=1 (see cmd_set_checkpoint)
        {
            char* env = nullptr;
            std::size_t env_size = 0;
            const bool wanted = _dupenv_s(&env, &env_size, "SKATE3_GPU_CHECKPOINTS") == 0 && env && *env == '1';
            std::free(env);
            if (wanted) {
                std::uint32_t extension_count = 0;
                vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, nullptr);
                std::vector<VkExtensionProperties> available(extension_count);
                vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, available.data());
                checkpoints = std::any_of(available.begin(), available.end(), [](const VkExtensionProperties& e) {
                    return std::strcmp(e.extensionName, VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME) == 0;
                });
                if (checkpoints) device_extensions.push_back(VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME);
                std::cout << "GPU_CHECKPOINTS " << (checkpoints ? "on" : "requested, but VK_NV_device_diagnostic_checkpoints is missing") << '\n';
            }
        }
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.pNext = &enabled;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &q;
        info.enabledExtensionCount = static_cast<std::uint32_t>(device_extensions.size());
        info.ppEnabledExtensionNames = device_extensions.data();
        check(vkCreateDevice(physical, &info, nullptr, &device), "vkCreateDevice");
        vkGetDeviceQueue(device, queue_family, 0, &queue);
        if (checkpoints) {
            cmd_set_checkpoint = reinterpret_cast<PFN_vkCmdSetCheckpointNV>(vkGetDeviceProcAddr(device, "vkCmdSetCheckpointNV"));
            get_checkpoint_data = reinterpret_cast<PFN_vkGetQueueCheckpointDataNV>(vkGetDeviceProcAddr(device, "vkGetQueueCheckpointDataNV"));
            if (!cmd_set_checkpoint || !get_checkpoint_data) cmd_set_checkpoint = nullptr, get_checkpoint_data = nullptr;
        }
        std::cout << "FULLSCREEN_EXCLUSIVE " << (full_screen_exclusive ? "disallowed" : "not controllable (no VK_EXT_full_screen_exclusive)") << '\n';
    }

    // The map fragment shaders: with the subgroup-vote skip when the fragment stage has subgroup vote operations (every current
    // desktop driver), else the *plain build of the same source (research/PERFORMANCE.md).
    bool fragment_subgroup_vote() const {
        VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &subgroup;
        vkGetPhysicalDeviceProperties2(physical, &properties);
        char* v = nullptr; std::size_t n = 0; // SKATE3_SUBGROUP_VOTE=0: the plain shaders (A / B, tests)
        const bool off = _dupenv_s(&v, &n, "SKATE3_SUBGROUP_VOTE") == 0 && v && *v == '0'; std::free(v);
        return !off && (subgroup.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) && (subgroup.supportedOperations & VK_SUBGROUP_FEATURE_VOTE_BIT);
    }
    std::span<const std::uint32_t> map_world_frag() const {
        static const bool vote = fragment_subgroup_vote();
        return vote ? std::span<const std::uint32_t>(map_world_frag_spv) : std::span<const std::uint32_t>(map_worldplain_frag_spv);
    }
    std::span<const std::uint32_t> map_character_frag() const {
        static const bool vote = fragment_subgroup_vote();
        return vote ? std::span<const std::uint32_t>(map_character_frag_spv) : std::span<const std::uint32_t>(map_characterplain_frag_spv);
    }

    std::uint32_t memory_type(std::uint32_t bits, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags liked = 0) const {
        for (const auto flags : {wanted | liked, wanted})
            for (std::uint32_t i = 0; i < memory_properties.memoryTypeCount; ++i)
                if ((bits & (1u << i)) && (memory_properties.memoryTypes[i].propertyFlags & flags) == flags) return i;
        throw std::runtime_error("Vulkan: no suitable memory type");
    }

    // HOST performance (research/PERFORMANCE.md): host-written buffers the GPU reads every frame (the dynamic board / character /
    // actor vertex stream) go to device-local memory the CPU can map (ReBAR / the 256 MB BAR window) when there is one: the shadow
    // and scene passes then read them from VRAM instead of across PCIe. The same bytes either way. SKATE3_DEVICE_MAPPED=0: never.
    Buffer make_buffer_device_mapped(VkDeviceSize size, VkBufferUsageFlags usage) {
        static const bool allowed = [] { char* v = nullptr; std::size_t n = 0; const bool off = _dupenv_s(&v, &n, "SKATE3_DEVICE_MAPPED") == 0 && v && *v == '0'; std::free(v); return !off; }();
        constexpr VkMemoryPropertyFlags mapped = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (allowed) {
            Buffer b;
            b.size = size;
            VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            info.size = size;
            info.usage = usage;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            check(vkCreateBuffer(device, &info, nullptr, &b.buffer), "vkCreateBuffer");
            VkMemoryRequirements req;
            vkGetBufferMemoryRequirements(device, b.buffer, &req);
            for (std::uint32_t i = 0; i < memory_properties.memoryTypeCount; ++i) {
                const auto flags = memory_properties.memoryTypes[i].propertyFlags;
                if (!(req.memoryTypeBits & (1u << i)) || (flags & (mapped | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) != (mapped | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
                VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                alloc.allocationSize = req.size;
                alloc.memoryTypeIndex = i;
                if (vkAllocateMemory(device, &alloc, nullptr, &b.memory) != VK_SUCCESS) { b.memory = VK_NULL_HANDLE; break; } // heap full: host memory
                check(vkBindBufferMemory(device, b.buffer, b.memory, 0), "vkBindBufferMemory");
                return b;
            }
            vkDestroyBuffer(device, b.buffer, nullptr);
        }
        return make_buffer(size, usage, mapped);
    }

    Buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkMemoryPropertyFlags liked = 0) {
        Buffer b;
        b.size = size;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        check(vkCreateBuffer(device, &info, nullptr, &b.buffer), "vkCreateBuffer");
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device, b.buffer, &req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = memory_type(req.memoryTypeBits, props, liked);
        check(vkAllocateMemory(device, &alloc, nullptr, &b.memory), "vkAllocateMemory(buffer)");
        check(vkBindBufferMemory(device, b.buffer, b.memory, 0), "vkBindBufferMemory");
        return b;
    }

    void destroy(Buffer& b) {
        if (b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
        if (b.memory) vkFreeMemory(device, b.memory, nullptr);
        b = {};
    }

    template <class F> void one_time_submit(F&& record) {
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        a.commandPool = command_pool;
        a.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        a.commandBufferCount = 1;
        VkCommandBuffer cb;
        check(vkAllocateCommandBuffers(device, &a, &cb), "vkAllocateCommandBuffers(upload)");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &begin);
        record(cb);
        vkEndCommandBuffer(cb);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cb;
        check(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit(upload)");
        check(vkQueueWaitIdle(queue), "vkQueueWaitIdle(upload)");
        vkFreeCommandBuffers(device, command_pool, 1, &cb);
    }

    // HOST performance (research/PERFORMANCE.md): uploads made between frames (the object dropper / world DMO props) without draining
    // the GPU. The data goes to a staging buffer now; the next draw copies it into the target at the start of its command buffer,
    // behind a barrier on the earlier frames' vertex / index reads (queue order, as update_dynamic_prop_vertices). The target keeps
    // its memory while the data fits and is re-made 1.5x larger otherwise; the replaced buffer and the used staging buffers are freed
    // once the frames that may read them have completed (retired[slot], after that slot's fence). The next frame draws the same bytes
    // the old wait-idle upload gave it. SKATE3_PROP_UPLOAD=sync keeps the old upload.
    struct PendingCopy { Buffer staging; VkBuffer target{}; VkDeviceSize size{}; };
    std::vector<PendingCopy> pending_copies;
    std::array<std::vector<Buffer>, frames_in_flight> retired;
    static bool sync_prop_upload() {
        static const bool sync = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_PROP_UPLOAD") == 0 && v && std::string_view(v) == "sync"; std::free(v); return on; }();
        return sync;
    }
    void upload_deferred(Buffer& target, const void* data, VkDeviceSize size, std::uint32_t count, VkBufferUsageFlags usage) {
        if (sync_prop_upload()) { upload(target, data, size, count, usage); return; }
        const std::size_t last_submitted = (frame + frames_in_flight - 1) % frames_in_flight; // its fence covers every frame before it
        if (size == 0) {
            if (target.buffer) retired[last_submitted].push_back(target);
            target = {};
            return;
        }
        if (!target.buffer || target.size < size) {
            if (target.buffer) retired[last_submitted].push_back(target);
            target = make_buffer(size + size / 2, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        }
        target.count = count;
        Buffer staging = make_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* mapped = nullptr;
        check(vkMapMemory(device, staging.memory, 0, size, 0, &mapped), "vkMapMemory(staging)");
        std::memcpy(mapped, data, static_cast<std::size_t>(size));
        vkUnmapMemory(device, staging.memory);
        pending_copies.push_back({staging, target.buffer, size});
    }
    void release_pending_uploads() { // with the device idle
        for (auto& c : pending_copies) destroy(c.staging);
        pending_copies.clear();
        for (auto& list : retired) { for (auto& b : list) destroy(b); list.clear(); }
    }

    void upload(Buffer& target, const void* data, VkDeviceSize size, std::uint32_t count,
                VkBufferUsageFlags usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, const std::function<void()>& progress = {}) {
        vkDeviceWaitIdle(device);
        destroy(target);
        if (size == 0) return;
        target = make_buffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        target.count = count;
        const VkDeviceSize limit=progress?(16ull<<20):size;
        for(VkDeviceSize offset=0;offset<size;){
            const VkDeviceSize bytes=std::min(limit,size-offset);
            Buffer staging=make_buffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            void* mapped=nullptr;
            check(vkMapMemory(device,staging.memory,0,bytes,0,&mapped),"vkMapMemory(staging)");
            std::memcpy(mapped,static_cast<const std::uint8_t*>(data)+offset,static_cast<std::size_t>(bytes));
            vkUnmapMemory(device,staging.memory);
            one_time_submit([&](VkCommandBuffer cb){VkBufferCopy region{0,offset,bytes};vkCmdCopyBuffer(cb,staging.buffer,target.buffer,1,&region);});
            destroy(staging);offset+=bytes;
            if(progress)progress();
        }
    }

    void create_frames() {
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = queue_family;
        check(vkCreateCommandPool(device, &pool, nullptr, &command_pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        a.commandPool = command_pool;
        a.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        a.commandBufferCount = frames_in_flight;
        check(vkAllocateCommandBuffers(device, &a, commands.data()), "vkAllocateCommandBuffers");
        VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        f.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        for (std::uint32_t i = 0; i < frames_in_flight; ++i) {
            check(vkCreateSemaphore(device, &s, nullptr, &image_available[i]), "vkCreateSemaphore");
            check(vkCreateFence(device, &f, nullptr, &in_flight[i]), "vkCreateFence");
        }
    }

    void destroy_swapchain_resources() {
        for (VkSemaphore s : render_finished) vkDestroySemaphore(device, s, nullptr);
        render_finished.clear();
        for (VkImageView v : image_views) vkDestroyImageView(device, v, nullptr);
        image_views.clear();
        images.clear();
    }

    void destroy_image(VkImage& image, VkDeviceMemory& memory, VkImageView& view) {
        if (view) vkDestroyImageView(device, view, nullptr);
        if (image) vkDestroyImage(device, image, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
        view = VK_NULL_HANDLE;
        image = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
    }

    void destroy_render_targets() {
        for(std::size_t i=0;i<4;++i)destroy_image(bloom_images[i],bloom_memory[i],bloom_views[i]);
        for (std::size_t i = 0; i < blur_images.size(); ++i) destroy_image(blur_images[i], blur_memory[i], blur_views[i]);
        destroy_image(colour_image, colour_memory, colour_view);
        destroy_image(msaa_image, msaa_memory, msaa_view);
        destroy_image(depth_image, depth_memory, depth_view);
        for (std::size_t i = 0; i < park_post_images.size(); ++i) destroy_image(park_post_images[i], park_post_memory[i], park_post_views[i]);
        destroy_image(park_depth_image, park_depth_memory, park_depth_view);
        destroy_image(bone_depth_image, bone_depth_memory, bone_depth_view);
        park_prev_valid = false;
        render_size = {};
    }

    void make_image(Extent size, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                    VkImage& image, VkDeviceMemory& memory, VkImageView& view,
                    VkSampleCountFlagBits image_samples = VK_SAMPLE_COUNT_1_BIT) {
        VkImageCreateInfo d{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        d.imageType = VK_IMAGE_TYPE_2D;
        d.format = format;
        d.extent = {size.width, size.height, 1};
        d.mipLevels = 1;
        d.arrayLayers = 1;
        d.samples = image_samples;
        d.tiling = VK_IMAGE_TILING_OPTIMAL;
        d.usage = usage;
        check(vkCreateImage(device, &d, nullptr, &image), "vkCreateImage(render target)");
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, image, &req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkAllocateMemory(device, &alloc, nullptr, &memory), "vkAllocateMemory(render target)");
        check(vkBindImageMemory(device, image, memory, 0), "vkBindImageMemory(render target)");
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = image;
        v.viewType = VK_IMAGE_VIEW_TYPE_2D;
        v.format = format;
        v.subresourceRange = {aspect, 0, 1, 0, 1};
        check(vkCreateImageView(device, &v, nullptr, &view), "vkCreateImageView(render target)");
    }

    // Recreates the internal targets when the resolution policy asks for a new size.
    void ensure_render_targets() {
        const Extent want = internal_extent(options.resolution, {extent.width, extent.height});
        if (want.width == render_size.width && want.height == render_size.height && colour_image) return;
        vkDeviceWaitIdle(device);
        destroy_render_targets();
        make_image(want, render_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, colour_image, colour_memory, colour_view);
        if (samples != VK_SAMPLE_COUNT_1_BIT)
            make_image(want, render_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, msaa_image, msaa_memory, msaa_view, samples);
        // Single-sampled: the park post effects (park_postfx.frag) sample depth_image itself (set 286, 6.2.4).
        make_image(want, depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | (samples == VK_SAMPLE_COUNT_1_BIT ? VK_IMAGE_USAGE_SAMPLED_BIT : 0u),
                   VK_IMAGE_ASPECT_DEPTH_BIT, depth_image, depth_memory, depth_view, samples);
        for (std::size_t i = 0; i < blur_images.size(); ++i)
            make_image(want, render_format,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, blur_images[i], blur_memory[i], blur_views[i]);
        for (std::size_t i = 0; i <= blur_sets.size(); ++i) { // [2]: the presentation upscale reads colour_image
            const bool present = i == blur_sets.size();
            const VkDescriptorImageInfo image{blur_sampler, present ? colour_view : blur_views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = present ? present_set : blur_sets[i];
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &image;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
        for (std::uint32_t b = 0; b < 2; ++b) { // the masked FE blur: the scene copy [0], the stencil-128 mark [1]
            const VkDescriptorImageInfo image{blur_sampler, blur_views[b], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = masked_blur_set;
            write.dstBinding = b;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &image;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
        write_fisheye_descriptors(); // the fisheye pass reads the scene copy blur_images[0]
        for(std::size_t i=0;i<4;++i){const std::uint32_t divisor=i<2?4u:16u;bloom_sizes[i]={std::max(1u,want.width/divisor),std::max(1u,want.height/divisor)};
            make_image(bloom_sizes[i],render_format,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,VK_IMAGE_ASPECT_COLOR_BIT,bloom_images[i],bloom_memory[i],bloom_views[i]);}
        ensure_park_post_targets(want);
        const VkImageView sources[6][2]={{colour_view,colour_view},{bloom_views[0],bloom_views[0]},
          {bloom_views[2],bloom_views[2]},{bloom_views[3],bloom_views[3]},{bloom_views[1],bloom_views[2]},{colour_view,bloom_views[0]}};
        for(std::size_t i=0;i<6;++i)for(std::uint32_t b=0;b<3;++b){const VkDescriptorImageInfo image{blur_sampler,b==2?colour_lut_textures.back().view:sources[i][b],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=bloom_sets[i];write.dstBinding=b;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;vkUpdateDescriptorSets(device,1,&write,0,nullptr);}
        render_size = want;
    }

    // ==== skater photo ==== the off-screen targets (draw_offscreen): created at `size`, used by that draw, released after it.
    void ensure_offscreen_targets(Extent size) {
        auto& t = offscreen_targets;
        if (t.colour && t.size.width == size.width && t.size.height == size.height) return;
        release_offscreen_targets();
        make_image(size, render_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, t.colour, t.colour_memory, t.colour_view);
        if (samples != VK_SAMPLE_COUNT_1_BIT)
            make_image(size, render_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, t.msaa, t.msaa_memory, t.msaa_view, samples);
        make_image(size, depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, t.depth, t.depth_memory,
                   t.depth_view, samples);
        t.size = size;
    }
    // Only once the GPU is done with them (draw_offscreen waits for its fence before the read back).
    void release_offscreen_targets() {
        auto& t = offscreen_targets;
        destroy_image(t.colour, t.colour_memory, t.colour_view);
        destroy_image(t.msaa, t.msaa_memory, t.msaa_view);
        destroy_image(t.depth, t.depth_memory, t.depth_view);
        t.size = {};
    }
    // The scene pass records against colour_image / msaa_image / depth_image at render_size: exchanging them with the off-screen
    // set makes the same recording draw into the photo's targets. Called twice per draw_offscreen (in, then back out).
    void swap_offscreen_targets() {
        auto& t = offscreen_targets;
        std::swap(colour_image, t.colour); std::swap(colour_memory, t.colour_memory); std::swap(colour_view, t.colour_view);
        std::swap(msaa_image, t.msaa); std::swap(msaa_memory, t.msaa_memory); std::swap(msaa_view, t.msaa_view);
        std::swap(depth_image, t.depth); std::swap(depth_memory, t.depth_memory); std::swap(depth_view, t.depth_view);
        std::swap(render_size, t.size);
    }

    // Returns false when the surface currently has zero area.
    bool create_swapchain() {
        VkSurfaceCapabilitiesKHR caps;
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        VkExtent2D e = caps.currentExtent;
        if (e.width == 0xffffffffu) {
            e.width = std::clamp(requested_width, caps.minImageExtent.width, caps.maxImageExtent.width);
            e.height = std::clamp(requested_height, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (e.width == 0 || e.height == 0) return false;

        std::uint32_t n = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &n, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(n);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &n, formats.data());
        // UNORM swapchain: the internal image is blitted without a colour-space change.
        VkSurfaceFormatKHR chosen = formats.front();
        for (const auto& f : formats)
            if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen = f;
                break;
            }
        colour_format = chosen.format;
        VkFormatProperties blit{};
        vkGetPhysicalDeviceFormatProperties(physical, colour_format, &blit);
        if (!(blit.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) ||
            !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            throw std::runtime_error("Vulkan: swapchain cannot be a blit destination; presentation unavailable");

        VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &n, nullptr);
        std::vector<VkPresentModeKHR> modes(n);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &n, modes.data());
        // Uncapped: IMMEDIATE, else MAILBOX. In a visible 2560x1377 window (RTX 4070 Ti SUPER, 2026-11-03) IMMEDIATE ran
        // 346 fps against MAILBOX's 332 at native resolution; windowed presentation goes through the compositor either way.
        if (!options.vsync) {
            for (VkPresentModeKHR m : modes)
                if (m == VK_PRESENT_MODE_IMMEDIATE_KHR || (m == VK_PRESENT_MODE_MAILBOX_KHR && mode == VK_PRESENT_MODE_FIFO_KHR))
                    mode = m;
        }
        // SKATE3_PRESENT_MODE=fifo|fifo_relaxed|mailbox|immediate: diagnostic override when the surface supports it.
        char* forced = nullptr;
        std::size_t forced_length = 0;
        if (_dupenv_s(&forced, &forced_length, "SKATE3_PRESENT_MODE") == 0 && forced && *forced) {
            const std::string name = forced;
            const VkPresentModeKHR want = name == "immediate" ? VK_PRESENT_MODE_IMMEDIATE_KHR : name == "mailbox" ? VK_PRESENT_MODE_MAILBOX_KHR
                                        : name == "fifo_relaxed" ? VK_PRESENT_MODE_FIFO_RELAXED_KHR : VK_PRESENT_MODE_FIFO_KHR;
            const bool supported = std::find(modes.begin(), modes.end(), want) != modes.end();
            if (supported) mode = want;
            std::cout << "PRESENT_MODE override " << name << (supported ? " applied" : " unsupported") << " (surface modes";
            for (VkPresentModeKHR m : modes) std::cout << ' ' << static_cast<int>(m);
            std::cout << ")\n";
        }
        std::free(forced);

        // The swapchain is presentation only: nothing renders into it directly.
        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface = surface;
        // A borderless window covering its monitor (Alt+Enter) stays a window: the driver may not switch to exclusive fullscreen.
        VkSurfaceFullScreenExclusiveInfoEXT no_exclusive{VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT};
        no_exclusive.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;
        if (full_screen_exclusive) info.pNext = &no_exclusive;
        // Uncapped modes get one more image: the compositor holds the shown (and the queued) image, and every frame's GPU work
        // waits for a free one (image_available gates the whole command buffer), so with minImageCount + 1 the GPU stalled.
        // SKATE3_SWAPCHAIN_IMAGES=N overrides the request (diagnostic).
        std::uint32_t image_request = caps.minImageCount + (mode == VK_PRESENT_MODE_FIFO_KHR || mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? 1u : 2u);
        char* images_env = nullptr;
        std::size_t images_env_length = 0;
        if (_dupenv_s(&images_env, &images_env_length, "SKATE3_SWAPCHAIN_IMAGES") == 0 && images_env && *images_env)
            image_request = static_cast<std::uint32_t>(std::max(1, std::atoi(images_env)));
        std::free(images_env);
        image_request = std::max(image_request, caps.minImageCount);
        info.minImageCount = caps.maxImageCount ? std::min(image_request, caps.maxImageCount) : image_request;
        info.imageFormat = chosen.format;
        info.imageColorSpace = chosen.colorSpace;
        info.imageExtent = e;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        // We present by blit or by the bicubic upscale pass (a colour attachment);
        // installed overlays may also render into acquired images. Transfer source
        // only serves Capture::window.
        info.imageUsage |= caps.supportedUsageFlags & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        swapchain_readable = (info.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = caps.currentTransform;
        info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        info.presentMode = present_mode = mode;
        info.clipped = VK_TRUE;
        VkSwapchainKHR old = swapchain;
        info.oldSwapchain = old;
        check(vkCreateSwapchainKHR(device, &info, nullptr, &swapchain), "vkCreateSwapchainKHR");
        if (old) vkDestroySwapchainKHR(device, old, nullptr);
        extent = e;

        vkGetSwapchainImagesKHR(device, swapchain, &n, nullptr);
        images.resize(n);
        vkGetSwapchainImagesKHR(device, swapchain, &n, images.data());
        if (info.imageUsage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
            for (VkImage image : images) image_views.push_back(make_view(image, colour_format, VK_IMAGE_ASPECT_COLOR_BIT));
        VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (std::size_t i = 0; i < images.size(); ++i) {
            VkSemaphore done;
            check(vkCreateSemaphore(device, &s, nullptr, &done), "vkCreateSemaphore(render_finished)");
            render_finished.push_back(done);
        }
        return true;
    }

    bool recreate_swapchain() {
        vkDeviceWaitIdle(device);
        destroy_swapchain_resources();
        ++recreations;
        swapchain_dirty = false;
        if (!create_swapchain()) {
            swapchain_dirty = true; // try again once the window has area
            return false;
        }
        return true;
    }

    VkShaderModule module(std::span<const std::uint32_t> code) {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = code.size_bytes();
        info.pCode = code.data();
        VkShaderModule m;
        check(vkCreateShaderModule(device, &info, nullptr, &m), "vkCreateShaderModule");
        return m;
    }

    VkPipeline make_pipeline(std::span<const std::uint32_t> vs, std::span<const std::uint32_t> fs,
                             const VkVertexInputBindingDescription& binding,
                             std::span<const VkVertexInputAttributeDescription> attributes,
                             VkPrimitiveTopology topology, bool depth_write, bool dynamic_depth_test,
                             VkPipelineLayout pipeline_layout = VK_NULL_HANDLE, bool alpha_blend = false,
                             bool scene = true, VkCullModeFlags cull = VK_CULL_MODE_NONE,
                             bool hair_blend = false, VkPipelineCache cache=VK_NULL_HANDLE, bool dynamic_cull = false,
                             bool additive = false, VkCompareOp depth_compare = VK_COMPARE_OP_GREATER_OR_EQUAL,
                             VkColorComponentFlags colour_write = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
                             const VkPipelineColorBlendAttachmentState* blend_state = nullptr, // exact blend (the spline ribbons)
                             bool single_sampled = false) { // a scene pipeline drawn after the resolve (Hall of Meat's bones)
        VkShaderModule v = module(vs), f = module(fs);
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, v, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, f, "main", nullptr};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
        input.pVertexAttributeDescriptions = attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = topology;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = cull; // generic/collision paths remain uncull(ed); dynamic_cull: set per draw (vkCmdSetCullMode)
        // With the projection's Y flip, VK_FRONT_FACE_COUNTER_CLOCKWISE classifies
        // triangles whose authored corners are CCW in right-handed view space as front.
        // TU3's Xenos cullmode 5 (removes window-space CW triangles) is VK_CULL_MODE_BACK_BIT here, 6 is FRONT (research/CULLING.md).
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;
        // Scene pipelines draw into the multisampled pass; the UI draws after the
        // resolve, single-sampled and without a depth attachment.
        VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        msaa.rasterizationSamples = scene && !single_sampled ? samples : VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = depth_write ? VK_TRUE : VK_FALSE;
        depth.depthCompareOp = depth_compare; // default GREATER_OR_EQUAL: reverse-Z
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = colour_write; // default RGBA; the DMO ghost passes: none (8307DE88) / RGB (8307DE9C)
        if (alpha_blend) {
            blend.blendEnable = VK_TRUE;
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.colorBlendOp = VK_BLEND_OP_ADD;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        if (additive) {
            blend.blendEnable = VK_TRUE;
            blend.srcColorBlendFactor = blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        if(hair_blend) {
            blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
            blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
        }
        if (blend_state) blend = *blend_state;
        VkPipelineColorBlendStateCreateInfo colour{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        colour.attachmentCount = 1;
        colour.pAttachments = &blend;
        std::vector<VkDynamicState> dynamic{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        if (dynamic_depth_test) dynamic.push_back(VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE);
        if (dynamic_cull) dynamic.push_back(VK_DYNAMIC_STATE_CULL_MODE); // core in Vulkan 1.3
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = static_cast<std::uint32_t>(dynamic.size());
        dyn.pDynamicStates = dynamic.data();
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        const VkFormat attachment_format = render_format; // internal target, not the swapchain
        rendering.pColorAttachmentFormats = &attachment_format;
        rendering.depthAttachmentFormat = scene ? depth_format : VK_FORMAT_UNDEFINED;

        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &colour;
        info.pDynamicState = &dyn;
        info.layout = pipeline_layout ? pipeline_layout : layout;
        VkPipeline pipeline;
        const auto create_began = std::chrono::steady_clock::now();
        const VkResult r = vkCreateGraphicsPipelines(device, cache, 1, &info, nullptr, &pipeline);
        { // ==== loading times ==== a pipeline the driver had to compile (no cache hit) shows here
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - create_began).count();
            if (ms > 25.) std::cout << "LOADING pipeline_create ms=" << ms << " vs_words=" << vs.size() << " fs_words=" << fs.size() << " app_cache=" << (cache != VK_NULL_HANDLE) << '\n';
        }
        vkDestroyShaderModule(device, v, nullptr);
        vkDestroyShaderModule(device, f, nullptr);
        check(r, "vkCreateGraphicsPipelines");
        return pipeline;
    }

    void create_pipelines() {
        VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
        VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        l.pushConstantRangeCount = 1;
        l.pPushConstantRanges = &range;
        check(vkCreatePipelineLayout(device, &l, nullptr, &layout), "vkCreatePipelineLayout");

        const VkVertexInputBindingDescription cb{0, sizeof(CollisionVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription ca[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(CollisionVertex, position)},
            {1, 0, VK_FORMAT_R32G32B32_UINT, offsetof(CollisionVertex, surface_group)}};
        collision_pipeline = make_pipeline(collision_vert_spv, collision_frag_spv, cb, ca,
                                           VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, true, false);
        const VkVertexInputBindingDescription lb{0, sizeof(LineVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription la[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LineVertex, position)},
            {1, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(LineVertex, rgba)}};
        lines_pipeline = make_pipeline(lines_vert_spv, lines_frag_spv, lb, la,
                                       VK_PRIMITIVE_TOPOLOGY_LINE_LIST, false, true);
        create_blur_pipeline();
        create_bloom_pipeline();
        create_park_postfx();
        create_shadow_resources();
        char* timing = nullptr;
        std::size_t timing_length = 0;
        if (_dupenv_s(&timing, &timing_length, "SKATE3_GPU_TIMING") == 0 && timing && *timing && *timing != '0') {
            if (limits.timestampComputeAndGraphics) {
                VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                q.queryType = VK_QUERY_TYPE_TIMESTAMP;
                q.queryCount = frames_in_flight * 3;
                check(vkCreateQueryPool(device, &q, nullptr, &timing_pool), "vkCreateQueryPool(GPU timing)");
            } else std::cout << "GPU_TIMING unavailable: no graphics-queue timestamps\n";
        }
        render_stats = timing && *timing && *timing != '0';
        {
            char* passes = nullptr;
            std::size_t passes_length = 0;
            if (_dupenv_s(&passes, &passes_length, "SKATE3_GPU_PASSES") == 0 && passes && *passes == '1' && limits.timestampComputeAndGraphics) {
                VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                q.queryType = VK_QUERY_TYPE_TIMESTAMP;
                q.queryCount = frames_in_flight * pass_marks;
                check(vkCreateQueryPool(device, &q, nullptr, &passes_pool), "vkCreateQueryPool(GPU passes)");
            }
            std::free(passes);
        }
        std::free(timing);
        char* stats = nullptr;
        std::size_t stats_length = 0;
        if (_dupenv_s(&stats, &stats_length, "SKATE3_RENDER_STATS") == 0 && stats && *stats == '1') render_stats = true;
        std::free(stats);
        char* ab = nullptr;
        std::size_t ab_length = 0;
        cull_ab = _dupenv_s(&ab, &ab_length, "SKATE3_CULL_AB") == 0 && ab && *ab == '1';
        std::free(ab);
        ab = nullptr;
        proxy_ab = _dupenv_s(&ab, &ab_length, "SKATE3_PROXY_AB") == 0 && ab && *ab == '1';
        std::free(ab);
        if (cull_ab || proxy_ab) render_stats = true;
        if (render_stats && physical_features.pipelineStatisticsQuery) {
            VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            q.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
            q.queryCount = frames_in_flight;
            q.pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT;
            check(vkCreateQueryPool(device, &q, nullptr, &stats_pool), "vkCreateQueryPool(render stats)");
        }
    }

    // RENDER_STATS: the frame slot's previous primitive count (its fence has signalled), then the window's averages every 120 frames.
    void read_render_stats(double cull_ms, std::uint64_t recorded_calls, std::uint64_t recorded_items) {
        if (!render_stats) return;
        if (stats_pool && stats_written[frame]) {
            std::uint64_t primitives = 0;
            if (vkGetQueryPoolResults(device, stats_pool, frame, 1, sizeof primitives, &primitives, sizeof primitives, VK_QUERY_RESULT_64_BIT) ==
                VK_SUCCESS)
                stats_primitives += static_cast<double>(primitives);
        }
        stats_draw_calls += static_cast<double>(recorded_calls);
        stats_draw_items += static_cast<double>(recorded_items);
        stats_map_triangles += map_opaque_visible.triangles;
        stats_map_ranges += static_cast<double>(map_opaque_visible.ranges.size());
        stats_visible_clusters += map_opaque_visible.visible_clusters;
        stats_area_culled += map_opaque_visible.area_culled;
        stats_curtain_culled += map_opaque_visible.curtain_culled + map_blend_visible.curtain_culled;
        stats_anti += static_cast<double>(anti_frustums.size());
        if (map_residency_on) {
            stats_resident_cells += residency_frame.resident_cells;
            stats_proxy_sets += residency_frame.proxy_sets_drawn;
            stats_full_sets += residency_frame.full_sets_drawn;
            stats_residency_hidden += map_opaque_visible.residency_hidden;
        }
        stats_blend_triangles += map_blend_drawn / 3;
        stats_cull_ms += cull_ms;
        stats_record_ms += last_record_ms;
        if (++stats_frames < 120) return;
        const double n = stats_frames;
        std::cout << "RENDER_STATS" << (cull_ab ? (ab_off ? " mode nocull" : " mode cull") : "") << (proxy_ab ? (ab_off ? " mode full" : " mode proxy") : "") << " gpu_ms "
                  << (stats_gpu_frames ? stats_gpu_ms / stats_gpu_frames : 0.0) << " cpu_record_ms " << stats_record_ms / n << " draw_calls " << stats_draw_calls / n << " draws " << stats_draw_items / n << " primitives "
                  << stats_primitives / n << " map_opaque_triangles " << stats_map_triangles / n << " of " << map_opaque_indices / 3
                  << " map_ranges " << stats_map_ranges / n << " clusters " << stats_visible_clusters / n << " of " << map_opaque_clusters.size()
                  << " area_culled " << stats_area_culled / n << " curtain_culled " << stats_curtain_culled / n << " anti_frustums " << stats_anti / n
                  << " of " << map_curtains.size() << " actors_drawn " << actor_drawn_scene << " actors_hidden " << actor_hidden << " actors_culled "
                  << actor_culled_scene << " actor_tile_culls " << actor_culled_tiles << " map_blend_triangles " << stats_blend_triangles / n << " of "
                  << map_blend_indices / 3 << " cull_ms " << stats_cull_ms / n << (map_islands ? " islands" : " host_blocks");
        if (map_residency.active())
            std::cout << " resident_cells " << stats_resident_cells / n << " of " << map_residency.cells.size() << " full_sets " << stats_full_sets / n
                      << " proxy_cells " << stats_proxy_sets / n << " residency_hidden " << stats_residency_hidden / n << " focus_cell "
                      << residency_frame.focus_cell.x << ',' << residency_frame.focus_cell.z;
        std::cout << '\n';
        stats_resident_cells = stats_proxy_sets = stats_full_sets = stats_residency_hidden = 0;
        stats_frames = 0;
        stats_draw_calls = stats_draw_items = stats_map_triangles = stats_map_ranges = stats_visible_clusters = stats_area_culled =
            stats_blend_triangles = stats_cull_ms = stats_primitives = stats_curtain_culled = stats_anti = stats_gpu_ms = stats_record_ms = 0;
        stats_gpu_frames = 0;
        if (cull_ab || proxy_ab) ab_off = !ab_off;
    }

    // SKATE3_GPU_TIMING: the frame slot's previous timestamps (its fence has signalled).
    void read_timing() {
        if (!timing_pool || !timing_written[frame]) return;
        std::array<std::uint64_t, 3> t{};
        if (vkGetQueryPoolResults(device, timing_pool, frame * 3, 3, sizeof t, t.data(), sizeof(std::uint64_t),
                                  VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return;
        const double ms = static_cast<double>(limits.timestampPeriod) * 1e-6;
        timing_frame_ms += static_cast<double>(t[2] - t[0]) * ms;
        last_gpu_ms = static_cast<double>(t[2] - t[0]) * ms;
        stats_gpu_ms += last_gpu_ms;
        ++stats_gpu_frames;
        timing_present_ms += static_cast<double>(t[2] - t[1]) * ms;
        if (++timing_frames < 120) return;
        std::cout << "GPU_TIMING frame_ms " << timing_frame_ms / timing_frames << " present_ms " << timing_present_ms / timing_frames
                  << " present " << present_path << ' ' << render_size.width << 'x' << render_size.height << " -> " << extent.width << 'x'
                  << extent.height << '\n';
        timing_frame_ms = timing_present_ms = 0.0;
        timing_frames = 0;
        if (!timing_intervals) return;
        const double n = timing_intervals;
        const char* mode = present_mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate"
                         : present_mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? "fifo_relaxed" : "fifo";
        std::cout << "FRAME_TIMING interval_ms " << timing_interval_ms / n << " (" << 1000.0 * n / timing_interval_ms << " fps) draw_ms "
                  << timing_draw_ms / n << " fence_ms " << timing_fence_ms / n << " acquire_ms " << timing_acquire_ms / n
                  << " queue_present_ms " << timing_queue_present_ms / n << " host_ms " << (timing_interval_ms - timing_draw_ms) / n
                  << " mode " << mode << " images " << images.size() << '\n';
        timing_interval_ms = timing_fence_ms = timing_acquire_ms = timing_queue_present_ms = timing_draw_ms = 0.0;
        timing_intervals = 0;
    }

    // ---- Skate 3 dynamic shadows (research/SHADOWS.md) ----
    bool depth_stencil_sampleable(VkFormat f) const {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(physical, f, &props);
        const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        return (props.optimalTilingFeatures & need) == need;
    }

    VkImageView make_view(VkImage image, VkFormat format, VkImageAspectFlags aspect) {
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = image;
        v.viewType = VK_IMAGE_VIEW_TYPE_2D;
        v.format = format;
        v.subresourceRange = {aspect, 0, 1, 0, 1};
        VkImageView view;
        check(vkCreateImageView(device, &v, nullptr, &view), "vkCreateImageView(shadow)");
        return view;
    }

    VkPipeline make_shadow_fullscreen(std::span<const std::uint32_t> fs, VkPipelineLayout pipeline_layout, VkFormat format) {
        const VkShaderModule v = module(shadow_quad_vert_spv), f = module(fs);
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, v, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, f, "main", nullptr};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo colour{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        colour.attachmentCount = 1;
        colour.pAttachments = &blend;
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &format;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pColorBlendState = &colour;
        info.pDynamicState = &dyn;
        info.layout = pipeline_layout;
        VkPipeline pipeline;
        const VkResult r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device, v, nullptr);
        vkDestroyShaderModule(device, f, nullptr);
        check(r, "vkCreateGraphicsPipelines(shadow post)");
        return pipeline;
    }

    void create_shadow_resources() {
        // The game's atlas is D24S8 (0x2D200196). D32S8 is the fallback where D24S8
        // cannot be sampled; the alias pass quantises it to 24 bits either way.
        if (depth_stencil_sampleable(VK_FORMAT_D24_UNORM_S8_UINT)) shadow_ds_format = VK_FORMAT_D24_UNORM_S8_UINT;
        else if (depth_stencil_sampleable(VK_FORMAT_D32_SFLOAT_S8_UINT)) shadow_ds_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
        else throw std::runtime_error("Vulkan: no sampleable depth/stencil format for the shadow atlas");
        const Extent atlas{shadow_atlas_width, shadow_tile}, tile{shadow_tile, shadow_tile};
        make_image(atlas, shadow_ds_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, shadow_ds, shadow_ds_memory, shadow_ds_view);
        shadow_depth_view = make_view(shadow_ds, shadow_ds_format, VK_IMAGE_ASPECT_DEPTH_BIT);
        shadow_stencil_view = make_view(shadow_ds, shadow_ds_format, VK_IMAGE_ASPECT_STENCIL_BIT);
        const VkImageUsageFlags colour_use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        make_image(atlas, shadow_raw_format, colour_use, VK_IMAGE_ASPECT_COLOR_BIT, shadow_raw, shadow_raw_memory, shadow_raw_view);
        make_image(tile, shadow_blur_format, colour_use, VK_IMAGE_ASPECT_COLOR_BIT, shadow_tile_image, shadow_tile_memory, shadow_tile_view);
        make_image(atlas, shadow_blur_format, colour_use, VK_IMAGE_ASPECT_COLOR_BIT, shadow_blurred, shadow_blurred_memory, shadow_blurred_view);
        // 827F7CA8: the shadow manager's +36 is a 512 x 512 D24S8 depth-stencil render target used as a texture (zCull index 5,
        // no colour target): shadowWorld. Same format choice as the atlas.
        make_image(tile, shadow_ds_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, world_shadow_ds, world_shadow_ds_memory, world_shadow_ds_view);
        world_shadow_depth_view = make_view(world_shadow_ds, shadow_ds_format, VK_IMAGE_ASPECT_DEPTH_BIT);
        world_shadow_kept.valid = false; // a new image: nothing drawn into it yet
        // 827F7F90 (created when S+0 turns 1, 827FFFB0): the shadow manager's +128, 1024 x 512 G16R16 (EDRAM G16R16_EDRAM, texture
        // G16R16), linear filter, no depth: shadowAtlasExponential. HOST: allocated once and cleared while the far set is off.
        make_image(Extent{2 * shadow_tile, shadow_tile}, shadow_blur_format, colour_use | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, shadow_exp, shadow_exp_memory, shadow_exp_view);
        {
            char* value = nullptr;
            std::size_t length = 0;
            if (_dupenv_s(&value, &length, "SKATE3_PARK_SHADOW_DUMP") == 0 && value && *value) park_shadow_dump_path = value;
            std::free(value);
            if (!park_shadow_dump_path.empty())
                park_shadow_dump = make_buffer(VkDeviceSize{2 * shadow_tile} * shadow_tile * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        }
        {
            char* value = nullptr;
            std::size_t length = 0;
            if (_dupenv_s(&value, &length, "SKATE3_WORLD_SHADOW_DUMP") == 0 && value && *value) world_shadow_dump_path = value;
            std::free(value);
            value = nullptr;
            if (_dupenv_s(&value, &length, "SKATE3_WORLD_SHADOW_DUMP_FRAME") == 0 && value && *value)
                world_shadow_dump_at = static_cast<std::uint32_t>(std::strtoul(value, nullptr, 10));
            std::free(value);
            if (!world_shadow_dump_path.empty())
                world_shadow_dump = make_buffer(VkDeviceSize{shadow_tile} * shadow_tile * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        }

        VkSamplerCreateInfo point{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        point.magFilter = point.minFilter = VK_FILTER_NEAREST;
        point.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        point.addressModeU = point.addressModeV = point.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device, &point, nullptr, &shadow_point), "vkCreateSampler(shadow point)");
        VkSamplerCreateInfo border = point;
        // Blurred atlas receiver: RECOVERED (round 12) as TU3's sampler state 8307E024 (82CF5A10 82CF7F58..82CF7FBC: addressU / V
        // D3DTADDRESS_BORDER 6, mag / min LINEAR, mip NONE, bordercolorWhite false), bound to the environment programs'
        // shadowAtlasBlurred fetch (defaultenvironment 82CCC848 / environmentparkdiffuse 82CD61C8, id 0). The border's alpha: I.
        // Raw depth PCF and blur taps retain their separate point sampler.
        border.magFilter = border.minFilter = VK_FILTER_LINEAR;
        border.addressModeU = border.addressModeV = border.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        border.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        check(vkCreateSampler(device, &border, nullptr, &shadow_border), "vkCreateSampler(shadow border)");
        // RECOVERED (round 12): the depth receivers' sampler state 8307E02C (82CF5A10 82CF8044..82CF8098: addressU / V BORDER, mag / min
        // POINT, mip NONE, bordercolorWhite true), which the DMO / character effects bind to shadowAtlasDepth and shadowWorld (e.g.
        // dynamicobject 82CD1098 ids 0 / 1, character_skin 82CC2070): a lookup outside the 512 x 512 world-shadow map (or the atlas)
        // reads white = depth 1.0, i.e. lit. And 8307E028 (82CF7FCC..82CF8030: BORDER, LINEAR, bordercolorWhite true) for
        // shadowAtlasExponential (environmentparkdiffuse 82CD61C8 id 2).
        VkSamplerCreateInfo receiver = point;
        receiver.addressModeU = receiver.addressModeV = receiver.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        receiver.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        check(vkCreateSampler(device, &receiver, nullptr, &shadow_receiver_point), "vkCreateSampler(shadow receiver)");
        receiver.magFilter = receiver.minFilter = VK_FILTER_LINEAR;
        check(vkCreateSampler(device, &receiver, nullptr, &shadow_exp_sampler), "vkCreateSampler(shadow exponential)");
        VkSamplerCreateInfo board = point;
        board.magFilter = board.minFilter = VK_FILTER_LINEAR;
        check(vkCreateSampler(device, &board, nullptr, &board_sampler), "vkCreateSampler(board occlusion)");

        const VkDescriptorSetLayoutBinding alias_bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set_info.bindingCount = 3;
        set_info.pBindings = alias_bindings;
        check(vkCreateDescriptorSetLayout(device, &set_info, nullptr, &shadow_alias_set_layout), "vkCreateDescriptorSetLayout(shadow alias)");
        const VkDescriptorSetLayoutBinding post_bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        set_info.bindingCount = 2;
        set_info.pBindings = post_bindings;
        check(vkCreateDescriptorSetLayout(device, &set_info, nullptr, &shadow_post_set_layout), "vkCreateDescriptorSetLayout(shadow post)");
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4}, {VK_DESCRIPTOR_TYPE_SAMPLER, 3}};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.maxSets = 3;
        pool_info.poolSizeCount = 2;
        pool_info.pPoolSizes = sizes;
        check(vkCreateDescriptorPool(device, &pool_info, nullptr, &shadow_pool), "vkCreateDescriptorPool(shadow)");
        const VkDescriptorSetLayout set_layouts[] = {shadow_alias_set_layout, shadow_post_set_layout, shadow_post_set_layout};
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = shadow_pool;
        allocate.descriptorSetCount = 3;
        allocate.pSetLayouts = set_layouts;
        VkDescriptorSet sets[3];
        check(vkAllocateDescriptorSets(device, &allocate, sets), "vkAllocateDescriptorSets(shadow)");
        shadow_alias_set = sets[0];
        shadow_post_sets = {sets[1], sets[2]};
        const VkDescriptorImageInfo depth_info{VK_NULL_HANDLE, shadow_depth_view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo stencil_info{VK_NULL_HANDLE, shadow_stencil_view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo point_info{shadow_point, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        const VkDescriptorImageInfo raw_info{VK_NULL_HANDLE, shadow_raw_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo tile_info{VK_NULL_HANDLE, shadow_tile_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const auto write = [](VkDescriptorSet set, std::uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* info) {
            return VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, binding, 0, 1, type, info, nullptr, nullptr};
        };
        const VkWriteDescriptorSet writes[] = {
            write(shadow_alias_set, 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth_info),
            write(shadow_alias_set, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &stencil_info),
            write(shadow_alias_set, 2, VK_DESCRIPTOR_TYPE_SAMPLER, &point_info),
            write(shadow_post_sets[0], 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &raw_info),
            write(shadow_post_sets[0], 1, VK_DESCRIPTOR_TYPE_SAMPLER, &point_info),
            write(shadow_post_sets[1], 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &tile_info),
            write(shadow_post_sets[1], 1, VK_DESCRIPTOR_TYPE_SAMPLER, &point_info)};
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(std::size(writes)), writes, 0, nullptr);

        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &shadow_alias_set_layout;
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &shadow_alias_layout), "vkCreatePipelineLayout(shadow alias)");
        const VkPushConstantRange post_range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ShadowPostPush)};
        layout_info.pSetLayouts = &shadow_post_set_layout;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &post_range;
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &shadow_post_layout), "vkCreatePipelineLayout(shadow post)");
        shadow_alias_pipeline = make_shadow_fullscreen(shadow_alias_frag_spv, shadow_alias_layout, shadow_raw_format);
        shadow_post_pipeline = make_shadow_fullscreen(shadow_post_frag_spv, shadow_post_layout, shadow_blur_format);
        // RECOVERED (research/CULLING.md): the CSM caster loop 827FC8E8 draws every caster with technique "shadow", whose pass uses
        // Xenos cullmode 6 (culls CCW) in every character / hair / board / living-world effect. The caster matrices negate clip y so
        // the atlas has TU3's orientation (shadows.hpp), so that is FRONT culling with the default CCW front face: back faces cast.
        shadow_caster_pipeline = create_shadow_caster_pipeline(VK_CULL_MODE_FRONT_BIT);
        // RECOVERED: WorldShadowView's render 827FD170 applies the WorldShadow effect (device +0x4421C, FNV-1 0x0386FA83, created by
        // 826DD6B8) with 82CA5D10(effect, 3): its `default` pass (SetTechnique 82CF4720) binds depth-stencil 8307DDAC (LESSEQUAL, z
        // write, stencil ALWAYS / REPLACE ref 0xFF, masks 0xFF: the atlas caster state below), blend 8307DEF8 (no colour target) and
        // rasterizer 830782E0 (cullmode 5 = BACK here, the same mapping as the scene's), then sets the pixel shader to null (depth
        // only) and runs each mesh with WorldShadow_defaultVS (four dp4 with g_matVP = the camera-10 projection, i.e. this matrix).
        world_shadow_caster_pipeline = create_shadow_caster_pipeline(VK_CULL_MODE_BACK_BIT);
        // RECOVERED (cull/techs.json, technique `shadow` 0xBB34865D): environmentparkalphatest / alphatestdynamicobject bind rasterizer
        // 830782E4 (Xenos cullmode 4: none) where every other caster effect binds 830782EC (raw 6 = FRONT above); the park far set
        // draws those two-sided pieces with this one. Both use depth-stencil 8307DDAC (the atlas caster state).
        shadow_caster_two_sided_pipeline = create_shadow_caster_pipeline(VK_CULL_MODE_NONE);

        shadow_uniforms = make_buffer(shadow_uniform_stride * frames_in_flight, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkMapMemory(device, shadow_uniforms.memory, 0, VK_WHOLE_SIZE, 0, &shadow_uniform_mapped), "vkMapMemory(shadow uniforms)");
        std::memset(shadow_uniform_mapped, 0, static_cast<std::size_t>(shadow_uniform_stride * frames_in_flight));
        upload_textures({}, false, false, &colour_lut_textures);
        upload_textures({}, false, false, &board_occlusion_textures); // [0] = white until the retail sprite is set
    }

    // Depth / stencil-only caster pipeline over world-space SkateVertex positions (shadow_caster.vert: clip = M * (p, 1), the
    // math of the casters' vertex programs, e.g. WorldShadow_defaultVS's four dp4 with g_matVP).
    VkPipeline create_shadow_caster_pipeline(VkCullModeFlags cull_mode) {
        const VkShaderModule v = module(shadow_caster_vert_spv);
        const VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                                                    VK_SHADER_STAGE_VERTEX_BIT, v, "main", nullptr};
        const VkVertexInputBindingDescription binding{0, sizeof(assets::SkateVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription position{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(assets::SkateVertex, position)};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = 1;
        input.pVertexAttributeDescriptions = &position;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = cull_mode; // per caster technique (create_shadow_resources)
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL; // D3D default ZFUNC (INFERRED); cleared to 1.0
        // Blur coverage: covered texels carry stencil 0xFF over the cleared 0
        // (INFERRED ref; the blur ucode reads the stencil byte / 255 as coverage).
        depth.stencilTestEnable = VK_TRUE;
        depth.front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xff, 0xff, 0xff};
        depth.back = depth.front;
        VkPipelineColorBlendStateCreateInfo colour{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.depthAttachmentFormat = shadow_ds_format;
        rendering.stencilAttachmentFormat = shadow_ds_format;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 1;
        info.pStages = &stage;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &colour;
        info.pDynamicState = &dyn;
        info.layout = layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        const VkResult r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device, v, nullptr);
        check(r, "vkCreateGraphicsPipelines(shadow caster)");
        return pipeline;
    }

    // The alpha-tested casters' `shadow` technique (research/SHADOWS.md 10, RECOVERED, cull/techs.json): environmentparkalphatest /
    // alphatestdynamicobject bind depth-stencil 8307DDAC (the atlas caster state above), blend 8307DE88 (colour writes off),
    // rasterizer 830782E4 (raw 4: no culling), their simpleVS and the 21-dword *_shadowPS that kills pixels with diffuse alpha < 0.12
    // (shadow_caster_alpha.vert / .frag). The fragment program reads the map's materials / textures, so the pipeline uses the map's
    // layout (created on first use for each map layout). VK_NULL_HANDLE without a map.
    // The alpha casters are looked up by the map layout's handle: they go with the layout (a later layout can get the same handle).
    void forget_map_layout(VkPipelineLayout gone) {
        if (!gone) return;
        std::erase_if(shadow_alpha_casters, [&](const std::pair<VkPipelineLayout, VkPipeline>& c) {
            if (c.first != gone) return false;
            vkDestroyPipeline(device, c.second, nullptr);
            return true;
        });
    }
    VkPipeline shadow_alpha_caster_pipeline() {
        if (!map_layout) return VK_NULL_HANDLE;
        for (const auto& [l, p] : shadow_alpha_casters) if (l == map_layout) return p;
        const VkShaderModule v = module(shadow_caster_alpha_vert_spv), f = module(shadow_caster_alpha_frag_spv);
        const VkPipelineShaderStageCreateInfo stages[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, v, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, f, "main", nullptr}};
        const VkVertexInputBindingDescription binding{0, sizeof(assets::SkateVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription attributes[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(assets::SkateVertex, position)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(assets::SkateVertex, uv)},
            {3, 0, VK_FORMAT_R32_UINT, offsetof(assets::SkateVertex, material)}};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(std::size(attributes));
        input.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE; // 830782E4, raw 4
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL; // 8307DDAC, as create_shadow_caster_pipeline
        depth.stencilTestEnable = VK_TRUE;
        depth.front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xff, 0xff, 0xff};
        depth.back = depth.front;
        VkPipelineColorBlendStateCreateInfo colour{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.depthAttachmentFormat = shadow_ds_format;
        rendering.stencilAttachmentFormat = shadow_ds_format;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &colour;
        info.pDynamicState = &dyn;
        info.layout = map_layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        const VkResult r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device, v, nullptr);
        vkDestroyShaderModule(device, f, nullptr);
        check(r, "vkCreateGraphicsPipelines(shadow alpha caster)");
        shadow_alpha_casters.emplace_back(map_layout, pipeline);
        return pipeline;
    }

    // HOST A / B switch: SKATE3_SHADOW_ALPHA_SOLID=1 draws the alpha-tested casters solid (round 12's far set; the near set's props in
    // one FRONT-culled draw), without their `shadow` pixel program.
    static bool shadow_alpha_solid() {
        static const bool on = [] { char* v = nullptr; std::size_t n = 0; const bool r = _dupenv_s(&v, &n, "SKATE3_SHADOW_ALPHA_SOLID") == 0 && v && *v == '1'; std::free(v); return r; }();
        return on;
    }

    // One caster run of the far / near sets (each with its effect's `shadow` technique): FRONT culling, or the alpha-tested pass
    // (no culling, alpha < 0.12 killed) for the effects that do not cull. `alpha` = shadow_alpha_caster_pipeline(), bound together
    // with the map descriptor set (frame block offset `frame_offset`) by the caller's first use.
    void draw_caster_run(VkCommandBuffer c, const CullRun& run, VkPipeline alpha, std::uint32_t frame_offset, std::int32_t vertex_base = 0) {
        if (!run.cull_back && alpha) {
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, alpha);
            vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, map_layout, 0, 2, map_bind_sets().data(), 1, &frame_offset);
        } else
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, run.cull_back ? shadow_caster_pipeline : shadow_caster_two_sided_pipeline);
        vkCmdDrawIndexed(c, run.count, 1, run.first, vertex_base, 0);
    }

    void destroy_shadows() {
        for (auto& [l, p] : shadow_alpha_casters) vkDestroyPipeline(device, p, nullptr);
        shadow_alpha_casters.clear();
        for (VkPipeline* pipeline : {&shadow_caster_pipeline, &world_shadow_caster_pipeline, &shadow_caster_two_sided_pipeline,
                                     &shadow_alias_pipeline, &shadow_post_pipeline})
            if (*pipeline) { vkDestroyPipeline(device, *pipeline, nullptr); *pipeline = VK_NULL_HANDLE; }
        for (VkPipelineLayout* l : {&shadow_alias_layout, &shadow_post_layout})
            if (*l) { vkDestroyPipelineLayout(device, *l, nullptr); *l = VK_NULL_HANDLE; }
        if (shadow_pool) { vkDestroyDescriptorPool(device, shadow_pool, nullptr); shadow_pool = VK_NULL_HANDLE; }
        for (VkDescriptorSetLayout* l : {&shadow_alias_set_layout, &shadow_post_set_layout})
            if (*l) { vkDestroyDescriptorSetLayout(device, *l, nullptr); *l = VK_NULL_HANDLE; }
        for (VkSampler* sampler : {&shadow_point, &shadow_border, &board_sampler, &shadow_receiver_point, &shadow_exp_sampler})
            if (*sampler) { vkDestroySampler(device, *sampler, nullptr); *sampler = VK_NULL_HANDLE; }
        if (shadow_uniform_mapped) { vkUnmapMemory(device, shadow_uniforms.memory); shadow_uniform_mapped = nullptr; }
        destroy(shadow_uniforms);
        for (VkImageView* view : {&shadow_depth_view, &shadow_stencil_view, &world_shadow_depth_view})
            if (*view) { vkDestroyImageView(device, *view, nullptr); *view = VK_NULL_HANDLE; }
        destroy_image(shadow_ds, shadow_ds_memory, shadow_ds_view);
        destroy_image(world_shadow_ds, world_shadow_ds_memory, world_shadow_ds_view);
        world_shadow_kept.valid = false;
        destroy(world_shadow_dump);
        destroy_image(shadow_raw, shadow_raw_memory, shadow_raw_view);
        destroy_image(shadow_tile_image, shadow_tile_memory, shadow_tile_view);
        destroy_image(shadow_blurred, shadow_blurred_memory, shadow_blurred_view);
        destroy_image(shadow_exp, shadow_exp_memory, shadow_exp_view);
        destroy(park_shadow_dump);
        for (Texture& t : board_occlusion_textures) destroy_image(t.image, t.memory, t.view);
        board_occlusion_textures.clear();
        for(Texture& t:colour_lut_textures)destroy_image(t.image,t.memory,t.view);
        colour_lut_textures.clear();
    }

    void set_colour_lut(const assets::SkateTexture& texture){
        if(texture.width!=1024||texture.height!=32||texture.rgba.size()!=1024*32*4)throw std::invalid_argument("colour LUT must contain original32^3 RGB");
        vkDeviceWaitIdle(device);for(Texture& t:colour_lut_textures)destroy_image(t.image,t.memory,t.view);upload_textures(std::span(&texture,1),false,false,&colour_lut_textures);
        // Reset internal targets to refresh all descriptors before the next draw.
        destroy_render_targets();
    }
    void set_board_occlusion(const assets::SkateTexture& texture) {
        if (!texture.width || !texture.height || texture.rgba.size() != std::size_t{texture.width} * texture.height * 4)
            throw std::invalid_argument("Vulkan: board occlusion texture has no decoded pixels");
        vkDeviceWaitIdle(device);
        for (Texture& t : board_occlusion_textures) destroy_image(t.image, t.memory, t.view);
        upload_textures(std::span(&texture, 1), false, false, &board_occlusion_textures);
        if (map_set) write_map_shadow_descriptors();
    }
    // The fisheye pass's f_vignette_texture (FrameParams::lens; research/PARTY_PLAY.md section 13).
    void set_vignette(const assets::SkateTexture& texture) {
        if (!texture.width || !texture.height || texture.rgba.size() != std::size_t{texture.width} * texture.height * 4)
            throw std::invalid_argument("Vulkan: vignette texture has no decoded pixels");
        vkDeviceWaitIdle(device);
        for (Texture& t : vignette_textures) destroy_image(t.image, t.memory, t.view);
        vignette_textures.clear();
        upload_textures(std::span(&texture, 1), false, false, &vignette_textures);
        write_fisheye_descriptors();
    }
    void write_fisheye_descriptors() {
        if (!fisheye_set) return;
        if (blur_views[0]) {
            const VkDescriptorImageInfo scene{blur_sampler, blur_views[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, fisheye_set, 0, 0, 1,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &scene, nullptr, nullptr};
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            fisheye_scene_written = true;
        }
        if (!vignette_textures.empty()) {
            const VkDescriptorImageInfo vignette{blur_sampler, vignette_textures.back().view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, fisheye_set, 1, 0, 1,
                                             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &vignette, nullptr, nullptr};
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
    }

    // map.frag bindings 4..12: shadow atlas, blurred atlas, samplers, board sprite, frame block, static world-shadow map, the park
    // far set's exponential atlas.
    void write_map_shadow_descriptors() {
        const VkDescriptorImageInfo depth{VK_NULL_HANDLE, shadow_depth_view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo world{VK_NULL_HANDLE, world_shadow_depth_view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo exponential{VK_NULL_HANDLE, shadow_exp_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo blurred{VK_NULL_HANDLE, shadow_blurred_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        // binding 6 = the depth receivers' 8307E02C (point, white border), 13 = the exponential atlas's 8307E028 (linear, white border)
        const VkDescriptorImageInfo point{shadow_receiver_point, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        const VkDescriptorImageInfo exp_sampler{shadow_exp_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        const VkDescriptorImageInfo border{shadow_border, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        const VkDescriptorImageInfo board{VK_NULL_HANDLE, board_occlusion_textures.back().view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo board_s{board_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        const VkDescriptorBufferInfo frame_block{shadow_uniforms.buffer, 0, sizeof(ShadowUniform)};
        ensure_map_frame_set(); // ==== texture limits ==== the frame block is map_layout's set 1
        const VkWriteDescriptorSet frame_write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, map_frame_set, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                                               nullptr, &frame_block, nullptr};
        vkUpdateDescriptorSets(device, 1, &frame_write, 0, nullptr);
        for (const VkDescriptorSet set : map_sets) { // every frame's set (callers have waited for the device)
        if (!set) continue;
        const auto image = [&](std::uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* info) {
            return VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, binding, 0, 1, type, info, nullptr, nullptr};
        };
        const VkWriteDescriptorSet writes[] = {
            image(4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth), image(5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &blurred),
            image(6, VK_DESCRIPTOR_TYPE_SAMPLER, &point), image(7, VK_DESCRIPTOR_TYPE_SAMPLER, &border),
            image(8, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &board), image(9, VK_DESCRIPTOR_TYPE_SAMPLER, &board_s),
            image(11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &world), image(12, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &exponential),
            image(13, VK_DESCRIPTOR_TYPE_SAMPLER, &exp_sampler)};
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(std::size(writes)), writes, 0, nullptr);
        }
    }

    void write_shadow_uniform(const FrameParams& p) {
        ShadowUniform u{};
        std::memcpy(u.csm_row0, p.shadows.csm_row0.data(), sizeof u.csm_row0);
        std::memcpy(u.csm_row1, p.shadows.csm_row1.data(), sizeof u.csm_row1);
        std::memcpy(u.csm_row2, p.shadows.csm_row2.data(), sizeof u.csm_row2);
        std::memcpy(u.self_bias, p.shadows.self_bias.data(), sizeof u.self_bias);
        std::memcpy(u.blur_bias, p.shadows.blur_bias.data(), sizeof u.blur_bias);
        std::memcpy(u.deck_row, p.deck_occlusion.rows.data(), sizeof u.deck_row);
        std::memcpy(u.deck_params, p.deck_occlusion.params.data(), sizeof u.deck_params);
        std::memcpy(u.deck_colour, p.deck_occlusion.colour.data(), sizeof u.deck_colour);
        u.flags[0] = p.shadows.enabled ? 1u : 0u;
        u.flags[1] = p.deck_occlusion.enabled ? 1u : 0u;
        std::memcpy(u.view_light,p.view_light.data(),sizeof u.view_light);
        std::memcpy(u.water_pca,p.water_pca.data(),sizeof u.water_pca);
        std::memcpy(u.water_time,p.water_time.data(),sizeof u.water_time);
        for (std::size_t s = 0; s < max_actor_looks; ++s) {
            if (s < p.actor_looks.size()) std::memcpy(u.actor_look[3 * s], p.actor_looks[s].data(), sizeof(float) * 12);
            else { u.actor_look[3 * s][0] = 1.f; u.actor_look[3 * s + 1][2] = 1.f; u.actor_look[3 * s + 2][0] = 1.f; }
        }
        for (std::size_t z = 0; z < p.cas_graphics.size(); ++z) {
            const auto& g = p.cas_graphics[z];
            u.cas_graphic[2 * z][0] = g.map[0]; u.cas_graphic[2 * z][1] = g.map[1]; u.cas_graphic[2 * z][2] = g.map[2];
            u.cas_graphic[2 * z][3] = g.live ? 1.f : 0.f;
            u.cas_graphic[2 * z + 1][0] = g.map[3]; u.cas_graphic[2 * z + 1][1] = g.map[4]; u.cas_graphic[2 * z + 1][2] = g.map[5];
            u.cas_graphic[2 * z + 1][3] = 0.f;
        }
        std::memcpy(u.park_highlight, p.park_items.highlight.data(), sizeof u.park_highlight);
        u.park_flags[0] = p.park_items.skatepark ? 1u : 0u;
        if (world_shadow.pass) std::memcpy(u.world_row, world_shadow.rows.data(), sizeof u.world_row);
        // Park-world set (research/SHADOWS.md 9): the rows of the far set while it is drawn (zero otherwise: the atlas is cleared);
        // g_CSMExpBias / the three shadow colours are S-block values: the park world's (csm_park_edit, the world collection) or
        // TU3's S+0 != 1 values (0; (0.2, 0.2, 0.2, 1)).
        if (park_shadow.draw) {
            std::memcpy(u.exp_row0, park_shadow.fit.row0.data(), sizeof u.exp_row0);
            std::memcpy(u.exp_row1, park_shadow.fit.row1.data(), sizeof u.exp_row1);
            std::memcpy(u.exp_row2, park_shadow.fit.row2.data(), sizeof u.exp_row2);
        }
        std::memcpy(u.exp_bias, park_shadow.exp_bias.data(), sizeof u.exp_bias);
        std::memcpy(u.dynamic_shadow_colour, park_shadow.colours[0].data(), sizeof u.dynamic_shadow_colour);
        std::memcpy(u.exp_shadow_colour, park_shadow.colours[1].data(), sizeof u.exp_shadow_colour);
        std::memcpy(u.self_shadow_colour, park_shadow.colours[2].data(), sizeof u.self_shadow_colour);
        // The characters' `skatepark` programs (research/SHADOWS.md 10): the world's projected lightmap and its transform.
        u.park_flags[1] = p.park_shadow.projected_texture < map_texture_capacity ? p.park_shadow.projected_texture : 0u;
        std::memcpy(u.park_projected, p.park_shadow.projected_rows.data(), sizeof u.park_projected);
        u.host_exposure[0] = p.user_exposure; u.host_exposure[1] = std::sqrt(p.user_exposure); // HOST user exposure (1, 1 = retail)
        std::memcpy(static_cast<std::uint8_t*>(shadow_uniform_mapped) + frame * shadow_uniform_stride, &u, sizeof u);
    }

    // One translated shadow program over one 512x512 tile of `target` at x.
    void shadow_post(VkCommandBuffer cb, VkDescriptorSet source, VkImageView target, std::int32_t x, std::uint32_t program,
                     const float scale_offset[4], const std::array<float, 4>& weights, const std::array<float, 4>& exp_bias = {}) {
        VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = target;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{x, 0}, {shadow_tile, shadow_tile}};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(cb, &rendering);
        const VkViewport viewport{static_cast<float>(x), 0.f, static_cast<float>(shadow_tile), static_cast<float>(shadow_tile), 0.f, 1.f};
        const VkRect2D scissor{{x, 0}, {shadow_tile, shadow_tile}};
        vkCmdSetViewport(cb, 0, 1, &viewport);
        vkCmdSetScissor(cb, 0, 1, &scissor);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_post_pipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_post_layout, 0, 1, &source, 0, nullptr);
        ShadowPostPush push{};
        std::memcpy(push.uv_scale_offset, scale_offset, sizeof push.uv_scale_offset);
        std::memcpy(push.blur_weights, weights.data(), sizeof push.blur_weights);
        std::memcpy(push.exp_bias, exp_bias.data(), sizeof push.exp_bias);
        push.program = program;
        vkCmdPushConstants(cb, shadow_post_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
    }

    // 827F82F8: three cascade tiles, then the 5-tap (cascade 0) / 3-tap (cascade 1)
    // separable blurs through the 512x512 tile, and cascade 2's format conversion
    // (never blurred). `casters(cb, tile)` draws the shadow casters for one tile. Park worlds (research/SHADOWS.md 9): the loop's
    // iteration 0 first draws the far set (`far_casters(cb, tile)`, two tiles) into the same atlas and blurs it with the
    // shadow_*blur_exp_* programs into shadowAtlasExponential; iteration 1 is the near set.
    template <class Casters, class FarCasters>
    void record_shadow_passes(VkCommandBuffer cb, const FrameParams& p, Casters&& casters, FarCasters&& far_casters) {
        const VkPipelineStageFlags2 fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        const VkPipelineStageFlags2 out = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        const VkAccessFlags2 colour_access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
        const VkAccessFlags2 read = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        const float atlas_w = static_cast<float>(shadow_atlas_width), size = static_cast<float>(shadow_tile);
        image_barrier(cb, shadow_exp, VK_IMAGE_ASPECT_COLOR_BIT, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, out, colour_access,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (park_shadow.draw) {
            // 827F82F8 v262 = 1: tiles 0 / 1 of the atlas (+28) with the far cascades' casters, then per tile the horizontal pass
            // (technique a1[41 + i]: 0xF279726B / 0x44A821D9 = shadow_hblur_exp_5PS / _3PS, PS 83084BE4 / 83084BEC) into the 512 x 512
            // tile (+40) and the vertical pass (a1[43 + i]: 0x72BD0AB1 / 0xEB398EE3 = shadow_vblur_exp_5PS / _3PS, 83084BE8 / 83084BF0)
            // into +128 at x = 512 i, with the S+204 / S+208 weights (param 0x74A3A0C9) and g_CSMExpBias.
            record_shadow_atlas(cb, park_shadow.fit.caster_view_projection.data(), 2, far_casters);
            for (std::uint32_t i = 0; i < 2; ++i) {
                const auto& weights = i ? park_shadow.fit.weights_3 : park_shadow.fit.weights_5;
                image_barrier(cb, shadow_tile_image, VK_IMAGE_ASPECT_COLOR_BIT, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, out, colour_access,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                const float horizontal[4]{1.f / atlas_w, 1.f / size, static_cast<float>(i) / 3.f, 0.f};
                shadow_post(cb, shadow_post_sets[0], shadow_tile_view, 0, 5 + i * 2, horizontal, weights, park_shadow.exp_bias);
                image_barrier(cb, shadow_tile_image, VK_IMAGE_ASPECT_COLOR_BIT, out, colour_access, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              fs, read, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                const float vertical[4]{1.f / size, 1.f / size, -static_cast<float>(i), 0.f};
                shadow_post(cb, shadow_post_sets[1], shadow_exp_view, static_cast<std::int32_t>(i * shadow_tile), 6 + i * 2, vertical,
                            weights, park_shadow.exp_bias);
            }
        } else {
            // Off (open worlds; TU3 frees +128 when S+0 leaves 1): cleared, read by no receiver whose term it changes (g_CSMExpBias 0).
            VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            attachment.imageView = shadow_exp_view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo clear{VK_STRUCTURE_TYPE_RENDERING_INFO};
            clear.renderArea = {{0, 0}, {2 * shadow_tile, shadow_tile}};
            clear.layerCount = 1;
            clear.colorAttachmentCount = 1;
            clear.pColorAttachments = &attachment;
            vkCmdBeginRendering(cb, &clear);
            vkCmdEndRendering(cb);
        }
        if (park_shadow.draw && park_shadow_dump.buffer && ++park_shadow_drawn == world_shadow_dump_at) {
            const VkPipelineStageFlags2 copy = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
            image_barrier(cb, shadow_exp, VK_IMAGE_ASPECT_COLOR_BIT, out, colour_access, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          copy, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {2 * shadow_tile, shadow_tile, 1};
            vkCmdCopyImageToBuffer(cb, shadow_exp, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, park_shadow_dump.buffer, 1, &region);
            image_barrier(cb, shadow_exp, VK_IMAGE_ASPECT_COLOR_BIT, copy, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          fs, read, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            park_shadow_dump_slot = static_cast<int>(frame);
            std::cout << "PARK_SHADOW dump rows";
            for (const auto& r : park_shadow.fit.row0) std::cout << ' ' << r[0] << ',' << r[1] << ',' << r[2] << ',' << r[3];
            for (const auto& r : {park_shadow.fit.row1, park_shadow.fit.row2}) std::cout << ' ' << r[0] << ',' << r[1] << ',' << r[2] << ',' << r[3];
            std::cout << '\n';
        } else
            image_barrier(cb, shadow_exp, VK_IMAGE_ASPECT_COLOR_BIT, out, colour_access, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          fs, read, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        record_shadow_atlas(cb, p.shadows.caster_view_projection.data(), p.shadows.enabled ? 3u : 0u, casters);
        image_barrier(cb, shadow_blurred, VK_IMAGE_ASPECT_COLOR_BIT, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, out, colour_access,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        for (std::uint32_t i = 0; i < 2; ++i) {
            const auto& weights = i ? p.shadows.weights_3 : p.shadows.weights_5;
            image_barrier(cb, shadow_tile_image, VK_IMAGE_ASPECT_COLOR_BIT, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, out, colour_access,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            const float horizontal[4]{1.f / atlas_w, 1.f / size, static_cast<float>(i) / 3.f, 0.f};
            shadow_post(cb, shadow_post_sets[0], shadow_tile_view, 0, i * 2, horizontal, weights);
            image_barrier(cb, shadow_tile_image, VK_IMAGE_ASPECT_COLOR_BIT, out, colour_access, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          fs, read, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            const float vertical[4]{1.f / size, 1.f / size, -static_cast<float>(i), 0.f};
            shadow_post(cb, shadow_post_sets[1], shadow_blurred_view, static_cast<std::int32_t>(i * shadow_tile), i * 2 + 1, vertical, weights);
        }
        const float convert[4]{1.f / atlas_w, 1.f / size, 0.f, 0.f};
        shadow_post(cb, shadow_post_sets[0], shadow_blurred_view, static_cast<std::int32_t>(2 * shadow_tile), 4, convert, {});
        image_barrier(cb, shadow_blurred, VK_IMAGE_ASPECT_COLOR_BIT, out, colour_access, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      fs, read, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    // The 1536 x 512 depth atlas (+28) with `count` cascade tiles (each cleared by the default clear 82A7BDE8: depth 1.0, stencil 0;
    // the far cascades' mode-1 clear to the depth of height S+240 is 1.0 too, S+240 being their near plane), then the HOST alias pass.
    template <class Draw> void record_shadow_atlas(VkCommandBuffer cb, const Mat4* tiles, std::uint32_t count, Draw&& draw) {
        constexpr VkImageAspectFlags depth_aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        const VkPipelineStageFlags2 ds_stages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        const VkAccessFlags2 ds_access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        const VkPipelineStageFlags2 fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        const VkPipelineStageFlags2 out = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        const VkAccessFlags2 colour_access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
        const VkAccessFlags2 read = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        image_barrier(cb, shadow_ds, depth_aspect, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, ds_stages, ds_access,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo ds{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ds.imageView = shadow_ds_view;
        ds.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        ds.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        ds.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ds.clearValue.depthStencil = {1.f, 0}; // 82A7BDE8 default clear: depth 1.0, stencil 0
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, {shadow_atlas_width, shadow_tile}};
        rendering.layerCount = 1;
        rendering.pDepthAttachment = &ds;
        rendering.pStencilAttachment = &ds;
        vkCmdBeginRendering(cb, &rendering);
        for (std::uint32_t i = 0; i < count; ++i) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_caster_pipeline);
            const VkViewport viewport{static_cast<float>(i * shadow_tile), 0.f, static_cast<float>(shadow_tile),
                                      static_cast<float>(shadow_tile), 0.f, 1.f};
            const VkRect2D scissor{{static_cast<std::int32_t>(i * shadow_tile), 0}, {shadow_tile, shadow_tile}};
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
            PushConstants push{};
            std::memcpy(push.view_projection, tiles[i].data(), sizeof push.view_projection);
            vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
            draw(cb, i);
        }
        vkCmdEndRendering(cb);
        image_barrier(cb, shadow_ds, depth_aspect, ds_stages, ds_access, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                      fs, read, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);

        // HOST alias pass: the D24S8 surface as the 8888 view the blur ucode reads.
        image_barrier(cb, shadow_raw, VK_IMAGE_ASPECT_COLOR_BIT, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, out, colour_access,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        {
            VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            attachment.imageView = shadow_raw_view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo alias{VK_STRUCTURE_TYPE_RENDERING_INFO};
            alias.renderArea = {{0, 0}, {shadow_atlas_width, shadow_tile}};
            alias.layerCount = 1;
            alias.colorAttachmentCount = 1;
            alias.pColorAttachments = &attachment;
            vkCmdBeginRendering(cb, &alias);
            const VkViewport viewport{0.f, 0.f, static_cast<float>(shadow_atlas_width), static_cast<float>(shadow_tile), 0.f, 1.f};
            const VkRect2D scissor{{0, 0}, {shadow_atlas_width, shadow_tile}};
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_alias_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_alias_layout, 0, 1, &shadow_alias_set, 0, nullptr);
            vkCmdDraw(cb, 3, 1, 0, 0);
            vkCmdEndRendering(cb);
        }
        image_barrier(cb, shadow_raw, VK_IMAGE_ASPECT_COLOR_BIT, out, colour_access, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      fs, read, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    // The park far set's fit for this frame (research/SHADOWS.md 9): 827FBDC8 / 827FC4D0 with S+0 = 1. The highest top scanned by
    // 827FC4D0 covers every renderable entity of the shadow view: here the far caster blocks, the casting props and the host's
    // characters (HOST: block / vertex AABBs for TU3's entity AABBs).
    void fit_park_shadow_frame(const ParkShadowParams& w) {
        if (park_shadow_dump_slot == static_cast<int>(frame)) { // this slot's fence has completed: the copy is in the buffer
            park_shadow_dump_slot = -1;
            void* mapped = nullptr;
            check(vkMapMemory(device, park_shadow_dump.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(park shadow dump)");
            const std::size_t texels = std::size_t{2 * shadow_tile} * shadow_tile;
            std::vector<std::uint8_t> rgba(texels * 4);
            for (std::size_t i = 0; i < texels; ++i) {
                std::uint16_t x = 0;
                std::memcpy(&x, static_cast<const std::uint8_t*>(mapped) + 4 * i, 2);
                const auto grey = static_cast<std::uint8_t>(std::clamp(1.f - x / 65535.f, 0.f, 1.f) * 255.f + 0.5f);
                rgba[4 * i] = rgba[4 * i + 1] = rgba[4 * i + 2] = grey;
                rgba[4 * i + 3] = 255;
            }
            vkUnmapMemory(device, park_shadow_dump.memory);
            write_png_rgba(park_shadow_dump_path, rgba, 2 * shadow_tile, shadow_tile);
            std::cout << "PARK_SHADOW dump " << park_shadow_dump_path << '\n';
        }
        park_shadow.park = w.park;
        park_shadow.draw = w.park && w.draw && map_set && (w.sun.x != 0.f || w.sun.y != 0.f || w.sun.z != 0.f);
        // S+224 / S+256..S+288: csm_park_edit + the world collection in a park world, else the S+0 != 1 values (cascade_shadowmap
        // authors no g_CSMExpBias: Attrib's null 0.0; 827FFFB0 82800D60.. stores (0.2, 0.2, 0.2, 1) into the three colours).
        const ParkShadowSettings open_world{.exp_bias = {0.f, 0.f, 0.f, 0.f}};
        const ParkShadowSettings& s = w.park ? w.settings : open_world;
        park_shadow.exp_bias = s.exp_bias;
        park_shadow.colours[0] = s.dynamic_colour;
        park_shadow.colours[1] = s.exponential_colour;
        park_shadow.colours[2] = s.self_colour;
        if (!park_shadow.draw) { park_shadow.fit = {}; return; }
        const float top = std::max({w.character_top, prop_top, park_shadow_top});
        park_shadow.fit = fit_park_shadows(w.settings, w.centre_mask, w.sun, w.camera_row2, w.camera_position, top);
        if (++park_shadow_fits == 120) {
            std::size_t triangles = 0, props = 0;
            for (const auto& r : park_shadow_runs) triangles += r.count / 3;
            for (const auto& r : prop_shadow_runs) props += r.count / 3;
            std::size_t alpha_tested = 0; // the runs drawn with the alpha-tested `shadow` pass (research/SHADOWS.md 10)
            for (const auto* runs : {&park_shadow_runs, &prop_shadow_runs}) for (const auto& r : *runs) if (!r.cull_back) alpha_tested += r.count / 3;
            std::cout << "PARK_SHADOW far set 2 x 512 (half extents " << w.settings.half_extent[0] << ", " << w.settings.half_extent[1]
                      << ") casters " << triangles << " merged park triangles (" << park_shadow_runs.size() << " draws) + " << props
                      << " dynamic prop / live park triangles (" << prop_shadow_runs.size() << " draws), " << alpha_tested
                      << " alpha-tested (" << (shadow_alpha_solid() ? "solid, SKATE3_SHADOW_ALPHA_SOLID" : "*_shadowPS, alpha >= 0.12")
                      << "), height " << park_shadow.fit.depth_near << ".." << park_shadow.fit.depth_far << " (top " << top << "), exp_bias "
                      << s.exp_bias[0] << ',' << s.exp_bias[1] << ',' << s.exp_bias[2] << " [RECOVERED 827FBDC8 / 827FC4D0 S+0 = 1]\n";
        }
    }

    // WorldShadowView 827FCC60 (fit, cull, depth range) for this frame (research/SHADOWS.md 8). The rows reach the receivers
    // through write_shadow_uniform; the visible blocks become the caster draw ranges of record_world_shadow_pass.
    void fit_world_shadow_frame(const WorldShadowParams& w) {
        if (world_shadow_dump_slot == static_cast<int>(frame)) { // this slot's fence has completed: the copy is in the buffer
            world_shadow_dump_slot = -1;
            void* mapped = nullptr;
            check(vkMapMemory(device, world_shadow_dump.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(world shadow dump)");
            std::vector<std::uint8_t> rgba(std::size_t{shadow_tile} * shadow_tile * 4);
            for (std::size_t i = 0; i < std::size_t{shadow_tile} * shadow_tile; ++i) {
                std::uint32_t raw = 0;
                std::memcpy(&raw, static_cast<const std::uint8_t*>(mapped) + 4 * i, 4);
                const float depth = shadow_ds_format == VK_FORMAT_D24_UNORM_S8_UINT ? static_cast<float>(raw & 0xffffffu) / 16777215.f
                                                                                   : std::bit_cast<float>(raw);
                const auto grey = static_cast<std::uint8_t>(std::clamp(1.f - depth, 0.f, 1.f) * 255.f + 0.5f);
                rgba[4 * i] = rgba[4 * i + 1] = rgba[4 * i + 2] = grey;
                rgba[4 * i + 3] = 255;
            }
            vkUnmapMemory(device, world_shadow_dump.memory);
            write_png_rgba(world_shadow_dump_path, rgba, shadow_tile, shadow_tile);
            std::cout << "WORLD_SHADOW dump " << world_shadow_dump_path << '\n';
        }
        world_shadow.pass = w.pass && map_set && (w.sun.x != 0.f || w.sun.y != 0.f || w.sun.z != 0.f);
        world_shadow.draw = false;
        world_shadow.rows = {};
        world_shadow.runs.clear();
        if (!world_shadow.pass) return;
        // ==== proxy world ==== only the drawn sets' blocks cast (the WorldPresentation entities of the registered collections)
        const std::vector<WorldShadowBlock>& casters = map_residency_on ? world_shadow_resident : world_shadow_blocks;
        const auto fit = fit_world_shadow(w.settings, w.sun, w.camera_row2, w.camera_position, casters);
        world_shadow.rows = fit.rows;
        world_shadow.caster = fit.caster_view_projection;
        for (const std::uint32_t i : fit.visible) {
            const auto& b = casters[i];
            if (!world_shadow.runs.empty() && world_shadow.runs.back().first + world_shadow.runs.back().count == b.first)
                world_shadow.runs.back().count += b.count;
            else world_shadow.runs.push_back({b.first, b.count, true});
        }
        world_shadow.draw = w.draw && !world_shadow.runs.empty() && map_vertices.count;
        if (++world_shadow_fits == 120) {
            std::size_t triangles = 0;
            for (const auto& r : world_shadow.runs) triangles += r.count / 3;
            std::cout << "WORLD_SHADOW 512x512 half_extent " << w.settings.half_extent << " blocks " << world_shadow_blocks.size()
                      << " visible " << fit.visible.size() << " (" << world_shadow.runs.size() << " draws, " << triangles
                      << " triangles) height " << fit.depth_near << ".." << fit.depth_far << (world_shadow.draw ? " drawn" : " cleared only")
                      << " [827FCC60 fit/cull, 827FD170 casters; HOST: 256-triangle caster blocks]\n";
        }
    }

    // 827F82F8 827F92CC..827F9470 (RECOVERED): viewport and scissor 0, 0, 512, 512 (z 0..1); the +36 target begun without its
    // own clear (827E8C48(rt, 0)); XBox2GraphicsMan::Clear in mode 0, i.e. the device's default clear 82A7BDE8 (depth 1.0,
    // stencil 0: the depth of world height S+240 computed just before goes to an argument that mode ignores); camera 10 = identity
    // view and this matrix; WorldShadowView vt+16 827FD170 while drawing; Resolve(depth). Recorded every frame so the image keeps
    // a valid layout; with the pass off it stays cleared (every shadowWorld tap lit).
    void record_world_shadow_pass(VkCommandBuffer cb) {
        static const bool reuse = [] { char* v = nullptr; std::size_t n = 0; const bool off = _dupenv_s(&v, &n, "SKATE3_WORLD_SHADOW_REUSE") == 0 && v && *v == '0'; std::free(v); return !off; }();
        const auto same_runs = [this] {
            const auto& a = world_shadow_kept.runs;
            const auto& b = world_shadow.runs;
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (a[i].first != b[i].first || a[i].count != b[i].count || a[i].cull_back != b[i].cull_back) return false;
            return true;
        };
        auto& kept = world_shadow_kept;
        if (world_shadow_recorded + world_shadow_reused == 1999)
            std::printf("WORLD_SHADOW reuse: %llu of the first 1999 passes kept the map (SKATE3_WORLD_SHADOW_REUSE=0 draws every one)\n",
                        static_cast<unsigned long long>(world_shadow_reused));
        if (reuse && world_shadow_dump_path.empty() && kept.valid && kept.draw == world_shadow.draw && kept.geometry == map_geometry_generation &&
            kept.pipeline == world_shadow_caster_pipeline && kept.image == world_shadow_ds &&
            (!world_shadow.draw || (std::memcmp(kept.caster.data(), world_shadow.caster.data(), sizeof(float) * 16) == 0 && same_runs()))) {
            ++world_shadow_reused; // the image holds these depths, in DEPTH_STENCIL_READ_ONLY_OPTIMAL since that pass
            return;
        }
        kept.valid = true;
        kept.draw = world_shadow.draw;
        kept.caster = world_shadow.caster;
        kept.runs = world_shadow.runs;
        kept.geometry = map_geometry_generation;
        kept.pipeline = world_shadow_caster_pipeline;
        kept.image = world_shadow_ds;
        ++world_shadow_recorded;
        constexpr VkImageAspectFlags depth_aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        const VkPipelineStageFlags2 ds_stages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        const VkAccessFlags2 ds_access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        const VkPipelineStageFlags2 fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        image_barrier(cb, world_shadow_ds, depth_aspect, fs, 0, VK_IMAGE_LAYOUT_UNDEFINED, ds_stages, ds_access,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo ds{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ds.imageView = world_shadow_ds_view;
        ds.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        ds.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        ds.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ds.clearValue.depthStencil = {1.f, 0};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, {shadow_tile, shadow_tile}};
        rendering.layerCount = 1;
        rendering.pDepthAttachment = &ds;
        rendering.pStencilAttachment = &ds;
        vkCmdBeginRendering(cb, &rendering);
        if (world_shadow.draw) {
            const VkViewport viewport{0.f, 0.f, static_cast<float>(shadow_tile), static_cast<float>(shadow_tile), 0.f, 1.f};
            const VkRect2D scissor{{0, 0}, {shadow_tile, shadow_tile}};
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, world_shadow_caster_pipeline);
            PushConstants push{};
            std::memcpy(push.view_projection, world_shadow.caster.data(), sizeof push.view_projection);
            vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
            const VkDeviceSize origin = 0;
            vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &origin);
            vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
            for (const CullRun& run : world_shadow.runs) vkCmdDrawIndexed(cb, run.count, 1, run.first, 0, 0);
        }
        vkCmdEndRendering(cb);
        if (world_shadow.draw && world_shadow_dump.buffer && ++world_shadow_drawn == world_shadow_dump_at) {
            const VkPipelineStageFlags2 copy = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
            image_barrier(cb, world_shadow_ds, depth_aspect, ds_stages, ds_access, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                          copy, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
            region.imageExtent = {shadow_tile, shadow_tile, 1};
            vkCmdCopyImageToBuffer(cb, world_shadow_ds, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, world_shadow_dump.buffer, 1, &region);
            image_barrier(cb, world_shadow_ds, depth_aspect, copy, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
            world_shadow_dump_slot = static_cast<int>(frame);
            std::cout << "WORLD_SHADOW dump rows";
            for (const auto& r : world_shadow.rows) std::cout << ' ' << r[0] << ',' << r[1] << ',' << r[2] << ',' << r[3];
            std::cout << '\n';
            return;
        }
        image_barrier(cb, world_shadow_ds, depth_aspect, ds_stages, ds_access, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                      fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }


    void create_bloom_pipeline(){
        VkDescriptorSetLayoutBinding bindings[3]={{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},{1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},{2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}};
        VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};set.bindingCount=3;set.pBindings=bindings;check(vkCreateDescriptorSetLayout(device,&set,nullptr,&bloom_set_layout),"bloom set layout");
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,18};VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pool.maxSets=6;pool.poolSizeCount=1;pool.pPoolSizes=&size;check(vkCreateDescriptorPool(device,&pool,nullptr,&bloom_pool),"bloom pool");
        const std::array<VkDescriptorSetLayout,6> layouts{bloom_set_layout,bloom_set_layout,bloom_set_layout,bloom_set_layout,bloom_set_layout,bloom_set_layout};
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};alloc.descriptorPool=bloom_pool;alloc.descriptorSetCount=6;alloc.pSetLayouts=layouts.data();check(vkAllocateDescriptorSets(device,&alloc,bloom_sets.data()),"bloom sets");
        const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,80};VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layout_info.setLayoutCount=1;layout_info.pSetLayouts=&bloom_set_layout;layout_info.pushConstantRangeCount=1;layout_info.pPushConstantRanges=&push;check(vkCreatePipelineLayout(device,&layout_info,nullptr,&bloom_layout),"bloom layout");
        bloom_pipeline=make_shadow_fullscreen(bloom_frag_spv,bloom_layout,render_format);
    }
    // composite = false (set 286, park worlds): stop at the bloom result bloom_images[0] (f_bloom_texture of postfx_visualfxPS) and
    // leave colour_image in SHADER_READ_ONLY_OPTIMAL for record_park_postfx; the fast uber (stage 5) is not run.
    void record_bloom(VkCommandBuffer cb,const FrameParams& p,bool composite=true){
        const auto fs=VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,colour=VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,transfer=VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        const auto aspect=VK_IMAGE_ASPECT_COLOR_BIT;
        image_barrier(cb,colour_image,aspect,colour,VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,fs,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        auto pass=[&](VkDescriptorSet source,VkImage target,VkImageView view,Extent extent,float stage,float multiply){
            image_barrier(cb,target,aspect,VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,colour,VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};attachment.imageView=view;attachment.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;attachment.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};info.renderArea={{0,0},{extent.width,extent.height}};info.layerCount=1;info.colorAttachmentCount=1;info.pColorAttachments=&attachment;vkCmdBeginRendering(cb,&info);
            const VkViewport viewport{0,0,float(extent.width),float(extent.height),0,1};const VkRect2D scissor{{0,0},{extent.width,extent.height}};vkCmdSetViewport(cb,0,1,&viewport);vkCmdSetScissor(cb,0,1,&scissor);
            float data[20]={float(extent.width),float(extent.height),stage,multiply,p.bloom.threshold,p.bloom.saturation,p.bloom.medium,p.bloom.fine};
            for(int r=0;r<3;++r)for(int k=0;k<4;++k){const float id=(r==k)?1.f:0.f;data[8+4*r+k]=id+(p.killed_it_rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(k)]-id)*p.killed_it_mix;}
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,bloom_pipeline);vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,bloom_layout,0,1,&source,0,nullptr);vkCmdPushConstants(cb,bloom_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof data,data);vkCmdDraw(cb,3,1,0,0);vkCmdEndRendering(cb);
            image_barrier(cb,target,aspect,colour,VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,fs,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        };
        pass(bloom_sets[0],bloom_images[0],bloom_views[0],bloom_sizes[0],0,1);
        pass(bloom_sets[1],bloom_images[2],bloom_views[2],bloom_sizes[2],1,1);
        if(p.meter){
            const VkDeviceSize bytes=VkDeviceSize{bloom_sizes[2].width}*bloom_sizes[2].height*4;
            if(meter[frame].size!=bytes){destroy(meter[frame]);meter[frame]=make_buffer(bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,VK_MEMORY_PROPERTY_HOST_CACHED_BIT);}
            image_barrier(cb,bloom_images[2],aspect,fs,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,transfer,VK_ACCESS_2_TRANSFER_READ_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy region{};region.imageSubresource={aspect,0,0,1};region.imageExtent={bloom_sizes[2].width,bloom_sizes[2].height,1};
            vkCmdCopyImageToBuffer(cb,bloom_images[2],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,meter[frame].buffer,1,&region);
            image_barrier(cb,bloom_images[2],aspect,transfer,VK_ACCESS_2_TRANSFER_READ_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,fs,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            metered[frame]=bloom_sizes[2];
        }
        pass(bloom_sets[1],bloom_images[1],bloom_views[1],bloom_sizes[1],2,1);
        pass(bloom_sets[2],bloom_images[3],bloom_views[3],bloom_sizes[3],2,p.bloom.medium);
        pass(bloom_sets[3],bloom_images[2],bloom_views[2],bloom_sizes[2],3,1);
        pass(bloom_sets[4],bloom_images[0],bloom_views[0],bloom_sizes[0],4,p.bloom.wide);
        if(!composite)return;
        pass(bloom_sets[5],blur_images[0],blur_views[0],render_size,5,float((p.bloom.colour_grade?1u:0u)|(p.bloom.enabled?2u:0u)|(p.killed_it_mix>0.f?4u:0u)));
        image_barrier(cb,blur_images[0],aspect,fs,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,transfer,VK_ACCESS_2_TRANSFER_READ_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        image_barrier(cb,colour_image,aspect,fs,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,transfer,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy copy{};copy.srcSubresource=copy.dstSubresource={aspect,0,0,1};copy.extent={render_size.width,render_size.height,1};vkCmdCopyImage(cb,blur_images[0],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,colour_image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        image_barrier(cb,colour_image,aspect,transfer,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,colour,VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }

    // ---- Post-effect set 286: park worlds (research/park_editor/remaining.md 6.2.4) ----
    // PostFX 0x827F4D28 sets 286 while RenderMan+0x34786 (the world's IsSkatePark) and clears 0x10 at 0x827F4FFC; 827F50B0 then runs
    // bloom 827EFD98 (4), effect 0x100 827F2688 (visualfx: scene + bloom + depth / stencil -> the offscreen target +0xEC), effect 8
    // 827EE4D8 (offscreen -> the half-size DOF target, then its two 9-tap passes), the edge pass 827F7928 (0x200, on the offscreen
    // target: Begin / f_source_texture / End all +0xEC) and ApplyUber 827F2DC8 (offscreen, DOF, stencil -> the frame). Elsewhere
    // (set 21) the fast uber of record_bloom runs.
    bool park_post_on(const FrameParams& p) const {
        return (p.park_items.skatepark || p.ice_postfx) && p.park_postfx.loaded && park_post_pipeline && park_post_mapped && park_post_images[0] &&
               (p.bloom.enabled || p.bloom.native_output) && p.map_view == MapView::lit;
    }
    void create_park_postfx() {
        // Depth resolve of a multisampled scene: MIN (reverse-Z: the farthest sample, so a pixel the character covers passes its
        // own depth test in the mark pass) where supported, else SAMPLE_ZERO (always supported). HOST.
        VkPhysicalDeviceDepthStencilResolveProperties resolve{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &resolve;
        vkGetPhysicalDeviceProperties2(physical, &properties);
        park_depth_resolve = (resolve.supportedDepthResolveModes & VK_RESOLVE_MODE_MIN_BIT) ? VK_RESOLVE_MODE_MIN_BIT : VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; // f_depth_texture: point (a D24S8 texture is not filtered)
        sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device, &sampler, nullptr, &park_point_sampler), "vkCreateSampler(park post)");
        VkDescriptorSetLayoutBinding bindings[5]{};
        for (std::uint32_t b = 0; b < 5; ++b)
            bindings[b] = {b, b == 4 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                           VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set_info.bindingCount = 5;
        set_info.pBindings = bindings;
        check(vkCreateDescriptorSetLayout(device, &set_info, nullptr, &park_post_set_layout), "vkCreateDescriptorSetLayout(park post)");
        const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * 5}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 5}};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.maxSets = 5;
        pool_info.poolSizeCount = 2;
        pool_info.pPoolSizes = sizes;
        check(vkCreateDescriptorPool(device, &pool_info, nullptr, &park_post_pool), "vkCreateDescriptorPool(park post)");
        std::array<VkDescriptorSetLayout, 5> layouts;
        layouts.fill(park_post_set_layout);
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = park_post_pool;
        allocate.descriptorSetCount = 5;
        allocate.pSetLayouts = layouts.data();
        check(vkAllocateDescriptorSets(device, &allocate, park_post_sets.data()), "vkAllocateDescriptorSets(park post)");
        const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &park_post_set_layout;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push;
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &park_post_layout), "vkCreatePipelineLayout(park post)");
        park_post_pipeline = make_shadow_fullscreen(park_postfx_frag_spv, park_post_layout, render_format);
        park_post_uniforms = make_buffer(park_postfx_uniform_stride * frames_in_flight, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkMapMemory(device, park_post_uniforms.memory, 0, VK_WHOLE_SIZE, 0, &park_post_mapped), "vkMapMemory(park post)");
        const VkDescriptorBufferInfo buffer{park_post_uniforms.buffer, 0, sizeof(ParkPostFxUniform)};
        for (VkDescriptorSet s : park_post_sets) {
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = s;
            write.dstBinding = 4;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            write.pBufferInfo = &buffer;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
    }
    void destroy_park_postfx() {
        if (park_post_mapped) vkUnmapMemory(device, park_post_uniforms.memory);
        park_post_mapped = nullptr;
        destroy(park_post_uniforms);
        if (park_post_pipeline) vkDestroyPipeline(device, park_post_pipeline, nullptr);
        if (park_post_layout) vkDestroyPipelineLayout(device, park_post_layout, nullptr);
        if (park_post_pool) vkDestroyDescriptorPool(device, park_post_pool, nullptr);
        if (park_post_set_layout) vkDestroyDescriptorSetLayout(device, park_post_set_layout, nullptr);
        if (park_point_sampler) vkDestroySampler(device, park_point_sampler, nullptr);
        park_post_pipeline = VK_NULL_HANDLE;
    }
    // The targets (render size W x H: TU3's 1152 x 640 scene and offscreen targets; W/2 x H/2 its DOF target, InitBuffers_Xbox360
    // 827EBEF0) and the per-stage descriptor sets. Every binding of every set is in a sampled layout whenever its stage draws.
    void ensure_park_post_targets(Extent want) {
        if (!park_post_set_layout) return;
        park_post_half = {std::max(1u, want.width / 2), std::max(1u, want.height / 2)};
        for (std::size_t i = 0; i < park_post_images.size(); ++i)
            make_image(i == 0 ? want : park_post_half, render_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, park_post_images[i], park_post_memory[i], park_post_views[i]);
        if (samples != VK_SAMPLE_COUNT_1_BIT)
            make_image(want, depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                       park_depth_image, park_depth_memory, park_depth_view);
        const VkImageView depth = samples != VK_SAMPLE_COUNT_1_BIT ? park_depth_view : depth_view;
        const VkImageView sources[5][2] = {{colour_view, bloom_views[0]},
                                           {park_post_views[0], park_post_views[0]},
                                           {park_post_views[1], park_post_views[1]},
                                           {park_post_views[2], park_post_views[2]},
                                           {park_post_views[0], park_post_views[1]}};
        for (std::size_t s = 0; s < park_post_sets.size(); ++s) {
            const VkDescriptorImageInfo infos[4] = {{blur_sampler, sources[s][0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                                     {blur_sampler, sources[s][1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                                     {park_point_sampler, depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
                                                     {blur_sampler, blur_views[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
            for (std::uint32_t b = 0; b < 4; ++b) {
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = park_post_sets[s];
                write.dstBinding = b;
                write.descriptorCount = 1;
                write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                write.pImageInfo = &infos[b];
                vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            }
        }
        park_prev_valid = false;
    }
    // The characters' stencil-255 mark (park_char_mark.frag): single-sampled into the mark target, depth test GREATER_OR_EQUAL
    // (reverse-Z LESSEQUAL, 8307DDAC) against the scene's (resolved) depth, no depth write, unculled.
    VkPipeline make_park_char_mark_pipeline(const VkVertexInputBindingDescription& binding,
                                            std::span<const VkVertexInputAttributeDescription> attributes, VkPipelineLayout pipeline_layout) {
        VkShaderModule v = module(map_vert_spv), f = module(park_char_mark_frag_spv);
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, v, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, f, "main", nullptr};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
        input.pVertexAttributeDescriptions = attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_FALSE;
        depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo colour{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        colour.attachmentCount = 1;
        colour.pAttachments = &blend;
        const VkDynamicState dynamic[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        const VkFormat attachment_format = render_format;
        rendering.pColorAttachmentFormats = &attachment_format;
        rendering.depthAttachmentFormat = depth_format;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &colour;
        info.pDynamicState = &dyn;
        info.layout = pipeline_layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        const VkResult r = vkCreateGraphicsPipelines(device, map_pipeline_cache, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device, v, nullptr);
        vkDestroyShaderModule(device, f, nullptr);
        check(r, "vkCreateGraphicsPipelines(park character mark)");
        return pipeline;
    }
    // Column-major 4 x 4 (Mat4's convention) in double: r = a * b, and the inverse (Gauss-Jordan, partial pivoting).
    static void park_multiply(const double* a, const double* b, double* r) {
        double t[16];
        for (int c = 0; c < 4; ++c)
            for (int row = 0; row < 4; ++row) {
                double s = 0.0;
                for (int k = 0; k < 4; ++k) s += a[k * 4 + row] * b[c * 4 + k];
                t[c * 4 + row] = s;
            }
        std::memcpy(r, t, sizeof t);
    }
    static bool park_invert(const double* m, double* out) {
        double a[4][8];
        for (int row = 0; row < 4; ++row)
            for (int c = 0; c < 4; ++c) { a[row][c] = m[c * 4 + row]; a[row][4 + c] = row == c ? 1.0 : 0.0; }
        for (int c = 0; c < 4; ++c) {
            int pivot = c;
            for (int row = c + 1; row < 4; ++row) if (std::abs(a[row][c]) > std::abs(a[pivot][c])) pivot = row;
            if (std::abs(a[pivot][c]) < 1e-300) return false;
            if (pivot != c) for (int k = 0; k < 8; ++k) std::swap(a[c][k], a[pivot][k]);
            const double inv = 1.0 / a[c][c];
            for (int k = 0; k < 8; ++k) a[c][k] *= inv;
            for (int row = 0; row < 4; ++row)
                if (row != c && a[row][c] != 0.0) {
                    const double f = a[row][c];
                    for (int k = 0; k < 8; ++k) a[row][k] -= f * a[c][k];
                }
        }
        for (int row = 0; row < 4; ++row)
            for (int c = 0; c < 4; ++c) out[c * 4 + row] = a[row][4 + c];
        return true;
    }
    // The frame's ParkPostFx uniform: the host's constants (FrameParams::park_postfx) plus
    // * f_DOFCameraInfoX / Y (SetParameters 827F3F30: splat(-(f n) / (f - n)), splat(f / (f - n))), here the depth encoding's (n, f);
    // * the blur matrices (SetParameters_MotionBlur 827F3418, R): Z maps the current frame's (u, v, depth, 1) (row vector) to the same
    //   world point's previous-frame uv, homogeneous: Z = E2 Pj^-1 C P^-1 Pj E1 with the camera matrices of this and the previous frame;
    //   M = Z - Z33 I; XXX = (M00, M01, -M03), YYY = (M10, M11, -M13), ZZZ = (M20, M21, -M23), WWW = (M30, M31, 0). HOST: Z is built from
    //   the port's own view_projection of this frame and of the host's previous-tick camera with this frame's projection
    //   (FrameParams::motion_previous_view_projection; else the previous drawn frame), the same mapping, its projection and pixel centres;
    // * f_sampleOffsets4x4_1 (InitWeights_DirBlur9Quadratic 827EB278, R): tap k = (t c / w, t s / h, q_k / sum q, t / w) with
    //   t = (k - 4) 0.2222222, q = 1 - t^2 + 0.05, c / s = cos / sin of the angle (|c| < 0.001 -> 0, |s| > 0.999 -> 1), w x h the
    //   DOF target; angle 0 for tap9dofMotionBlur, 1.5707964 for 0x699192F3 (827EE4D8).
    void write_park_post_uniform(const FrameParams& p) {
        ParkPostFxUniform u{};
        const ParkPostFxParams& pp = p.park_postfx;
        for (std::size_t i = 0; i < 17; ++i) std::memcpy(u.vfx[i], pp.visualfx[i].data(), sizeof u.vfx[i]);
        for (std::size_t i = 0; i < 6; ++i) std::memcpy(u.uber[i], pp.uber[i].data(), sizeof u.uber[i]);
        if (p.killed_it_mix > 0.f) // VisualFX_Animation 827F607C: both FxMatrix sets (near 7..9, far 10..12) lerp to the Killed It rows
            for (std::size_t set : {std::size_t{7}, std::size_t{10}})
                for (std::size_t r = 0; r < 3; ++r)
                    for (std::size_t k = 0; k < 4; ++k)
                        u.vfx[set + r][k] = pp.visualfx[set + r][k] + (p.killed_it_rows[r][k] - pp.visualfx[set + r][k]) * p.killed_it_mix;
        const double n = pp.near_plane, f = pp.far_plane, X = -(f * n) / (f - n), Y = f / (f - n);
        for (int k = 0; k < 4; ++k) { u.vfx[3][k] = static_cast<float>(X); u.vfx[4][k] = static_cast<float>(Y); }
        double vp[16], previous[16];
        for (int i = 0; i < 16; ++i) vp[i] = p.view_projection[static_cast<std::size_t>(i)];
        // The previous camera (827F3418 -> GetMatrixPrevious 827E1E30, R): the camera sim's previous tick at this frame's phase (the
        // host's FrameParams::motion_previous_view_projection). HOST fallback without one: the previous drawn frame.
        // The editor's GodHand camera (research/SHADOWS.md 10, R): the render-side hand-off 0x8288DF10 (Presentation::Update 0x8279E350,
        // once per render tick) passes it to CameraPresentation::SetICEMatrix 0x82530C68, which moves the previous call's matrix (+0xF60)
        // into +0xFA0 before storing the new one, and GetMatrixPrevious returns +0xFA0 while the shot-camera byte +0xF52 (set on the
        // editor's entry) is set: the previous drawn frame's camera, as this fallback. The entry also sets +0xF53, which makes the
        // first SetICEMatrix store the new matrix as its own previous: no blur on the frame the camera source changes (here: the host's
        // tick camera stops being drawn; HOST for the other host cameras).
        if (p.has_motion_previous)
            for (int i = 0; i < 16; ++i) previous[i] = p.motion_previous_view_projection[static_cast<std::size_t>(i)];
        else std::memcpy(previous, park_prev_valid && !park_prev_from_tick ? park_prev_view_projection.data() : vp, sizeof previous);
        park_prev_from_tick = p.has_motion_previous;
        std::copy(vp, vp + 16, park_prev_view_projection.begin());
        park_prev_valid = true;
        const double port_near = vp[14]; // perspective_reverse_z: clip.z = near (column 3, row 2 of P V)
        // A: (u, v, d, 1) -> (2u - 1, 2v - 1, port depth = near (d - Y) / X, 1); B: clip -> (uv w, z, w)
        double A[16]{}, B[16]{};
        A[0] = 2.0; A[12] = -1.0; A[5] = 2.0; A[13] = -1.0; A[10] = port_near / X; A[14] = -port_near * Y / X; A[15] = 1.0;
        B[0] = 0.5; B[12] = 0.5; B[5] = 0.5; B[13] = 0.5; B[10] = 1.0; B[15] = 1.0;
        double inverse[16], Q[16];
        if (port_near > 0.0 && park_invert(vp, inverse)) {
            park_multiply(inverse, A, Q);
            park_multiply(previous, Q, Q);
            park_multiply(B, Q, Q);
        } else {
            for (int i = 0; i < 16; ++i) Q[i] = i % 5 == 0 ? 1.0 : 0.0; // no usable camera: Z = I, M = 0 (no motion)
        }
        const auto Z = [&](int i, int j) { return Q[i * 4 + j]; }; // row-vector Z[i][j] = column-vector Q(row j, column i)
        const double z33 = Z(3, 3);
        const auto M = [&](int i, int j) { return Z(i, j) - (i == j ? z33 : 0.0); };
        const float xxx[4] = {float(M(0, 0)), float(M(0, 1)), float(-M(0, 3)), 0.f};
        const float yyy[4] = {float(M(1, 0)), float(M(1, 1)), float(-M(1, 3)), 0.f};
        const float zzz[4] = {float(M(2, 0)), float(M(2, 1)), float(-M(2, 3)), 0.f};
        const float www[4] = {float(M(3, 0)), float(M(3, 1)), 0.f, 0.f};
        std::memcpy(u.blur_xxx, xxx, sizeof xxx);
        std::memcpy(u.blur_yyy, yyy, sizeof yyy);
        std::memcpy(u.blur_www, www, sizeof www);
        std::memcpy(u.vfx[6], zzz, sizeof zzz);
        const auto taps = [&](float angle, float (*out)[4]) {
            float c = std::cos(angle), s = std::sin(angle);
            if (std::abs(c) < 0.00100000005f) c = 0.f;
            if (std::abs(s) > 0.999000013f) s = 1.f;
            const float iw = 1.f / static_cast<float>(park_post_half.width), ih = 1.f / static_cast<float>(park_post_half.height);
            float sum = 0.f;
            for (int k = 0; k < 9; ++k) {
                const float t = (static_cast<float>(k) - 4.f) * 0.222222224f;
                out[k][0] = t * c * iw;
                out[k][1] = t * s * ih;
                out[k][2] = (1.f - t * t) + 0.0500000007f;
                out[k][3] = t * iw;
                sum += out[k][2];
            }
            const float scale = 1.f / sum;
            for (int k = 0; k < 9; ++k) out[k][2] *= scale;
        };
        taps(0.f, u.taps_mb);
        taps(1.57079637f, u.taps_dof);
        const float adapter[4] = {float(X), float(Y), float(port_near), 0.f};
        std::memcpy(u.depth_adapter, adapter, sizeof adapter);
        const float texel[4] = {1.f / float(render_size.width), 1.f / float(render_size.height),
                                1.f / float(park_post_half.width), 1.f / float(park_post_half.height)};
        std::memcpy(u.texel, texel, sizeof texel);
        u.misc[0] = p.bloom.enabled ? 1.f : 0.f; // HOST: --no-bloom comparison
        std::memcpy(static_cast<char*>(park_post_mapped) + frame * park_postfx_uniform_stride, &u, sizeof u);
    }
    // Effect 0x100, effect 8, the edge pass (on the offscreen target) and the full uber, after record_bloom(composite = false);
    // colour_image (the scene, SHADER_READ_ONLY_OPTIMAL) receives the uber's result and ends in COLOR_ATTACHMENT_OPTIMAL.
    void record_park_postfx(VkCommandBuffer cb, const FrameParams& p, bool edge_pass) {
        const auto fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, colour = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        const auto aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        const std::uint32_t offset = static_cast<std::uint32_t>(frame * park_postfx_uniform_stride);
        const Extent full = render_size;
        auto begin = [&](VkImageView view, Extent extent, VkAttachmentLoadOp load) {
            VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            attachment.imageView = view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = load;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
            info.renderArea = {{0, 0}, {extent.width, extent.height}};
            info.layerCount = 1;
            info.colorAttachmentCount = 1;
            info.pColorAttachments = &attachment;
            vkCmdBeginRendering(cb, &info);
            const VkViewport viewport{0.f, 0.f, float(extent.width), float(extent.height), 0.f, 1.f};
            const VkRect2D scissor{{0, 0}, {extent.width, extent.height}};
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
        };
        auto pass = [&](int stage, VkImage target, VkImageView view, Extent extent, bool keep_attachment) {
            image_barrier(cb, target, aspect, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                          VK_IMAGE_LAYOUT_UNDEFINED, colour, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            begin(view, extent, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
            const float push[4] = {float(extent.width), float(extent.height), float(stage), 0.f};
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_post_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_post_layout, 0, 1, &park_post_sets[static_cast<std::size_t>(stage)], 1, &offset);
            vkCmdPushConstants(cb, park_post_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
            vkCmdDraw(cb, 3, 1, 0, 0);
            vkCmdEndRendering(cb);
            if (!keep_attachment)
                image_barrier(cb, target, aspect, colour, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        };
        write_park_post_uniform(p);
        pass(0, park_post_images[0], park_post_views[0], full, false);           // effect 0x100: visualfx -> offscreen
        pass(1, park_post_images[1], park_post_views[1], park_post_half, false); // effect 8: motion_blur_dof_downsample
        pass(2, park_post_images[2], park_post_views[2], park_post_half, false); // tap9dofMotionBlur (angle 0)
        pass(3, park_post_images[1], park_post_views[1], park_post_half, false); // 0x699192F3 (angle pi / 2)
        if (edge_pass) {
            // 0x200 (827F7928): postfx_edgedetectstencilPS on the offscreen target (park_edge.frag, additive = source + edge colour),
            // after effect 8, so the DOF target holds no edge colour (TU3's order).
            image_barrier(cb, park_post_images[0], aspect, fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          colour, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            begin(park_post_views[0], full, VK_ATTACHMENT_LOAD_OP_LOAD);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_edge_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, blur_layout, 0, 1, &blur_sets[1], 0, nullptr); // the mark
            // the same f_EdgeOffset / f_HighlightColour as the set-21 edge pass in draw_frame (HOST: scaled with the internal height)
            const float edge = std::max(1.f, std::round(p.park_items.edge_pixels * static_cast<float>(full.height) / 720.f));
            const auto& oc = p.park_items.outline_colour;
            const float edge_push[8] = {edge, edge, 0.f, 0.f, oc[0], oc[1], oc[2], oc[3]};
            vkCmdPushConstants(cb, blur_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof edge_push, edge_push);
            vkCmdDraw(cb, 3, 1, 0, 0);
            vkCmdEndRendering(cb);
            image_barrier(cb, park_post_images[0], aspect, colour, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        pass(4, colour_image, colour_view, full, true);                          // ApplyUber: postfx_uberPS -> the frame
    }
    void create_blur_pipeline() {
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device, &sampler, nullptr, &blur_sampler), "vkCreateSampler(FE blur)");
        const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set_info.bindingCount = 1;
        set_info.pBindings = &binding;
        check(vkCreateDescriptorSetLayout(device, &set_info, nullptr, &blur_set_layout), "vkCreateDescriptorSetLayout(FE blur)");
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.maxSets = 3;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &size;
        check(vkCreateDescriptorPool(device, &pool_info, nullptr, &blur_pool), "vkCreateDescriptorPool(FE blur)");
        const std::array<VkDescriptorSetLayout, 3> layouts{blur_set_layout, blur_set_layout, blur_set_layout};
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = blur_pool;
        allocate.descriptorSetCount = 3;
        allocate.pSetLayouts = layouts.data();
        std::array<VkDescriptorSet, 3> sets{};
        check(vkAllocateDescriptorSets(device, &allocate, sets.data()), "vkAllocateDescriptorSets(FE blur)");
        blur_sets = {sets[0], sets[1]};
        present_set = sets[2]; // the presentation upscale shares the layout
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float) * 24}; // blur.frag's BlurPush (+ the marker noise)
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &blur_set_layout;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &range;
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &blur_layout), "vkCreatePipelineLayout(FE blur)");
        blur_pipeline = make_fullscreen_pipeline(blur_frag_spv, render_format, "FE blur");
        park_edge_pipeline = make_fullscreen_pipeline(park_edge_frag_spv, render_format, "skate.Park edge", true);
        // The masked FE blur: the scene copy and the stencil-128 mark (ensure_render_targets writes the set).
        const VkDescriptorSetLayoutBinding masked[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                                        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo masked_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        masked_info.bindingCount = 2;
        masked_info.pBindings = masked;
        check(vkCreateDescriptorSetLayout(device, &masked_info, nullptr, &masked_blur_set_layout), "vkCreateDescriptorSetLayout(masked FE blur)");
        const VkDescriptorPoolSize masked_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
        VkDescriptorPoolCreateInfo masked_pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        masked_pool.maxSets = 1;
        masked_pool.poolSizeCount = 1;
        masked_pool.pPoolSizes = &masked_size;
        check(vkCreateDescriptorPool(device, &masked_pool, nullptr, &masked_blur_pool), "vkCreateDescriptorPool(masked FE blur)");
        VkDescriptorSetAllocateInfo masked_allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        masked_allocate.descriptorPool = masked_blur_pool;
        masked_allocate.descriptorSetCount = 1;
        masked_allocate.pSetLayouts = &masked_blur_set_layout;
        check(vkAllocateDescriptorSets(device, &masked_allocate, &masked_blur_set), "vkAllocateDescriptorSets(masked FE blur)");
        VkPipelineLayoutCreateInfo masked_layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        masked_layout_info.setLayoutCount = 1;
        masked_layout_info.pSetLayouts = &masked_blur_set_layout;
        masked_layout_info.pushConstantRangeCount = 1;
        masked_layout_info.pPushConstantRanges = &range;
        check(vkCreatePipelineLayout(device, &masked_layout_info, nullptr, &masked_blur_layout), "vkCreatePipelineLayout(masked FE blur)");
        masked_blur_pipeline = make_fullscreen_pipeline(blur_masked_frag_spv, render_format, "masked FE blur", false, masked_blur_layout);
        // The fisheye final pass (fisheye.frag): the scene copy and the vignette gradient, f_VignetteUVOffset / f_Fisheye_Warp / f_bTint.
        const VkDescriptorSetLayoutBinding fisheye[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                                         {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo fisheye_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        fisheye_info.bindingCount = 2;
        fisheye_info.pBindings = fisheye;
        check(vkCreateDescriptorSetLayout(device, &fisheye_info, nullptr, &fisheye_set_layout), "vkCreateDescriptorSetLayout(fisheye)");
        const VkDescriptorPoolSize fisheye_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
        VkDescriptorPoolCreateInfo fisheye_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        fisheye_pool_info.maxSets = 1;
        fisheye_pool_info.poolSizeCount = 1;
        fisheye_pool_info.pPoolSizes = &fisheye_size;
        check(vkCreateDescriptorPool(device, &fisheye_pool_info, nullptr, &fisheye_pool), "vkCreateDescriptorPool(fisheye)");
        VkDescriptorSetAllocateInfo fisheye_allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        fisheye_allocate.descriptorPool = fisheye_pool;
        fisheye_allocate.descriptorSetCount = 1;
        fisheye_allocate.pSetLayouts = &fisheye_set_layout;
        check(vkAllocateDescriptorSets(device, &fisheye_allocate, &fisheye_set), "vkAllocateDescriptorSets(fisheye)");
        const VkPushConstantRange fisheye_range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float) * 12};
        VkPipelineLayoutCreateInfo fisheye_layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        fisheye_layout_info.setLayoutCount = 1;
        fisheye_layout_info.pSetLayouts = &fisheye_set_layout;
        fisheye_layout_info.pushConstantRangeCount = 1;
        fisheye_layout_info.pPushConstantRanges = &fisheye_range;
        check(vkCreatePipelineLayout(device, &fisheye_layout_info, nullptr, &fisheye_layout), "vkCreatePipelineLayout(fisheye)");
        fisheye_pipeline = make_fullscreen_pipeline(fisheye_frag_spv, render_format, "fisheye", false, fisheye_layout);
    }

    // Full-screen triangle (blur.vert) running `fs` into one `format` attachment with
    // blur_layout and no blending: the FE blur passes and the presentation upscale.
    // additive: colour ONE + ONE, alpha kept (the skate.Park edge pass: source + edge colour).
    VkPipeline make_fullscreen_pipeline(std::span<const std::uint32_t> fs, VkFormat format, const char* what, bool additive = false,
                                        VkPipelineLayout pipeline_layout = VK_NULL_HANDLE) {
        const std::string name = std::string("(") + what + ')';
        auto module = [&](std::span<const std::uint32_t> code) {
            VkShaderModuleCreateInfo m{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            m.codeSize = code.size_bytes();
            m.pCode = code.data();
            VkShaderModule out;
            check(vkCreateShaderModule(device, &m, nullptr, &out), ("vkCreateShaderModule" + name).c_str());
            return out;
        };
        const VkShaderModule v = module(blur_vert_spv), f = module(fs);
        VkPipelineShaderStageCreateInfo stages[2]{};
        for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = v;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = f;
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (additive) {
            blend.blendEnable = VK_TRUE;
            blend.srcColorBlendFactor = blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo colour{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        colour.attachmentCount = 1;
        colour.pAttachments = &blend;
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &format;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pColorBlendState = &colour;
        info.pDynamicState = &dyn;
        info.layout = pipeline_layout ? pipeline_layout : blur_layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        const VkResult r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device, v, nullptr);
        vkDestroyShaderModule(device, f, nullptr);
        check(r, ("vkCreateGraphicsPipelines" + name).c_str());
        return pipeline;
    }

    // One retail blur pass: `source` (shader-read) into `target` (colour attachment).
    void blur_pass(VkCommandBuffer cb, VkDescriptorSet source, VkImageView target, VkExtent2D size,
                   float step_u, float step_v, const float tint[4], bool masked = false, const ScreenBlur* noise = nullptr) {
        VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = target;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, size};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(cb, &rendering);
        const VkViewport viewport{0.f, 0.f, static_cast<float>(size.width), static_cast<float>(size.height), 0.f, 1.f};
        const VkRect2D scissor{{0, 0}, size};
        vkCmdSetViewport(cb, 0, 1, &viewport);
        vkCmdSetScissor(cb, 0, 1, &scissor);
        const VkPipelineLayout pass_layout = masked ? masked_blur_layout : blur_layout;
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, masked ? masked_blur_pipeline : blur_pipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pass_layout, 0, 1, &source, 0, nullptr);
        float push[24] = {step_u, step_v, 0.f, 0.f, tint[0], tint[1], tint[2], tint[3]};
        if (noise && noise->noise && !masked) { // blur.frag noise_fade (z = on), noise_p1, noise_p2, noise_scroll
            push[8] = noise->noise_fade[0]; push[9] = noise->noise_fade[1]; push[10] = 1.f;
            for (int i = 0; i < 4; ++i) {
                push[12 + i] = noise->noise_p1[i]; push[16 + i] = noise->noise_p2[i]; push[20 + i] = noise->noise_scroll[i];
            }
        }
        // The masked layout keeps its 8-float range; blur_layout takes the full BlurPush.
        vkCmdPushConstants(cb, pass_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, masked ? sizeof(float) * 8 : sizeof push, push);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
    }


    void destroy_ui() {
        destroy_ui_pipelines();
        for (Texture& t : ui_textures) destroy_image(t.image, t.memory, t.view);
        ui_textures.clear();
    }
    // ==== loading frames ==== everything of the UI but its images: the pipelines, layouts, descriptor sets and samplers
    void destroy_ui_pipelines() {
        ui_descriptor_count = 0;
        for (VkPipeline* p : {&ribbon_blend, &ribbon_add, &particle_pipeline, &gizmo_pipeline, &overlay_pipeline, &bone_pipeline, &ribbon_mark_pipeline,
                              &ribbon_spline_pipelines[0][0],
                              &ribbon_spline_pipelines[0][1], &ribbon_spline_pipelines[1][0], &ribbon_spline_pipelines[1][1]}) {
            if (*p) vkDestroyPipeline(device, *p, nullptr);
            *p = VK_NULL_HANDLE;
        }
        if (ribbon_layout) vkDestroyPipelineLayout(device, ribbon_layout, nullptr);
        ribbon_layout = VK_NULL_HANDLE;
        if (ribbon_spline_layout) vkDestroyPipelineLayout(device, ribbon_spline_layout, nullptr);
        ribbon_spline_layout = VK_NULL_HANDLE;
        for (VkPipeline* p : {&ribbon_spline_vs_pipelines[0][0], &ribbon_spline_vs_pipelines[0][1], &ribbon_spline_vs_pipelines[1][0],
                              &ribbon_spline_vs_pipelines[1][1], &ribbon_spline_vs_mark_pipeline, &label_pipeline}) {
            if (*p) vkDestroyPipeline(device, *p, nullptr);
            *p = VK_NULL_HANDLE;
        }
        if (ribbon_spline_vs_layout) vkDestroyPipelineLayout(device, ribbon_spline_vs_layout, nullptr);
        ribbon_spline_vs_layout = VK_NULL_HANDLE;
        if (spline_block_pool) vkDestroyDescriptorPool(device, spline_block_pool, nullptr); // frees spline_block_sets
        spline_block_pool = VK_NULL_HANDLE;
        spline_block_sets.fill(VK_NULL_HANDLE);
        if (spline_block_set_layout) vkDestroyDescriptorSetLayout(device, spline_block_set_layout, nullptr);
        spline_block_set_layout = VK_NULL_HANDLE;
        if (ui_pipeline) vkDestroyPipeline(device, ui_pipeline, nullptr);
        if (ui_layout) vkDestroyPipelineLayout(device, ui_layout, nullptr);
        if (ui_pool) vkDestroyDescriptorPool(device, ui_pool, nullptr);
        if (ui_set_layout) vkDestroyDescriptorSetLayout(device, ui_set_layout, nullptr);
        ui_pipeline = VK_NULL_HANDLE;
        ui_layout = VK_NULL_HANDLE;
        ui_pool = VK_NULL_HANDLE;
        ui_set_layout = VK_NULL_HANDLE;
        ui_set = VK_NULL_HANDLE;
        for (VkSampler& sampler : ui_samplers) {
            if (sampler) vkDestroySampler(device, sampler, nullptr);
            sampler = VK_NULL_HANDLE;
        }
    }
    // Driver cache is optional and private. Only the joined map compiler uses it.
    // Validate the envelope and Vulkan device/driver UUID before giving data back
    // to the driver. Never make a cache read/write failure prevent loading.
    static std::uint64_t cache_hash(std::span<const char> data) {
        std::uint64_t h=14695981039346656037ull;
        for(unsigned char b:data){h^=b;h*=1099511628211ull;}return h;
    }
    static constexpr std::uint64_t map_cache_limit=512ull*1024*1024;
    std::filesystem::path map_cache_path() const {
        // Keep obsolete shader builds out of the current cache. A valid Vulkan
        // UUID alone does not stop unused older shader variants filling it.
        const auto hash_words=[](std::span<const std::uint32_t> words){return cache_hash(std::span<const char>(reinterpret_cast<const char*>(words.data()),words.size()*sizeof(std::uint32_t)));};
        // Keyed by every map shader variant: the world vertex / fragment pair and the character fragment shader (map.vert is the first key).
        std::uint64_t variants=14695981039346656037ull;
        for(const auto words:{std::span<const std::uint32_t>(map_world_vert_spv),map_world_frag(),map_character_frag()}){variants^=hash_words(words);variants*=1099511628211ull;}
        VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(physical,&props);
        // The enabled device features are part of the driver's pipeline key: a BC-enabled device (world textures) misses every entry a
        // device without it saved, and the driver did not add the new pipelines to the shared blob (2 s per load, 2026-11-10).
        return std::filesystem::path("local/cache")/("vulkan-map-"+std::to_string(hash_words(map_vert_spv))+"-"+std::to_string(variants)+"-"+std::to_string(props.vendorID)+"-"+std::to_string(props.deviceID)+"-"+std::to_string(props.driverVersion)+(bc_supported?"-bc":"")
                                                     +(map_fixed_slots?"-L"+std::to_string(map_fixed_slots)+"x"+std::to_string(map_fixed_cubes):std::string())+".cache");
    }
    void load_map_pipeline_cache() {
        if(map_pipeline_cache)return;
        std::vector<char> data;
        constexpr std::uint64_t magic=0x3148434143333353ull;
        try {
            skate3::io::ifstream file(map_cache_path(),std::ios::binary|std::ios::ate);
            const auto size=file?static_cast<std::streamoff>(file.tellg()):0;
            if(size>=static_cast<std::streamoff>(24+sizeof(VkPipelineCacheHeaderVersionOne))&&static_cast<std::uint64_t>(size-24)<=map_cache_limit) {
                std::array<std::uint64_t,3> envelope{};file.seekg(0);
                file.read(reinterpret_cast<char*>(envelope.data()),24);
                if(envelope[0]==magic&&envelope[1]==static_cast<std::uint64_t>(size-24)) {
                    data.resize(static_cast<std::size_t>(size-24));file.read(data.data(),static_cast<std::streamsize>(data.size()));
                    VkPipelineCacheHeaderVersionOne header{};std::memcpy(&header,data.data(),sizeof(header));
                    VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(physical,&props);
                    if(!file||cache_hash(data)!=envelope[2]||header.headerSize!=sizeof(header)||
                       header.headerVersion!=VK_PIPELINE_CACHE_HEADER_VERSION_ONE||header.vendorID!=props.vendorID||header.deviceID!=props.deviceID||
                       std::memcmp(header.pipelineCacheUUID,props.pipelineCacheUUID,VK_UUID_SIZE)!=0)data.clear();
                }
            }
        }catch(...){data.clear();}
        VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        info.initialDataSize=data.size();info.pInitialData=data.empty()?nullptr:data.data();
        auto result=vkCreatePipelineCache(device,&info,nullptr,&map_pipeline_cache);
        if(result!=VK_SUCCESS&&!data.empty()) {data.clear();info.initialDataSize=0;info.pInitialData=nullptr;result=vkCreatePipelineCache(device,&info,nullptr,&map_pipeline_cache);}
        if(result!=VK_SUCCESS)map_pipeline_cache=VK_NULL_HANDLE;
        std::cout<<"LOADING pipeline_cache bytes="<<data.size()<<" enabled="<<(map_pipeline_cache!=VK_NULL_HANDLE)<<'\n';
    }
    void save_map_pipeline_cache() {
        if(!map_pipeline_cache)return;
        try {
            std::size_t size=0;
            if(vkGetPipelineCacheData(device,map_pipeline_cache,&size,nullptr)!=VK_SUCCESS)return;
            if(size>map_cache_limit){std::cout<<"LOADING pipeline_cache not saved: bytes="<<size<<" limit="<<map_cache_limit<<'\n';return;}
            std::vector<char> data(size);
            if(vkGetPipelineCacheData(device,map_pipeline_cache,&size,data.data())!=VK_SUCCESS)return;
            data.resize(size);
            const std::array<std::uint64_t,3> envelope{0x3148434143333353ull,size,cache_hash(data)};
            {std::error_code dir_error;skate3::io::create_directories("local/cache",dir_error);if(dir_error)return;} // ==== dev setup ==== your machine's caches: local/cache
            const auto destination=map_cache_path();
            auto temp=destination;temp+="."+std::to_string(GetCurrentProcessId())+".tmp";
            {skate3::io::ofstream file(temp,std::ios::binary|std::ios::trunc);file.write(reinterpret_cast<const char*>(envelope.data()),24);file.write(data.data(),static_cast<std::streamsize>(size));file.close();if(!file)return;}
            if(!MoveFileExW(skate3::io::long_path(temp).c_str(),skate3::io::long_path(destination).c_str(),MOVEFILE_REPLACE_EXISTING)) {std::error_code ec;skate3::io::remove(temp,ec);}
            else std::cout<<"LOADING pipeline_cache saved bytes="<<size<<'\n';
        }catch(...){ /* Optional optimization; no gameplay dependency. */ }
    }

    void destroy_visual_map(const std::function<void()>& progress={},bool keep_pipelines=false,bool cache_textures=false) {
        if(!keep_pipelines){
        if (map_opaque_pipeline) vkDestroyPipeline(device, map_opaque_pipeline, nullptr);
        if (map_blend_pipeline) vkDestroyPipeline(device, map_blend_pipeline, nullptr);
        if (char_opaque_pipeline) vkDestroyPipeline(device, char_opaque_pipeline, nullptr);
        if (char_blend_pipeline) vkDestroyPipeline(device, char_blend_pipeline, nullptr);
        if (char_blend_depth_pipeline) vkDestroyPipeline(device, char_blend_depth_pipeline, nullptr);
        char_opaque_pipeline = char_blend_pipeline = char_blend_depth_pipeline = VK_NULL_HANDLE;
        if (hair_back_faces) vkDestroyPipeline(device, hair_back_faces, nullptr);
        if (hair_front_faces) vkDestroyPipeline(device, hair_front_faces, nullptr);
        if (park_foreground_pipeline) vkDestroyPipeline(device, park_foreground_pipeline, nullptr);
        if (park_mask_pipeline) vkDestroyPipeline(device, park_mask_pipeline, nullptr);
        if (park_char_mark_pipeline) vkDestroyPipeline(device, park_char_mark_pipeline, nullptr);
        park_char_mark_pipeline = VK_NULL_HANDLE;
        if (dmo_ghost_depth_pipeline) vkDestroyPipeline(device, dmo_ghost_depth_pipeline, nullptr); // ==== DMO ghost ====
        if (dmo_ghost_blend_pipeline) vkDestroyPipeline(device, dmo_ghost_blend_pipeline, nullptr);
        dmo_ghost_depth_pipeline = dmo_ghost_blend_pipeline = VK_NULL_HANDLE;
        forget_map_layout(map_layout);
        if (map_layout) vkDestroyPipelineLayout(device, map_layout, nullptr);
        if (map_set_layout) vkDestroyDescriptorSetLayout(device, map_set_layout, nullptr);
        map_opaque_pipeline = map_blend_pipeline = VK_NULL_HANDLE;
        hair_back_faces=hair_front_faces=VK_NULL_HANDLE;
        park_foreground_pipeline=park_mask_pipeline=VK_NULL_HANDLE;
        map_layout = VK_NULL_HANDLE;
        map_set_layout = VK_NULL_HANDLE;
        map_texture_capacity=map_cube_capacity=0;
        }
        if (map_pool) vkDestroyDescriptorPool(device, map_pool, nullptr);
        map_pool = VK_NULL_HANDLE;
        map_set = VK_NULL_HANDLE;
        map_sets.fill(VK_NULL_HANDLE);
        destroy_streamed_textures(); // callers waited for the device
        map_texture_bytes = 0;
        video_screen = 0;
        // Map descriptors/pipelines are detached above; the loader draws only its
        // separate UI atlas. Yield while retiring thousands of old allocations.
        auto last=std::chrono::steady_clock::now();
        for (Texture& t : textures) {
            if(cache_textures&&t.original_pixels&&t.allocation_bytes<=retained_texture_limit){
                while(!retained_textures.empty()&&retained_texture_bytes+t.allocation_bytes>retained_texture_limit){
                    auto old=retained_textures.begin();retained_texture_bytes-=old->second.allocation_bytes;
                    destroy_map_image(old->second);retained_textures.erase(old);
                }
                const auto& pixels=*t.original_pixels;
                retained_texture_bytes+=t.allocation_bytes;
                retained_textures.emplace(TextureCacheKey{pixels.name,pixels.width,pixels.height},std::move(t));t={};
            }else destroy_map_image(t);
            if(progress&&std::chrono::steady_clock::now()-last>=std::chrono::milliseconds(8)) {
                progress();last=std::chrono::steady_clock::now();
            }
        }
        textures.clear();
        for (Texture& t : cube_textures) destroy_image(t.image, t.memory, t.view);
        cube_textures.clear();
        for (VkSampler& s : samplers) {
            if (s) vkDestroySampler(device, s, nullptr);
            s = VK_NULL_HANDLE;
        }
        blend_triangles.clear();
        for (Buffer& b : sorted_blend) destroy(b);
        for (Buffer& b : map_indirect) destroy(b);
        map_indirect_mapped = {};
        map_opaque_clusters.clear(); map_blend_clusters.clear(); map_opaque_groups.clear(); map_blend_groups.clear();
        map_curtains.clear(); anti_frustums.clear();
        map_residency = {}; residency_frame = {}; map_residency_on = false; world_shadow_resident.clear();
        actor_instance_runs.clear(); actor_excluded_scene.clear(); for (auto& t : actor_excluded_tile) t.clear();
        map_opaque_visible = {}; map_blend_visible = {};
        map_blend_drawn = 0; map_blend_behind = 0; map_islands = false;
        destroy(map_vertices);
        ++map_geometry_generation; world_shadow_kept.valid = false; // ==== performance ==== the world shadow map's geometry
        destroy(prop_vertices); destroy(prop_indices);
        release_pending_uploads();
        for (auto& b : board_vertices) destroy(b);
        board_stale.fill(true);
        model_vertex_first = model_vertex_count = 0;
        destroy(map_indices);
        destroy(map_materials);
        map_opaque_indices = map_blend_indices = map_total_opaque_indices = 0;
        actor_opaque_first = actor_opaque_indices = actor_blend_first = actor_blend_indices = actor_blend_depth_indices = 0;
        actor_opaque_casters = actor_blend_casters = 0;
        board_opaque_first = board_opaque_indices = board_blend_first = board_blend_indices = 0;
        map_opaque_runs.clear(); actor_opaque_runs.clear(); board_opaque_runs.clear();
        world_shadow_blocks.clear(); world_shadow_fits = 0;
        park_shadow_runs.clear(); park_shadow_top = -INFINITY; park_shadow_fits = 0;
        // ==== bug-scan ==== the dynamic-prop bookkeeping goes with its buffers (the far-shadow depth range read the old
        // map's highest prop until the next upload_dynamic_props)
        prop_shadow_runs.clear(); prop_top = -INFINITY; prop_caster_indices = 0; prop_ranges = {};
    }

    static std::uint32_t mip_count(std::uint32_t w, std::uint32_t h) {
        std::uint32_t levels = 1;
        while ((w | h) > 1) w = std::max(1u, w / 2), h = std::max(1u, h / 2), ++levels;
        return levels;
    }

    // ---- original world textures (assets::GpuTexture: the game's stored format and mips, world_texture_stream.hpp)
    static VkFormat vk_format_of(assets::GpuTextureFormat f) {
        switch (f) {
        case assets::GpuTextureFormat::bc1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK; // DXT1's 3-colour mode is transparent black (D3D9)
        case assets::GpuTextureFormat::bc2: return VK_FORMAT_BC2_UNORM_BLOCK;
        case assets::GpuTextureFormat::bc3: return VK_FORMAT_BC3_UNORM_BLOCK;
        case assets::GpuTextureFormat::bc5: return VK_FORMAT_BC5_UNORM_BLOCK;
        case assets::GpuTextureFormat::b5g6r5: return VK_FORMAT_R5G6B5_UNORM_PACK16;
        case assets::GpuTextureFormat::b8g8r8a8: return VK_FORMAT_B8G8R8A8_UNORM;
        case assets::GpuTextureFormat::r8: return VK_FORMAT_R8_UNORM;
        }
        return VK_FORMAT_UNDEFINED;
    }
    bool format_usable(VkFormat f) {
        if (const auto it = format_usable_cache.find(f); it != format_usable_cache.end()) return it->second;
        const bool bc = f == VK_FORMAT_BC1_RGBA_UNORM_BLOCK || f == VK_FORMAT_BC2_UNORM_BLOCK || f == VK_FORMAT_BC3_UNORM_BLOCK || f == VK_FORMAT_BC5_UNORM_BLOCK;
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(physical, f, &props);
        const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        const bool ok = (!bc || bc_supported) && (props.optimalTilingFeatures & need) == need;
        format_usable_cache.emplace(f, ok);
        return ok;
    }
    // The bytes and copy regions of one original texture: its own blocks when the device samples the format, else every stored
    // level decoded to RGBA8 on the CPU (same mips, more memory). `regions` offsets are relative to the texture's staging start.
    struct OriginalUpload {
        VkFormat format = VK_FORMAT_UNDEFINED;
        std::uint32_t width = 0, height = 0, levels = 0, layers = 1;
        bool r8 = false;
        const std::uint8_t* bytes = nullptr;
        VkDeviceSize size = 0;
        std::vector<std::uint8_t> decoded; // fallback storage
        std::vector<VkBufferImageCopy> regions;
    };
    OriginalUpload prepare_original(const assets::GpuTexture& g) {
        OriginalUpload u;
        u.width = g.width;
        u.height = g.height;
        u.levels = static_cast<std::uint32_t>(g.levels.size());
        u.layers = g.faces;
        u.format = vk_format_of(g.format);
        if (format_usable(u.format)) {
            u.r8 = g.format == assets::GpuTextureFormat::r8;
            u.bytes = g.data.data();
            u.size = g.data.size();
            for (std::uint32_t l = 0; l < u.levels; ++l) {
                VkBufferImageCopy r{};
                r.bufferOffset = g.levels[l].offset;
                r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, u.layers};
                r.imageExtent = {g.levels[l].width, g.levels[l].height, 1};
                u.regions.push_back(r);
            }
            return u;
        }
        u.format = VK_FORMAT_R8G8B8A8_UNORM;
        for (std::uint32_t l = 0; l < u.levels; ++l) {
            VkBufferImageCopy r{};
            r.bufferOffset = u.decoded.size();
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, u.layers};
            r.imageExtent = {g.levels[l].width, g.levels[l].height, 1};
            for (std::uint32_t f = 0; f < g.faces; ++f) {
                const auto rgba = assets::decode_texture_level(g, l, f);
                u.decoded.insert(u.decoded.end(), rgba.begin(), rgba.end());
            }
            u.regions.push_back(r);
            u.decoded.resize((u.decoded.size() + 15) & ~std::size_t{15}, 0);
        }
        u.bytes = u.decoded.data();
        u.size = u.decoded.size();
        return u;
    }
    VkImageCreateInfo original_image_info(const OriginalUpload& u, bool cube) const {
        VkImageCreateInfo d{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        d.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u;
        d.imageType = VK_IMAGE_TYPE_2D;
        d.format = u.format;
        d.extent = {u.width, u.height, 1};
        d.mipLevels = u.levels;
        d.arrayLayers = u.layers;
        d.samples = VK_SAMPLE_COUNT_1_BIT;
        d.tiling = VK_IMAGE_TILING_OPTIMAL;
        d.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        return d;
    }
    void create_original_view(Texture& t, const OriginalUpload& u, bool cube) {
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = t.image;
        v.viewType = cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
        v.format = u.format;
        // k_8: the converter replicated the byte into RGBA (park_models decode_unit); the view does the same
        if (u.r8) v.components = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};
        v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, u.levels, 0, u.layers};
        check(vkCreateImageView(device, &v, nullptr, &t.view), "vkCreateImageView(original texture)");
    }
    // Records the copies of `u` (staged at `staging_offset`) and the transition to shader reads.
    void record_original_copy(VkCommandBuffer cb, VkBuffer staging, VkDeviceSize staging_offset, VkImage image, const OriginalUpload& u) {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, u.levels, 0, u.layers};
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cb, &dep);
        std::vector<VkBufferImageCopy> regions = u.regions;
        for (auto& r : regions) r.bufferOffset += staging_offset;
        vkCmdCopyBufferToImage(cb, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
        b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier2(cb, &dep);
    }
    static bool same_original(const assets::GpuTexture* a, const assets::GpuTexture* b) {
        if (a == b) return true;
        if (!a || !b) return false;
        return a->format == b->format && a->width == b->width && a->height == b->height && a->faces == b->faces &&
               a->levels.size() == b->levels.size() && a->data == b->data;
    }

    // Uploads mip-0 RGBA8 images in staging batches and builds box-filtered mips with linear blits (the converted package keeps
    // no mips), or, for entries with an `original` (the game's texture: stored format and mip chain), uploads those levels as they
    // are. With `cube`, each RGBA source is a vertical strip of six faces uploaded unchanged as the six layers of a cube-compatible
    // image (each layer gets its own mip chain, so filtering never crosses face boundaries); a cube `original` holds its six faces.
    std::uint64_t upload_textures(std::span<const assets::SkateTexture> source, bool cube = false, bool ui = false,
                                  std::vector<Texture>* custom_target = nullptr, const std::function<void()>& progress = {}, std::span<const std::uint32_t> selection = {}) {
        struct Pending { std::uint32_t slot, width, height, levels; VkDeviceSize offset; std::shared_ptr<OriginalUpload> original; };
        const VkDeviceSize batch_limit = progress ? 16ull << 20 : 256ull << 20;
        std::uint64_t gpu_bytes = 0;
        std::size_t reused_images=0, originals=0, original_fallbacks=0;
        auto cache_progress=std::chrono::steady_clock::now();
        const bool cacheable=!cube&&!ui&&!custom_target;
        const bool pooled=cacheable; // the map's own textures: freed only by destroy_map_image
        std::array<std::uint8_t, 24> white;
        white.fill(255);
        auto& target = custom_target ? *custom_target : cube ? cube_textures : (ui ? ui_textures : textures);
        const std::uint32_t layers = cube ? 6u : 1u;
        const std::size_t source_count=selection.empty()?source.size():selection.size();
        const auto texture=[&](std::size_t index)->const assets::SkateTexture&{return source[selection.empty()?index:selection[index]-1];};
        // the original is used when it has this pass's shape (2D: one face, cube pass: six)
        const auto original_of=[&](const assets::SkateTexture& t)->const assets::GpuTexture*{
            return !ui&&t.original&&t.original->faces==layers?t.original.get():nullptr;
        };
        // White in this pass: no size, or only an original of the other shape (the native district's cube maps have no RGBA strip:
        // their 2D slot is never sampled, the cube pass uploads them).
        const auto stand_in=[&](const assets::SkateTexture& t){return t.width==0||(t.rgba.empty()&&t.original&&t.original->faces!=layers);};
        target.resize(source_count + 1);

        std::size_t next = 0; // index into [white, source...]
        const std::size_t total = source_count + 1;
        while (next < total) {
            std::vector<Pending> batch;
            VkDeviceSize bytes = 0;
            const std::size_t first = next;
            for (; next < total; ++next) {
                const bool is_white = next == 0 || stand_in(texture(next - 1));
                const assets::GpuTexture* gpu = is_white ? nullptr : original_of(texture(next - 1));
                if(cacheable&&!is_white){
                    const auto& src=texture(next-1);
                    const auto range=retained_textures.equal_range(TextureCacheKey{src.name,src.width,src.height});
                    auto found=range.first;
                    for(;found!=range.second;++found){
                        const auto& kept=*found->second.original_pixels;
                        if(gpu?same_original(kept.original.get(),gpu):(!kept.original&&kept.rgba==src.rgba))break;
                    }
                    if(found!=range.second){
                        retained_texture_bytes-=found->second.allocation_bytes;
                        gpu_bytes+=found->second.allocation_bytes;
                        target[next]=std::move(found->second);retained_textures.erase(found);++reused_images;
                        if(progress&&next%32==0&&std::chrono::steady_clock::now()-cache_progress>=std::chrono::milliseconds(8)){
                            progress();cache_progress=std::chrono::steady_clock::now();
                        }
                        continue;
                    }
                }
                std::shared_ptr<OriginalUpload> original;
                if (gpu) original = std::make_shared<OriginalUpload>(prepare_original(*gpu));
                const std::uint32_t w = is_white ? 1 : texture(next - 1).width, h = is_white ? 1 : texture(next - 1).height / layers;
                const VkDeviceSize size = original ? original->size : VkDeviceSize{w} * h * layers * 4;
                if (!batch.empty() && bytes + size > batch_limit) break;
                batch.push_back({static_cast<std::uint32_t>(next), w, h, original ? original->levels : mip_count(w, h), bytes, original});
                bytes += (size + 15) & ~VkDeviceSize{15};
            }
            (void)first;
            if(batch.empty())continue;
            Buffer staging = make_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            void* mapped = nullptr;
            check(vkMapMemory(device, staging.memory, 0, bytes, 0, &mapped), "vkMapMemory(texture staging)");
            for (const Pending& p : batch) {
                const bool is_white = p.slot == 0 || stand_in(texture(p.slot - 1));
                Texture& t = target[p.slot];
                if (p.original) {
                    const OriginalUpload& u = *p.original;
                    std::memcpy(static_cast<std::uint8_t*>(mapped) + p.offset, u.bytes, static_cast<std::size_t>(u.size));
                    ++originals;
                    if (!u.decoded.empty()) ++original_fallbacks;
                    const VkImageCreateInfo d = original_image_info(u, cube);
                    check(vkCreateImage(device, &d, nullptr, &t.image), "vkCreateImage(original texture)");
                    VkMemoryRequirements req;
                    vkGetImageMemoryRequirements(device, t.image, &req);
                    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                    alloc.allocationSize = req.size;
                    alloc.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
                    if (pooled) pool_allocate(map_texture_pool, req, t);
                    else check(vkAllocateMemory(device, &alloc, nullptr, &t.memory), "vkAllocateMemory(original texture)");
                    check(vkBindImageMemory(device, t.image, t.memory, t.pool_offset), "vkBindImageMemory(original texture)");
                    gpu_bytes += req.size;
                    t.allocation_bytes = req.size;
                    create_original_view(t, u, cube);
                    if(cacheable)t.original_pixels=std::make_shared<const assets::SkateTexture>(texture(p.slot-1));
                    continue;
                }
                const std::uint8_t* src = is_white ? white.data() : texture(p.slot - 1).rgba.data();
                const std::size_t texel_bytes = std::size_t{p.width} * p.height * layers * 4;
                if (!is_white && texture(p.slot - 1).rgba.size() != texel_bytes)
                    throw std::runtime_error("Vulkan: texture '" + texture(p.slot - 1).name + "' has no decoded pixels");
                std::memcpy(static_cast<std::uint8_t*>(mapped) + p.offset, src, texel_bytes);
                VkImageCreateInfo d{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
                d.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u;
                d.imageType = VK_IMAGE_TYPE_2D;
                d.format = VK_FORMAT_R8G8B8A8_UNORM; // stored values sampled as-is (see map.frag)
                d.extent = {p.width, p.height, 1};
                d.mipLevels = p.levels;
                d.arrayLayers = layers;
                d.samples = VK_SAMPLE_COUNT_1_BIT;
                d.tiling = VK_IMAGE_TILING_OPTIMAL;
                d.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
                check(vkCreateImage(device, &d, nullptr, &t.image), "vkCreateImage(texture)");
                VkMemoryRequirements req;
                vkGetImageMemoryRequirements(device, t.image, &req);
                VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                alloc.allocationSize = req.size;
                alloc.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
                if (pooled) pool_allocate(map_texture_pool, req, t);
                else check(vkAllocateMemory(device, &alloc, nullptr, &t.memory), "vkAllocateMemory(texture)");
                check(vkBindImageMemory(device, t.image, t.memory, t.pool_offset), "vkBindImageMemory(texture)");
                gpu_bytes += req.size;
                t.allocation_bytes=req.size;
                VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                v.image = t.image;
                v.viewType = cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
                v.format = d.format;
                v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, p.levels, 0, layers};
                check(vkCreateImageView(device, &v, nullptr, &t.view), "vkCreateImageView(texture)");
                if(cacheable&&!is_white)t.original_pixels=std::make_shared<const assets::SkateTexture>(texture(p.slot-1));
            }
            vkUnmapMemory(device, staging.memory);

            one_time_submit([&](VkCommandBuffer cb) {
                for (const Pending& p : batch) {
                    const VkImage image = target[p.slot].image;
                    if (p.original) { record_original_copy(cb, staging.buffer, p.offset, image, *p.original); continue; }
                    auto barrier = [&](std::uint32_t level, std::uint32_t count, VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                                       VkImageLayout ol, VkPipelineStageFlags2 ds, VkAccessFlags2 da, VkImageLayout nl) {
                        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                        b.srcStageMask = ss, b.srcAccessMask = sa, b.dstStageMask = ds, b.dstAccessMask = da;
                        b.oldLayout = ol, b.newLayout = nl;
                        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        b.image = image;
                        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, count, 0, layers};
                        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                        dep.imageMemoryBarrierCount = 1;
                        dep.pImageMemoryBarriers = &b;
                        vkCmdPipelineBarrier2(cb, &dep);
                    };
                    const auto T = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
                    barrier(0, p.levels, VK_PIPELINE_STAGE_2_NONE, 0, VK_IMAGE_LAYOUT_UNDEFINED, T,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                    VkBufferImageCopy region{};
                    region.bufferOffset = p.offset;
                    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
                    region.imageExtent = {p.width, p.height, 1};
                    vkCmdCopyBufferToImage(cb, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                    std::int32_t w = static_cast<std::int32_t>(p.width), h = static_cast<std::int32_t>(p.height);
                    for (std::uint32_t level = 1; level < p.levels; ++level) {
                        barrier(level - 1, 1, T, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, T,
                                VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                        VkImageBlit blit{};
                        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, layers};
                        blit.srcOffsets[1] = {w, h, 1};
                        w = std::max(1, w / 2), h = std::max(1, h / 2);
                        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, layers};
                        blit.dstOffsets[1] = {w, h, 1};
                        vkCmdBlitImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
                    }
                    barrier(p.levels - 1, 1, T, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, T,
                            VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                    barrier(0, p.levels, T, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
            });
            destroy(staging);
            if(progress)progress();
        }
        if(cacheable)std::cout<<"LOADING texture_cache reused="<<reused_images<<" total="<<source_count<<" retained_mb="<<(retained_texture_bytes>>20)<<'\n';
        if(originals)std::cout<<"LOADING original_textures "<<(cube?"cube":"2d")<<"="<<originals<<" cpu_decoded="<<original_fallbacks<<" bc="<<(bc_supported?1:0)<<'\n';
        return gpu_bytes;
    }

    // ---- world texture streaming: images sub-allocated from big device-local blocks (no vkAllocateMemory per streamed texture)
    bool pool_allocate(const VkMemoryRequirements& req, Texture& t) { return pool_allocate(stream_pool, req, t); }
    bool pool_allocate(std::vector<PoolBlock>& pool, const VkMemoryRequirements& req, Texture& t) {
        const std::uint32_t type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        const auto take = [&](std::int32_t b) {
            auto& block = pool[static_cast<std::size_t>(b)];
            for (auto it = block.free.begin(); it != block.free.end(); ++it) {
                const VkDeviceSize start = (it->first + req.alignment - 1) / req.alignment * req.alignment;
                if (start + req.size > it->first + it->second) continue;
                const VkDeviceSize off = it->first, len = it->second;
                block.free.erase(it);
                if (start > off) block.free.emplace(off, start - off);
                if (off + len > start + req.size) block.free.emplace(start + req.size, off + len - (start + req.size));
                t.memory = block.memory, t.pool_block = b, t.pool_offset = start, t.pool_size = req.size;
                return true;
            }
            return false;
        };
        for (std::size_t b = 0; b < pool.size(); ++b)
            if (pool[b].type == type && pool[b].memory && take(static_cast<std::int32_t>(b))) return true;
        PoolBlock block;
        block.size = std::max<VkDeviceSize>(64ull << 20, (req.size + 0xFFFF) & ~VkDeviceSize{0xFFFF});
        block.type = type;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = block.size;
        alloc.memoryTypeIndex = type;
        check(vkAllocateMemory(device, &alloc, nullptr, &block.memory), "vkAllocateMemory(stream pool)");
        block.free.emplace(0, block.size);
        pool.push_back(std::move(block));
        std::cout << (&pool == &map_texture_pool ? "MAP_TEX" : "STREAM_TEX") << " pool block " << pool.size() << " mb=" << (pool.back().size >> 20) << '\n';
        return take(static_cast<std::int32_t>(pool.size() - 1));
    }
    void destroy_stream_image(Texture& t) {
        if (t.view) vkDestroyImageView(device, t.view, nullptr);
        if (t.image) vkDestroyImage(device, t.image, nullptr);
        if (t.pool_block >= 0) {
            pool_release(stream_pool, t);
            stream_bytes -= t.pool_size;
        } else if (t.memory) vkFreeMemory(device, t.memory, nullptr);
        t = {};
    }
    void pool_release(std::vector<PoolBlock>& pool, const Texture& t) {
        auto& block = pool[static_cast<std::size_t>(t.pool_block)];
        auto& f = block.free;
        auto it = f.emplace(t.pool_offset, t.pool_size).first;
        if (it != f.begin()) { auto prev = std::prev(it); if (prev->first + prev->second == it->first) { prev->second += it->second; f.erase(it); it = prev; } }
        if (auto nx = std::next(it); nx != f.end() && it->first + it->second == nx->first) { it->second += nx->second; f.erase(nx); }
        if (&pool == &map_texture_pool && f.size() == 1 && f.begin()->first == 0 && f.begin()->second == block.size) { // emptied: back to the driver
            vkFreeMemory(device, block.memory, nullptr);
            block.memory = VK_NULL_HANDLE;
            f.clear();
        }
    }
    // A map texture (textures / retained_textures): its memory may be a map_texture_pool range. The device is idle.
    void destroy_map_image(Texture& t) {
        if (t.pool_block < 0) { destroy_image(t.image, t.memory, t.view); return; }
        if (t.view) vkDestroyImageView(device, t.view, nullptr);
        if (t.image) vkDestroyImage(device, t.image, nullptr);
        pool_release(map_texture_pool, t);
        t.view = VK_NULL_HANDLE, t.image = VK_NULL_HANDLE, t.memory = VK_NULL_HANDLE, t.pool_block = -1;
    }
    // Creates the image of one queued stream texture and stages it at `staging` + `used`, recording the copy into `cb`.
    void stage_stream_texture(std::uint32_t id, VkCommandBuffer cb, Buffer& staging, void* mapped, VkDeviceSize& used, const OriginalUpload& u) {
        StreamSlot& s = stream_slots[id];
        Texture t;
        const bool cube = stream_cube_of.count(id) != 0;
        const VkImageCreateInfo d = original_image_info(u, cube);
        check(vkCreateImage(device, &d, nullptr, &t.image), "vkCreateImage(stream texture)");
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, t.image, &req);
        pool_allocate(req, t);
        check(vkBindImageMemory(device, t.image, t.memory, t.pool_offset), "vkBindImageMemory(stream texture)");
        stream_bytes += t.pool_size;
        create_original_view(t, u, cube);
        std::memcpy(static_cast<std::uint8_t*>(mapped) + used, u.bytes, static_cast<std::size_t>(u.size));
        record_original_copy(cb, staging.buffer, used, t.image, u);
        used = (used + u.size + 15) & ~VkDeviceSize{15};
        if (s.image.image) stream_retired.push_back({s.image, stream_frame_counter + frames_in_flight});
        s.image = t;
        s.shown = s.wanted;
        for (auto& dirty : stream_dirty) dirty.push_back(id);
    }
    // Takes queued slots in order while `budget` lasts (at least one); returns the bytes staged.
    VkDeviceSize stream_uploads(VkCommandBuffer cb, Buffer& staging, void*& mapped, VkDeviceSize budget, bool grow) {
        VkDeviceSize used = 0;
        while (!stream_queue.empty()) {
            const std::uint32_t id = stream_queue.front();
            StreamSlot& s = stream_slots[id];
            if (s.wanted == s.shown) { stream_queue.pop_front(); s.queued = false; continue; }
            if (!s.wanted) { // back to the map's own copy
                if (s.image.image) stream_retired.push_back({s.image, stream_frame_counter + frames_in_flight});
                s.image = {};
                s.shown = nullptr;
                for (auto& dirty : stream_dirty) dirty.push_back(id);
                stream_queue.pop_front();
                s.queued = false;
                continue;
            }
            const OriginalUpload u = prepare_original(*s.wanted);
            const VkDeviceSize need = (u.size + 15) & ~VkDeviceSize{15};
            if (used && used + need > budget) break;
            if (used + need > staging.size) {
                if (used || !grow) break; // the buffer may only be replaced while nothing is staged in it
                if (mapped) vkUnmapMemory(device, staging.memory);
                mapped = nullptr;
                destroy(staging);
                staging = make_buffer(std::max<VkDeviceSize>(16ull << 20, need), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                check(vkMapMemory(device, staging.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(stream staging)");
            }
            stage_stream_texture(id, cb, staging, mapped, used, u);
            stream_queue.pop_front();
            s.queued = false;
        }
        return used;
    }
    void write_stream_descriptors(std::uint32_t set) {
        auto& dirty = stream_dirty[set];
        if (dirty.empty() || !map_sets[set]) { dirty.clear(); return; }
        std::sort(dirty.begin(), dirty.end());
        dirty.erase(std::unique(dirty.begin(), dirty.end()), dirty.end());
        std::vector<VkDescriptorImageInfo> infos(dirty.size());
        std::vector<VkWriteDescriptorSet> writes(dirty.size());
        for (std::size_t i = 0; i < dirty.size(); ++i) {
            const std::uint32_t id = dirty[i];
            const auto cube = stream_cube_of.find(id); // an environment cube: its element of binding 3 (the 2D slot keeps its stand-in)
            const bool streamed = id < stream_slots.size() && stream_slots[id].image.view;
            const VkImageView view = streamed ? stream_slots[id].image.view : cube != stream_cube_of.end() ? cube_textures[cube->second].view : textures[id].view;
            infos[i] = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            writes[i] = cube != stream_cube_of.end()
                ? VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, map_sets[set], 3, cube->second, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &infos[i], nullptr, nullptr}
                : VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, map_sets[set], 0, id, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &infos[i], nullptr, nullptr};
        }
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        dirty.clear();
    }
    // draw(): after this frame's fence: retire images no pending frame can use; then (inside the command buffer, before any bind)
    // upload within the budget and update this frame's set.
    void stream_frame_begin() {
        // stream_frame_counter counts submissions (incremented after vkQueueSubmit2 in draw): an image retired while recording
        // submission K is referenced by submissions <= K - 1 and set (K + 1) % 2 until submission K + 1 rewrites it, so it goes at K + 2.
        for (std::size_t i = 0; i < stream_retired.size();) {
            if (stream_retired[i].at <= stream_frame_counter) {
                destroy_stream_image(stream_retired[i].t);
                stream_retired[i] = stream_retired.back();
                stream_retired.pop_back();
            } else ++i;
        }
    }
    void stream_record(VkCommandBuffer cb) {
        stream_uploaded_last = 0;
        if (!map_set) return;
        if (!stream_queue.empty()) {
            constexpr VkDeviceSize budget = 8ull << 20; // HOST: bytes copied per frame (TU3 activates one collection per update)
            stream_uploaded_last = stream_uploads(cb, stream_staging[frame], stream_staging_mapped[frame], budget, true);
            stream_uploaded_total += stream_uploaded_last;
        }
        write_stream_descriptors(frame);
    }
    void flush_stream() {
        if (!map_set || stream_queue.empty()) return;
        vkDeviceWaitIdle(device);
        Buffer staging{};
        void* mapped = nullptr;
        while (!stream_queue.empty()) // rounds of up to 64 MB (one_time_submit waits, so the buffer is free again)
            one_time_submit([&](VkCommandBuffer cb) { stream_uploaded_total += stream_uploads(cb, staging, mapped, 64ull << 20, true); });
        if (mapped) vkUnmapMemory(device, staging.memory);
        destroy(staging);
        for (std::uint32_t f = 0; f < frames_in_flight; ++f) write_stream_descriptors(f); // the device is idle: every set
        for (auto& r : stream_retired) destroy_stream_image(r.t);
        stream_retired.clear();
    }
    void destroy_streamed_textures() {
        for (auto& s : stream_slots) if (s.image.image) destroy_stream_image(s.image);
        for (auto& r : stream_retired) destroy_stream_image(r.t);
        stream_slots.clear();
        stream_cube_of.clear();
        stream_retired.clear();
        stream_queue.clear();
        for (auto& d : stream_dirty) d.clear();
        stream_bytes = 0;
    }

    VisualMapStats upload_visual_map(const VisualMapData& data, std::span<const assets::SkateTexture> source, const std::function<void()>& presentation) {
        auto last=std::chrono::steady_clock::now(), began=last;
        const char* phase="retire old district";
        const std::function<void()> progress=presentation?std::function<void()>([&]{
            const auto now=std::chrono::steady_clock::now();
            const auto gap=std::chrono::duration<double,std::milli>(now-last).count();
            if(gap>40.)std::cout<<"LOADING gpu gap_ms="<<gap<<" phase="<<phase<<'\n';
            presentation();last=std::chrono::steady_clock::now();
        }):std::function<void()>{};
        const auto stage=[&](const char* next){
            const auto now=std::chrono::steady_clock::now();
            if(presentation)std::cout<<"LOADING gpu phase="<<phase<<" elapsed_ms="<<std::chrono::duration<double,std::milli>(now-began).count()<<'\n';
            if(progress)progress();phase=next;began=std::chrono::steady_clock::now();
        };
        const std::size_t actual_slots = source.size() + 1;
        const std::size_t actual_cubes = data.environment_textures.size() + 1;
        // ==== loading times ==== the fixed layout (prepared_map) for every map that fits it: one pipeline set for every scene
        const bool fixed_layout = map_fixed_slots && actual_slots <= map_fixed_slots && actual_cubes <= map_fixed_cubes;
        // Stable small-scene descriptor layout: different pro texture counts
        // must not force the driver to compile the same giant shader again.
        // Fill unused descriptors with white; retain live compatible pipelines.
        // District character replacements need stable layouts too: previously
        // each different pro texture count could trigger another full shader
        // compile. Bound a power-of-two capacity by the actual device limits.
        std::size_t capacity=128;
        while(capacity<actual_slots)capacity*=2;
        const bool supported_capacity=capacity+actual_cubes+map_extra_sampled_images<=texture_array_limit; // ==== texture limits ====
        const std::size_t slots=fixed_layout?map_fixed_slots:supported_capacity?capacity:actual_slots;
        const std::size_t cube_slots=fixed_layout?map_fixed_cubes:actual_cubes;
        if(!fixed_layout&&map_fixed_slots)std::cout<<"LOADING map layout: "<<actual_slots<<" textures / "<<actual_cubes<<" cubes do not fit the fixed "
                                                     <<map_fixed_slots<<" / "<<map_fixed_cubes<<": per-map layout (its pipelines compile here)\n";
        vkDeviceWaitIdle(device);
        // Career districts and the CAS room need different descriptor layouts.
        // Retain both sets of driver-compiled pipelines across round trips.
        if(map_layout&&(map_texture_capacity!=slots||map_cube_capacity!=cube_slots)){
            const auto key=std::pair{map_texture_capacity,map_cube_capacity};
            auto& saved=retained_map_pipelines[key];destroy_retained_map_pipelines(saved);
            // the park / ghost pipelines are built on this layout too: they go with it (bound with another map's set they would be
            // used with an incompatible descriptor set layout)
            saved={map_opaque_pipeline,map_blend_pipeline,hair_back_faces,hair_front_faces,map_layout,map_set_layout,char_opaque_pipeline,char_blend_pipeline,char_blend_depth_pipeline,
                   park_foreground_pipeline,park_mask_pipeline,park_char_mark_pipeline,dmo_ghost_depth_pipeline,dmo_ghost_blend_pipeline};
            map_opaque_pipeline=map_blend_pipeline=hair_back_faces=hair_front_faces=char_opaque_pipeline=char_blend_pipeline=char_blend_depth_pipeline=VK_NULL_HANDLE;
            park_foreground_pipeline=park_mask_pipeline=park_char_mark_pipeline=dmo_ghost_depth_pipeline=dmo_ghost_blend_pipeline=VK_NULL_HANDLE;
            map_layout=VK_NULL_HANDLE;map_set_layout=VK_NULL_HANDLE;
            map_texture_capacity=map_cube_capacity=0;
        }
        if(!map_layout){
            const auto cached=retained_map_pipelines.find({slots,cube_slots});
            if(cached!=retained_map_pipelines.end()){
                const auto p=cached->second;
                map_opaque_pipeline=p.opaque;map_blend_pipeline=p.blend;hair_back_faces=p.hair_back;hair_front_faces=p.hair_front;
                char_opaque_pipeline=p.char_opaque;char_blend_pipeline=p.char_blend;char_blend_depth_pipeline=p.char_blend_depth;
                park_foreground_pipeline=p.park_foreground;park_mask_pipeline=p.park_mask;park_char_mark_pipeline=p.park_char_mark;
                dmo_ghost_depth_pipeline=p.ghost_depth;dmo_ghost_blend_pipeline=p.ghost_blend;
                map_layout=p.layout;map_set_layout=p.descriptors;map_texture_capacity=slots;map_cube_capacity=cube_slots;
                retained_map_pipelines.erase(cached);
            }
        }
        // ==== loading times ==== the start-up compile's layouts now; its pipelines at the pipelines stage below (the textures and the
        // geometry upload while it may still compile)
        const bool adopt_prepared=!map_layout&&fixed_layout&&prepared_map.layout;
        if(adopt_prepared){
            map_layout=prepared_map.layout;map_set_layout=prepared_map.set_layout;prepared_map.layout=VK_NULL_HANDLE;prepared_map.set_layout=VK_NULL_HANDLE;
            map_texture_capacity=slots;map_cube_capacity=cube_slots;
        }
        while(retained_map_pipelines.size()>8){auto first=retained_map_pipelines.begin();destroy_retained_map_pipelines(first->second);retained_map_pipelines.erase(first);}
        const bool reuse_pipelines=map_layout&&map_opaque_pipeline&&map_blend_pipeline&&char_opaque_pipeline&&char_blend_pipeline&&char_blend_depth_pipeline&&hair_back_faces&&hair_front_faces&&
                                   map_texture_capacity==slots&&map_cube_capacity==cube_slots;
        destroy_visual_map(progress,reuse_pipelines||adopt_prepared,true);
        stage("textures");
        if (slots + cube_slots + map_extra_sampled_images > texture_array_limit) // ==== texture limits ====
            throw std::runtime_error(texture_limit_problem("this map needs", slots + cube_slots + map_extra_sampled_images));
        if (samplers.size() + 4 > texture_array_samplers)
            throw std::runtime_error("Vulkan: this graphics card allows " + std::to_string(texture_array_samplers) + " samplers in a set; the map needs " + std::to_string(samplers.size() + 4));
        for (const VisualMaterial& m : data.materials)
            if (m.albedo >= actual_slots || m.lightmap >= actual_slots || m.decal >= actual_slots || m.normal >= actual_slots || m.specular >= actual_slots ||
                m.environment >= cube_slots || m.reserved[0]>=actual_slots || m.reserved[1]>=actual_slots)
                throw std::runtime_error("Vulkan: material references a missing texture");
        for (const std::uint32_t id : data.environment_textures) {
            if (!id || id >= actual_slots || !source[id - 1].width || source[id - 1].height != source[id - 1].width * 6)
                throw std::runtime_error("Vulkan: environment texture is not a complete six-face cube");
        }

        VisualMapStats stats;
        stats.textures = static_cast<std::uint32_t>(source.size());
        stats.materials = static_cast<std::uint32_t>(data.materials.size() - 1);
        stats.vertices = data.vertices.size();
        stats.opaque_triangles = data.opaque_indices.size() / 3;
        stats.blend_triangles = (data.blend_indices.size()+data.hair_indices.size()) / 3;
        stats.texture_bytes = upload_textures(source,false,false,nullptr,progress);
        for (std::size_t i = 0; i < source.size(); ++i)
            if (source[i].name == "__video_screen") { video_screen = static_cast<std::uint32_t>(i + 1); video_screen_size = {source[i].width, source[i].height}; }
        map_texture_bytes = stats.texture_bytes;
        stage("environment cubes");
        stats.texture_bytes += data.environment_textures.empty()?upload_textures({},true):upload_textures(source,true,false,nullptr,progress,data.environment_textures);
        stats.environment_cubes = static_cast<std::uint32_t>(data.environment_textures.size());
        stage("geometry");
        blend_triangles = build_blend_triangles(data);
        if (!blend_triangles.empty())
            for (Buffer& b : sorted_blend)
                b = make_buffer(blend_triangles.size() * 3 * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        upload(map_vertices, data.vertices.data(), data.vertices.size() * sizeof(assets::SkateVertex),
               static_cast<std::uint32_t>(data.vertices.size()),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,progress);
        ++map_geometry_generation; world_shadow_kept.valid = false; // ==== performance ==== the world shadow map's geometry
        std::vector<std::uint32_t> indices(data.opaque_indices);
        indices.insert(indices.end(), data.blend_indices.begin(), data.blend_indices.end());
        indices.insert(indices.end(), data.hair_indices.begin(), data.hair_indices.end());
        upload(map_indices, indices.data(), indices.size() * 4, static_cast<std::uint32_t>(indices.size()), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,progress);
        ++map_geometry_generation; world_shadow_kept.valid = false;
        map_total_opaque_indices = static_cast<std::uint32_t>(data.opaque_indices.size());
        map_opaque_indices = data.map_opaque_count;
        map_blend_indices = data.map_blend_count;
        actor_opaque_first = data.actor_opaque_first;
        actor_opaque_indices = data.actor_opaque_count;
        actor_opaque_casters = data.actor_opaque_caster_count;
        board_opaque_first = data.board_opaque_first;
        model_vertex_first = data.model_vertex_first;
        model_vertex_count = data.model_vertex_count;
        board_opaque_indices = data.board_opaque_count;
        actor_blend_first = data.actor_blend_first;
        actor_blend_indices = data.actor_blend_count;
        actor_blend_depth_indices = std::min(data.actor_blend_depth_count, data.actor_blend_count);
        actor_blend_casters = data.actor_blend_caster_count;
        actor_hair_first=data.actor_hair_first;
        actor_hair_indices=data.actor_hair_count;
        board_blend_first = data.board_blend_first;
        board_blend_indices = data.board_blend_count;
        map_opaque_runs = cull_runs(data, 0, data.map_opaque_count);
        {
            // View-frustum cull clusters (research/RENDER_CULL_LOD.md): TU3's Optimesh islands when the host attached them
            // (attach_island_clusters, from the map's island sidecar), else HOST blocks (consecutive triangles of one material and cull
            // mode, at most 256 triangles and 32 m on an axis). The sky (family 40) is never culled (map.vert moves it with the camera).
            // Opaque clusters address map_indices directly (the opaque list is uploaded first).
            if (!data.opaque_clusters.empty() || !data.blend_clusters.empty()) {
                map_opaque_clusters = data.opaque_clusters;
                map_blend_clusters = data.blend_clusters;
            } else make_host_clusters(data, map_opaque_clusters, map_blend_clusters);
            tag_cluster_residency(data, map_opaque_clusters, map_blend_clusters); // ==== proxy world ==== before the groups take theirs
            map_residency = data.residency;
            map_opaque_groups = group_clusters(map_opaque_clusters);
            map_blend_groups = group_clusters(map_blend_clusters);
            map_islands = data.island_clusters != 0;
            map_curtains = data.curtains;
            actor_instance_runs = data.actor_instances;
            map_blend_behind = map_blend_drawn = data.map_blend_count;
            const VkDeviceSize indirect_size = std::max<std::size_t>(map_opaque_clusters.size(), 1) * sizeof(VkDrawIndexedIndirectCommand);
            for (std::uint32_t f = 0; f < frames_in_flight; ++f) {
                map_indirect[f] = make_buffer(indirect_size, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                void* mapped = nullptr;
                check(vkMapMemory(device, map_indirect[f].memory, 0, indirect_size, 0, &mapped), "vkMapMemory(map indirect)");
                map_indirect_mapped[f] = static_cast<VkDrawIndexedIndirectCommand*>(mapped);
            }
            std::size_t sky = 0;
            for (const DrawCluster& c : map_opaque_clusters) sky += c.never_cull;
            std::cout << "MAP_CULL clusters opaque " << map_opaque_clusters.size() << " blend " << map_blend_clusters.size() << " (never culled "
                      << sky << ") TU3 islands " << data.island_clusters << " in " << map_opaque_groups.size() + map_blend_groups.size()
                      << " model groups, the rest HOST blocks of <= 256 triangles / 32 m; multi-draw indirect "
                      << (multi_draw_indirect ? "on" : "off") << '\n';
            if (map_residency.active()) {
                std::size_t full = 0, proxy = 0, proxy_clusters = 0;
                for (const auto& s : map_residency.sets) full += s.kind == ResidencySet::full, proxy += s.kind == ResidencySet::proxy;
                for (const DrawCluster& c : map_opaque_clusters)
                    proxy_clusters += c.residency && map_residency.sets[c.residency].kind == ResidencySet::proxy;
                std::cout << "MAP_RESIDENCY " << map_residency.cells.size() << " Pres cells, " << full << " full-detail cell sets, " << proxy
                          << " proxy cells (" << proxy_clusters << " opaque proxy clusters); reach " << map_residency.reach << " m\n";
            }
        }
        {
            // Static world-shadow casters (research/SHADOWS.md 8): every mesh of the WorldPresentation entities, opaque and blended
            // alike (WorldPresEntity GetShadowCulledMeshList / the Optimesh island lists hold the whole LOD), drawn depth-only
            // without alpha test (827FD170 sets a null pixel shader). Not the sky (family 40: a SkyPresEntity of its own, INFERRED
            // not in WorldPresentation's views). HOST: blocks of at most 256 consecutive triangles stand in for TU3's entity /
            // island AABBs; the map's opaque range, then its blended range (uploaded after every opaque index).
            static_assert(sizeof(assets::SkateVertex) % sizeof(float) == 0);
            constexpr std::size_t stride = sizeof(assets::SkateVertex) / sizeof(float);
            const auto blocks_of = [&](const std::vector<std::uint32_t>& list, std::uint32_t count, std::uint32_t base) {
                if (data.vertices.empty() || !count) return std::vector<WorldShadowBlock>{};
                const std::span<const float> positions(&data.vertices.front().position[0], data.vertices.size() * stride);
                // ==== proxy world ==== blocks never span two residency sets (each block casts only while its set is drawn).
                const auto set_of = [&](std::uint32_t t) -> std::uint16_t {
                    const auto material = data.vertices[list[t]].material;
                    return material < data.residency.material_set.size() ? data.residency.material_set[material] : 0;
                };
                std::vector<WorldShadowBlock> blocks;
                for (std::uint32_t at = 0; at + 2 < count;) {
                    const std::uint16_t set = set_of(at);
                    std::uint32_t end = at + 3;
                    while (end + 2 < count && set_of(end) == set) end += 3;
                    auto part = skate3::render::world_shadow_blocks(positions, stride, list, at, end - at, 256, [&](std::uint32_t t) {
                        const auto material = data.vertices[list[t]].material;
                        return material < data.materials.size() && data.materials[material].family != 40u;
                    });
                    for (auto& b : part) { b.first += base; b.residency = set; }
                    blocks.insert(blocks.end(), part.begin(), part.end());
                    at = end;
                }
                return blocks;
            };
            world_shadow_blocks = blocks_of(data.opaque_indices, data.map_opaque_count, 0);
            const auto blended = blocks_of(data.blend_indices, data.map_blend_count, map_total_opaque_indices);
            world_shadow_blocks.insert(world_shadow_blocks.end(), blended.begin(), blended.end());
        }
        {
            // Park far-set casters (research/SHADOWS.md 9): the shadow view holds every TerrianPresEntity (its render record byte
            // +0x60 is always 1, 82866980, so 82868C10 adds it to all of the skate.Park presentation's views: scene and shadow) and
            // every DMO; their type 0x42 has no character bit, so a park world draws them into the far set. HOST: the triangles of
            // the skate.Park objects merged after the district (VisualMapData::park_vertex_first), opaque then blended range, in
            // runs of one cull mode (the `shadow` technique: FRONT for the culling effects, none for the alpha-test ones).
            park_shadow_runs.clear();
            park_shadow_top = -INFINITY;
            material_culls_back.assign(data.materials.size(), 0);
            for (std::size_t m = 0; m < data.materials.size(); ++m)
                material_culls_back[m] = (data.materials[m].flags & visual_material_flags::culls_back) ? 1 : 0;
            const auto runs_of = [&](const std::vector<std::uint32_t>& list, std::uint32_t count, std::uint32_t base) {
                for (std::uint32_t t = 0; t + 2 < count; t += 3) {
                    const auto v = list[t];
                    if (v < data.park_vertex_first || v >= data.vertices.size()) continue;
                    const auto material = data.vertices[v].material;
                    const bool culls = material < data.materials.size() && (data.materials[material].flags & visual_material_flags::culls_back);
                    for (std::uint32_t k = 0; k < 3; ++k) park_shadow_top = std::max(park_shadow_top, data.vertices[list[t + k]].position[1]);
                    if (!park_shadow_runs.empty() && park_shadow_runs.back().first + park_shadow_runs.back().count == base + t &&
                        park_shadow_runs.back().cull_back == culls)
                        park_shadow_runs.back().count += 3;
                    else park_shadow_runs.push_back({base + t, 3, culls});
                }
            };
            runs_of(data.opaque_indices, data.map_opaque_count, 0);
            runs_of(data.blend_indices, data.map_blend_count, map_total_opaque_indices);
        }
        actor_opaque_runs = cull_runs(data, data.actor_opaque_first, data.actor_opaque_count);
        board_opaque_runs = cull_runs(data, data.board_opaque_first, data.board_opaque_count);
        {
            // Map shader variants (HOST check): the map ranges are drawn with the world variant, the actor / board / hair ranges (the
            // skater model's materials, appended by build_visual_map without a world bank) with the character variant. Counts the
            // triangles whose native program only the other variant holds (expected 0).
            const auto needs_other=[&](std::uint32_t vertex,bool drawn_by_character){
                const auto material=vertex<data.vertices.size()?data.vertices[vertex].material:0u;
                if(material>=data.materials.size()||!data.materials[material].reserved[1])return false;
                const bool world=(data.materials[material].flags&visual_material_flags::native_world)!=0;
                return drawn_by_character?world:!world&&(data.materials[material].flags&visual_material_flags::dynamic_lit)!=0;
            };
            std::size_t other=0;
            const auto scan=[&](const std::vector<std::uint32_t>& list,std::size_t first,std::size_t last,bool drawn_by_character){
                for(std::size_t t=first;t+2<last&&t+2<list.size();t+=3)other+=needs_other(list[t],drawn_by_character);
            };
            scan(data.opaque_indices,0,data.map_opaque_count,false);scan(data.blend_indices,0,data.map_blend_count,false);
            scan(data.opaque_indices,data.map_opaque_count,data.opaque_indices.size(),true);
            scan(data.blend_indices,data.map_blend_count,data.blend_indices.size(),true);scan(data.hair_indices,0,data.hair_indices.size(),true);
            std::cout<<"LOADING map shader variants: world "<<(data.map_opaque_count+data.map_blend_count)/3<<" triangles, character "
                     <<(data.opaque_indices.size()+data.blend_indices.size()+data.hair_indices.size()-data.map_opaque_count-data.map_blend_count)/3
                     <<", needing the other variant "<<other<<'\n';
        }
        upload(map_materials, data.materials.data(), data.materials.size() * sizeof(VisualMaterial),
               static_cast<std::uint32_t>(data.materials.size()), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,progress);

        stage("descriptors");
        // Basic sampling: repeat, trilinear, 8x anisotropic. Original sampler state is not recovered.
        VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        s.magFilter = s.minFilter = VK_FILTER_LINEAR;
        s.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        s.anisotropyEnable = VK_TRUE;
        s.maxAnisotropy = std::min(8.f, limits.maxSamplerAnisotropy);
        s.maxLod = VK_LOD_CLAMP_NONE;
        check(vkCreateSampler(device, &s, nullptr, &samplers[0]), "vkCreateSampler(base)");
        auto decal_sampler=s;decal_sampler.addressModeU=decal_sampler.addressModeV=decal_sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device,&decal_sampler,nullptr,&samplers[3]),"vkCreateSampler(decal clamp)");
        // Lightmap atlas: clamped, bilinear, mip 0, no anisotropy (recomp scene.hlsl's recorded fetch).
        VkSamplerCreateInfo lm = s;
        lm.addressModeU = lm.addressModeV = lm.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        lm.anisotropyEnable = VK_FALSE;
        lm.maxAnisotropy = 1.f;
        lm.maxLod = 0.f;
        check(vkCreateSampler(device, &lm, nullptr, &samplers[1]), "vkCreateSampler(lightmap)");
        // Environment cube: trilinear over the generated per-face mips (diagnostic choice).
        VkSamplerCreateInfo env = s;
        env.addressModeU = env.addressModeV = env.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        env.anisotropyEnable = VK_FALSE;
        env.maxAnisotropy = 1.f;
        check(vkCreateSampler(device, &env, nullptr, &samplers[2]), "vkCreateSampler(environment)");

        if(!reuse_pipelines&&!adopt_prepared)map_set_layout=make_map_set_layout(slots,cube_slots);
        // one set per frame in flight (world texture streaming swaps a frame's set only after that frame's fence)
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, static_cast<std::uint32_t>((slots + cube_slots + map_extra_sampled_images) * frames_in_flight)},
                                              {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, frames_in_flight},
                                              {VK_DESCRIPTOR_TYPE_SAMPLER, static_cast<std::uint32_t>((samplers.size() + 4) * frames_in_flight)}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        if (texture_arrays_uab) pi.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT; // ==== texture limits ====
        pi.maxSets = frames_in_flight;
        pi.poolSizeCount = static_cast<std::uint32_t>(std::size(sizes));
        pi.pPoolSizes = sizes;
        check(vkCreateDescriptorPool(device, &pi, nullptr, &map_pool), "vkCreateDescriptorPool(map)");
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = map_pool;
        std::array<VkDescriptorSetLayout, frames_in_flight> set_layouts;
        set_layouts.fill(map_set_layout);
        ai.descriptorSetCount = frames_in_flight;
        ai.pSetLayouts = set_layouts.data();
        check(vkAllocateDescriptorSets(device, &ai, map_sets.data()), "vkAllocateDescriptorSets(map)");
        map_set = map_sets[frame];
        std::vector<VkDescriptorImageInfo> image_infos(slots);
        for (std::size_t i = 0; i < slots; ++i)
            image_infos[i] = {VK_NULL_HANDLE, i<textures.size()&&textures[i].view ? textures[i].view : textures[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        std::array<VkDescriptorImageInfo, std::tuple_size_v<decltype(samplers)>> sampler_infos{};
        for (std::size_t i = 0; i < samplers.size(); ++i) sampler_infos[i].sampler = samplers[i];
        std::vector<VkDescriptorImageInfo> cube_infos(cube_slots);
        for (std::size_t i = 0; i < cube_slots; ++i)
            cube_infos[i] = {VK_NULL_HANDLE, i<cube_textures.size()&&cube_textures[i].view ? cube_textures[i].view : cube_textures[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorBufferInfo materials_info{map_materials.buffer, 0, VK_WHOLE_SIZE};
        for (const VkDescriptorSet set : map_sets) {
            VkWriteDescriptorSet writes[4]{};
            writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, static_cast<std::uint32_t>(slots),
                         VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, image_infos.data(), nullptr, nullptr};
            writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1,
                         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &materials_info, nullptr};
            writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0, static_cast<std::uint32_t>(samplers.size()),
                         VK_DESCRIPTOR_TYPE_SAMPLER, sampler_infos.data(), nullptr, nullptr};
            writes[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 3, 0, static_cast<std::uint32_t>(cube_slots),
                         VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, cube_infos.data(), nullptr, nullptr};
            vkUpdateDescriptorSets(device, 4, writes, 0, nullptr);
        }
        stream_slots.assign(slots, {});
        stream_cube_of.clear(); // ==== world streaming ==== a cube map's stream copies go to its binding 3 element
        for (std::size_t k = 0; k < data.environment_textures.size(); ++k)
            stream_cube_of.emplace(data.environment_textures[k], static_cast<std::uint32_t>(k + 1));
        write_map_shadow_descriptors();

        if(!reuse_pipelines&&!adopt_prepared)map_layout=make_map_pipeline_layout(map_set_layout);
        if(reuse_pipelines){
            std::cout<<"LOADING pipelines reused capacity="<<slots<<" cubes="<<cube_slots<<'\n';
            stage("complete");return stats;
        }
        stage("pipelines");
        if(adopt_prepared){ // ==== loading times ==== the start-up compile (waiting for it if it still runs)
            start_map_pipelines(); // nobody asked for it earlier: it starts here
            const auto waited=std::chrono::steady_clock::now();
            const bool was_ready=!prepared_map.pending.valid()||prepared_map.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready;
            if(prepared_map.pending.valid()){
                while(progress&&prepared_map.pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)progress();
                adopt_map_pipelines(prepared_map.pending.get());
            }
            std::cout<<"LOADING map pipelines from the start-up compile ("<<(was_ready?"ready":"waited")<<" "
                     <<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-waited).count()<<" ms, started "
                     <<std::chrono::duration<double,std::milli>(waited-prepared_map.started).count()<<" ms before) capacity="<<slots<<" cubes="<<cube_slots<<'\n';
            stage("complete");
            return stats;
        }
        // ==== loading times ==== a per-map layout: the start-up compile finishes first (one compile at a time loads / saves the cache)
        while(prepared_map.pending.valid()&&prepared_map.pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)if(progress)progress();else prepared_map.pending.wait();
        const auto compile=[&]{return compile_map_pipelines(map_layout);};
        std::array<VkPipeline,mp_count> ready;
        if(progress){auto pending=std::async(std::launch::async,compile);
            try{while(pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)progress();}
            catch(...){load_compile_left=std::move(pending);throw;} // ==== closing ==== the load was given up: the compile is not waited for here
            ready=pending.get();
        }else ready=compile();
        adopt_map_pipelines(ready);
        map_texture_capacity=slots;map_cube_capacity=cube_slots;
        stage("complete");
        return stats;
    }

    // ==== loading times ==== the map pipelines' layouts and compile, shared by the per-map path (upload_visual_map) and the fixed
    // layout's start-up compile (prepare_map_pipelines). Unchanged bindings, states and shaders.
    VkDescriptorSetLayout make_map_set_layout(std::size_t slots, std::size_t cube_slots) {
        const VkDescriptorSetLayoutBinding bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, static_cast<std::uint32_t>(slots), VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_SAMPLER, static_cast<std::uint32_t>(samplers.size()), VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT, nullptr},
            {3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, static_cast<std::uint32_t>(cube_slots), VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            // Shadows and deck occlusion (map.frag, research/SHADOWS.md).
            {4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {6, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {7, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {8, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {9, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            // 10, the frame block, is set 1 (map_frame_set_layout: ==== texture limits ====); map.vert reads its g_fAnimationTime
            // (water_time) for TU3's UV scroll (visual_material_flags::uv_scroll).
            {11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},  // shadowWorld (research/SHADOWS.md 8)
            {12, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},  // shadowAtlasExponential (SHADOWS.md 9)
            {13, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};      // its sampler state 8307E028 (SHADOWS.md 9)
        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sl.bindingCount = static_cast<std::uint32_t>(std::size(bindings));
        sl.pBindings = bindings;
        VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{};
        std::vector<VkDescriptorBindingFlags> flags;
        texture_array_flags(sl, flags_info, flags, bindings, {0, 3}); // ==== texture limits ==== the textures and the cubes
        VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
        check(vkCreateDescriptorSetLayout(device, &sl, nullptr, &set_layout), "vkCreateDescriptorSetLayout(map)");
        return set_layout;
    }
    VkPipelineLayout make_map_pipeline_layout(VkDescriptorSetLayout set_layout) {
        ensure_map_frame_set(); // ==== texture limits ==== set 1: the frame block
        VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
        const VkDescriptorSetLayout sets[2] = {set_layout, map_frame_set_layout};
        VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        l.setLayoutCount = 2;
        l.pSetLayouts = sets;
        l.pushConstantRangeCount = 1;
        l.pPushConstantRanges = &range;
        VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
        check(vkCreatePipelineLayout(device, &l, nullptr, &pipeline_layout), "vkCreatePipelineLayout(map)");
        return pipeline_layout;
    }
    void adopt_map_pipelines(const std::array<VkPipeline,mp_count>& ready) {
        map_opaque_pipeline=ready[mp_world_opaque];map_blend_pipeline=ready[mp_world_blend];
        char_opaque_pipeline=ready[mp_char_opaque];char_blend_pipeline=ready[mp_char_blend];char_blend_depth_pipeline=ready[mp_char_blend_depth];
        hair_back_faces=ready[mp_hair_back];hair_front_faces=ready[mp_hair_front];
        park_foreground_pipeline=ready[mp_foreground];park_mask_pipeline=ready[mp_park_mask];park_char_mark_pipeline=ready[mp_park_char_mark];
        dmo_ghost_depth_pipeline=ready[mp_ghost_depth];dmo_ghost_blend_pipeline=ready[mp_ghost_blend]; // ==== DMO ghost ====
    }
    std::array<VkPipeline,mp_count> compile_map_pipelines(VkPipelineLayout pipeline_layout) {
        const VkVertexInputBindingDescription mb{0, sizeof(assets::SkateVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription ma[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(assets::SkateVertex, position)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(assets::SkateVertex, uv)},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(assets::SkateVertex, lightmap_uv)},
            {3, 0, VK_FORMAT_R32_UINT, offsetof(assets::SkateVertex, material)},
            {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(assets::SkateVertex, decal_uv)},
            {5, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(assets::SkateVertex, normal)},
            {6, 0, VK_FORMAT_R8G8B8A8_SNORM, offsetof(assets::SkateVertex, tangent_frame)},
            {12,0,VK_FORMAT_R32_SFLOAT,offsetof(assets::SkateVertex,tangent_frame)},
            // decal_uv's raw bits (an environment.decal2 vertex's packed halves, visual_material_flags::decal2_uv): read as integers so no
            // float path can flush or canonicalize them (a half pair whose v is 0 is a denormal float)
            {13,0,VK_FORMAT_R32G32_UINT,offsetof(assets::SkateVertex,decal_uv)}};
        // Culling follows TU3's per-effect rasterizer state (research/CULLING.md). The opaque pipeline takes the cull mode per draw
        // (cull runs of VisualMaterial culls_back); the sorted blend draw stays unculled and map.frag drops the back faces of culled
        // materials, which gives the same image. Hair: TU3 pass 0 culls CCW (FRONT here), pass 1 culls CW (BACK); its pass 2 (same
        // cull as pass 1, own depth/blend states) is not drawn.
        // Pipeline compilation can take seconds in the driver. A dedicated pipeline
        // cache used only by this worker and unpublished output handles are independent of queue
        // submission/presentation, which remain on the constructing thread.
        // Map shader variants (docs/rendering/WORLD_MATERIALS.md): every pipeline compiles only the variant its draws need, the world
        // one (map_world.vert / .frag: the map and prop buffers) or the character one (map.vert + map_character.frag: the actor and board
        // ranges). HOST: the driver compiles them on parallel workers (the pipeline cache is internally synchronized and a compile
        // shares no state), the largest (character) shaders first; the pipelines and their states are unchanged.
        const std::span<const std::uint32_t> wv=map_world_vert_spv,wf=map_world_frag(),cv=map_vert_spv,cf=map_character_frag();
        {
            load_map_pipeline_cache();
            const std::array<std::function<VkPipeline()>,mp_count> jobs{
                [&]{return make_pipeline(cv,cf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,true,false,pipeline_layout,false,true,VK_CULL_MODE_NONE,false,map_pipeline_cache,true);},
                [&]{return make_pipeline(cv,cf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,false,false,pipeline_layout,true,true,VK_CULL_MODE_NONE,false,map_pipeline_cache);},
                [&]{return make_pipeline(cv,cf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,false,false,pipeline_layout,true,true,VK_CULL_MODE_FRONT_BIT,true,map_pipeline_cache);},
                [&]{return make_pipeline(cv,cf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,false,false,pipeline_layout,true,true,VK_CULL_MODE_BACK_BIT,true,map_pipeline_cache);},
                [&]{return make_pipeline(wv,wf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,true,false,pipeline_layout,false,true,VK_CULL_MODE_NONE,false,map_pipeline_cache,true);},
                [&]{return make_pipeline(wv,wf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,false,false,pipeline_layout,true,true,VK_CULL_MODE_NONE,false,map_pipeline_cache);},
                // skate.Park `foreground` pass 0: depth-stencil state 8307DDB0 / 8307DDB8 (depth ALWAYS, write on), blend 8307DE80
                // (opaque); the rasterizer is the effect's (830782E0 BACK for the decal / diffuse / dynamicobject effects, 830782E8
                // two-sided for the alphatest ones): unculled here, map.frag drops the back faces of the materials TU3 culls.
                [&]{return make_pipeline(wv,wf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,true,false,pipeline_layout,false,true,VK_CULL_MODE_NONE,false,map_pipeline_cache,false,false,VK_COMPARE_OP_ALWAYS);},
                // ==== DMO ghost ==== dynamicobject `ghost` 0xEFCD14BE (cull/techs.json): pass 0 depth-stencil 8307DDA0 (LESSEQUAL, write)
                // with blend 8307DE88 (colour write off), pass 1 8307DDD0 (LESSEQUAL, write; its stencil REPLACE 255 has no reader in an
                // open world's set 21: not reproduced) with 8307DE9C (SRC_ALPHA / INV_SRC_ALPHA, RGB write, alpha test GREATEREQUAL 1:
                // map.frag's discard); rasterizer 830782E0 (BACK): unculled here, map.frag drops the culled materials' back faces.
                [&]{return make_pipeline(wv,wf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,true,false,pipeline_layout,false,true,VK_CULL_MODE_NONE,false,map_pipeline_cache,false,false,VK_COMPARE_OP_GREATER_OR_EQUAL,0);},
                [&]{return make_pipeline(wv,wf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,true,false,pipeline_layout,true,true,VK_CULL_MODE_NONE,false,map_pipeline_cache,false,false,VK_COMPARE_OP_GREATER_OR_EQUAL,
                                         VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT);},
                // the stencil-128 mark (0x14D5E4F4 / 0x1202B885 pass 0: depth ALWAYS, stencil REPLACE 128): single-sampled, no depth
                // attachment (the whole silhouette), unculled; park_mask.frag drops the back faces of the 0x1202B885 range's culled
                // materials (its passes use the effect's rasterizer; 0x14D5E4F4 is unculled, 830782DC)
                [&]{return make_pipeline(map_vert_spv,park_mask_frag_spv,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,false,false,pipeline_layout,false,false,VK_CULL_MODE_NONE,false,map_pipeline_cache);},
                // the characters' stencil-255 mark for the park post effects (set 286): depth-tested against the scene's depth
                [&]{return make_park_char_mark_pipeline(mb,ma,pipeline_layout);},
                // TU3 cac_alpha (Glasses): the char blend with depth WRITE (depth 8307DDAC, blend 8307DE98 SrcAlpha / InvSrcAlpha), unculled
                // like the char blend (map.frag drops its back faces: culls_back)
                [&]{return make_pipeline(cv,cf,mb,ma,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,true,false,pipeline_layout,true,true,VK_CULL_MODE_NONE,false,map_pipeline_cache);}};
            std::array<VkPipeline,mp_count> result{};
            std::array<double,mp_count> took{};
            std::exception_ptr failure;
            std::mutex failure_lock;
            std::atomic<std::size_t> next{0};
            const auto worker=[&]{
                for(std::size_t i;(i=next.fetch_add(1))<jobs.size();){
                    const auto began=std::chrono::steady_clock::now();
                    try{result[i]=jobs[i]();}catch(...){std::lock_guard lock(failure_lock);if(!failure)failure=std::current_exception();}
                    took[i]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
                }
            };
            // SKATE3_MAP_PIPELINE_WORKERS=N (HOST) overrides the worker count (1 = one after another, as before the variants).
            std::size_t workers=std::thread::hardware_concurrency()/2;
            {char* v=nullptr;std::size_t n=0;if(_dupenv_s(&v,&n,"SKATE3_MAP_PIPELINE_WORKERS")==0&&v&&std::atoi(v)>0)workers=static_cast<std::size_t>(std::atoi(v));std::free(v);}
            workers=std::clamp<std::size_t>(workers,1,jobs.size());
            {
                std::vector<std::future<void>> running;
                for(std::size_t w=1;w<workers;++w)running.push_back(std::async(std::launch::async,worker));
                worker();
                for(auto& r:running)r.wait();
            }
            if(failure){for(auto pipeline:result)if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);std::rethrow_exception(failure);}
            std::cout<<"LOADING map pipelines workers="<<workers<<" ms: character opaque/blend/hair "<<took[mp_char_opaque]<<'/'<<took[mp_char_blend]<<'/'
                     <<took[mp_hair_back]<<'/'<<took[mp_hair_front]<<", world opaque/blend/foreground/ghost "<<took[mp_world_opaque]<<'/'<<took[mp_world_blend]
                     <<'/'<<took[mp_foreground]<<'/'<<took[mp_ghost_depth]<<'/'<<took[mp_ghost_blend]<<", marks "<<took[mp_park_mask]<<'/'<<took[mp_park_char_mark]<<'\n';
            save_map_pipeline_cache();
            return result;
        }
    }
    // ==== loading times ==== the fixed layout and its pipelines, compiled on worker threads from the renderer's start
    // (Options::prepare_map_pipelines). upload_visual_map takes them for the first map that fits the layout.
    // The fixed layout and its cache (VulkanRenderer construction); the compile itself starts in start_map_pipelines.
    void prepare_map_pipelines() {
        const std::uint64_t image_limit = texture_array_limit; // ==== texture limits ====
        if (map_fixed_slots_wanted + map_fixed_cubes_wanted + map_extra_sampled_images > image_limit) {
            std::cout << "LOADING map pipelines not prepared: the device allows " << image_limit << " sampled images (the fixed layout needs "
                      << map_fixed_slots_wanted + map_fixed_cubes_wanted + 5 << "); per-map layouts\n";
            return;
        }
        map_fixed_slots = map_fixed_slots_wanted;
        map_fixed_cubes = map_fixed_cubes_wanted;
        load_map_pipeline_cache(); // here: the start-up compile is the only one running
        prepared_map.set_layout = make_map_set_layout(map_fixed_slots, map_fixed_cubes);
        prepared_map.layout = make_map_pipeline_layout(prepared_map.set_layout);
    }
    // The compile on worker threads: VulkanRenderer::prepare_map_pipelines (the loading screen is up), else the first map that uses
    // the fixed layout. Once only.
    void start_map_pipelines() {
        if (!prepared_map.layout || prepared_map.pending.valid()) return;
        prepared_map.started = std::chrono::steady_clock::now();
        prepared_map.pending = std::async(std::launch::async, [this, layout = prepared_map.layout] {
            const auto began = std::chrono::steady_clock::now();
            auto ready = compile_map_pipelines(layout);
            std::cout << "LOADING map pipelines prepared (fixed layout " << map_fixed_slots << " / " << map_fixed_cubes << ") in "
                      << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() << " ms\n";
            return ready;
        });
    }

    // A new picture for an RGBA texture: level 0 from `staging`, or blitted out of `from_image` (in TRANSFER_SRC_OPTIMAL), then the levels below it.
    void record_rgba_update(VkCommandBuffer cb,VkBuffer staging,VkImage image,std::uint32_t width,std::uint32_t height,const VkImageBlit* from=nullptr,VkImage from_image=VK_NULL_HANDLE) {
        const auto levels=mip_count(width,height);
        auto barrier=[&](std::uint32_t first,std::uint32_t count,VkImageLayout old,VkImageLayout next,VkPipelineStageFlags2 ss,VkAccessFlags2 sa,VkPipelineStageFlags2 ds,VkAccessFlags2 da){
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};b.srcStageMask=ss;b.srcAccessMask=sa;b.dstStageMask=ds;b.dstAccessMask=da;b.oldLayout=old;b.newLayout=next;
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,first,count,0,1};VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};dep.imageMemoryBarrierCount=1;dep.pImageMemoryBarriers=&b;vkCmdPipelineBarrier2(cb,&dep);
        };
        const auto t=VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        barrier(0,levels,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,t,VK_ACCESS_2_TRANSFER_WRITE_BIT);
        if(from)vkCmdBlitImage(cb,from_image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,from,VK_FILTER_LINEAR);
        else{VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};vkCmdCopyBufferToImage(cb,staging,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);}
        std::int32_t w=static_cast<std::int32_t>(width),h=static_cast<std::int32_t>(height);
        for(std::uint32_t level=1;level<levels;++level){
            barrier(level-1,1,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,t,VK_ACCESS_2_TRANSFER_WRITE_BIT,t,VK_ACCESS_2_TRANSFER_READ_BIT);
            VkImageBlit blit{};blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level-1,0,1};blit.srcOffsets[1]={w,h,1};w=std::max(1,w/2);h=std::max(1,h/2);blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,0,1};blit.dstOffsets[1]={w,h,1};vkCmdBlitImage(cb,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_LINEAR);
        }
        barrier(levels-1,1,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,t,VK_ACCESS_2_TRANSFER_WRITE_BIT,t,VK_ACCESS_2_TRANSFER_READ_BIT);
        barrier(0,levels,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,t,VK_ACCESS_2_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    // ==== big screens ==== the finished picture, before the lens look and the HUD, for the screens of the next frame (viewer/src/retail_world.cpp).
    // HOST: its 16:9 middle, which is all the original's own view shows, and smaller levels, so that a far screen does not flicker (the
    // original's target has one level). Rows flipped, as every map texture's are.
    void record_video_screen(VkCommandBuffer cb) {
        if (!video_screen) return;
        const auto w = static_cast<std::int32_t>(render_size.width), h = static_cast<std::int32_t>(render_size.height);
        const std::int32_t cw = std::min(w, h * 16 / 9), ch = std::min(h, w * 9 / 16), x = (w - cw) / 2, y = (h - ch) / 2;
        const auto colour = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, colour, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      transfer, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {x, y + ch, 0};
        blit.srcOffsets[1] = {x + cw, y, 1};
        blit.dstOffsets[1] = {static_cast<std::int32_t>(video_screen_size.width), static_cast<std::int32_t>(video_screen_size.height), 1};
        record_rgba_update(cb, VK_NULL_HANDLE, textures[video_screen].image, video_screen_size.width, video_screen_size.height, &blit, colour_image);
        image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      colour, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }

    void update_ui_texture(std::uint32_t slot,const assets::SkateTexture& source) {
        if(slot>=ui_sizes.size()||ui_sizes[slot]!=std::pair{source.width,source.height}||
           source.rgba.size()!=std::size_t(source.width)*source.height*4)
            throw std::runtime_error("Vulkan: invalid UI texture update");
        vkDeviceWaitIdle(device);
        const auto bytes=static_cast<VkDeviceSize>(source.rgba.size());
        Buffer staging=make_buffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* mapped=nullptr;check(vkMapMemory(device,staging.memory,0,bytes,0,&mapped),"vkMapMemory(movie)");
        std::memcpy(mapped,source.rgba.data(),source.rgba.size());vkUnmapMemory(device,staging.memory);
        one_time_submit([&](VkCommandBuffer cb){record_rgba_update(cb,staging.buffer,ui_textures[slot+1].image,source.width,source.height);});destroy(staging);
        ui_textures[slot+1].ui_identity=0; // ==== loading frames ==== its texels changed in place: never kept by the next table upload
    }

    // ==== loading frames ==== A UI image's identity: its name, size and texels (64-bit word hash, ~7 ms for the whole ~47 MB APT table).
    static std::uint64_t ui_texture_identity(const assets::SkateTexture& t) {
        std::uint64_t h = 0x9E3779B97F4A7C15ull ^ ((std::uint64_t{t.width} << 32) | t.height);
        const auto mix = [&h](std::uint64_t v) { h ^= v; h *= 0xFF51AFD7ED558CCDull; h ^= h >> 33; };
        for (const char c : t.name) mix(static_cast<unsigned char>(c));
        mix(t.name.size());
        const std::uint8_t* p = t.rgba.data();
        const std::size_t n = t.rgba.size();
        std::size_t i = 0;
        for (; i + 8 <= n; i += 8) { std::uint64_t v; std::memcpy(&v, p + i, 8); mix(v); }
        std::uint64_t tail = 0;
        if (i < n) std::memcpy(&tail, p + i, n - i);
        mix(tail ^ n);
        return h ? h : 1;
    }

    void upload_ui_textures(std::span<const assets::SkateTexture> source) {
        const auto began = std::chrono::steady_clock::now();
        vkDeviceWaitIdle(device);
        // ==== loading frames ==== The images of the table this one replaces are kept when the new table repeats them (same name, size
        // and texels, ui_texture_identity), only the rest is freed / uploaded. A district or Create-A-Skater travel re-uploaded all
        // ~1250 APT images: ~185 ms of frees and ~170 ms of allocations on the main thread with no loading frame between (the short
        // black loads hitched ~0.4 s; 2026-11-25), while only a few dozen differ between two tables.
        std::vector<Texture> previous = std::move(ui_textures);
        ui_textures.clear();
        const std::uint64_t image_count = source.size() + 1ull;
        if (image_count > texture_array_limit) throw std::runtime_error(texture_limit_problem("the menus need", image_count)); // ==== texture limits ====
        for (const auto& texture : source) {
            const std::uint64_t expected = std::uint64_t{texture.width} * texture.height * 4;
            if (!texture.width || !texture.height || expected != texture.rgba.size())
                throw std::runtime_error("Vulkan: invalid decoded APT texture '" + texture.name + "'");
        }
        std::vector<std::uint64_t> identities(source.size());
        for (std::size_t i = 0; i < source.size(); ++i) identities[i] = ui_texture_identity(source[i]);
        // HOST A/B switch SKATE3_UI_FULL_UPLOAD=1: every image freed and uploaded again and the pipelines rebuilt (the old behaviour)
        static const bool full_upload = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_UI_FULL_UPLOAD") == 0 && v && *v == '1'; std::free(v); return on; }();
        std::unordered_multimap<std::uint64_t, std::size_t> kept;
        for (std::size_t k = 1; k < previous.size() && !full_upload; ++k)
            if (previous[k].image && previous[k].ui_identity) kept.emplace(previous[k].ui_identity, k);
        ui_textures.resize(source.size() + 1);
        std::vector<std::uint32_t> missing; // 1-based source indices (= slots) still to upload
        for (std::size_t i = 0; i < source.size(); ++i) {
            const auto it = kept.find(identities[i]);
            if (it == kept.end()) { missing.push_back(static_cast<std::uint32_t>(i + 1)); continue; }
            ui_textures[i + 1] = std::move(previous[it->second]);
            previous[it->second] = Texture{};
            kept.erase(it);
        }
        const bool white_kept = !full_upload && !previous.empty() && previous[0].image;
        if (white_kept) { ui_textures[0] = std::move(previous[0]); previous[0] = Texture{}; }
        std::size_t freed = 0;
        for (Texture& t : previous) if (t.image) { destroy_image(t.image, t.memory, t.view); ++freed; }
        if (!missing.empty() || !white_kept) {
            std::vector<Texture> fresh; // [0] = white, then the missing slots in order
            if (missing.empty()) upload_textures({}, false, true, &fresh);
            else upload_textures(source, false, true, &fresh, {}, missing);
            if (white_kept) destroy_image(fresh[0].image, fresh[0].memory, fresh[0].view);
            else ui_textures[0] = std::move(fresh[0]);
            for (std::size_t k = 0; k < missing.size(); ++k) ui_textures[missing[k]] = std::move(fresh[k + 1]);
        }
        ui_textures[0].ui_identity = 0;
        for (std::size_t i = 0; i < source.size(); ++i) ui_textures[i + 1].ui_identity = identities[i];
        ui_sizes.clear();for(const auto& t:source)ui_sizes.emplace_back(t.width,t.height);

        // ==== loading frames ==== The descriptor array is sized in steps of 256 (the tail holds the white image; the shaders index an
        // unsized array). While that size is the current set's, the set layout, the pipeline layouts, the samplers and the UI / ribbon /
        // particle / label pipelines stay and only the image descriptors are written again: every table upload used to rebuild ~20
        // pipelines (~110 ms when entering Create-A-Skater, a few ms on a driver-cache hit).
        const std::uint64_t descriptor_limit = texture_array_limit; // ==== texture limits ====
        const std::uint32_t count = static_cast<std::uint32_t>(
            (std::max<std::uint64_t>)(ui_textures.size(), (std::min<std::uint64_t>)((ui_textures.size() + 255) / 256 * 256, descriptor_limit)));
        std::vector<VkDescriptorImageInfo> descriptor_images(count);
        for (std::uint32_t i = 0; i < count; ++i)
            descriptor_images[i] = {VK_NULL_HANDLE, (i < ui_textures.size() ? ui_textures[i] : ui_textures[0]).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const bool keep_pipelines = !full_upload && ui_set && ui_pipeline && count == ui_descriptor_count;
        std::printf("UI_TEXTURES %zu images: %zu kept, %zu uploaded, %zu freed, pipelines %s (%.1f ms)\n", source.size(),
                    source.size() - missing.size(), missing.size(), freed, keep_pipelines ? "kept" : "rebuilt",
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
        std::fflush(stdout);
        if (keep_pipelines) {
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ui_set, 0, 0, count, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                             descriptor_images.data(), nullptr, nullptr};
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            return;
        }
        destroy_ui_pipelines(); // the old pipelines, layouts, sets and samplers (the images are this table's now)
        ui_descriptor_count = count;

        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
        sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.maxLod = VK_LOD_CLAMP_NONE;
        check(vkCreateSampler(device, &sampler, nullptr, &ui_samplers[0]), "vkCreateSampler(APT clamp)");
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        check(vkCreateSampler(device, &sampler, nullptr, &ui_samplers[1]), "vkCreateSampler(APT wrap)");

        const VkDescriptorSetLayoutBinding bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_SAMPLER, static_cast<std::uint32_t>(ui_samplers.size()), VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set_info.bindingCount = 2;
        set_info.pBindings = bindings;
        VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{};
        std::vector<VkDescriptorBindingFlags> binding_flags;
        texture_array_flags(set_info, flags_info, binding_flags, bindings, {0}); // ==== texture limits ==== the image table
        check(vkCreateDescriptorSetLayout(device, &set_info, nullptr, &ui_set_layout), "vkCreateDescriptorSetLayout(APT)");
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count},
                                               {VK_DESCRIPTOR_TYPE_SAMPLER, static_cast<std::uint32_t>(ui_samplers.size())}};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        if (texture_arrays_uab) pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
        pool_info.maxSets = 1;
        pool_info.poolSizeCount = 2;
        pool_info.pPoolSizes = sizes;
        check(vkCreateDescriptorPool(device, &pool_info, nullptr, &ui_pool), "vkCreateDescriptorPool(APT)");
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = ui_pool;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &ui_set_layout;
        check(vkAllocateDescriptorSets(device, &allocate, &ui_set), "vkAllocateDescriptorSets(APT)");
        std::array<VkDescriptorImageInfo, 2> descriptor_samplers{};
        for (std::size_t i = 0; i < descriptor_samplers.size(); ++i) descriptor_samplers[i].sampler = ui_samplers[i];
        const VkWriteDescriptorSet writes[] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ui_set, 0, 0, count, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, descriptor_images.data(), nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ui_set, 1, 0, static_cast<std::uint32_t>(descriptor_samplers.size()), VK_DESCRIPTOR_TYPE_SAMPLER, descriptor_samplers.data(), nullptr, nullptr}};
        vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);

        VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(std::uint32_t)};
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &ui_set_layout;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &range;
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &ui_layout), "vkCreatePipelineLayout(APT)");
        const VkVertexInputBindingDescription binding{0, sizeof(UiVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription attributes[] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(UiVertex, position)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(UiVertex, uv)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(UiVertex, colour)},
            {3, 0, VK_FORMAT_R32_UINT, offsetof(UiVertex, texture)}};
        ui_pipeline = make_pipeline(ui_vert_spv, ui_frag_spv, binding, attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                    false, true, ui_layout, true, false);
        // Ribbons: scene pass (multisampled, depth attachment), depth test without depth write, both sides.
        VkPushConstantRange ribbon_range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
        layout_info.pPushConstantRanges = &ribbon_range;
        check(vkCreatePipelineLayout(device, &layout_info, nullptr, &ribbon_layout), "vkCreatePipelineLayout(ribbons)");
        const VkVertexInputBindingDescription ribbon_binding{0, sizeof(RibbonVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription ribbon_attributes[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RibbonVertex, position)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RibbonVertex, uv)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RibbonVertex, colour)},
            {3, 0, VK_FORMAT_R32_UINT, offsetof(RibbonVertex, texture)}};
        ribbon_blend = make_pipeline(ribbon_vert_spv, ribbon_frag_spv, ribbon_binding, ribbon_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                     false, false, ribbon_layout, true, true);
        ribbon_add = make_pipeline(ribbon_vert_spv, ribbon_frag_spv, ribbon_binding, ribbon_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                   false, false, ribbon_layout, false, true, VK_CULL_MODE_NONE, false, VK_NULL_HANDLE, false, true);
        {
            // Retail particles (research/PARTICLES.md): lionREC `default` (82CDE0F8): depth-stencil 8307DDE4 (LESSEQUAL -> reverse-Z
            // GREATER_OR_EQUAL, no z write), rasterizer 830782DC (no culling), blend 8307DECC (82CF74F0: BLENDCONTROL colour
            // SRC_ALPHA / INV_SRC_ALPHA, alpha fields at the defaults ONE / ZERO, write mask RGBA; its alpha test is particle.frag's discard).
            VkPipelineColorBlendAttachmentState particle_blend{};
            particle_blend.blendEnable = VK_TRUE;
            particle_blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            particle_blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            particle_blend.colorBlendOp = VK_BLEND_OP_ADD;
            particle_blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            particle_blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            particle_blend.alphaBlendOp = VK_BLEND_OP_ADD;
            particle_blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            particle_pipeline = make_pipeline(ribbon_vert_spv, particle_frag_spv, ribbon_binding, ribbon_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                              false, false, ribbon_layout, false, true, VK_CULL_MODE_NONE, false, VK_NULL_HANDLE, false, false,
                                              VK_COMPARE_OP_GREATER_OR_EQUAL,
                                              VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
                                              &particle_blend);
        }
        // The skate.Park axis gizmo (0x8277F838, FrameParams::park_gizmo): a scene pipeline (TU3 draws it into the scene render target,
        // before the post effects: research/park_editor/remaining.md 6.4); depth state 0x83067B48 (z enable, LESSEQUAL -> reverse-Z
        // GREATER_OR_EQUAL, z write), blend 0x83068094 (the FE alpha blend: SRC_ALPHA / ONE_MINUS_SRC_ALPHA). The ribbon shaders with the
        // white texture are SimpleDraw's flat colour (rgb * 1, a). No culling: every technique of the `simpledraw` effect binds the
        // rasterizer state 830782DC (cullmode 4, cull/techs.json + the factory 82CF5A10: RECOVERED).
        gizmo_pipeline = make_pipeline(ribbon_vert_spv, ribbon_frag_spv, ribbon_binding, ribbon_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                       true, false, ribbon_layout, true, true, VK_CULL_MODE_NONE);
        // ==== replay-camera-menu ==== FrameParams::scene_overlay (the Replay Editor tint quad 0x827FE770): the gizmo's blend, no depth
        // test (ALWAYS) and no depth write.
        overlay_pipeline = make_pipeline(ribbon_vert_spv, ribbon_frag_spv, ribbon_binding, ribbon_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                         false, false, ribbon_layout, true, true, VK_CULL_MODE_NONE, false, VK_NULL_HANDLE, false, false,
                                         VK_COMPARE_OP_ALWAYS);
        // ==== Hall of Meat ==== the bones x-ray: TU3's defaulthom technique (opaque, depth tested and written, CW culled:
        // research/CULLING.md), after the resolve
        const VkVertexInputBindingDescription bone_binding{0, sizeof(BoneVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription bone_attributes[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(BoneVertex, position)},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(BoneVertex, normal)},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(BoneVertex, uv)},
            {3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(BoneVertex, colour)}};
        bone_pipeline = make_pipeline(hom_bones_vert_spv, hom_bones_frag_spv, bone_binding, bone_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                      true, false, ribbon_layout, false, true, VK_CULL_MODE_BACK_BIT, false, VK_NULL_HANDLE, false, false,
                                      VK_COMPARE_OP_GREATER_OR_EQUAL,
                                      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
                                      nullptr, true);
        // skate.Park location ribbons: the `spline` effect's techniques, pass 0 only (0x827AFBE8: SetTechnique then SetPass(0); RECOVERED,
        // research/park_editor/remaining.md 6.3). Rasterizers 830782DC / 830782E8: no culling. Depth-stencil 8307DDE4 / 8307DDF0
        // (LESSEQUAL -> reverse-Z GREATER_OR_EQUAL, no write; 8307DDF0's NOTEQUAL 0x80 is the push constant mask) and 8307DDB8 (ALWAYS,
        // z write; its stencil REPLACE 0x80 goes to the colour mark through ribbon_mark_pipeline). Blend 8307DEE4 = ONE + ONE and
        // 8307DEE0 = SRC_ALPHA / INV_SRC_ALPHA, colour and alpha alike.
        if (blur_set_layout) {
            const VkDescriptorSetLayout spline_sets[2] = {ui_set_layout, blur_set_layout};
            VkPipelineLayoutCreateInfo spline_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            spline_info.setLayoutCount = 2;
            spline_info.pSetLayouts = spline_sets;
            spline_info.pushConstantRangeCount = 1;
            spline_info.pPushConstantRanges = &ribbon_range;
            check(vkCreatePipelineLayout(device, &spline_info, nullptr, &ribbon_spline_layout), "vkCreatePipelineLayout(spline ribbons)");
            VkPipelineColorBlendAttachmentState blends[2]{};
            for (auto& b : blends) {
                b.blendEnable = VK_TRUE;
                b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
                b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            }
            blends[0].srcColorBlendFactor = blends[0].dstColorBlendFactor = blends[0].srcAlphaBlendFactor = blends[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blends[1].srcColorBlendFactor = blends[1].srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blends[1].dstColorBlendFactor = blends[1].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            for (int program = 0; program < 2; ++program)
                for (int fg = 0; fg < 2; ++fg)
                    ribbon_spline_pipelines[program][fg] =
                        make_pipeline(ribbon_vert_spv, ribbon_spline_frag_spv, ribbon_binding, ribbon_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                      fg != 0, false, ribbon_spline_layout, false, true, VK_CULL_MODE_NONE, false, VK_NULL_HANDLE, false, false,
                                      fg ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_GREATER_OR_EQUAL,
                                      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
                                      &blends[program]);
            ribbon_mark_pipeline = make_pipeline(ribbon_vert_spv, ribbon_mark_frag_spv, ribbon_binding, ribbon_attributes,
                                                 VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false, false, ribbon_layout, false, false, VK_CULL_MODE_NONE);
            // TU3's spline_defaultVS (ribbon_spline.vert): SplineIndicator::Render 0x827B2200 draws the Spline's stream as one
            // D3DPT_TRIANGLESTRIP per strip with the constants of its SplineBlock (set 2, the frame's storage buffer).
            const VkDescriptorSetLayoutBinding block_binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
            VkDescriptorSetLayoutCreateInfo block_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            block_info.bindingCount = 1;
            block_info.pBindings = &block_binding;
            check(vkCreateDescriptorSetLayout(device, &block_info, nullptr, &spline_block_set_layout), "vkCreateDescriptorSetLayout(spline blocks)");
            const VkDescriptorPoolSize block_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, frames_in_flight};
            VkDescriptorPoolCreateInfo block_pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            block_pool.maxSets = frames_in_flight;
            block_pool.poolSizeCount = 1;
            block_pool.pPoolSizes = &block_size;
            check(vkCreateDescriptorPool(device, &block_pool, nullptr, &spline_block_pool), "vkCreateDescriptorPool(spline blocks)");
            std::array<VkDescriptorSetLayout, frames_in_flight> block_layouts{};
            block_layouts.fill(spline_block_set_layout);
            VkDescriptorSetAllocateInfo block_allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            block_allocate.descriptorPool = spline_block_pool;
            block_allocate.descriptorSetCount = frames_in_flight;
            block_allocate.pSetLayouts = block_layouts.data();
            check(vkAllocateDescriptorSets(device, &block_allocate, spline_block_sets.data()), "vkAllocateDescriptorSets(spline blocks)");
            const VkDescriptorSetLayout vs_sets[3] = {ui_set_layout, blur_set_layout, spline_block_set_layout};
            VkPipelineLayoutCreateInfo vs_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            vs_info.setLayoutCount = 3;
            vs_info.pSetLayouts = vs_sets;
            vs_info.pushConstantRangeCount = 1;
            vs_info.pPushConstantRanges = &ribbon_range;
            check(vkCreatePipelineLayout(device, &vs_info, nullptr, &ribbon_spline_vs_layout), "vkCreatePipelineLayout(spline VS ribbons)");
            const VkVertexInputAttributeDescription spline_attributes[] = { // the Spline's (x, y, z) and the pass texture
                {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RibbonVertex, position)},
                {3, 0, VK_FORMAT_R32_UINT, offsetof(RibbonVertex, texture)}};
            for (int program = 0; program < 2; ++program)
                for (int fg = 0; fg < 2; ++fg)
                    ribbon_spline_vs_pipelines[program][fg] =
                        make_pipeline(ribbon_spline_vert_spv, ribbon_spline_frag_spv, ribbon_binding, spline_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
                                      fg != 0, false, ribbon_spline_vs_layout, false, true, VK_CULL_MODE_NONE, false, VK_NULL_HANDLE, false, false,
                                      fg ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_GREATER_OR_EQUAL,
                                      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
                                      &blends[program]);
            ribbon_spline_vs_mark_pipeline = make_pipeline(ribbon_spline_vert_spv, ribbon_mark_frag_spv, ribbon_binding, spline_attributes,
                                                           VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, false, false, ribbon_spline_vs_layout, false, false,
                                                           VK_CULL_MODE_NONE);
            // The ribbon labels (0x82869488 -> cFont 0x82808388, RECOVERED, research/park_editor/remaining.md 6.3.2): the font effect's
            // technique 0x77D60133 (0x828093F0: test depth, write depth, font type 2; pass table 0x82CDB7E0): depth-stencil 8307DDA8
            // (82CF5A10: LESSEQUAL -> reverse-Z GREATER_OR_EQUAL, z write, no stencil), blend 8307DEBC (SRC_ALPHA / INV_SRC_ALPHA, colour
            // and alpha, ADD, RGBA), rasterizer 830782E4 (no culling); a scene pipeline: TU3 draws them into the scene target.
            const VkVertexInputBindingDescription label_binding{0, sizeof(LabelVertex), VK_VERTEX_INPUT_RATE_VERTEX};
            const VkVertexInputAttributeDescription label_attributes[] = {
                {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(LabelVertex, anchor)},
                {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(LabelVertex, offset)},
                {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(LabelVertex, uv)},
                {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(LabelVertex, colour)},
                {4, 0, VK_FORMAT_R32_UINT, offsetof(LabelVertex, texture)}};
            label_pipeline = make_pipeline(font_label_vert_spv, font_label_frag_spv, label_binding, label_attributes, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                           true, false, ribbon_layout, false, true, VK_CULL_MODE_NONE, false, VK_NULL_HANDLE, false, false,
                                           VK_COMPARE_OP_GREATER_OR_EQUAL,
                                           VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
                                           &blends[1]);
        }
    }
    static void image_barrier(VkCommandBuffer cb, VkImage image, VkImageAspectFlags aspect,
                              VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkImageLayout old_layout,
                              VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, VkImageLayout new_layout) {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = src_stage;
        b.srcAccessMask = src_access;
        b.dstStageMask = dst_stage;
        b.dstAccessMask = dst_access;
        b.oldLayout = old_layout;
        b.newLayout = new_layout;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {aspect, 0, 1, 0, 1};
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cb, &dep);
    }

    // HOST diagnostic (SKATE3_GPU_CHECKPOINTS=1): after a device loss, the last checkpoint each pipeline stage reached
    // (marker = draw() frame * 64 + pass, see the `checkpoint` calls in draw()).
    void report_checkpoints(const char* where) {
        if (!get_checkpoint_data) return;
        static constexpr const char* names[] = {"frame begin", "shadow cascades", "world shadow", "ribbon pre-mark", "scene begin",
                                                "map opaque", "props", "map blend", "DMO ghost", "park foreground", "characters", "characters see-through",
                                                "collision / debug lines", "ribbons", "gizmo", "labels", "scene end (marks, edge)",
                                                "bloom / post effects", "UI", "present", "frame end"};
        std::uint32_t count = 0;
        get_checkpoint_data(queue, &count, nullptr);
        std::vector<VkCheckpointDataNV> data(count, VkCheckpointDataNV{VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV});
        get_checkpoint_data(queue, &count, data.data());
        std::cout << "GPU_CHECKPOINT device lost at " << where << " (recording frame " << checkpoint_frame << "), " << count << " markers\n";
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto marker = reinterpret_cast<std::uintptr_t>(data[i].pCheckpointMarker);
            const std::size_t pass = marker % 64;
            std::cout << "GPU_CHECKPOINT stage 0x" << std::hex << static_cast<std::uint32_t>(data[i].stage) << std::dec << " frame "
                      << marker / 64 << " pass " << pass << ' ' << (pass < sizeof names / sizeof *names ? names[pass] : "?") << '\n';
        }
        std::cout.flush();
    }

    // `offscreen` (draw_offscreen): the frame is drawn into offscreen_targets at that size and read back into `capture`; the
    // swapchain is not acquired, written or presented, so the window keeps showing the last presented frame.
    bool draw(const FrameParams& p, Capture* capture, const Extent* offscreen = nullptr) {
        note_board_changes(p); // first: the host counts these changes as taken by this call, whatever happens below
        if (offscreen) {
            if (!capture || !offscreen->width || !offscreen->height) return false;
        } else {
            if (swapchain_dirty && !recreate_swapchain()) return false;
            if (!swapchain) return false;
        }
        using timing_clock = std::chrono::steady_clock;
        const auto draw_began = timing_pool ? timing_clock::now() : timing_clock::time_point{};
        const auto timing_since = [](timing_clock::time_point from) { return std::chrono::duration<double, std::milli>(timing_clock::now() - from).count(); };
        if (timing_pool && timing_last_draw != timing_clock::time_point{}) {
            timing_interval_ms += std::chrono::duration<double, std::milli>(draw_began - timing_last_draw).count();
            ++timing_intervals;
        }
        const VkResult fence_waited = vkWaitForFences(device, 1, &in_flight[frame], VK_TRUE, UINT64_MAX);
        if (fence_waited == VK_ERROR_DEVICE_LOST) report_checkpoints("vkWaitForFences");
        check(fence_waited, "vkWaitForFences");
        for (auto& b : retired[frame]) destroy(b); // their last readers / copies were in this slot's previous frame or earlier
        retired[frame].clear();
        luminance = -1.f;
        if (const Extent size = std::exchange(metered[frame], Extent{}); size.width) {
            void* mapped = nullptr;
            check(vkMapMemory(device, meter[frame].memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(meter)");
            luminance = metered_luminance(static_cast<const std::uint8_t*>(mapped), size.width, size.height);
            vkUnmapMemory(device, meter[frame].memory);
        }
        if (map_sets[frame]) map_set = map_sets[frame]; // this frame's set: its last use has completed
        stream_frame_begin();
        const auto fenced = timing_pool ? timing_clock::now() : timing_clock::time_point{};
        std::uint32_t index = 0;
        const VkResult acquired = offscreen ? VK_SUCCESS
                                            : vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, image_available[frame], VK_NULL_HANDLE, &index);
        if (timing_pool && timing_intervals) {
            timing_fence_ms += std::chrono::duration<double, std::milli>(fenced - draw_began).count();
            timing_acquire_ms += timing_since(fenced);
        }
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
            recreate_swapchain();
            return false;
        }
        if (acquired != VK_SUBOPTIMAL_KHR) check(acquired, "vkAcquireNextImageKHR");
        const auto record_began = std::chrono::steady_clock::now(); // RENDER_STATS cpu_record_ms: this frame's CPU work up to the submit
        check(vkResetFences(device, 1, &in_flight[frame]), "vkResetFences");

        // ==== skater photo ==== off screen: the photo's own targets stand in for the internal ones until this draw returns
        struct SwapBack { Impl* r; ~SwapBack() { if (r) r->swap_offscreen_targets(); } } swap_back{nullptr};
        if (offscreen) {
            ensure_offscreen_targets(*offscreen);
            swap_offscreen_targets();
            swap_back.r = this;
        } else ensure_render_targets();
        const VkExtent2D internal{render_size.width, render_size.height};
        const bool capture_window = capture && capture->window && swapchain_readable && !offscreen;
        const VkExtent2D captured = capture_window ? extent : internal;
        const VkDeviceSize capture_bytes = VkDeviceSize{captured.width} * captured.height * 4;
        if (capture && readback.size != capture_bytes) {
            destroy(readback);
            readback = make_buffer(capture_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        }

        if (!p.ui.vertices.empty()) {
            if (!ui_pipeline || !ui_set) throw std::runtime_error("Vulkan: APT UI textures are not uploaded");
            Buffer& b = ui_vertices[frame];
            const VkDeviceSize need = p.ui.vertices.size_bytes();
            if (b.size < need) {
                destroy(b);
                b = make_buffer(std::max<VkDeviceSize>(need * 2, 64 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, b.memory, 0, need, 0, &mapped), "vkMapMemory(APT vertices)");
            std::memcpy(mapped, p.ui.vertices.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, b.memory);
            b.count = static_cast<std::uint32_t>(p.ui.vertices.size());
            const std::size_t texture_count = ui_textures.size() - 1;
            for (const UiVertex& v : p.ui.vertices)
                if (v.texture != std::numeric_limits<std::uint32_t>::max() && v.texture >= texture_count)
                    throw std::runtime_error("Vulkan: APT vertex texture index is out of range");
            for (const UiBatch& batch : p.ui.batches)
                if (batch.vertex_count % 3 || std::uint64_t{batch.first_vertex} + batch.vertex_count > p.ui.vertices.size())
                    throw std::runtime_error("Vulkan: invalid APT UI triangle batch");
        } else if (!p.ui.batches.empty()) {
            throw std::runtime_error("Vulkan: APT UI batches supplied without vertices");
        }
        // View-frustum cull of the map (research/RENDER_CULL_LOD.md): this frame's fence has completed, so its indirect buffer may be
        // rewritten. The opaque clusters that pass become indirect draws; only the blended triangles of visible clusters are sorted
        // (a stable sort of the survivors keeps the order the full sort gave them).
        const auto cull_start = std::chrono::steady_clock::now();
        const std::uint64_t recorded_calls = g_draw_calls, recorded_items = g_draw_items; // the previous frame's recording
        g_draw_calls = g_draw_items = 0;
        const ViewFrustum view = view_frustum(p.view_projection, p.camera_position);
        frame_cull = p.frustum_cull && !(cull_ab && ab_off);
        ClusterCullOptions cull_options;
        cull_options.frustum = frame_cull;
        cull_options.detail = p.detail_cull;
        // ==== proxy world ==== this frame's resident Pres cells around the stream focus, and which sets draw (research/RENDER_CULL_LOD.md
        // 1.6); the clusters, curtains and world-shadow blocks of the other sets are left out.
        map_residency_on = map_residency.active();
        if (map_residency_on) {
            const Vec3 focus = p.has_stream_focus ? p.stream_focus : p.camera_position;
            const bool proxies = p.proxy_world && !(proxy_ab && ab_off);
            if (p.resident_cells.size() == map_residency.cells.size()) { // the host's pump (TU3's request timing)
                residency_frame.focus_cell = residency_focus_cell(map_residency, focus);
                select_residency_sets(map_residency, p.resident_cells, proxies, residency_frame);
            } else select_residency(map_residency, focus, proxies, residency_frame);
            cull_options.resident = residency_frame.set_drawn;
            world_shadow_resident.clear();
            for (const WorldShadowBlock& b : world_shadow_blocks)
                if (!b.residency || (b.residency < residency_frame.set_drawn.size() && residency_frame.set_drawn[b.residency]))
                    world_shadow_resident.push_back(b);
        }
        // Anti-frustums (TU3 viz curtains), selected each frame from the camera (Frustum::UpdateCullParams 82809E00).
        if (frame_cull && p.show_map) select_anti_frustums(map_curtains, view, p.curtain_radius, anti_frustums, cull_options.resident);
        else anti_frustums.clear();
        cull_options.anti_frustums = anti_frustums;
        {
            // ==== living-world instances ==== TU3 culls every scene-view entity's AABB with the camera FrustumParams, anti-frustums
            // included (827FA630), and each CSM cascade's entities with the cascade frustum (827FC0E0); a hidden instance is not drawn at
            // all. Here: instances not posed this frame, and posed ones whose box is outside the scene frustum (HOST 1 cm guard) or
            // behind an anti-frustum, leave the scene pass; hidden ones and those outside a near tile's x / y planes (HOST: the tile's
            // depth range is TU3's +-1000 m along the light) leave that tile.
            actor_excluded_scene.clear();
            for (auto& t : actor_excluded_tile) t.clear();
            actor_drawn_scene = actor_hidden = actor_culled_scene = actor_culled_tiles = 0;
            if (frame_cull && !actor_instance_runs.empty() && p.actor_instances.size() == actor_instance_runs.size()) {
                std::array<ViewFrustum, 3> tiles{};
                for (std::size_t k = 0; k < 3; ++k) {
                    tiles[k] = view_frustum(p.shadows.caster_view_projection[k], {});
                    tiles[k].planes[4] = tiles[k].planes[5] = {0.f, 0.f, 0.f, 1.f};
                }
                const auto add = [](std::vector<IndexRun>& to, const std::vector<IndexRun>& runs) { to.insert(to.end(), runs.begin(), runs.end()); };
                for (std::size_t a = 0; a < actor_instance_runs.size(); ++a) {
                    const auto& runs = actor_instance_runs[a];
                    const auto& v = p.actor_instances[a];
                    if (!v.shown) {
                        ++actor_hidden;
                        add(actor_excluded_scene, runs);
                        for (auto& t : actor_excluded_tile) add(t, runs);
                        continue;
                    }
                    bool out = !box_in_frustum(view, v.minimum, v.maximum, cull_options.guard);
                    for (std::size_t q = 0; !out && q < anti_frustums.size(); ++q) out = box_behind_anti_frustum(anti_frustums[q], v.minimum, v.maximum);
                    if (out) { ++actor_culled_scene; add(actor_excluded_scene, runs); }
                    else ++actor_drawn_scene;
                    if (p.shadows.enabled)
                        for (std::size_t k = 0; k < 3; ++k)
                            if (!box_in_frustum(tiles[k], v.minimum, v.maximum, cull_options.guard)) { ++actor_culled_tiles; add(actor_excluded_tile[k], runs); }
                }
                const auto by_first = [](const IndexRun& x, const IndexRun& y) { return x.first < y.first; };
                std::sort(actor_excluded_scene.begin(), actor_excluded_scene.end(), by_first);
                for (auto& t : actor_excluded_tile) std::sort(t.begin(), t.end(), by_first);
            }
        }
        if (p.show_map && map_opaque_indices) {
            cull_clusters(map_opaque_clusters, map_opaque_groups, view, cull_options, map_opaque_visible);
            VkDrawIndexedIndirectCommand* commands_out = map_indirect_mapped[frame];
            for (std::size_t r = 0; r < map_opaque_visible.ranges.size(); ++r)
                commands_out[r] = {map_opaque_visible.ranges[r].count, 1, map_opaque_visible.ranges[r].first, 0, 0};
        } else map_opaque_visible = {};
        if (!blend_triangles.empty() && p.show_map) {
            // This frame's fence has completed: its host-visible index buffer may be
            // rewritten without touching the other frame in flight.
            std::span<const BlendTriangle> candidates(blend_triangles);
            if (frame_cull || map_residency_on) {
                cull_clusters(map_blend_clusters, map_blend_groups, view, cull_options, map_blend_visible);
                visible_blend_scratch.clear();
                for (const auto& r : map_blend_visible.ranges)
                    visible_blend_scratch.insert(visible_blend_scratch.end(), blend_triangles.begin() + r.first / 3,
                                                 blend_triangles.begin() + (r.first + r.count) / 3);
                candidates = visible_blend_scratch;
            }
            const auto& vp = p.view_projection;
            const auto& skater = p.skater_middle; // (known with the dynamic shadows on)
            const float skater_w = skater[3] > 0.f ? vp[3] * skater[0] + vp[7] * skater[1] + vp[11] * skater[2] + vp[15] : -INFINITY;
            const auto sorted = sort_blend_triangles(candidates, vp, &map_blend_behind, skater_w);
            map_blend_drawn = static_cast<std::uint32_t>(sorted.size());
            Buffer& b = sorted_blend[frame];
            void* mapped = nullptr;
            check(vkMapMemory(device, b.memory, 0, b.size, 0, &mapped), "vkMapMemory(blend indices)");
            std::memcpy(mapped, sorted.data(), sorted.size() * sizeof(std::uint32_t));
            vkUnmapMemory(device, b.memory);
        }
        read_render_stats(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cull_start).count(), recorded_calls,
                          recorded_items);

        // Dynamic board/actor stream: this frame's fence has completed, so its
        // host-visible buffer may be rewritten. Both the shadow casters and the
        // scene's board pass read it.
        std::int32_t board_base = 0;
        const bool dynamic_board = p.show_board && !p.board_vertices.empty();
        if (dynamic_board) {
            if (p.board_vertices.size() != model_vertex_count || model_vertex_first > INT32_MAX)
                throw std::invalid_argument("Dynamic board vertex count/base differs from upload");
            Buffer& buffer = board_vertices[frame];
            const VkDeviceSize size = p.board_vertices.size_bytes();
            if (buffer.size < size) {
                destroy(buffer);
                buffer = make_buffer_device_mapped(size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
                board_stale[frame] = true;
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, buffer.memory, 0, size, 0, &mapped), "vkMapMemory(board)");
            auto& pending = board_pending[frame];
            if (board_stale[frame] || board_filled_count[frame] != p.board_vertices.size()) {
                std::memcpy(mapped, p.board_vertices.data(), static_cast<std::size_t>(size));
            } else { // only the ranges written since this slot was filled (merged, in order)
                std::sort(pending.begin(), pending.end());
                const std::size_t n = p.board_vertices.size();
                std::size_t i = 0;
                while (i < pending.size()) {
                    std::size_t first = pending[i].first, end = std::size_t{pending[i].first} + pending[i].second;
                    for (++i; i < pending.size() && pending[i].first <= end; ++i) end = std::max(end, std::size_t{pending[i].first} + pending[i].second);
                    end = std::min(end, n);
                    if (first < end)
                        std::memcpy(static_cast<assets::SkateVertex*>(mapped) + first, p.board_vertices.data() + first, (end - first) * sizeof(assets::SkateVertex));
                }
            }
            static const bool verify_upload = [] { char* v = nullptr; std::size_t l = 0; const bool on = _dupenv_s(&v, &l, "SKATE3_VERIFY_BOARD_UPLOAD") == 0 && v && *v == '1'; std::free(v); return on; }();
            if (verify_upload && std::memcmp(mapped, p.board_vertices.data(), static_cast<std::size_t>(size)) != 0)
                std::cout << "BOARD_UPLOAD_MISMATCH slot " << frame << " vertices " << p.board_vertices.size() << '\n';
            vkUnmapMemory(device, buffer.memory);
            pending.clear();
            board_stale[frame] = false;
            board_filled_count[frame] = p.board_vertices.size();
            board_base = -static_cast<std::int32_t>(model_vertex_first);
        }
        fit_world_shadow_frame(p.world_shadow);
        fit_park_shadow_frame(p.park_shadow);
        write_shadow_uniform(p);

        VkCommandBuffer cb = commands[frame];
        check(vkResetCommandBuffer(cb, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cb, &begin), "vkBeginCommandBuffer");
        stream_record(cb); // world texture streaming: copies + this frame's descriptor writes, before any bind
        ++checkpoint_frame;
        const auto checkpoint = [&](std::uintptr_t pass) { // HOST diagnostic (report_checkpoints): marker = frame * 64 + pass
            if (cmd_set_checkpoint) cmd_set_checkpoint(cb, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(checkpoint_frame * 64 + pass)));
            if (passes_pool && pass < pass_marks) { // SKATE3_GPU_PASSES
                vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, passes_pool, static_cast<std::uint32_t>(frame * pass_marks + pass));
                passes_written[frame][pass] = true;
            }
        };
        if (passes_pool) { read_passes(); vkCmdResetQueryPool(cb, passes_pool, frame * pass_marks, pass_marks); }
        checkpoint(0);
        if (!pending_copies.empty() || (!prop_vertex_updates.empty() && prop_vertices.buffer)) { // upload_deferred, then
            // update_dynamic_prop_vertices: in place, ahead of every pass. The barriers' first scopes hold the earlier frames' commands
            // on this queue (frames in flight still reading the buffers) and this frame's copies: no host wait.
            VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            before.srcAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
            before.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr);
            for (auto& c : pending_copies) { // a copy for a buffer replaced since (a later upload) is dropped
                if (c.target == prop_vertices.buffer || c.target == prop_indices.buffer) {
                    const VkBufferCopy region{0, 0, c.size};
                    vkCmdCopyBuffer(cb, c.staging.buffer, c.target, 1, &region);
                }
                retired[frame].push_back(c.staging);
            }
            pending_copies.clear();
            if (prop_vertices.buffer) for (const auto& [offset, bytes] : prop_vertex_updates)
                for (std::size_t at = 0; at < bytes.size(); at += 65536) {
                    const auto n = std::min<std::size_t>(65536, bytes.size() - at); // vkCmdUpdateBuffer: <= 65536 bytes, multiples of 4
                    vkCmdUpdateBuffer(cb, prop_vertices.buffer, offset + at, n, bytes.data() + at);
                }
            VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            after.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &after, 0, nullptr, 0, nullptr);
            prop_vertex_updates.clear();
        }
        read_timing();
        if (timing_pool) {
            vkCmdResetQueryPool(cb, timing_pool, frame * 3, 3);
            vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timing_pool, frame * 3);
            timing_written[frame] = true;
        }
        if (stats_pool) {
            vkCmdResetQueryPool(cb, stats_pool, frame, 1);
            vkCmdBeginQuery(cb, stats_pool, frame, 0);
            stats_written[frame] = true;
        }

        checkpoint(1);
        // ---- Skate 3 shadow passes (always recorded so the atlases hold valid layouts) ----
        // HOST: only the dynamic world-space board/actor stream casts. The hat casts none (it sits after the caster
        // counts of the actor ranges, VisualMapData::actor_*_caster_count): TU3 keeps the Create-A-Skater hat out of its
        // shadow passes.
        const bool casters = p.shadows.enabled && dynamic_board && map_set;
        FrameParams caster_frame;
        const FrameParams& shadow_frame = casters ? p : caster_frame;
        // Park worlds (S+0 = 1, 827FC4D0 R): the near cascades 0 / 1 list only the shadow-view entities with a character type bit
        // (0x2F80: the skater with his board, pedestrians, vehicles, NIS / CAS characters), cascade 2 none; DMOs and terrain pieces
        // (eEntTypDynObj 0x42) go to the far set instead.
        const bool park_near = park_shadow.park;
        record_shadow_passes(cb, shadow_frame, [&](VkCommandBuffer c, std::uint32_t tile) {
            if (park_near && tile == 2) return;
            const VkDeviceSize origin = 0;
            vkCmdBindVertexBuffers(c, 0, 1, &board_vertices[frame].buffer, &origin);
            vkCmdBindIndexBuffer(c, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
            const std::span<const IndexRun> excluded = tile < 3 ? std::span<const IndexRun>(actor_excluded_tile[tile]) : std::span<const IndexRun>{};
            const auto stream = [&](std::uint32_t count, std::uint32_t first) {
                for_each_unexcluded(first, count, excluded, [&](std::uint32_t f, std::uint32_t n) { vkCmdDrawIndexed(c, n, 1, f, board_base, 0); });
            };
            if (board_opaque_indices) stream(board_opaque_indices, board_opaque_first);
            if (board_blend_indices) stream(board_blend_indices, board_blend_first);
            if (p.board_stream_includes_actor) {
                if (actor_opaque_casters) stream(actor_opaque_casters, actor_opaque_first);
                if (actor_blend_casters) stream(actor_blend_casters, actor_blend_first);
                if (actor_hair_indices) stream(actor_hair_indices, actor_hair_first);
            }
            if (!park_near && prop_indices.count && prop_vertices.count) { // object dropper props cast too (they are dynamic world geometry)
                vkCmdBindVertexBuffers(c, 0, 1, &prop_vertices.buffer, &origin);
                vkCmdBindIndexBuffer(c, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                // Each run with its effect's `shadow` technique (827FC8E8: FRONT culling, or the alpha-tested pass; research/SHADOWS.md
                // 10), over the leading caster indices; record_shadow_atlas rebinds the FRONT pipeline per tile.
                const VkPipeline alpha = shadow_alpha_solid() ? VK_NULL_HANDLE : shadow_alpha_caster_pipeline();
                const std::uint32_t frame_offset = static_cast<std::uint32_t>(frame * shadow_uniform_stride);
                for (CullRun run : prop_shadow_runs) {
                    if (run.first >= prop_caster_indices) break;
                    run.count = std::min(run.count, prop_caster_indices - run.first);
                    if (!run.cull_back && !alpha) run.cull_back = true; // as before without the alpha pass: one FRONT-culled draw
                    draw_caster_run(c, run, alpha, frame_offset);
                }
                vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_caster_pipeline);
            }
        }, [&](VkCommandBuffer c, std::uint32_t) {
            // The far set's casters (both tiles): the merged skate.Park objects' triangles, then the whole dynamic props buffer (the
            // dropper's DMOs and the live park's pieces / objects / held items), each run with its technique's cull mode.
            // HOST diagnostic: SKATE3_PARK_FAR_CASTERS=0 draws none (the atlas stays cleared: every far tap lit).
            static const bool no_far_casters = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_PARK_FAR_CASTERS") == 0 && v && *v == '0'; std::free(v); return on; }();
            if (no_far_casters) return;
            const VkDeviceSize origin = 0;
            // The alpha-tested runs (environmentparkalphatest / alphatestdynamicobject) with their `shadow` pixel program
            // (research/SHADOWS.md 10); HOST diagnostic SKATE3_SHADOW_ALPHA_SOLID=1 draws them solid as before (round 12).
            const VkPipeline alpha = shadow_alpha_solid() ? VK_NULL_HANDLE : shadow_alpha_caster_pipeline();
            const std::uint32_t frame_offset = static_cast<std::uint32_t>(frame * shadow_uniform_stride);
            vkCmdBindVertexBuffers(c, 0, 1, &map_vertices.buffer, &origin);
            vkCmdBindIndexBuffer(c, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
            for (const CullRun& run : park_shadow_runs) draw_caster_run(c, run, alpha, frame_offset);
            if (prop_indices.count && prop_vertices.count && !prop_shadow_runs.empty()) {
                vkCmdBindVertexBuffers(c, 0, 1, &prop_vertices.buffer, &origin);
                vkCmdBindIndexBuffer(c, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                for (const CullRun& run : prop_shadow_runs) draw_caster_run(c, run, alpha, frame_offset);
            }
        });
        checkpoint(2);
        record_world_shadow_pass(cb); // after the cascades and their blur, as in 827F82F8
        checkpoint(3);

        // ---- skate.Park location ribbons: vertices, and the stencil-128 mark their `*_maskstencil` techniques test ----
        // TU3 (RECOVERED, research/park_editor/remaining.md 6.3): the VI render 0x827AFC80 runs after SceneRenderView::Render, so the
        // stencil it tests holds the items' 128 (0x14D5E4F4 / 0x1202B885, deferred multi-pass keys after every single-pass key) and
        // the 128 of the foreground ribbons (0xA885326F / 0x9802B3D5 pass 0, 8307DDB8) drawn before it. HOST: the port's stencil is a
        // colour mark made outside the scene pass, so the ribbons get it here, before the scene: the items' two ranges and every
        // foreground ribbon (INFERRED order: TU3 marks a foreground ribbon when its own darken / default pass draws; a maskstencil
        // ribbon earlier in the list draws its darken pass before a later foreground ribbon's mark). Nothing here needs the scene
        // depth (both states are depth ALWAYS); the full mark is redrawn after the scene pass for the post effects.
        // RibbonBatch::spline_block: TU3's spline_defaultVS on the GPU (ribbon_spline.vert) with the frame's SplineBlock buffer.
        const bool spline_vs_ready = ribbon_spline_vs_layout && ribbon_spline_vs_mark_pipeline && spline_block_sets[frame] &&
                                     !p.ribbon_splines.empty();
        const auto spline_vs = [&](const RibbonBatch& batch) { return batch.spline_block != 0xFFFFFFFFu; };
        const auto drawable = [&](const RibbonBatch& batch) {
            if (batch.first_vertex + batch.vertex_count > p.ribbons.size()) return false;
            return !spline_vs(batch) || (spline_vs_ready && batch.spline_block < p.ribbon_splines.size() && batch.strip < 3u);
        };
        bool spline_ribbons = false, foreground_ribbons = false;
        for (const RibbonBatch& batch : p.ribbon_batches) {
            if (batch.program == RibbonProgram::indicator || batch.program == RibbonProgram::particle || !drawable(batch)) continue;
            spline_ribbons = true;
            foreground_ribbons = foreground_ribbons || batch.depth_stencil == RibbonDepthStencil::foreground;
        }
        spline_ribbons = spline_ribbons && ribbon_spline_layout && ribbon_mark_pipeline && ui_set && blur_images[1];
        foreground_ribbons = foreground_ribbons && spline_ribbons;
        if (!p.ribbons.empty() && ui_set) { // the ribbon vertices, before any pass that draws them
            Buffer& rb = ribbon_vertices[frame];
            const VkDeviceSize need = p.ribbons.size_bytes();
            if (rb.size < need) {
                destroy(rb);
                rb = make_buffer(std::max<VkDeviceSize>(need * 2, 64 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, rb.memory, 0, need, 0, &mapped), "vkMapMemory(ribbons)");
            std::memcpy(mapped, p.ribbons.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, rb.memory);
        }
        if (spline_vs_ready && ui_set) { // the spline_defaultVS constants (one SplineBlock per location ribbon), set 2 of the frame
            Buffer& sb = spline_blocks[frame];
            const VkDeviceSize need = p.ribbon_splines.size_bytes();
            if (sb.size < need) {
                destroy(sb);
                sb = make_buffer(std::max<VkDeviceSize>(need * 2, 64 * 1024), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, sb.memory, 0, need, 0, &mapped), "vkMapMemory(spline blocks)");
            std::memcpy(mapped, p.ribbon_splines.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, sb.memory);
            const VkDescriptorBufferInfo block_info{sb.buffer, 0, VK_WHOLE_SIZE};
            const VkWriteDescriptorSet block_write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, spline_block_sets[frame], 0, 0, 1,
                                                   VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &block_info, nullptr};
            vkUpdateDescriptorSets(device, 1, &block_write, 0, nullptr);
        }
        // pad = the SplineBlock index * 4 + the i_spline_pos_offset pair (RibbonBatch::spline_block / strip) for ribbon_spline.vert
        struct RibbonPush { float view_projection[16]; std::uint32_t sampler_id, program, mask, pad; };
        const auto draw_ribbon_marks = [&](VkCommandBuffer c) { // the foreground ribbons' stencil 128 (8307DDB8) into the colour mark
            const VkDeviceSize origin = 0;
            vkCmdBindVertexBuffers(c, 0, 1, &ribbon_vertices[frame].buffer, &origin);
            RibbonPush rp{};
            std::memcpy(rp.view_projection, p.view_projection.data(), sizeof rp.view_projection);
            int bound = -1; // 0 ribbon_mark_pipeline, 1 the spline_defaultVS strip version
            for (const RibbonBatch& batch : p.ribbon_batches) {
                if (batch.program == RibbonProgram::indicator || batch.program == RibbonProgram::particle ||
                    batch.depth_stencil != RibbonDepthStencil::foreground ||
                    !drawable(batch) || !batch.vertex_count) continue;
                if (spline_vs(batch)) {
                    if (bound != 1) {
                        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_spline_vs_mark_pipeline);
                        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_spline_vs_layout, 2, 1, &spline_block_sets[frame], 0, nullptr);
                        bound = 1;
                    }
                    rp.pad = batch.spline_block * 4u + batch.strip;
                    vkCmdPushConstants(c, ribbon_spline_vs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
                } else {
                    if (bound != 0) {
                        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_mark_pipeline);
                        bound = 0;
                    }
                    rp.pad = 0;
                    vkCmdPushConstants(c, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
                }
                vkCmdDraw(c, batch.vertex_count, 1, batch.first_vertex, 0);
            }
        };
        if (spline_ribbons) {
            image_barrier(cb, blur_images[1], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo pre_mark{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            pre_mark.imageView = blur_views[1];
            pre_mark.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            pre_mark.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // the stencil clear: 0
            pre_mark.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo pre_mark_rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            pre_mark_rendering.renderArea = {{0, 0}, internal};
            pre_mark_rendering.layerCount = 1;
            pre_mark_rendering.colorAttachmentCount = 1;
            pre_mark_rendering.pColorAttachments = &pre_mark;
            vkCmdBeginRendering(cb, &pre_mark_rendering);
            const VkViewport mark_viewport{0.f, 0.f, static_cast<float>(internal.width), static_cast<float>(internal.height), 0.f, 1.f};
            const VkRect2D mark_scissor{{0, 0}, internal};
            vkCmdSetViewport(cb, 0, 1, &mark_viewport);
            vkCmdSetScissor(cb, 0, 1, &mark_scissor);
            if (p.show_map && prop_indices.count && prop_vertices.count && map_set && park_mask_pipeline) { // the items (as below)
                const VkDeviceSize origin = 0;
                const std::uint32_t mark_offset = static_cast<std::uint32_t>(frame * shadow_uniform_stride);
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_mask_pipeline);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_layout, 0, 2, map_bind_sets().data(), 1, &mark_offset);
                vkCmdBindVertexBuffers(cb, 0, 1, &prop_vertices.buffer, &origin);
                vkCmdBindIndexBuffer(cb, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                PushConstants mark_push{};
                std::memcpy(mark_push.view_projection, p.view_projection.data(), sizeof mark_push.view_projection);
                mark_push.camera_position[0] = p.camera_position.x;
                mark_push.camera_position[1] = p.camera_position.y;
                mark_push.camera_position[2] = p.camera_position.z;
                mark_push.mode[0] = 0; // 0x14D5E4F4: unculled (830782DC)
                const VkShaderStageFlags mark_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
                vkCmdPushConstants(cb, map_layout, mark_stages, 0, sizeof mark_push, &mark_push);
                if (prop_ranges.foreground_first > prop_ranges.outline_first)
                    vkCmdDrawIndexed(cb, prop_ranges.foreground_first - prop_ranges.outline_first, 1, prop_ranges.outline_first, 0, 0);
                if (prop_indices.count > prop_ranges.foreground_stencil_first) {
                    mark_push.mode[0] = 1; // 0x1202B885: the effect's rasterizer
                    vkCmdPushConstants(cb, map_layout, mark_stages, 0, sizeof mark_push, &mark_push);
                    vkCmdDrawIndexed(cb, prop_indices.count - prop_ranges.foreground_stencil_first, 1, prop_ranges.foreground_stencil_first, 0, 0);
                }
            }
            if (foreground_ribbons) draw_ribbon_marks(cb);
            vkCmdEndRendering(cb);
            image_barrier(cb, blur_images[1], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }

        // ---- Scene: every pass renders at the internal resolution ----
        // Internal targets are shared by frames in flight: order after the previous
        // frame's present blit or upscale pass / capture copy and depth tests.
        image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT,
                      VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (msaa_image)
            image_barrier(cb, msaa_image, VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        image_barrier(cb, depth_image, VK_IMAGE_ASPECT_DEPTH_BIT,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

        VkRenderingAttachmentInfo colour{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        colour.imageView = colour_view;
        colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colour.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colour.clearValue.color = {{p.clear_colour[0], p.clear_colour[1], p.clear_colour[2], 1.f}};
        if (msaa_image) {
            colour.imageView = msaa_view;
            colour.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; // only the resolved image is used after the pass
            colour.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            colour.resolveImageView = colour_view;
            colour.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = depth_view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth.clearValue.depthStencil = {0.f, 0}; // reverse-Z: 0 is infinitely far
        // Park worlds (post-effect set 286, record_park_postfx): the post effects read the scene depth (f_depth_texture): kept when
        // single-sampled, resolved into park_depth_image when multisampled.
        const bool park_post = park_post_on(p);
        if (!park_post) park_prev_valid = false; // the blur matrices restart from a still camera when set 286 resumes
        if (park_post) {
            if (!msaa_image) depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            else if (park_depth_image) {
                image_barrier(cb, park_depth_image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT,
                              VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                              VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
                depth.resolveMode = park_depth_resolve;
                depth.resolveImageView = park_depth_view;
                depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            }
        }
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, internal};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &colour;
        rendering.pDepthAttachment = &depth;
        checkpoint(4);
        vkCmdBeginRendering(cb, &rendering);

        const VkViewport viewport{0.f, 0.f, static_cast<float>(internal.width), static_cast<float>(internal.height), 0.f, 1.f};
        const VkRect2D scissor{{0, 0}, internal};
        vkCmdSetViewport(cb, 0, 1, &viewport);
        vkCmdSetScissor(cb, 0, 1, &scissor);

        PushConstants push{};
        std::memcpy(push.view_projection, p.view_projection.data(), sizeof push.view_projection);
        push.camera_position[0] = p.camera_position.x;
        push.camera_position[1] = p.camera_position.y;
        push.camera_position[2] = p.camera_position.z;
        push.mode[0] = static_cast<std::uint32_t>(p.colour);
        push.mode[1] = static_cast<std::uint32_t>(p.wire);
        push.mode[2] = p.picked_triangle;
        push.mode[3] = static_cast<std::uint32_t>(p.filter);
        push.extra[0] = p.filter_value;
        const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        const VkDeviceSize zero = 0;
        if (!p.backdrop.empty() && gizmo_pipeline && ui_set) {
            // ==== skater photo ==== the photo's background (TU3 82790158: Clear, then the background texture drawn white into the
            // crop rect, before the skater; research/CAS_SKATER_PHOTO.md 3): first in the scene pass, with the scene-compatible
            // SimpleDraw pipeline (texel x vertex colour, z test + z write, FE alpha blend). The host places the quad far behind
            // the skater, so the skater (blended hair included) draws over it.
            Buffer& bb = backdrop_vertices[frame];
            const VkDeviceSize need = p.backdrop.size_bytes();
            if (bb.size < need) {
                destroy(bb);
                bb = make_buffer(std::max<VkDeviceSize>(need, 4 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, bb.memory, 0, need, 0, &mapped), "vkMapMemory(backdrop)");
            std::memcpy(mapped, p.backdrop.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, bb.memory);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gizmo_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
            vkCmdBindVertexBuffers(cb, 0, 1, &bb.buffer, &zero);
            struct { float view_projection[16]; std::uint32_t sampler_id, pad[3]; } bp{};
            std::memcpy(bp.view_projection, push.view_projection, sizeof bp.view_projection);
            vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof bp, &bp);
            vkCmdDraw(cb, static_cast<std::uint32_t>(p.backdrop.size()), 1, 0, 0);
        }
        if ((p.show_map || p.show_skater || p.show_board) && map_set && map_vertices.count) {
            PushConstants map_push = push;
            map_push.mode[0] = static_cast<std::uint32_t>(p.map_view);
            // reference cube mip bias log2(width / 640), from the width of the 16:9 frame at this height (internal.width at 16:9)
            map_push.extra[0] = (internal.height * 16u + 4u) / 9u;
            map_push.extra[1] = std::bit_cast<std::uint32_t>(p.exposure);
            map_push.extra[2] = std::bit_cast<std::uint32_t>(p.world_exposure * p.user_exposure); // HOST user exposure (x1 = retail)
            map_push.extra[3] = p.glass_response ? 1u : 0u;
            vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
            vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
            const std::uint32_t frame_offset = static_cast<std::uint32_t>(frame * shadow_uniform_stride);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_layout, 0, 2, map_bind_sets().data(), 1, &frame_offset);
            // Opaque ranges, after binding map_opaque_pipeline (dynamic cull mode): each run with TU3's cull state, in index order.
            const auto draw_opaque = [&](const std::vector<CullRun>& runs, std::int32_t vertex_offset) {
                for (const CullRun& run : runs) {
                    vkCmdSetCullMode(cb, run.cull_back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE);
                    vkCmdDrawIndexed(cb, run.count, 1, run.first, vertex_offset, 0);
                }
            };
            const DynamicPropRanges pr = prop_ranges; // clamped to the uploaded count
            if (p.show_map) {
                checkpoint(5);
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_opaque_pipeline);
                vkCmdPushConstants(cb, map_layout, stages, 0, sizeof map_push, &map_push);
                if (map_opaque_indices && !frame_cull && !map_residency_on) draw_opaque(map_opaque_runs, 0);
                else if (map_opaque_indices) {
                    // The visible ranges, in index order, one indirect call per run of one cull mode (or per range without
                    // multi-draw indirect).
                    const auto& ranges = map_opaque_visible.ranges;
                    for (std::size_t r = 0; r < ranges.size();) {
                        std::size_t end = r + 1;
                        while (end < ranges.size() && ranges[end].cull_back == ranges[r].cull_back) ++end;
                        vkCmdSetCullMode(cb, ranges[r].cull_back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE);
                        const VkDeviceSize stride = sizeof(VkDrawIndexedIndirectCommand);
                        if (multi_draw_indirect)
                            vkCmdDrawIndexedIndirect(cb, map_indirect[frame].buffer, r * stride, static_cast<std::uint32_t>(end - r), static_cast<std::uint32_t>(stride));
                        else
                            for (std::size_t k = r; k < end; ++k) vkCmdDrawIndexedIndirect(cb, map_indirect[frame].buffer, k * stride, 1, static_cast<std::uint32_t>(stride));
                        r = end;
                    }
                }
                { // HOST diagnostic (SKATE3_DMO_DRAW_TRACE=1): the props' draw counts whenever they differ from the frame before
                    static const bool trace = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_DMO_DRAW_TRACE") == 0 && v && *v != '0'; std::free(v); return on; }();
                    static std::array<std::uint32_t, 7> last{~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
                    const std::array<std::uint32_t, 7> now{prop_vertices.buffer ? prop_vertices.count : 0u, prop_indices.buffer ? prop_indices.count : 0u, pr.ghost_first,
                                                           pr.highlight_first, pr.outline_first, pr.foreground_first, pr.foreground_stencil_first};
                    if (trace && now != last) {
                        std::printf("PROP_DRAW renderer frame %llu: %u vertices, %u indices; default [0, %u), ghost [%u, %u), highlight / outline / foreground / stencil from %u / %u / %u / %u\n",
                                    static_cast<unsigned long long>(checkpoint_frame), now[0], now[1], now[2], now[2], now[3], now[3], now[4], now[5], now[6]);
                        last = now;
                    }
                }
                checkpoint(6);
                if (prop_indices.count && prop_vertices.count) { // object dropper props, then the map buffers again
                    vkCmdBindVertexBuffers(cb, 0, 1, &prop_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                    // the default ranges unculled: map.frag drops the back faces of the materials TU3 culls (as for the blend pass)
                    vkCmdSetCullMode(cb, VK_CULL_MODE_NONE);
                    if (pr.ghost_first) vkCmdDrawIndexed(cb, pr.ghost_first, 1, 0, 0, 0); // the default range ends where `ghost` starts
                    // skate.Park `highlight` (rasterizer 830782DC) and 0x14D5E4F4 pass 1 (8307DDC4: the usual depth test, rasterizer
                    // 830782DC): both unculled, default shading (map.frag adds i_params[1] for the highlight vertices).
                    if (pr.foreground_first > pr.highlight_first) {
                        vkCmdSetCullMode(cb, VK_CULL_MODE_NONE);
                        vkCmdDrawIndexed(cb, pr.foreground_first - pr.highlight_first, 1, pr.highlight_first, 0, 0);
                    }
                    vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                }
            }
            // Indices [first, end) of the map's sorted blended triangles (camera-dependent stable far-to-near order, a presentation
            // approximation), unculled (map.frag drops the culled materials' back faces).
            const auto map_blend = [&](std::size_t first, std::size_t end) {
                if (!p.show_map || !map_blend_indices || end <= first) return;
                vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
                vkCmdBindIndexBuffer(cb, sorted_blend[frame].buffer, 0, VK_INDEX_TYPE_UINT32);
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_blend_pipeline);
                vkCmdPushConstants(cb, map_layout, stages, 0, sizeof map_push, &map_push);
                vkCmdDrawIndexed(cb, static_cast<std::uint32_t>(end - first), 1, static_cast<std::uint32_t>(first), 0, 0);
                vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
            };
            // The actor / board ranges (the skater model's materials: character programs) use the character variant's pipelines. Two goes:
            // `solid` what writes depth (the opaque ranges, cac_alpha), then the see-through rest (hair included).
            const auto characters = [&](bool solid) {
                PushConstants char_push = map_push;
                const auto use = [&](VkPipeline pipeline) {
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof char_push, &char_push);
                };
                const auto actor = [&](const auto& runs, const auto& draw) { // runs: opaque ranges with TU3's cull state; draw: (count, first)
                    const std::uint32_t depth_n = char_blend_depth_pipeline ? actor_blend_depth_indices : 0u; // cac_alpha first, with depth write
                    if (solid) {
                        use(char_opaque_pipeline);
                        if (actor_opaque_indices) runs(actor_opaque_runs);
                        if (depth_n) { use(char_blend_depth_pipeline); draw(depth_n, actor_blend_first); }
                        return;
                    }
                    if (actor_blend_indices > depth_n) { use(char_blend_pipeline); draw(actor_blend_indices - depth_n, actor_blend_first + depth_n); }
                    if (actor_hair_indices)
                        for (const VkPipeline faces : {hair_back_faces, hair_front_faces}) { use(faces); draw(actor_hair_indices, actor_hair_first); }
                };
                if (p.show_skater && !p.board_stream_includes_actor) {
                    vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
                    std::memcpy(char_push.view_projection, p.skater_view_projection.data(), sizeof char_push.view_projection);
                    actor([&](const auto& runs) { draw_opaque(runs, 0); }, [&](std::uint32_t count, std::uint32_t first) { vkCmdDrawIndexed(cb, count, 1, first, 0, 0); });
                }
                if (!p.show_board) return;
                vkCmdBindVertexBuffers(cb, 0, 1, dynamic_board ? &board_vertices[frame].buffer : &map_vertices.buffer, &zero);
                std::memcpy(char_push.view_projection, p.board_view_projection.data(), sizeof char_push.view_projection);
                // The stream's ranges without the living-world instances left out this frame (actor_excluded_scene).
                const auto stream = [&](std::uint32_t count, std::uint32_t first) {
                    for_each_unexcluded(first, count, actor_excluded_scene, [&](std::uint32_t f, std::uint32_t n) { vkCmdDrawIndexed(cb, n, 1, f, board_base, 0); });
                };
                const auto stream_runs = [&](const std::vector<CullRun>& runs) {
                    for (const CullRun& run : runs) {
                        vkCmdSetCullMode(cb, run.cull_back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE);
                        stream(run.count, run.first);
                    }
                };
                if (solid && board_opaque_indices) { use(char_opaque_pipeline); stream_runs(board_opaque_runs); }
                if (!solid && board_blend_indices) { use(char_blend_pipeline); stream(board_blend_indices, board_blend_first); }
                if (p.board_stream_includes_actor && !p.board_vertices.empty()) actor(stream_runs, stream);
            };
            // The map's blended triangles write no depth (a parked car's tyres with their alpha edge, glass, water), so they draw after what
            // the characters write depth with and cover what is behind them. The characters' see-through parts write none either: they go
            // between the blends behind the skater (his hair in front of a shop window) and those in front.
            checkpoint(10);
            characters(true);
            checkpoint(7);
            map_blend(0, map_blend_behind);
            if (p.show_map) {
                // ==== DMO ghost ==== open-world DMOs fading with distance (`ghost` 0xEFCD14BE, DynamicPropRanges [ghost_first,
                // highlight_first); 0x827C1188, research/park_editor/remaining.md 6.2.5): a two-pass technique, so 0x827FAF50 draws it
                // after every single-pass key (the world): pass 0 depth only, then pass 1 blended with the usual depth test (pc.mode.w = 1:
                // map.frag's alpha test of 8307DE9C). INFERRED: the order against the `foreground` items' passes (TU3 interleaves the
                // multi-pass keys' pass 0s, then their pass 1s, by sort key); the port draws the ghosts' two passes first.
                checkpoint(8);
                if (prop_indices.count && prop_vertices.count && pr.highlight_first > pr.ghost_first && dmo_ghost_depth_pipeline && dmo_ghost_blend_pipeline) {
                    const std::uint32_t n = pr.highlight_first - pr.ghost_first;
                    vkCmdBindVertexBuffers(cb, 0, 1, &prop_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                    PushConstants ghost_push = map_push;
                    ghost_push.mode[3] = 0u;
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dmo_ghost_depth_pipeline);
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof ghost_push, &ghost_push);
                    vkCmdDrawIndexed(cb, n, 1, pr.ghost_first, 0, 0);
                    ghost_push.mode[3] = 1u;
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dmo_ghost_blend_pipeline);
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof ghost_push, &ghost_push);
                    vkCmdDrawIndexed(cb, n, 1, pr.ghost_first, 0, 0);
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof map_push, &map_push);
                    vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                }
            }
            checkpoint(11);
            characters(false);
            map_blend(map_blend_behind, map_blend_drawn);
            if (p.show_map) {
                // skate.Park `foreground` (item states 3 / 4, techniques 0xDE8E9032 / 0x1202B885; both ranges): pass 0 depth ALWAYS with
                // depth write (8307DDB0 / 8307DDB8), pass 1 the usual LESSEQUAL test with write (8307DDB4 / 8307DDBC), the effect's
                // rasterizer (map.frag drops the culled materials' back faces), opaque. INFERRED: the order relative to the world (TU3's
                // technique keeps the entity's sort layer, 827A5A78; research/park_editor/remaining.md 6.2.2); the port draws it last, over
                // the glass and the characters too, as its stencil mark covers its whole silhouette.
                checkpoint(9);
                if (prop_indices.count && prop_vertices.count && prop_indices.count > pr.foreground_first && park_foreground_pipeline) {
                    const std::uint32_t n = prop_indices.count - pr.foreground_first;
                    vkCmdBindVertexBuffers(cb, 0, 1, &prop_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_foreground_pipeline);
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof map_push, &map_push);
                    vkCmdDrawIndexed(cb, n, 1, pr.foreground_first, 0, 0);
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_opaque_pipeline);
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof map_push, &map_push);
                    vkCmdSetCullMode(cb, VK_CULL_MODE_NONE);
                    vkCmdDrawIndexed(cb, n, 1, pr.foreground_first, 0, 0);
                    vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                }
            }
        }
        checkpoint(12);
        if (p.show_collision && collision.count) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, collision_pipeline);
            vkCmdPushConstants(cb, layout, stages, 0, sizeof push, &push);
            vkCmdBindVertexBuffers(cb, 0, 1, &collision.buffer, &zero);
            vkCmdDraw(cb, collision.count, 1, 0, 0);
        }
        // Debug lines for this frame: the frame's fence was waited above, so its buffer is free.
        const std::size_t debug_vertices = p.debug_tested.size() + p.debug_on_top.size();
        if (debug_vertices) {
            Buffer& db = debug_lines[frame];
            const VkDeviceSize need = debug_vertices * sizeof(LineVertex);
            if (db.size < need) {
                if (debug_mapped[frame]) vkUnmapMemory(device, db.memory);
                destroy(db);
                db = make_buffer(std::max<VkDeviceSize>(need * 2, 64 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                check(vkMapMemory(device, db.memory, 0, VK_WHOLE_SIZE, 0, &debug_mapped[frame]), "vkMapMemory(debug lines)");
            }
            auto* out = static_cast<LineVertex*>(debug_mapped[frame]);
            std::copy(p.debug_tested.begin(), p.debug_tested.end(), out);
            std::copy(p.debug_on_top.begin(), p.debug_on_top.end(), out + p.debug_tested.size());
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lines_pipeline);
            vkCmdPushConstants(cb, layout, stages, 0, sizeof push, &push);
            vkCmdBindVertexBuffers(cb, 0, 1, &db.buffer, &zero);
            if (!p.debug_tested.empty()) {
                vkCmdSetDepthTestEnable(cb, VK_TRUE);
                vkCmdDraw(cb, static_cast<std::uint32_t>(p.debug_tested.size()), 1, 0, 0);
            }
        }
        if (p.show_gizmos && lines.count) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lines_pipeline);
            vkCmdPushConstants(cb, layout, stages, 0, sizeof push, &push);
            vkCmdSetDepthTestEnable(cb, p.gizmos_on_top ? VK_FALSE : VK_TRUE);
            vkCmdBindVertexBuffers(cb, 0, 1, &lines.buffer, &zero);
            vkCmdDraw(cb, lines.count, 1, 0, 0);
        }
        if (!p.debug_on_top.empty()) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lines_pipeline);
            vkCmdPushConstants(cb, layout, stages, 0, sizeof push, &push);
            vkCmdSetDepthTestEnable(cb, VK_FALSE);
            vkCmdBindVertexBuffers(cb, 0, 1, &debug_lines[frame].buffer, &zero);
            vkCmdDraw(cb, static_cast<std::uint32_t>(p.debug_on_top.size()), 1,
                      static_cast<std::uint32_t>(p.debug_tested.size()), 0);
        }
        checkpoint(13);
        if (!p.ribbons.empty() && ribbon_blend && ribbon_add && ui_set) { // visual-indicator ribbons after the world
            // (uploaded before the scene pass, with the skate.Park ribbons' stencil-128 mark)
            Buffer& rb = ribbon_vertices[frame];
            const std::size_t texture_count = ui_textures.size() - 1;
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
            vkCmdBindVertexBuffers(cb, 0, 1, &rb.buffer, &zero);
            bool spline_sets_bound = false;
            for (const RibbonBatch& batch : p.ribbon_batches) {
                if (!drawable(batch)) continue;
                // texture 0xFFFFFFFF = ui_textures[0] (white): the shader samples images[texture + 1] (the skate.Park axis gizmo)
                if (batch.vertex_count && p.ribbons[batch.first_vertex].texture >= texture_count && p.ribbons[batch.first_vertex].texture != 0xFFFFFFFFu) continue;
                RibbonPush rp{};
                std::memcpy(rp.view_projection, push.view_projection, sizeof rp.view_projection);
                rp.sampler_id = batch.wrapped ? 1u : 0u;
                if (batch.program == RibbonProgram::particle) { // retail particles (TU3 0x82799418, before the VI ribbons)
                    if (!particle_pipeline) continue;
                    if (spline_sets_bound) {
                        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
                        spline_sets_bound = false;
                    }
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, particle_pipeline);
                    vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
                    vkCmdDraw(cb, batch.vertex_count, 1, batch.first_vertex, 0);
                    continue;
                }
                if (batch.program != RibbonProgram::indicator) {
                    // skate.Park location ribbons (0x827AFBE8, pass 0 of the technique 0x827AEF08 chose): the batches arrive in TU3's
                    // order (every ribbon's darken-family pass, then every ribbon's default-family pass: 0x827AFC80's two loops).
                    if (!spline_ribbons) continue;
                    if (!spline_sets_bound) {
                        const VkDescriptorSet sets[2] = {ui_set, blur_sets[1]}; // the mark, SHADER_READ_ONLY since the pass above
                        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_spline_layout, 0, 2, sets, 0, nullptr);
                        spline_sets_bound = true;
                    }
                    const bool fg = batch.depth_stencil == RibbonDepthStencil::foreground;
                    const int program = batch.program == RibbonProgram::spline_darken ? 1 : 0;
                    rp.program = static_cast<std::uint32_t>(batch.program);
                    rp.mask = batch.depth_stencil == RibbonDepthStencil::mask_stencil ? 1u : 0u;
                    if (spline_vs(batch)) { // spline_defaultVS: the Spline's stream as one triangle strip (0x827B2200)
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_spline_vs_pipelines[program][fg ? 1 : 0]);
                        // sets 0 / 1 as bound above (the same set layouts and push range: compatible); set 2 the frame's blocks
                        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_spline_vs_layout, 2, 1, &spline_block_sets[frame], 0, nullptr);
                        rp.pad = batch.spline_block * 4u + batch.strip;
                        vkCmdPushConstants(cb, ribbon_spline_vs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
                        vkCmdDraw(cb, batch.vertex_count, 1, batch.first_vertex, 0);
                        rp.pad = 0;
                        continue;
                    }
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_spline_pipelines[program][fg ? 1 : 0]);
                    vkCmdPushConstants(cb, ribbon_spline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
                    vkCmdDraw(cb, batch.vertex_count, 1, batch.first_vertex, 0);
                    continue;
                }
                if (spline_sets_bound) { // back to the follow-trail layout
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
                    spline_sets_bound = false;
                }
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, batch.additive ? ribbon_add : ribbon_blend);
                vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rp, &rp);
                vkCmdDraw(cb, batch.vertex_count, 1, batch.first_vertex, 0);
            }
            if (spline_sets_bound) vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
        }
        checkpoint(14);
        if (!p.park_gizmo.empty() && gizmo_pipeline && ui_set) {
            // The skate.Park axis gizmo (TU3 0x8277F838): RenderMan's frame 0x827FF7D0 draws it into the scene render target after
            // SceneRenderView::Render (the whole sorted list, VI splines included), before RenderTarget::End and the post effects
            // (827F53B0: bloom, edge pass, uber, FE blur): "PostFX::End" (827EDDB8) is the scene target's Begin + clear (RECOVERED,
            // research/park_editor/remaining.md 6.4). SimpleDraw quads, z test and z write, alpha blend, no culling.
            Buffer& gb = gizmo_vertices[frame];
            const VkDeviceSize need = p.park_gizmo.size_bytes();
            if (gb.size < need) {
                destroy(gb);
                gb = make_buffer(std::max<VkDeviceSize>(need * 2, 64 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, gb.memory, 0, need, 0, &mapped), "vkMapMemory(gizmo)");
            std::memcpy(mapped, p.park_gizmo.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, gb.memory);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gizmo_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
            vkCmdBindVertexBuffers(cb, 0, 1, &gb.buffer, &zero);
            struct { float view_projection[16]; std::uint32_t sampler_id, pad[3]; } gp{};
            std::memcpy(gp.view_projection, push.view_projection, sizeof gp.view_projection);
            vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof gp, &gp);
            vkCmdDraw(cb, static_cast<std::uint32_t>(p.park_gizmo.size()), 1, 0, 0);
        }
        if (!p.scene_overlay.empty() && overlay_pipeline && ui_set) { // ==== replay-camera-menu ==== the tint quad 0x827FE770
            Buffer& ob = overlay_vertices[frame];
            const VkDeviceSize need = p.scene_overlay.size_bytes();
            if (ob.size < need) {
                destroy(ob);
                ob = make_buffer(std::max<VkDeviceSize>(need, 4 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, ob.memory, 0, need, 0, &mapped), "vkMapMemory(overlay)");
            std::memcpy(mapped, p.scene_overlay.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, ob.memory);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
            vkCmdBindVertexBuffers(cb, 0, 1, &ob.buffer, &zero);
            struct { float view_projection[16]; std::uint32_t sampler_id, pad[3]; } op{};
            for (int i = 0; i < 4; ++i) op.view_projection[i * 5] = 1.f; // identity: the vertices are clip-space
            vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof op, &op);
            vkCmdDraw(cb, static_cast<std::uint32_t>(p.scene_overlay.size()), 1, 0, 0);
        }
        checkpoint(15);
        if (!p.park_labels.empty() && label_pipeline && ui_set &&
            p.park_labels.front().texture < ui_textures.size() - 1) {
            // The skate.Park ribbon labels: 0x8277F838 draws them (0x82869488) after the gizmo, inside the same gate, into the scene
            // target (RECOVERED, research/park_editor/remaining.md 6.3.2): cFont glyph quads at the label's depth, z test + z write,
            // alpha blend, no culling (font technique 0x77D60133).
            Buffer& lb = label_vertices[frame];
            const VkDeviceSize need = p.park_labels.size_bytes();
            if (lb.size < need) {
                destroy(lb);
                lb = make_buffer(std::max<VkDeviceSize>(need * 2, 64 * 1024), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, lb.memory, 0, need, 0, &mapped), "vkMapMemory(labels)");
            std::memcpy(mapped, p.park_labels.data(), static_cast<std::size_t>(need));
            vkUnmapMemory(device, lb.memory);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, label_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
            vkCmdBindVertexBuffers(cb, 0, 1, &lb.buffer, &zero);
            struct { float view_projection[16]; std::uint32_t sampler_id; float aspect; std::uint32_t pad[2]; } lp{};
            std::memcpy(lp.view_projection, push.view_projection, sizeof lp.view_projection);
            lp.sampler_id = 0; // clamp
            lp.aspect = static_cast<float>(internal.width) / static_cast<float>(internal.height);
            vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof lp, &lp);
            vkCmdDraw(cb, static_cast<std::uint32_t>(p.park_labels.size()), 1, 0, 0);
        }
        vkCmdEndRendering(cb); // scene (resolved into colour_image when multisampled)
        checkpoint(16);
        // The stencil-128 silhouettes (HOST: a colour mark in blur_images[1], free until the FE blur; bloom does not touch it) of the
        // items in technique 0x14D5E4F4 `selectededges` (states 2 / 5) and 0x1202B885 (state 4), read by
        // postfx_edgedetectstencilPS (PostFX 0x827F7928, active effect 0x200 = RenderMan+0xDDF) and by the masked FE blur
        // (`hBlurMasked`, PostFX 0x827F7270 with +0xCDE = RenderMan+0xDDE). The edge pass adds its colour to the resolved scene; TU3
        // runs it before its uber pass (827F50B0), the port before bloom.
        const ScreenBlur& fe_blur = p.park_items.blur.enabled ? p.park_items.blur : p.screen_blur;
        const bool fe_blur_on = fe_blur.enabled && (fe_blur.radius[0] >= 0.01f || fe_blur.radius[1] >= 0.01f || fe_blur.noise);
        const bool masked_blur = fe_blur_on && fe_blur.masked && masked_blur_pipeline;
        const bool park_props = p.show_map && prop_indices.count && prop_vertices.count && map_set && park_mask_pipeline;
        // The foreground location ribbons' stencil 128 (8307DDB8) is in the mark too: TU3's edge pass outlines a held marker's ribbon in
        // RenderMan+0xE00, which 0x827AEF08 sets for `foreground_noblur` ribbons (selection[3] red, else selection[0]).
        const bool edge_pass = p.park_items.outline && park_edge_pipeline &&
                               ((park_props && prop_ranges.foreground_first > prop_ranges.outline_first) || foreground_ribbons);
        if (edge_pass || masked_blur || park_post) {
            image_barrier(cb, blur_images[1], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                          VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo mark{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            mark.imageView = blur_views[1];
            mark.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            mark.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // the stencil clear: 0
            mark.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            if (park_post) {
                // Set 286 reads the stencil (postfx_visualfxPS / postfx_uberPS): the scene depth goes read-only (sampled, and the
                // depth test of the characters' stencil-255 mark), then the characters (8307DDAC) before the items (whose
                // 0x14D5E4F4 / 0x1202B885 pass 0 TU3 draws after every single-pass key, depth ALWAYS: they win).
                const VkImage scene_depth = msaa_image ? park_depth_image : depth_image;
                image_barrier(cb, scene_depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                              VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                              VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                              VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                              VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                              VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
                if (park_char_mark_pipeline && (p.show_skater || p.show_board) && map_set && map_vertices.count) {
                    VkRenderingAttachmentInfo scene_depth_ro{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                    scene_depth_ro.imageView = msaa_image ? park_depth_view : depth_view;
                    scene_depth_ro.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
                    scene_depth_ro.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    scene_depth_ro.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
                    VkRenderingInfo chars{VK_STRUCTURE_TYPE_RENDERING_INFO};
                    chars.renderArea = {{0, 0}, internal};
                    chars.layerCount = 1;
                    chars.colorAttachmentCount = 1;
                    chars.pColorAttachments = &mark;
                    chars.pDepthAttachment = &scene_depth_ro;
                    vkCmdBeginRendering(cb, &chars);
                    vkCmdSetViewport(cb, 0, 1, &viewport);
                    vkCmdSetScissor(cb, 0, 1, &scissor);
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_char_mark_pipeline);
                    const std::uint32_t char_offset = static_cast<std::uint32_t>(frame * shadow_uniform_stride);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_layout, 0, 2, map_bind_sets().data(), 1, &char_offset);
                    vkCmdBindVertexBuffers(cb, 0, 1, &map_vertices.buffer, &zero);
                    vkCmdBindIndexBuffer(cb, map_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                    PushConstants char_push = push;
                    const auto ranges = [&](std::int32_t base, bool board) { // the scene pass's skater / board draws
                        // The stream (base != 0) without this frame's left-out living-world instances, as the scene pass.
                        const std::span<const IndexRun> excluded = base ? std::span<const IndexRun>(actor_excluded_scene) : std::span<const IndexRun>{};
                        const auto draw = [&](std::uint32_t count, std::uint32_t first) {
                            for_each_unexcluded(first, count, excluded, [&](std::uint32_t f, std::uint32_t n) { vkCmdDrawIndexed(cb, n, 1, f, base, 0); });
                        };
                        for (const CullRun& run : board ? board_opaque_runs : actor_opaque_runs) draw(run.count, run.first);
                        if (board ? board_blend_indices : actor_blend_indices)
                            draw(board ? board_blend_indices : actor_blend_indices, board ? board_blend_first : actor_blend_first);
                        if (!board && actor_hair_indices) draw(actor_hair_indices, actor_hair_first);
                    };
                    if (p.show_skater && !p.board_stream_includes_actor) {
                        std::memcpy(char_push.view_projection, p.skater_view_projection.data(), sizeof char_push.view_projection);
                        vkCmdPushConstants(cb, map_layout, stages, 0, sizeof char_push, &char_push);
                        ranges(0, false);
                    }
                    if (p.show_board) {
                        if (dynamic_board) vkCmdBindVertexBuffers(cb, 0, 1, &board_vertices[frame].buffer, &zero);
                        std::memcpy(char_push.view_projection, p.board_view_projection.data(), sizeof char_push.view_projection);
                        vkCmdPushConstants(cb, map_layout, stages, 0, sizeof char_push, &char_push);
                        ranges(board_base, true); // material_character `default_skateboard` (I: the character effects)
                        if (p.board_stream_includes_actor && !p.board_vertices.empty()) ranges(board_base, false);
                    }
                    vkCmdEndRendering(cb);
                    mark.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                }
            }
            VkRenderingInfo mark_rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            mark_rendering.renderArea = {{0, 0}, internal};
            mark_rendering.layerCount = 1;
            mark_rendering.colorAttachmentCount = 1;
            mark_rendering.pColorAttachments = &mark;
            vkCmdBeginRendering(cb, &mark_rendering);
            if (park_props) {
                vkCmdSetViewport(cb, 0, 1, &viewport);
                vkCmdSetScissor(cb, 0, 1, &scissor);
                const std::uint32_t mark_offset = static_cast<std::uint32_t>(frame * shadow_uniform_stride);
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_mask_pipeline);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, map_layout, 0, 2, map_bind_sets().data(), 1, &mark_offset);
                vkCmdBindVertexBuffers(cb, 0, 1, &prop_vertices.buffer, &zero);
                vkCmdBindIndexBuffer(cb, prop_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
                PushConstants mark_push = push;
                mark_push.mode[0] = 0; // 0x14D5E4F4: unculled (830782DC)
                vkCmdPushConstants(cb, map_layout, stages, 0, sizeof mark_push, &mark_push);
                if (prop_ranges.foreground_first > prop_ranges.outline_first)
                    vkCmdDrawIndexed(cb, prop_ranges.foreground_first - prop_ranges.outline_first, 1, prop_ranges.outline_first, 0, 0);
                if (prop_indices.count > prop_ranges.foreground_stencil_first) {
                    mark_push.mode[0] = 1; // 0x1202B885: the effect's rasterizer
                    vkCmdPushConstants(cb, map_layout, stages, 0, sizeof mark_push, &mark_push);
                    vkCmdDrawIndexed(cb, prop_indices.count - prop_ranges.foreground_stencil_first, 1, prop_ranges.foreground_stencil_first, 0, 0);
                }
            }
            if (foreground_ribbons) { // the VI ribbons (0x827AFC80) come after the scene view: their 128 over the characters' 255
                vkCmdSetViewport(cb, 0, 1, &viewport);
                vkCmdSetScissor(cb, 0, 1, &scissor);
                draw_ribbon_marks(cb);
            }
            vkCmdEndRendering(cb);
            image_barrier(cb, blur_images[1], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        if (edge_pass && !park_post) { // set 286: record_park_postfx draws it on the offscreen target (827F7928's +0xEC)
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo scene{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            scene.imageView = colour_view;
            scene.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            scene.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            scene.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo edge_rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            edge_rendering.renderArea = {{0, 0}, internal};
            edge_rendering.layerCount = 1;
            edge_rendering.colorAttachmentCount = 1;
            edge_rendering.pColorAttachments = &scene;
            vkCmdBeginRendering(cb, &edge_rendering);
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, park_edge_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, blur_layout, 0, 1, &blur_sets[1], 0, nullptr); // the mark
            // f_EdgeOffset = (w / width, w / height): w target pixels at 720 lines; HOST: scaled with the internal height so the
            // outline keeps its on-screen width at other resolutions (the console target is 1280 x 720).
            const float edge = std::max(1.f, std::round(p.park_items.edge_pixels * static_cast<float>(internal.height) / 720.f));
            const auto& oc = p.park_items.outline_colour;
            const float edge_push[8] = {edge, edge, 0.f, 0.f, oc[0], oc[1], oc[2], oc[3]};
            vkCmdPushConstants(cb, blur_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof edge_push, edge_push);
            vkCmdDraw(cb, 3, 1, 0, 0);
            vkCmdEndRendering(cb);
        }
        checkpoint(17);
        if (park_post) { // set 286 (park worlds): bloom, effect 0x100, effect 8, the edge pass, the full uber
            record_bloom(cb, p, false);
            record_park_postfx(cb, p, edge_pass);
        } else if((p.bloom.enabled||p.bloom.native_output)&&p.map_view==MapView::lit)record_bloom(cb,p);
        if (!offscreen) record_video_screen(cb);
        if (p.lens.enabled && fisheye_pipeline && fisheye_scene_written && !vignette_textures.empty()) {
            // TU3's fisheye final pass (PostFX sub_827EE180, postfx_basictex_fisheyePS): the scene is copied and drawn back warped
            // with the lens vignette, after the post effects and before the FE blur / UI (research/PARTY_PLAY.md section 13).
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            image_barrier(cb, blur_images[0], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT,
                          VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageCopy lens_copy{};
            lens_copy.srcSubresource = lens_copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            lens_copy.extent = {internal.width, internal.height, 1};
            vkCmdCopyImage(cb, colour_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, blur_images[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &lens_copy);
            image_barrier(cb, blur_images[0], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo lens_attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            lens_attachment.imageView = colour_view;
            lens_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            lens_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            lens_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo lens_rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            lens_rendering.renderArea = {{0, 0}, internal};
            lens_rendering.layerCount = 1;
            lens_rendering.colorAttachmentCount = 1;
            lens_rendering.pColorAttachments = &lens_attachment;
            vkCmdBeginRendering(cb, &lens_rendering);
            const VkViewport lens_viewport{0.f, 0.f, static_cast<float>(internal.width), static_cast<float>(internal.height), 0.f, 1.f};
            const VkRect2D lens_scissor{{0, 0}, internal};
            vkCmdSetViewport(cb, 0, 1, &lens_viewport);
            vkCmdSetScissor(cb, 0, 1, &lens_scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, fisheye_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, fisheye_layout, 0, 1, &fisheye_set, 0, nullptr);
            float lens_push[12];
            for (int i = 0; i < 4; ++i) { lens_push[i] = p.lens.vignette_uv_offset[i]; lens_push[4 + i] = p.lens.warp[i]; lens_push[8 + i] = p.lens.tint[i]; }
            vkCmdPushConstants(cb, fisheye_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof lens_push, lens_push);
            vkCmdDraw(cb, 3, 1, 0, 0);
            vkCmdEndRendering(cb);
        }
        if (!p.bones.empty() && !p.bone_indices.empty() && bone_pipeline && ui_set && p.bone_texture + 1ull < ui_textures.size()) { // ==== Hall of Meat ====
            Buffer& bb = bone_buffers[frame];
            const VkDeviceSize vertex_bytes = p.bones.size_bytes(), need = vertex_bytes + p.bone_indices.size_bytes();
            if (bb.size < need) {
                destroy(bb);
                bb = make_buffer(need + need / 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            void* mapped = nullptr;
            check(vkMapMemory(device, bb.memory, 0, need, 0, &mapped), "vkMapMemory(bones)");
            std::memcpy(mapped, p.bones.data(), static_cast<std::size_t>(vertex_bytes));
            std::memcpy(static_cast<std::byte*>(mapped) + vertex_bytes, p.bone_indices.data(), p.bone_indices.size_bytes());
            vkUnmapMemory(device, bb.memory);
            if (!bone_depth_image)
                make_image(render_size, depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                           bone_depth_image, bone_depth_memory, bone_depth_view);
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            constexpr auto depth_stages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
            image_barrier(cb, bone_depth_image, VK_IMAGE_ASPECT_DEPTH_BIT, depth_stages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_UNDEFINED, depth_stages,
                          VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo bone_colour{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            bone_colour.imageView = colour_view;
            bone_colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            bone_colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            bone_colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingAttachmentInfo bone_depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            bone_depth.imageView = bone_depth_view;
            bone_depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
            bone_depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // reverse-Z: 0 = the far plane
            bone_depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            VkRenderingInfo bone_pass{VK_STRUCTURE_TYPE_RENDERING_INFO};
            bone_pass.renderArea = {{0, 0}, internal};
            bone_pass.layerCount = 1;
            bone_pass.colorAttachmentCount = 1;
            bone_pass.pColorAttachments = &bone_colour;
            bone_pass.pDepthAttachment = &bone_depth;
            vkCmdBeginRendering(cb, &bone_pass);
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, bone_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ribbon_layout, 0, 1, &ui_set, 0, nullptr);
            struct { float view_projection[16], eye[3]; std::uint32_t texture; } bone_push{};
            std::memcpy(bone_push.view_projection, push.view_projection, sizeof bone_push.view_projection);
            bone_push.eye[0] = p.camera_position.x; bone_push.eye[1] = p.camera_position.y; bone_push.eye[2] = p.camera_position.z;
            bone_push.texture = p.bone_texture;
            vkCmdPushConstants(cb, ribbon_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof bone_push, &bone_push);
            vkCmdBindVertexBuffers(cb, 0, 1, &bb.buffer, &zero);
            vkCmdBindIndexBuffer(cb, bb.buffer, vertex_bytes, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cb, static_cast<std::uint32_t>(p.bone_indices.size()), 1, 0, 0, 0);
            vkCmdEndRendering(cb);
        }
        if (fe_blur_on) {
            // Retail sub_827D3740: copy the scene, hBlur into [1], vBlur back into the scene target,
            // both passes multiplying by the tint. The UI then draws on top. Masked (PostFX 0x827F7270, +0xCDE): `hBlurMasked` from
            // the copy and the stencil-128 mark straight into the scene target (its `vBlurMasked` pass is a copy).
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            image_barrier(cb, blur_images[0], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT,
                          VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageCopy copy{};
            copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.extent = {internal.width, internal.height, 1};
            vkCmdCopyImage(cb, colour_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, blur_images[0],
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            image_barrier(cb, blur_images[0], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            constexpr float tap = 0.0003125f; // blur_h/vBlurPS literal step per radius unit
            // The literal is a UV step of the 16:9 frame: the horizontal one keeps the 720-line scale off 16:9 (x1 at 16:9).
            const float blur_u = frame_x_scale({internal.width, internal.height});
            if (masked_blur) {
                image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                              VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                blur_pass(cb, masked_blur_set, colour_view, internal, fe_blur.radius[0] * tap * blur_u, 0.f, fe_blur.tint, true);
            } else {
                image_barrier(cb, blur_images[1], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                              VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                blur_pass(cb, blur_sets[0], blur_views[1], internal, fe_blur.radius[0] * tap * blur_u, 0.f, fe_blur.tint);
                image_barrier(cb, blur_images[1], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                              VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                blur_pass(cb, blur_sets[1], colour_view, internal, 0.f, fe_blur.radius[1] * tap, fe_blur.tint, false, &fe_blur);
            }
        }
        if (!p.ui.vertices.empty()) {
            // UI pass: single-sampled over the resolved (and possibly blurred) scene, no depth.
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo ui_colour{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            ui_colour.imageView = colour_view;
            ui_colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            ui_colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            ui_colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo ui_rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ui_rendering.renderArea = {{0, 0}, internal};
            ui_rendering.layerCount = 1;
            ui_rendering.colorAttachmentCount = 1;
            ui_rendering.pColorAttachments = &ui_colour;
            checkpoint(18);
            vkCmdBeginRendering(cb, &ui_rendering);
            vkCmdSetViewport(cb, 0, 1, &viewport);
            vkCmdSetScissor(cb, 0, 1, &scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_layout, 0, 1, &ui_set, 0, nullptr);
            vkCmdSetDepthTestEnable(cb, VK_FALSE);
            vkCmdBindVertexBuffers(cb, 0, 1, &ui_vertices[frame].buffer, &zero);
            for (const UiBatch& batch : p.ui.batches) {
                const std::uint32_t sampler_id = batch.wrapped ? 1u : 0u;
                vkCmdPushConstants(cb, ui_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof sampler_id, &sampler_id);
                vkCmdDraw(cb, batch.vertex_count, 1, batch.first_vertex, 0);
            }
            vkCmdEndRendering(cb);
        }

        image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                      VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

        // Capture is the internal image itself (unscaled, independent of the window)
        // unless Capture::window asks for the presented image below.
        if (capture && !capture_window) {
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {internal.width, internal.height, 1};
            vkCmdCopyImageToBuffer(cb, colour_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
        }

        checkpoint(19);
        // ---- Presentation only: fit the internal image into the window ----
        // Identity copy when sizes match (match_output), linear when reducing
        // (supersampled fixed mode). Enlarging follows options.upscale: nearest (the
        // true internal pixels), a linear blit, or the bicubic pass (present.frag).
        if (timing_pool) vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, timing_pool, frame * 3 + 1);
        VkPipelineStageFlags2 swapchain_wait_stage = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; // the submit's wait on image_available
        if (!offscreen) { // ==== skater photo ==== an off-screen draw never touches the swapchain image
        const Rect fit = fit_preserving_aspect(render_size, {extent.width, extent.height});
        const bool bars = fit.width != extent.width || fit.height != extent.height;
        const bool enlarge = fit.width > internal.width || fit.height > internal.height;
        const bool bicubic = enlarge && options.upscale == UpscaleFilter::bicubic && !image_views.empty();
        present_path = bicubic ? "bicubic" : enlarge ? (options.upscale == UpscaleFilter::nearest ? "nearest" : "linear")
                     : fit.width < internal.width ? "reduce" : "copy";
        // The swapchain image's first access, which waits for image_available.
        const VkPipelineStageFlags2 present_stage = bicubic ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        VkAccessFlags2 present_access = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        VkImageLayout present_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        if (bicubic) {
            if (present_format != colour_format) {
                if (present_pipeline) { vkDeviceWaitIdle(device); vkDestroyPipeline(device, present_pipeline, nullptr); }
                present_pipeline = make_fullscreen_pipeline(present_frag_spv, colour_format, "present upscale");
                present_format = colour_format;
            }
            present_access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
            present_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            image_barrier(cb, colour_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                          VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            image_barrier(cb, images[index], VK_IMAGE_ASPECT_COLOR_BIT, present_stage, 0, VK_IMAGE_LAYOUT_UNDEFINED,
                          present_stage, present_access, present_layout);
            VkRenderingAttachmentInfo target{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            target.imageView = image_views[index];
            target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            target.loadOp = bars ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            target.clearValue.color = {{0.f, 0.f, 0.f, 1.f}};
            VkRenderingInfo upscale{VK_STRUCTURE_TYPE_RENDERING_INFO};
            upscale.renderArea = {{0, 0}, extent};
            upscale.layerCount = 1;
            upscale.colorAttachmentCount = 1;
            upscale.pColorAttachments = &target;
            vkCmdBeginRendering(cb, &upscale);
            const VkViewport window_viewport{static_cast<float>(fit.x), static_cast<float>(fit.y), static_cast<float>(fit.width),
                                             static_cast<float>(fit.height), 0.f, 1.f};
            const VkRect2D window_scissor{{fit.x, fit.y}, {fit.width, fit.height}};
            vkCmdSetViewport(cb, 0, 1, &window_viewport);
            vkCmdSetScissor(cb, 0, 1, &window_scissor);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, present_pipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, blur_layout, 0, 1, &present_set, 0, nullptr);
            vkCmdDraw(cb, 3, 1, 0, 0);
            vkCmdEndRendering(cb);
        } else {
            image_barrier(cb, images[index], VK_IMAGE_ASPECT_COLOR_BIT, present_stage, 0, VK_IMAGE_LAYOUT_UNDEFINED,
                          present_stage, present_access, present_layout);
            if (bars) {
                const VkClearColorValue black{{0.f, 0.f, 0.f, 1.f}};
                const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCmdClearColorImage(cb, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
                VkMemoryBarrier2 clear_then_blit{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
                clear_then_blit.srcStageMask = clear_then_blit.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
                clear_then_blit.srcAccessMask = clear_then_blit.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.memoryBarrierCount = 1;
                dep.pMemoryBarriers = &clear_then_blit;
                vkCmdPipelineBarrier2(cb, &dep);
            }
            VkImageBlit blit{};
            blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {static_cast<std::int32_t>(internal.width), static_cast<std::int32_t>(internal.height), 1};
            blit.dstOffsets[0] = {fit.x, fit.y, 0};
            blit.dstOffsets[1] = {fit.x + static_cast<std::int32_t>(fit.width), fit.y + static_cast<std::int32_t>(fit.height), 1};
            const VkFilter filter = enlarge ? (options.upscale == UpscaleFilter::nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR)
                                            : (fit.width < internal.width ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
            vkCmdBlitImage(cb, colour_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, images[index],
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);
        }
        if (capture_window) {
            image_barrier(cb, images[index], VK_IMAGE_ASPECT_COLOR_BIT, present_stage, present_access, present_layout,
                          VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {extent.width, extent.height, 1};
            vkCmdCopyImageToBuffer(cb, images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
            image_barrier(cb, images[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0,
                          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        } else {
            image_barrier(cb, images[index], VK_IMAGE_ASPECT_COLOR_BIT, present_stage, present_access, present_layout,
                          VK_PIPELINE_STAGE_2_NONE, 0, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
        swapchain_wait_stage = present_stage;
        } // !offscreen
        checkpoint(20);
        if (timing_pool) vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, timing_pool, frame * 3 + 2);
        if (stats_pool) vkCmdEndQuery(cb, stats_pool, frame);
        check(vkEndCommandBuffer(cb), "vkEndCommandBuffer");

        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = image_available[frame];
        wait.stageMask = swapchain_wait_stage; // first swapchain access is the clear/blit or the upscale pass
        VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        signal.semaphore = offscreen ? VK_NULL_HANDLE : render_finished[index];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cmd.commandBuffer = cb;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = offscreen ? 0 : 1; // off screen: no swapchain image was acquired, none is presented
        submit.pWaitSemaphoreInfos = offscreen ? nullptr : &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &cmd;
        submit.signalSemaphoreInfoCount = offscreen ? 0 : 1;
        submit.pSignalSemaphoreInfos = offscreen ? nullptr : &signal;
        last_record_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - record_began).count();
        const VkResult submitted = vkQueueSubmit2(queue, 1, &submit, in_flight[frame]);
        if (submitted == VK_ERROR_DEVICE_LOST) report_checkpoints("vkQueueSubmit2");
        check(submitted, "vkQueueSubmit2");
        ++stream_frame_counter; // world texture streaming: the retire clock (stream_frame_begin)

        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &render_finished[index];
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain;
        present.pImageIndices = &index;
        const auto presenting = timing_pool ? timing_clock::now() : timing_clock::time_point{};
        const VkResult presented = offscreen ? VK_SUCCESS : vkQueuePresentKHR(queue, &present);
        if (timing_pool) {
            if (timing_intervals) {
                timing_queue_present_ms += timing_since(presenting);
                timing_draw_ms += timing_since(draw_began);
            }
            timing_last_draw = draw_began;
        }
        const std::uint32_t submitted_frame = frame;
        frame = (frame + 1) % frames_in_flight;
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) swapchain_dirty = true;
        else check(presented, "vkQueuePresentKHR");

        if (capture) {
            check(vkWaitForFences(device, 1, &in_flight[submitted_frame], VK_TRUE, UINT64_MAX), "vkWaitForFences(capture)");
            void* mapped = nullptr;
            check(vkMapMemory(device, readback.memory, 0, capture_bytes, 0, &mapped), "vkMapMemory(readback)");
            capture->width = captured.width;
            capture->height = captured.height;
            capture->rgba.resize(static_cast<std::size_t>(capture_bytes));
            std::memcpy(capture->rgba.data(), mapped, capture->rgba.size());
            vkUnmapMemory(device, readback.memory);
            // render_format is RGBA; the swapchain may be BGRA.
            const bool bgra = capture_window && (colour_format == VK_FORMAT_B8G8R8A8_UNORM || colour_format == VK_FORMAT_B8G8R8A8_SRGB);
            for (std::size_t i = 0; i < capture->rgba.size(); i += 4) {
                if (bgra) std::swap(capture->rgba[i], capture->rgba[i + 2]);
                capture->rgba[i + 3] = 255;
            }
        }
        return presented == VK_SUCCESS || presented == VK_SUBOPTIMAL_KHR;
    }

    // ==== closing ==== (render/game_closing.hpp) a map pipeline compile still running on worker threads: the start-up compile, a
    // given-up load's
    bool compiling() {
        const auto running = [](std::future<std::array<VkPipeline, mp_count>>& f) {
            return f.valid() && f.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
        };
        return running(prepared_map.pending) || running(load_compile_left);
    }

    ~Impl() {
        if (device) {
            vkDeviceWaitIdle(device);
            destroy_ui();
            if(prepared_map.pending.valid()){ // ==== loading times ==== a start-up compile no map took
                try{for(const auto pipeline:prepared_map.pending.get())if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);}catch(...){}
            }
            if(load_compile_left.valid()){ // ==== closing ==== a given-up load's compile (waited for: the device goes below)
                try{for(const auto pipeline:load_compile_left.get())if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);}catch(...){}
            }
            if(prepared_map.layout)vkDestroyPipelineLayout(device,prepared_map.layout,nullptr);
            if(prepared_map.set_layout)vkDestroyDescriptorSetLayout(device,prepared_map.set_layout,nullptr);
            destroy_visual_map();
            for(auto& [key,texture]:retained_textures)destroy_map_image(texture);
            retained_textures.clear();retained_texture_bytes=0;
            for (std::uint32_t i = 0; i < frames_in_flight; ++i) {
                if (stream_staging_mapped[i]) vkUnmapMemory(device, stream_staging[i].memory);
                destroy(stream_staging[i]);
            }
            for (auto& b : stream_pool) if (b.memory) vkFreeMemory(device, b.memory, nullptr);
            stream_pool.clear();
            for (auto& b : map_texture_pool) if (b.memory) vkFreeMemory(device, b.memory, nullptr);
            map_texture_pool.clear();
            for(auto& [key,pipelines]:retained_map_pipelines)destroy_retained_map_pipelines(pipelines);
            retained_map_pipelines.clear();
            if(map_frame_pool)vkDestroyDescriptorPool(device,map_frame_pool,nullptr); // ==== texture limits ==== map_layout's set 1
            if(map_frame_set_layout)vkDestroyDescriptorSetLayout(device,map_frame_set_layout,nullptr);
            if(map_pipeline_cache)vkDestroyPipelineCache(device,map_pipeline_cache,nullptr);
            for (std::uint32_t i = 0; i < frames_in_flight; ++i) {
                if (debug_mapped[i]) vkUnmapMemory(device, debug_lines[i].memory);
                destroy(ui_vertices[i]);
                destroy(ribbon_vertices[i]);
                destroy(gizmo_vertices[i]);
                destroy(overlay_vertices[i]); // ==== replay-camera-menu ====
                destroy(bone_buffers[i]); // ==== Hall of Meat ====
                destroy(backdrop_vertices[i]); // ==== skater photo ====
                destroy(spline_blocks[i]);
                destroy(label_vertices[i]);
                destroy(debug_lines[i]);
                destroy(board_vertices[i]);
                board_stale[i] = true;
            }
            destroy(collision);
            destroy(lines);
            destroy(prop_vertices); destroy(prop_indices);
            release_pending_uploads();
            destroy(readback);
            for (auto& b : meter) destroy(b);
            if (collision_pipeline) vkDestroyPipeline(device, collision_pipeline, nullptr);
            if(bloom_pipeline)vkDestroyPipeline(device,bloom_pipeline,nullptr);
            if(bloom_layout)vkDestroyPipelineLayout(device,bloom_layout,nullptr);
            if(bloom_pool)vkDestroyDescriptorPool(device,bloom_pool,nullptr);
            if(bloom_set_layout)vkDestroyDescriptorSetLayout(device,bloom_set_layout,nullptr);
            if (blur_pipeline) vkDestroyPipeline(device, blur_pipeline, nullptr);
            if (park_edge_pipeline) vkDestroyPipeline(device, park_edge_pipeline, nullptr);
            destroy_park_postfx();
            if (fisheye_pipeline) vkDestroyPipeline(device, fisheye_pipeline, nullptr);
            if (fisheye_layout) vkDestroyPipelineLayout(device, fisheye_layout, nullptr);
            if (fisheye_pool) vkDestroyDescriptorPool(device, fisheye_pool, nullptr);
            if (fisheye_set_layout) vkDestroyDescriptorSetLayout(device, fisheye_set_layout, nullptr);
            for (Texture& t : vignette_textures) destroy_image(t.image, t.memory, t.view);
            if (masked_blur_pipeline) vkDestroyPipeline(device, masked_blur_pipeline, nullptr);
            if (masked_blur_layout) vkDestroyPipelineLayout(device, masked_blur_layout, nullptr);
            if (masked_blur_pool) vkDestroyDescriptorPool(device, masked_blur_pool, nullptr);
            if (masked_blur_set_layout) vkDestroyDescriptorSetLayout(device, masked_blur_set_layout, nullptr);
            if (present_pipeline) vkDestroyPipeline(device, present_pipeline, nullptr);
            if (timing_pool) vkDestroyQueryPool(device, timing_pool, nullptr);
            if (passes_pool) vkDestroyQueryPool(device, passes_pool, nullptr);
            if (stats_pool) vkDestroyQueryPool(device, stats_pool, nullptr);
            if (blur_layout) vkDestroyPipelineLayout(device, blur_layout, nullptr);
            if (blur_pool) vkDestroyDescriptorPool(device, blur_pool, nullptr);
            if (blur_set_layout) vkDestroyDescriptorSetLayout(device, blur_set_layout, nullptr);
            if (blur_sampler) vkDestroySampler(device, blur_sampler, nullptr);
            if (lines_pipeline) vkDestroyPipeline(device, lines_pipeline, nullptr);
            destroy_shadows();
            if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
            for (std::uint32_t i = 0; i < frames_in_flight; ++i) {
                if (image_available[i]) vkDestroySemaphore(device, image_available[i], nullptr);
                if (in_flight[i]) vkDestroyFence(device, in_flight[i], nullptr);
            }
            if (command_pool) vkDestroyCommandPool(device, command_pool, nullptr);
            destroy_render_targets();
            release_offscreen_targets(); // ==== skater photo ====
            destroy_swapchain_resources();
            if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        if (messenger) {
            auto destroy_messenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroy_messenger) destroy_messenger(instance, messenger, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }
};

VulkanRenderer::VulkanRenderer(NativeWindow window, std::uint32_t width, std::uint32_t height, Options options)
    : impl_(std::make_unique<Impl>(window, width, height, options)) {
    // ==== loading times ==== where a new renderer's start-up goes (LOADING renderer_init)
    auto step_began = std::chrono::steady_clock::now();
    const auto began = step_began;
    std::ostringstream steps;
    const auto step = [&](const char* name) {
        const auto now = std::chrono::steady_clock::now();
        steps << ' ' << name << '=' << std::chrono::duration<double, std::milli>(now - step_began).count();
        step_began = now;
    };
    impl_->create_instance(); step("instance");
    impl_->pick_device(); step("device");
    impl_->create_frames(); step("frames");
    if (!impl_->create_swapchain()) impl_->swapchain_dirty = true;
    step("swapchain");
    // Pipelines target the internal render format, independent of the swapchain.
    impl_->create_pipelines(); step("pipelines");
    // ==== loading times ==== the fixed map layout and the pipeline cache; the compile starts on prepare_map_pipelines() (the host
    // calls it once its loading screen shows: started before the swapchain it slowed the swapchain and the loading screen's
    // first frame), else at the first map that uses the layout.
    // SKATE3_LOADING_AB=old (HOST A/B): the per-map layouts compiled during each load, as before (research/LOADING_TIMES.md)
    bool loading_ab_old = false;
    { char* v = nullptr; std::size_t n = 0; loading_ab_old = _dupenv_s(&v, &n, "SKATE3_LOADING_AB") == 0 && v && std::strcmp(v, "old") == 0; std::free(v); }
    if (impl_->options.prepare_map_pipelines && !loading_ab_old) { impl_->prepare_map_pipelines(); step("map_layout"); }
    std::cout << "LOADING renderer_init ms=" << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() << steps.str() << '\n';
}

// ==== closing ==== (render/game_closing.hpp) While the game closes, a renderer with a map pipeline compile still running is kept
// for the process's end instead of waiting for the driver (~70 s for a cold start-up compile: the
// "frozen" close): the compile's threads use it until the host ends the process (end_process_if_compiles_left).
VulkanRenderer::~VulkanRenderer() {
    if (impl_ && game_closing() && impl_->compiling()) {
        std::cout << "SHUTDOWN renderer kept for the process's end: a map pipeline compile is still running\n";
        note_compiles_left_running();
        (void)impl_.release();
    }
}

void VulkanRenderer::prepare_map_pipelines() { impl_->start_map_pipelines(); }

void VulkanRenderer::upload_collision(std::span<const CollisionVertex> v, const std::function<void()>& progress) {
    impl_->upload(impl_->collision, v.data(), v.size_bytes(), static_cast<std::uint32_t>(v.size()),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,progress);
}
void VulkanRenderer::upload_dynamic_props(std::span<const assets::SkateVertex> v, std::span<const std::uint32_t> i, std::size_t casters,
                                          DynamicPropRanges ranges) {
    impl_->prop_caster_indices = static_cast<std::uint32_t>(std::min(casters, i.size()));
    // The park far set (research/SHADOWS.md 9): every prop / piece of the buffer casts there, in runs of its material's `shadow`
    // technique cull mode, and 827FC4D0's height scan covers them.
    impl_->prop_top = -INFINITY;
    impl_->prop_shadow_runs.clear();
    for (std::size_t k = 0; k + 2 < i.size(); k += 3) {
        if (i[k] >= v.size()) continue;
        const auto material = v[i[k]].material;
        const bool culls = material >= impl_->material_culls_back.size() || impl_->material_culls_back[material];
        for (std::size_t c = 0; c < 3; ++c) if (i[k + c] < v.size()) impl_->prop_top = std::max(impl_->prop_top, v[i[k + c]].position[1]);
        auto& runs = impl_->prop_shadow_runs;
        if (!runs.empty() && runs.back().first + runs.back().count == k && runs.back().cull_back == culls) runs.back().count += 3;
        else runs.push_back({static_cast<std::uint32_t>(k), 3, culls});
    }
    const auto count = static_cast<std::uint32_t>(i.size());
    ranges.foreground_stencil_first = std::min(ranges.foreground_stencil_first, count);
    ranges.foreground_first = std::min(ranges.foreground_first, ranges.foreground_stencil_first);
    ranges.outline_first = std::min(ranges.outline_first, ranges.foreground_first);
    ranges.highlight_first = std::min(ranges.highlight_first, ranges.outline_first);
    ranges.ghost_first = std::min(ranges.ghost_first, ranges.highlight_first); // ==== DMO ghost ====
    impl_->prop_ranges = ranges;
    impl_->prop_vertex_updates.clear(); // they were for the buffer this upload replaces
    impl_->prop_heights.resize(v.size());
    impl_->prop_referenced.assign(v.size(), 0);
    for (std::size_t k = 0; k < v.size(); ++k) impl_->prop_heights[k] = v[k].position[1];
    for (std::size_t k = 0; k + 2 < i.size(); k += 3)
        if (i[k] < v.size()) for (std::size_t c = 0; c < 3; ++c) if (i[k + c] < v.size()) impl_->prop_referenced[i[k + c]] = 1;
    impl_->upload_deferred(impl_->prop_vertices, v.data(), v.size_bytes(), static_cast<std::uint32_t>(v.size()), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    impl_->upload_deferred(impl_->prop_indices, i.data(), i.size_bytes(), static_cast<std::uint32_t>(i.size()), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
}
bool VulkanRenderer::update_dynamic_prop_vertices(std::uint32_t first, std::span<const assets::SkateVertex> v) {
    auto& m = *impl_;
    if (v.empty()) return true;
    if (!m.prop_vertices.buffer || std::size_t{first} + v.size() > m.prop_vertices.count || std::size_t{first} + v.size() > m.prop_heights.size()) return false;
    std::size_t queued = v.size_bytes();
    for (const auto& u : m.prop_vertex_updates) queued += u.second.size();
    if (queued > (8u << 20)) return false; // a large rewrite: the caller re-uploads instead
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(v.data());
    m.prop_vertex_updates.emplace_back(VkDeviceSize{first} * sizeof(assets::SkateVertex), std::vector<std::uint8_t>(bytes, bytes + v.size_bytes()));
    for (std::size_t k = 0; k < v.size(); ++k) m.prop_heights[first + k] = v[k].position[1];
    m.prop_top = -INFINITY;
    for (std::size_t k = 0; k < m.prop_heights.size(); ++k) if (m.prop_referenced[k]) m.prop_top = std::max(m.prop_top, m.prop_heights[k]);
    return true;
}
void VulkanRenderer::upload_lines(std::span<const LineVertex> v) {
    impl_->upload(impl_->lines, v.data(), v.size_bytes(), static_cast<std::uint32_t>(v.size()));
}
void VulkanRenderer::resize(std::uint32_t width, std::uint32_t height) {
    impl_->requested_width = width;
    impl_->requested_height = height;
    impl_->swapchain_dirty = true;
}
bool VulkanRenderer::draw_frame(const FrameParams& p, Capture* capture) { return impl_->draw(p, capture); }
bool VulkanRenderer::draw_offscreen(const FrameParams& p, Extent size, Capture& capture) { // ==== skater photo ====
    // The scene pass only: the passes that read or write other internal-size images (bloom / native output, the FE blurs, the
    // park post effects and edge pass, the UI) are left out, as is anything that would need the swapchain.
    FrameParams q = p;
    q.bloom.enabled = q.bloom.native_output = false;
    q.screen_blur.enabled = false;
    q.park_items.blur.enabled = false;
    q.park_items.outline = false;
    q.ice_postfx = false;
    q.scene_overlay = {};
    q.bones = {};
    q.ui = {};
    capture.window = false;
    const bool drawn = impl_->draw(q, &capture, &size);
    impl_->release_offscreen_targets(); // the read back waited for this draw's fence: the GPU is done with them
    return drawn;
}
VisualMapStats VulkanRenderer::upload_visual_map(const VisualMapData& data, std::span<const assets::SkateTexture> textures, const std::function<void()>& progress) {
    return impl_->upload_visual_map(data, textures, progress);
}
void VulkanRenderer::set_colour_lut_texture(const assets::SkateTexture& t){impl_->set_colour_lut(t);}
void VulkanRenderer::set_board_occlusion_texture(const assets::SkateTexture& t) { impl_->set_board_occlusion(t); }
void VulkanRenderer::set_vignette_texture(const assets::SkateTexture& t) { impl_->set_vignette(t); }
void VulkanRenderer::upload_ui_textures(std::span<const assets::SkateTexture> textures) { impl_->upload_ui_textures(textures); }
void VulkanRenderer::update_ui_texture(std::uint32_t slot,const assets::SkateTexture& texture) { impl_->update_ui_texture(slot,texture); }
bool VulkanRenderer::has_visual_map() const { return impl_->map_set != VK_NULL_HANDLE; }
void VulkanRenderer::stream_map_texture(std::uint32_t id, std::shared_ptr<const assets::GpuTexture> texture) {
    auto& m = *impl_;
    if (!m.map_set || id == 0 || id >= m.textures.size() || id >= m.stream_slots.size()) return;
    if (texture && (texture->faces == 6) != (m.stream_cube_of.count(id) != 0)) return; // a cube copy only into an environment cube's slot
    auto& s = m.stream_slots[id];
    s.wanted = std::move(texture);
    if (!s.queued) { s.queued = true; m.stream_queue.push_back(id); }
}
void VulkanRenderer::flush_streamed_textures() { impl_->flush_stream(); }
VulkanRenderer::StreamedTextureStats VulkanRenderer::streamed_texture_stats() const {
    const auto& m = *impl_;
    StreamedTextureStats s;
    s.map_texture_bytes = m.map_texture_bytes;
    s.streamed_bytes = m.stream_bytes;
    for (const auto& slot : m.stream_slots) s.streamed += slot.image.image != VK_NULL_HANDLE;
    s.queued = m.stream_queue.size();
    s.uploaded_last_frame = m.stream_uploaded_last;
    s.uploaded_total = m.stream_uploaded_total;
    return s;
}
void VulkanRenderer::wait_idle() { vkDeviceWaitIdle(impl_->device); }
const std::string& VulkanRenderer::device_name() const { return impl_->device_name; }
std::uint32_t VulkanRenderer::width() const { return impl_->extent.width; }
std::uint32_t VulkanRenderer::height() const { return impl_->extent.height; }
void VulkanRenderer::set_resolution(const RenderResolution& r) { impl_->options.resolution = r; }
void VulkanRenderer::set_upscale(UpscaleFilter f) { impl_->options.upscale = f; }
UpscaleFilter VulkanRenderer::upscale() const { return impl_->options.upscale; }
const RenderResolution& VulkanRenderer::resolution() const { return impl_->options.resolution; }
Extent VulkanRenderer::render_extent() const {
    if (impl_->render_size.width) return impl_->render_size;
    const Extent output = impl_->extent.width ? Extent{impl_->extent.width, impl_->extent.height}
                                              : Extent{impl_->requested_width, impl_->requested_height};
    return internal_extent(impl_->options.resolution, output);
}
Rect VulkanRenderer::presented_rect() const {
    return fit_preserving_aspect(render_extent(), {impl_->extent.width, impl_->extent.height});
}
std::uint64_t VulkanRenderer::validation_messages() const { return impl_->validation_count; }
std::uint64_t VulkanRenderer::swapchain_recreations() const { return impl_->recreations; }
std::uint32_t VulkanRenderer::msaa_samples() const { return static_cast<std::uint32_t>(impl_->samples); }
float VulkanRenderer::scene_luminance() const { return impl_->luminance; }

} // namespace skate3::render
