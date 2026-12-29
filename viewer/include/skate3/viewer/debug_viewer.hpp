#pragma once
#include "skate3/collision.hpp"
#include "skate3/assets/skater_model.hpp"
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/text_edit.hpp"
#include "skate3/render/debug_draw.hpp"
#include "skate3/render/snapshot.hpp"
#include "skate3/render/vk_renderer.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Embeddable diagnostic viewer for physics / gameplay testing.
//
// The HOST owns the loop and simulation time: it steps its own code, then
// publishes value-copy snapshots and debug geometry, then calls frame(). The
// viewer never advances, mutates or feeds back into simulation; its free-fly /
// follow camera is presentation only.
//
//   skate3::viewer::DebugViewer viewer({.map = "private/University.skate"});
//   while (viewer.frame()) {
//       if (!paused || viewer.key_pressed('N')) step_physics();        // host code
//       viewer.publish(make_snapshot());                               // copies
//       viewer.draw().arrow(contact, contact + normal, debug_colour::yellow);
//   }
namespace skate3::assets { class ParkModelLibrary; }

namespace skate3::viewer {

struct DebugViewerOptions {
    // .skate (visual map + embedded original collision) or .s3collision (collision only).
    std::filesystem::path map = "private/University.s3collision";
    // HOST (skate.Park editor): render-only object maps merged into a .skate map at load (geometry and collision).
    // `rotation` (rows: the object's local axes in world space) when the layout gives one (skate.Park templates tilt pieces), else `yaw`.
    // `tint`: a template piece's stored paint tint (r, g, b), the park programs' i_tint_colour (assets::merge_skate_object).
    // Object dropper (research/OBJECT_DROPPER.md): `retail` is an object read directly from the user's parkassets.big, drawn
    // from its RX2 render mesh and solid through its own retail ClusteredMesh collision; `path` is then unused. With
    // `spawn_relative`, `position` is {right, up, forward} metres from the spawn (`anchor` when set, else the map spawn facing
    // +Z) and `yaw` is added to the anchor yaw; the object is dropped onto the collision below that point (HOST placement).
    struct MapObject {
        std::filesystem::path path; std::array<float, 3> position{}; float yaw{};
        std::optional<std::array<std::array<float, 3>, 3>> rotation;
        std::optional<std::array<float, 3>> tint;
        std::shared_ptr<const assets::DropperObject> retail;
        bool spawn_relative{};
        std::optional<std::array<float, 3>> anchor; float anchor_yaw{};
        // A terrain piece whose collision joins TU3's fused park mesh (skate3/park_collision.hpp). false: it keeps its own mesh
        // (IgnoreFuser pieces such as bushes, and dynamic objects, which TU3 does not fuse).
        bool park_fuse = true;
        // false: not merged into the map's static geometry (a live skate.Park piece the host draws through the dynamic props from
        // the park palette); its collision and grind rails are still added.
        bool static_render = true;
        // false: no collision from the viewer (the host fuses and uploads the live park's collision itself).
        bool collide = true;
    };
    // skate.Park worlds: every model the editor can place (the recipes' converted models), registered with the visual map BEFORE the
    // native world step (materials and textures, textures shared by content, no geometry), so live pieces drawn through the dynamic
    // props get the native park programs. Their park tint is the sentinel (-1, -1, -1): map.frag then takes the piece's own tint
    // from the vertex (native_uv2 = (r8 + 256 g8, b8), see park_tint_uv).
    struct ParkPaletteModel { std::uint64_t arena = 0; std::filesystem::path path; };
    std::vector<ParkPaletteModel> park_palette;
    std::vector<MapObject> map_objects;
    // The archives holding the park models' retail RX2 files (content/parkassets.big, then the DLC packs). A map object whose
    // path stem is a model id (`0x<arena id>`) collides through that model's own RenderWare ClusteredMesh(es) (RX2 0x00080006,
    // edge codes and sidedness as authored), placed with the object's rotation and position, instead of its visible
    // triangles; the visible triangles stay the HOST fallback when no archive holds the model.
    std::vector<std::filesystem::path> park_model_archives;
    // ==== skate.Park ==== the park models read from the game data (assets/park_models.hpp: parkassets.big + the DLC packs). A palette
    // entry / map object whose model id it holds (the palette arena, or a path stem `0x<arena id>`) is loaded from it; the path's
    // converted .skate (tools/park/convert_park_objects.py) is only the HOST fallback for a model it does not hold.
    std::shared_ptr<const assets::ParkModelLibrary> park_models;
    // Comparison path: every piece keeps its own ClusteredMesh instead of TU3's fused park mesh (--park-unfused-collision).
    bool park_unfused_collision = false;
    // ==== park grinds ==== diagnostic (--host-park-grinds): the live park's rails copied into the map's rails at load, as before
    // the placed-spline providers (a later editor commit does not reach them).
    bool park_rails_in_map = false;
    // Object dropper palette: every object the live dropper may place. Their materials / textures join the visual map at load
    // (after the native world step) so live props can use them; dropper_material_base(name) gives each one's first material id.
    std::vector<std::shared_ptr<const assets::DropperObject>> dropper_palette;
    // ==== career story ==== challenge hulls: the asset groups of content/missions.big (and the DLC packs) that hold a
    // challenge's own static geometry (contest ramps and props, cPres_Global.xsf, world space), its collision and grind rails
    // (cSim_Global.xsf). The groups named here are read with the world (assets::load_district on the group's directory):
    // their materials / textures join the visual map before the native world step, their geometry, collision and rails are
    // kept for the game to switch on while the challenge runs (mission_hull). A name no archive holds, or a group without
    // geometry, is skipped. Session notes challenge-props-design.md.
    std::vector<std::string> mission_hulls;
    std::vector<std::filesystem::path> mission_hull_archives; // content/missions.big, then the DLC packs
    std::optional<std::filesystem::path> skater_model;
    // Board-only S3SKTR03 rig (v2 legacy direct bindings also readable).
    // Cannot be combined with the legacy static CAS model.
    std::optional<std::filesystem::path> articulated_board_model;
    // Optional S3SKTR04 skinned character drawn with the articulated board and
    // posed each frame by the host (set_character_joint_poses).
    std::optional<std::filesystem::path> skinned_character_model;
    // Living world actors (pedestrians, AI skaters, vehicles): one skinned bundle path per
    // instance, drawn with the character and posed each frame by the host
    // (set_extra_actor_poses). Instances of one bundle share its materials and textures; an
    // instance without a pose this frame is hidden. Needs the skinned character.
    std::vector<std::filesystem::path> extra_actor_models;
    // ==== contests ==== the people in the stands: more instances after those (index extra_actor_count() and up, which does not count
    // them: a replay does not record them). Instances of one model with the same `colours` (1 and up) share a look, all share its textures.
    struct CrowdActor { std::filesystem::path model; int colours = 1; };
    std::vector<CrowdActor> crowd_actors;
    // Optional S3MATX01 normal/roughness maps (tools/material_maps.py); when set,
    // the articulated board and skinned character use the dynamically lit path.
    std::optional<std::filesystem::path> material_maps;
    std::optional<std::filesystem::path> native_material_maps; // original equations' explicit input bank/raw maps
    std::array<std::uint32_t, 7> board_part_body_ids{};
    std::array<render::Mat4, 7> board_inverse_rest{};
    std::array<render::Mat4, 2> board_truck_frames{};
    float board_truck_rest_height{};
    // Retail board shadow (postfx_deck_AO) and dynamic CSM shadows (research/SHADOWS.md).
    // Their inputs come from the user's disc data: the folder holding db.big and
    // miscboot.big. Without it both stay off and the reason is printed.
    bool board_shadow = true;
    bool dynamic_shadows = true;
    std::optional<std::filesystem::path> game_big_dir;
    // ==== dev setup ==== the TU3 water colour tables (S3WATER1): the deck viewer writes them from the mapped TU3 image into its
    // retail cache (tools/retail_cache); empty = the older private/retail-water.s3water.
    std::filesystem::path retail_water;
    // ==== world streaming ==== (research/WORLD_STREAMING_TEXTURES.md) a district map (`map` = <District>.skate; the file need not
    // exist) is read from the game's own world stream (content/worldDIST_<map stem>.big under the game data, else a DLC pack):
    // geometry, materials, lightmaps, collision and rails (assets/world_district.hpp), and its textures in their stored BC / 565 /
    // 8888 data with their mips, the Pres copies resident and the Tex stream's high-resolution copies swapped in around the stream
    // focus (TU3's cAssetStreamSystem). --skate-package (skate_package): the converted .skate as before (HOST fallback), its
    // textures still replaced by the stream's originals unless --no-world-textures; --no-texture-streaming: the Pres copies only.
    bool skate_package = false;
    bool world_textures = true;
    bool texture_streaming = true;
    // The focus for the first frame's blocking load (the host's spawn); default: the map's spawn.
    std::optional<std::array<float, 3>> stream_focus;
    bool bloom=true,colour_grade=true,reference_world_exposure=true,shipped_cube_candidate=false;
    bool auto_world_exposure=false; // --auto-exposure: the game's live exposure (render/live_exposure.hpp) in play too (default: only cutscenes, play at the authored maximum)
    bool native_world=true; // original supported world PS programs
    bool reference_foliage=true; // Skate 2 coverage state, S3 raster state pending
    std::string shadow_location = "university"; // render_locations collection for the sun
    std::uint32_t skater_body_id = 2;
    std::uint32_t board_body_id = 1;
    float skater_scale = 1.f;
    bool include_surfaceless = false;
    bool validation = false, vsync = true;
    // HOST (loading times): a renderer this viewer creates starts compiling the map pipelines at once (VulkanRenderer::Options::
    // prepare_map_pipelines): the loading screen's placeholder renderer, kept for every later scene, has them ready for the first map.
    bool prepare_map_pipelines = true;
    // --max-frame-rate N: frame() holds each frame to at least 1 / N s (0 = uncapped); F3 turns the cap off and on.
    float max_frame_rate = 0.f;
    // Create the window without ever showing it (scripted runs, screenshots and
    // --record frames render the same; nothing pops up or takes focus).
    bool hidden = false;
    bool print_fps = false; // diagnostic: print the half-second fps with the camera position / forward (perf checks)
    std::uintptr_t embed_parent_window{}; // Existing host HWND; render this viewer as a child covering its client area.
    int width = 1600, height = 900;
    render::RenderResolution resolution{};
    std::uint32_t msaa_samples = 1; // scene MSAA (1 = off), clamped to the device
    render::UpscaleFilter upscale = render::UpscaleFilter::bicubic; // internal image -> larger window
    render::ColourMode colour = render::ColourMode::shaded;
    render::WireMode wire = render::WireMode::off;
    render::MapView map_view = render::MapView::lit;
    bool show_collision_with_map = false;
    bool show_reference_gizmos = true;
    float exposure = 1.f;
    float user_exposure = 1.f; // HOST user exposure, linear 2^EV on the game's frame exposure (render::FrameParams::user_exposure)
    bool glass_response = true; // false: previous diffuse-only glass, for comparison (docs/rendering/GLASS.md)
    std::optional<std::array<float, 5>> camera; // x, y, z, yaw, pitch
    bool overview = false;
    bool low_camera = false; // start in the existing Low follow camera
    std::string title = "skate3_viewer [DIAGNOSTIC - not game UI]";
    // Window handed over by a previous viewer (DebugViewer::share_window) so a district reload keeps the same window open.
    std::shared_ptr<void> reuse_window;
    std::shared_ptr<void> reuse_renderer; // same render-thread device/swapchain across a loading handoff
    struct Presentation { std::shared_ptr<void> window,renderer; };
    // Loading presentation. While the pure-CPU load steps (map parse, collision mesh, visual data) run on a worker thread the constructing
    // thread calls loading_tick repeatedly, so the host can keep drawing a loading screen with another viewer that owns the window;
    // before_renderer runs once, just before this viewer creates its renderer (the host releases that other viewer there and returns its window).
    std::function<void()> loading_tick;
    std::function<Presentation()> before_renderer;
    // One-triangle placeholder world instead of a map file: a viewer that only owns the window and renderer (used to show the loading screen).
    bool placeholder_world = false;
    // View-frustum culling of the static map and TU3's island area test (FrameParams::frustum_cull / detail_cull;
    // research/RENDER_CULL_LOD.md). --no-frustum-cull / --no-detail-cull turn them off for comparisons.
    bool frustum_cull = true, detail_cull = true;
    bool anti_frustums = true; // TU3's occluder quads (viz curtains; FrameParams::curtain_radius from db.big); --no-anti-frustums
    // ==== proxy world ==== TU3's Pres cell residency: full detail in the 5 x 5 cells around the skater, the district's proxy world
    // (content/proxy<D>_100_Proxy.big) beyond (research/RENDER_CULL_LOD.md 1.6). --no-proxy-world: every cell in full detail, no proxy.
    bool proxy_world = true;
    bool print_controls = true;
    // false (the deck viewer: the game the playtesters run): none of the debug keys, the LMB triangle pick, Esc-to-quit or
    // the printed controls; F3 (frame-rate cap) and Alt+Enter (borderless) stay. The world / feature viewers keep them.
    bool debug_controls = true;
    // Automation (tests/CI): exit after N presented frames, capture the last one.
    std::optional<std::uint64_t> frames;
    std::optional<std::filesystem::path> screenshot;
    bool screenshot_window = false; // the screenshot is the presented window image (after the upscale), not the internal one
    bool resize_test = false;
    bool defer_character_presentation = false; // keep prior pixels until host publishes initial character pose
    // Create-A-Skater and the Free Play picker: keep the set and the board in memory so replace_character can swap the skater in place.
    bool live_character = false;
    // With live_character: keep each extra actor bundle's materials and textures so replace_character can swap the skater while
    // extra actors are up (Party Play: the waiting players' ghosts). Off elsewhere (the living world's many bundles stay unkept).
    bool swap_with_extra_actors = false;
    bool pick_test = false; // deterministic 3x3 click grid through the normal inspection handler
};

// ==== world streaming ==== the retail world stream of a district map path (<District>.skate, the file need not exist): the base
// game's content/worldDIST_<stem>.big under the game data (game_big_dir's parent, private/game-data, ../skate 3 data/game/data), else
// the DLC pack holding data/content/world/stream/DIST_<stem> or <stem> (case-insensitive). Results are cached per stem.
struct DistrictStream {
    std::filesystem::path data_dir;   // the game data folder holding content/ and big/ (base districts; empty for a DLC pack)
    std::filesystem::path pack;       // the DLC pack (empty for a base district)
    std::string directory;            // the pack's stream directory name
    std::string describe() const;     // the archive (and directory) for logs
};
std::optional<DistrictStream> find_district_stream(const std::filesystem::path& map, const std::optional<std::filesystem::path>& game_big_dir = std::nullopt);
// The map loads: its file exists, or it is a district .skate path whose world stream exists (the viewer then reads the stream).
bool map_available(const std::filesystem::path& map, const std::optional<std::filesystem::path>& game_big_dir = std::nullopt);

class DebugViewer {
public:
    // Keep the retained picker window responsive during asset replacement,
    // without submitting a loading overlay or touching GPU resources.
    static bool pump_shared_window(const std::shared_ptr<void>&);
    explicit DebugViewer(const DebugViewerOptions&);
    ~DebugViewer();
    DebugViewer(const DebugViewer&) = delete;
    DebugViewer& operator=(const DebugViewer&) = delete;

    // Pumps input, applies viewer controls, draws the map, collision, published
    // bodies and this frame's debug geometry, presents, then clears draw().
    // Returns false once the window was closed (or the automation limit hit).
    bool frame();

    // The window this viewer renders into; pass it as DebugViewerOptions::reuse_window to the next viewer before this one is destroyed.
    std::shared_ptr<void> share_window() const;
    std::shared_ptr<void> share_renderer() const;
    // HOST (loading times): the renderer starts compiling its map pipelines (VulkanRenderer::prepare_map_pipelines).
    void prepare_map_pipelines();

    // Debug geometry for the NEXT frame() call (cleared after each frame).
    render::DebugDraw& draw();

    // Value-copy body transforms. Rejected snapshots are reported once via
    // last_snapshot_error() and not drawn. The latest valid snapshot is drawn
    // every frame until replaced.
    bool publish(const render::TransformSnapshot&);
    const std::string& last_snapshot_error() const;
    void set_body_shape(std::uint32_t stable_id, render::BodyShape);
    void clear_bodies();
    void set_body_debug_visible(bool visible);
    void set_gizmos_visible(bool visible);
    // Host text entry (a TextEntryPopup is up): suspends the viewer's own key controls (Esc, letters, digits) and queues the
    // typed keys for it (Win32Window::set_text_keys: characters and editing keys in order, with the system's key repeat).
    void set_text_input(bool active);
    std::vector<assets::TextKey> consume_text_keys(); // the keys typed since the last call, for TextEntryPopup::key
    assets::TextClipboard text_clipboard();           // the system clipboard's text (Ctrl+C / X / V)
    // ==== cheat codes ==== mcfly (hoverboards): draw the board's trucks and wheels at zero scale, the deck as usual.
    void set_board_trucks_hidden(bool hidden);

    // Camera: follow a published body (orbit with right-drag, wheel = distance), or free-fly.
    void follow(std::optional<std::uint32_t> stable_id);
    // Optional speed hint used to blend the low camera between its slow and fast chase shots.
    void set_follow_speed(float world_units_per_second);
    // Host-owned gameplay camera (the retail camera rig runs in the host): replaces the built-in low-follow approximation.
    // ==== world streaming ==== the stream focus (TU3: the local skater; the scene camera in scene-controlled cases). nullopt (the
    // default): the skater body (options.skater_body_id), else the followed body, else the camera.
    void set_stream_focus(std::optional<std::array<float, 3>>);
    // ==== career story ==== the pictures of the player's team in the world (SkateMap::team_surfaces), by their challenge_team_brand
    // record; a surface whose record is not in it shows its material's own texture. Returns how many show a team picture.
    std::size_t set_team_pictures(std::unordered_map<std::uint64_t, std::shared_ptr<const assets::GpuTexture>>);
    // Replay-only presentation focus: camera and recorded skater, in world space. Empty restores gameplay streaming.
    void set_replay_stream_focus(std::optional<std::array<Vec3, 2>>);
    void set_gameplay_camera(const render::FreeFlyCamera&);
    // The camera one camera tick earlier at this frame's interpolation phase (the park post effects' motion blur, TU3
    // GetMatrixPrevious 827E1E30: research/park_editor/remaining.md 6.2.5). Call after set_gameplay_camera, which clears it; frames
    // without one fall back to the previous drawn frame (HOST).
    void set_gameplay_camera_previous(const render::FreeFlyCamera&);
    void set_board_steering(std::array<float,2> radians); // presentation copy of host drive inputs
    // Deck wobble sample (skeleton_output/wobble.rs): rolls the drawn deck about its
    // forward axis, moves it along the rolled up axis, and feeds board.rs truck tilt.
    void set_board_wobble(float tilt,float squish);
    // HOST: the board's trucks drawn as built, not leaned by its wheel bodies (a board held in a hand: the skater sets)
    void set_board_at_rest(bool at_rest);
    // Skinned character: joint names of the loaded model, and one bind-space ->
    // world matrix per joint (presentation copy; empty hides the character).
    std::vector<std::string> character_joint_names() const;
    std::vector<std::int32_t> character_joint_parents() const;
    std::vector<render::Mat4> character_joint_inverse_bind() const;
    void set_character_joint_poses(std::vector<render::Mat4>);
    // Living world actors (ViewerOptions::extra_actor_models, same order): the skin of each
    // instance and its joint poses (bind-space -> world per joint; empty hides it).
    std::size_t extra_actor_count() const;
    std::vector<std::string> extra_actor_joint_names(std::size_t instance) const;
    std::vector<std::int32_t> extra_actor_joint_parents(std::size_t instance) const;
    std::vector<render::Mat4> extra_actor_inverse_bind(std::size_t instance) const;
    // The bundle's bounds in its own (bind) space: minimum x, y, z, then maximum (a living-world vehicle's collision box).
    std::array<float, 6> extra_actor_bind_bounds(std::size_t instance) const;
    void set_extra_actor_poses(std::size_t instance, std::vector<render::Mat4> poses);
    // Its look: the colourise mask colours (i_colorize_red / i_colorize_blue) and the opacity. Instances of one bundle
    // share a look; the default is the identity (red, blue, opaque). Ignored while the instance has no pose (not drawn), so a
    // hidden instance never changes the look of a drawn one of the same bundle: set the pose first.
    void set_extra_actor_look(std::size_t instance, const std::array<float, 3>& red, const std::array<float, 3>& blue, float opacity);
    // ==== replay editor ==== what the actors are drawn with now, for the replay recording (viewer/examples/replay_host.hpp):
    // an instance's joint poses (empty while hidden), and every look slot (i_colorize_red, i_colorize_blue, opacity; the
    // layout set_extra_actor_look writes), which set_extra_actor_looks puts back.
    const std::vector<render::Mat4>& extra_actor_poses(std::size_t instance) const;
    std::vector<std::array<float, 12>> extra_actor_looks() const;
    void set_extra_actor_looks(const std::vector<std::array<float, 12>>& looks);
    // Create-A-Skater: the live i_customGraphic map per stamp zone (FrameParams::cas_graphics), held until changed.
    void set_cas_graphics(const std::array<render::FrameParams::CasGraphic, 5>&);
    // Create-A-Skater (DebugViewerOptions::live_character): the skinned character replaced in the running scene, as TU3 swaps
    // the CAS character's parts in place (no scene reload). `maps` are the character's own material maps (Retail_<slot>);
    // the set's scene lighting is applied to them here. Its joint table must start with the current one (new joints
    // appended); false (and nothing changed) otherwise. ==== Free Play characters ==== `board`: his own board replaces the
    // one on show too (the picker's in-place swap); it must be articulated like the loaded board.
    bool replace_character(assets::SkaterModel character, std::vector<assets::MaterialMap> maps,
                           std::optional<assets::SkaterModel> board = std::nullopt);
    // ==== Free Play characters ==== a skater, his board and their material maps read as the scene's load reads them (the
    // bundles, then the game's own textures in place of their RGBA), for replace_character. Pure CPU: any thread.
    struct CharacterSwap { assets::SkaterModel character; std::optional<assets::SkaterModel> board; std::vector<assets::MaterialMap> maps; };
    CharacterSwap load_character_swap(const std::filesystem::path& character, const std::optional<std::filesystem::path>& board,
                                      const std::optional<std::filesystem::path>& material_maps,
                                      const std::optional<std::filesystem::path>& native_maps) const;
    // The same character with new bind-space positions (morph weights changed): one per vertex, in the loaded order.
    bool set_character_positions(std::span<const std::array<float, 3>> positions);
    // Create-A-Skater: the dynamic shadows take the active cac_camera's rendering collection (csm_cas_*, csm_freeskate);
    // an unknown name restores rendering/cascade_shadowmap.
    void set_shadow_collection(std::string_view name);
    // HOST visual fallback (deck viewer --host-hands): the old relaxed finger curl.
    void set_character_hand_curl(float radians);
    // Presentation bounds only (e.g. placing the CAS preview on its set floor).
    std::optional<float> character_pose_min_y(const std::vector<render::Mat4>&) const;
    std::optional<float> board_pose_min_y(const render::TransformSnapshot&) const;
    std::optional<render::Mat4> board_root_bind() const;
    std::optional<std::uint32_t> followed() const;
    const render::FreeFlyCamera& camera() const;
    void set_camera(const render::FreeFlyCamera&);

    // Original collision (read-only) for host-side debug queries.
    const CollisionWorld& collision() const;
    // ==== object dropper ==== live props (research/OBJECT_DROPPER.md): replace all dynamic geometry / collision at once.
    void set_dynamic_props(std::span<const assets::SkateVertex> vertices, std::span<const std::uint32_t> indices, std::size_t caster_indices = ~std::size_t{0});
    // Vertices [first, first + n) of the last set_dynamic_props rewritten in place (render::VulkanRenderer::update_dynamic_prop_vertices);
    // false: not queued, call set_dynamic_props.
    bool update_dynamic_prop_vertices(std::uint32_t first, std::span<const assets::SkateVertex> vertices);
    // skate.Park item-state technique ranges (render::DynamicPropRanges) of the NEXT set_dynamic_props call only (the live park's
    // geometry writer sets them while appending; an upload without them draws every prop with the default technique).
    void set_dynamic_prop_ranges(const render::DynamicPropRanges&);
    // skate.Park editor item states: the `highlight` i_params[1] and the stencil edge pass (FrameParams::ParkItems), kept until changed.
    void set_park_items(const render::FrameParams::ParkItems&);
    // RenderMan+0x34786 = the current world's IsSkatePark (0C54AD24155E3220): 828A2D28 broadcasts it on the world load (message
    // 0x4B6965CE), 8279EBA0 stores it (and Presentation+0x2E658 = its negation, the DMO distance fade). FrameParams::ParkItems::skatepark
    // follows it every frame (the DMOs' `skatepark` / `default` technique, research/park_editor/remaining.md 6.2.3).
    void set_world_skatepark(bool);
    // `bodies`: CollisionWorld::set_dynamic's rigid-body ranges (the placed DMO props), moved in place by move_dynamic_collision.
    // HOST performance (research/PERFORMANCE.md): `wait` blocks until a worker that reads collision().asset() has finished; the next
    // set_dynamic_collision / move_dynamic_collision calls every pending wait first, so no change overlaps such a read.
    void hold_collision_changes(std::function<void()> wait);
    void set_dynamic_collision(std::vector<Triangle> triangles, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies = {});
    // The same with a tree built away from the frame (CollisionWorld::build_dynamic_tree: the park editor's fuser job), taken when it
    // matches the tree triangles (object-dropper 2026-12-04).
    void set_dynamic_collision(std::vector<Triangle> triangles, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies, const CollisionWorld::PrebuiltTree* prebuilt);
    bool move_dynamic_collision(std::uint32_t first, std::span<const Triangle> triangles); // CollisionWorld::move_dynamic
    std::optional<std::uint32_t> dropper_material_base(const std::string& object_name) const;
    // ==== career story ==== a challenge hull read with the world (DebugViewerOptions::mission_hulls): its geometry in world
    // space (vertex material ids are the hull's own, one-based: add material_base for the dynamic props), its collision
    // triangles (world space) and grind rails (world space). nullptr: not loaded / no geometry.
    struct MissionHull {
        std::string group;
        std::vector<assets::SkateVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<Triangle> collision;
        std::vector<assets::SkateRail> rails;
        std::uint32_t material_base = 0;
    };
    const MissionHull* mission_hull(std::string_view group) const;
    // skate.Park palette (DebugViewerOptions::park_palette): a model's geometry (model space, its own material ids) and the visual
    // map material id its first material got (a vertex's material = base + its own material id). nullptr / nullopt when absent.
    const assets::SkateMap* park_model(std::uint64_t arena) const;
    std::optional<std::uint32_t> park_material_base(std::uint64_t arena) const;
    static std::array<float, 2> park_tint_uv(std::array<float, 3> tint); // the vertex tint encoding map.frag decodes
    // Grind splines of a .skate map (its rails and WMET extensions, the inputs
    // of a static grind provider); empty for .s3collision maps.
    const std::vector<assets::SkateRail>& map_rails() const;
    const std::vector<assets::SkateExtension>& map_grind_extensions() const;

    // Host input. Viewer-reserved keys: WASD QE Shift Ctrl, 1-6, Z C G X R B O M V I P L,
    // [ ] J K F1 F2 F3 F, Esc, mouse. Free for the host: Space, N, T, Y, U, H, 7-9, 0,
    // F4-F12, arrows, Enter, Tab, and letters not listed above.
    bool key_pressed(int virtual_key) const; // went down this frame
    bool key_down(int virtual_key) const;

    // Appended to the window title (e.g. "tick 1200 | paused").
    void set_status(std::string);
    // HOST user exposure from the next frame on: linear scale 2^EV (1 = the retail image); see render::FrameParams::user_exposure.
    void set_user_exposure(float scale);
    // ==== Killed It effect ==== the FxMatrix rows (ApplyFX_NEW of tKilledItEffect) and the blend (0 = off); see render::FrameParams.
    void set_killed_it_effect(const std::array<std::array<float, 4>, 3>& rows, float mix);
    // ==== cheat codes ==== zombie mode's picture, on until set false (research/CHEAT_CODES.md "Zombie filter"). TU3 (RECOVERED):
    // PostFX 0x827F4D28 picks the post-effect set 0x113E | 0x2000 while IsZombieMode (the Replay Editor's pass list instead of the
    // open world's fast uber: FrameParams::ice_postfx), and VisualFX_Animation 0x827F5450 (0x827F6680: the mask's bit 0x2000)
    // replaces the default grade's FxMatrix rows with ApplyFX_NEW 0x827F13D8 of db.big post_fx / colour_matrix_zombiemode, near
    // and far, with no blend or fade. The Hall of Meat, Kill It, success and failure grades come before it in that function.
    void set_zombie_look(bool on);
    // ==== Hall of Meat ==== the local skater's bail while the Hall of Meat visuals are on, until set to none (hom_visuals.hpp works it
    // out; research/HOM_BAIL_VISUALS.md): the picture's grade, edge flash and pinch, and the hurt bones over it.
    struct HomBail {
        float effect = 0.f, flash = 0.f;                         // 0..1
        std::vector<std::optional<std::array<float, 3>>> bones;  // set_hom_skeleton's model, by material: its colour, none = not drawn
    };
    void set_hom_bail(std::optional<HomBail> bail);
    // The bones' model, skinned with the shown character's joints by name, and its diffuse in upload_ui_textures' table.
    void set_hom_skeleton(std::shared_ptr<const assets::SkaterModel> model, std::uint32_t texture);
    // The presentation clock for the NEXT frame: the 60 Hz sim frame count and the interpolation fraction the drawn poses use. TU3's
    // Sk8::WorldPresentation::Update 0x82791628 steps g_fAnimationTime (the UV scroll of scrollincandescent materials, the water) by its
    // change (research/UV_SCROLL_TICKER.md). Without it the viewer steps the time by the frame's real time (HOST).
    void set_presentation_clock(std::uint32_t frame, float fraction);

    // Frontend integration: decoded original RX2 textures and authored APT batches.
    void upload_ui_textures(std::span<const assets::SkateTexture>);
    void set_ui_frame(std::vector<render::UiVertex>, std::vector<render::UiBatch>);
    void set_world_ribbons(std::vector<render::RibbonVertex>, std::vector<render::RibbonBatch>); // visual-indicator ribbons (world space)
    // Retail particles (research/PARTICLES.md): RibbonProgram::particle batches, drawn in the ribbon pass BEFORE the world ribbons
    // (TU3 RenderMan 0x827FF7D0 draws the particles 0x82799418 before the VI ribbons 827AFC80). Kept until changed.
    void set_particles(std::vector<render::RibbonVertex>, std::vector<render::RibbonBatch>);
    // The skate.Park axis gizmo (FrameParams::park_gizmo: end of the scene pass, depth tested and written), kept until changed.
    void set_park_gizmo(std::vector<render::RibbonVertex>);
    // The constant blocks of the RibbonBatch::spline_block ribbons (FrameParams::ribbon_splines), kept until changed.
    void set_ribbon_splines(std::vector<render::SplineBlock>);
    // The skate.Park ribbon labels (FrameParams::park_labels: after the gizmo, depth tested and written), kept until changed.
    void set_park_labels(std::vector<render::LabelVertex>);
    void set_screen_blur(const render::ScreenBlur&); // FE background blur under the UI

    // Last left-click collision hit (inspection raycast, one-sidedness ignored).
    void set_preview_visible(bool);
    bool character_pose_ready() const;
    std::optional<RayHit> last_pick() const;

    // Capture the next frame's internal render image to a PNG.
    void request_screenshot(std::filesystem::path);
    // Capture the next frame's internal render image into memory; the callback runs once that frame is drawn.
    // `without_ui`: that one frame is drawn (and presented) with no UI layer and no screen blur: the scene alone (the
    // career photo of a magazine cover challenge; HOST, TU3 renders the photo into its own target).
    void request_capture(std::function<void(const render::Capture&)>, bool without_ui = false);
    // ==== skater photo ==== (research/CAS_SKATER_PHOTO.md) the next frame also draws TU3's photo OFF SCREEN (its own target at the
    // internal image's size, VulkanRenderer::draw_offscreen; TU3: RenderMan +664): the skater and board only (no map, UI, ribbons,
    // shadows or post effects), cleared to `clear_colour` with `backdrop` (world-space UI-textured triangles) drawn first, with the
    // camera and pose the host set. `done` receives the image; then the photo frame is cleared (one shot). That frame presents
    // nothing: the window keeps its last presented frame.
    struct PhotoFrame {
        std::array<float, 3> clear_colour{};
        std::vector<render::RibbonVertex> backdrop;
        std::function<void(const render::Capture&)> done;
    };
    void set_photo_frame(std::optional<PhotoFrame>);
    // ==== replay-camera-menu ==== the Replay Editor's look for the NEXT frame only (the host sets it every frame the editor shows the
    // take; research/REPLAY_EDITOR_SKATE_CREATE.md 7). TU3 with ICELITE::EditorOn: post-effect set 4414 (FrameParams::ice_postfx);
    // SetParameters 0x827F3D20's ICE branch builds the colour matrix with ApplyFX_NEW from the post-fx block the channels override
    // (ICELITEUserChannelBrightness / Contrast / Saturate::UpdateFrameEnd while the interval's *_OVERRIDE is on); the tint quad
    // 0x827FE770; Green Screen and the visibility flags (RenderMan +0x347AC / +0x347B4, draw predicate 0x827F9D40, green quad 0x827FE8D8).
    struct ReplayLook {
        std::optional<float> brightness_near, brightness_far; // elements 56 / 55 (the keyed value, -1..1)
        std::optional<float> contrast_near, contrast_far;     // 59 / 57 (with the midpoints 60 / 58)
        float midpoint_near = 0.5f, midpoint_far = 0.5f;
        std::optional<float> saturate;                        // 64 (the near intensity: the far matrix uses it too, 0x827F4384)
        std::optional<std::array<float, 4>> tint;             // 65, 66, 69, 68 = R, G, B, A (0..1)
        // ICE (full) takes: ICEUserChannelTint's near / far colours, the colour matrices' modulate (the spot intros)
        std::optional<std::array<float, 3>> modulate_near, modulate_far;
        bool green_screen = false, player_visible = true;
        // ==== cutscenes ==== a scene's take (research/PARTY_PLAY.md section 13): TU3's fisheye final pass (PostFX+3420 4414 while a scene
        // lasts: postfx_basictex_fisheyePS with postfx/main's warp and the vignette_gradient), and ICEUserChannelBloom's live values
        // (+0x94 threshold, +0x98 intensity; ICE defaults 1.4 / 0.5) where the take's bloom channel is on.
        float fisheye = 0.f; // how much of that lens (0 none, 1 all of it)
        std::optional<float> bloom_threshold, bloom_intensity;
        bool scene = false;                       // RenderMan+0x34784, which every scene sets: the world casts no shadow on its figures (0x827F8368)
        std::optional<std::array<float, 3>> blur; // what is out of the scene camera's focus: from where it blurs, from where wholly (m), how much (f_maxCoC)
    };
    void set_replay_look(std::optional<ReplayLook>);
    // ==== cameraman ==== Game Settings > Cameraman (ProfileBackEnd +0xA5): while on, TU3's PostFX 0x827F4D28 picks post-effect set
    // 4414 in play, whose bits 0x20 / 0x1000 draw the fisheye final pass (the Party Play intro's lens: postfx/main's warp and the
    // vignette_gradient edge). Kept until changed; not over a skater photo.
    void set_cameraman(bool);
    // While held, frames update as usual but draw and present nothing (the window keeps its last presented frame). The photo host
    // holds it while the photo's camera and pose stand in for the scene's, so they are never shown.
    void set_presentation_held(bool);
    float render_aspect() const; // internal image width / height (the projection's aspect)
    // Replace the pixels of an uploaded UI texture slot (zero-based, same dimensions).
    void update_ui_texture(std::uint32_t slot, const assets::SkateTexture&);
    void request_close();

    std::uint64_t presented_frames() const;
    std::uint64_t validation_messages() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace skate3::viewer

