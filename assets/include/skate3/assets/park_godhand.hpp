// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== skate.Park editor: the GodHand simulation object ==== TU3 (Xbox 360, title update 3): ctor 0x8288B2E8, per-frame Update
// 0x8288BAF0 (fixed dt 1/60, every speed is "per tick": the host calls tick() from a 60 Hz clock, never once per drawn frame,
// or the editor runs at frame rate / 60 speed). The cursor sub-object (GodHand+5200), the editor camera (GodHand+5728),
// picking, holding / moving / rotating / placing items, the park-volume bounds and the snapping pass, as a pure library: no
// renderer, window or collision dependency. The host owns the items and the world and answers through GodHandWorld callbacks
// (the three TU3 item providers GodHand+8/+12/+16 and the collision manager).
// Evidence: research notes park-editor-cursor.md (spec), park-editor-fe.md 8, park-editor-ops.md 2/5/6; code dumps
// research/private/tu3/symbols/pe-cursor/run1..run5. Labels per function: RECOVERED (read in TU3 code/data), INFERRED (deduced
// from usage or from garbled VMX128), PROVISIONAL (not read in TU3; a clean stand-in). Tuning values come from db.big only.
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/park.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace skate3::assets {

using GodHandVec3 = std::array<float, 3>;
using GodHandHandle = std::uint64_t; // host-defined item id (piece serial, DMO serial, catalog id ...)

// ---- tuning (Attribulator collections in db.big data/db/skatercollections) ----
// The objectdropper key the FE switches with SetTuning 0x8288B6A0 (low 32 bits of the collection key are passed).
enum class GodHandTuningKey : std::uint8_t { Default = 0, ObjectSpawner = 1, Manipulate = 2, FreeCam = 3 };
std::string_view godhand_tuning_key_name(GodHandTuningKey);                            // "default", "object_spawner", ...
std::optional<GodHandTuningKey> godhand_tuning_key_from_hash(std::uint32_t low32);      // 0x2D7D2152 / 0x80F987BE / 0xB5A9916A / 0x3F2B09C8

// Sk8::PointNegGraphData8 (80 bytes): 4 header words, x[8] at +0x10, y[8] at +0x30 (RECOVERED layout, 0x8288C310).
struct GodHandSpeedGraph {
    std::array<float, 4> header{};
    std::array<float, 8> x{}, y{};
    float evaluate(float t) const; // Sk8::PointGraphEval::Evaluate(8, x, y, t) 0x82481E10: piecewise linear (INFERRED end clamp)
};

struct GodHandTuning {
    GodHandTuningKey key = GodHandTuningKey::Default;
    // objectdropper.<key> (class 0x8F17062DAC4439CC), the instance at GodHand+5976
    float horizontal_speed = 0.f;      // BF2D64741246823F
    float elevate_speed = 0.f;         // 23E188CB1C0B3760
    float zoom_cursor_speed = 0.f;     // 0756B823F352DA22 (D-pad L/R move the cursor along the camera Z when zoom_moves_cursor)
    bool zoom_moves_cursor = false;    // D41775D720BA7D9E
    float rotate_rate = 0.f;           // 32D332B6A37CB956 (analog item rotation, rad per tick at full deflection)
    float camera_yaw_rate = 0.f;       // D5ABC2A4567B072F
    float camera_pitch_rate = 0.f;     // E2A0591E7E13858C
    float camera_zoom_rate = 0.f;      // 5A1E29986CA4DCFC
    float fit_fov_degrees = 0.f;       // 7F95A55E58B1CC17 (auto-zoom 0x8288D488)
    float fit_min_distance = 0.f;      // C4A69E25CD2DC747 = layout float [0] (read by 0x8288D488 through the layout pointer +5980)
    float fit_max_distance = 0.f;      // D9DEC2550CCCE506 = layout float [1]
    GodHandSpeedGraph speed_graph;     // D6BCD32064145E72 (cursor speed vs camera zoom ratio)
    // editor_cursor.objectdropper (the instance at cursor+20)
    bool leash_enabled = false;        // 26835378D7B948AF
    float leash_radius = 0.f;          // 893DA1B966231D76
    float leash_height = 0.f;          // 0B2454C666410860
    float pick_length = 0.f;           // E1CD8EB7B8E57904
    float pick_radius = 0.f;           // 1E93420AA852ED21
    float snap_distance = 0.f;         // B0C05776CE3E2630
    float snap_angle_degrees = 0.f;    // 31255295B85ECC39
    float cursor_visual_free = 0.f;    // 15EBF2E33CECD2F7 -> cursor+80 while nothing is held (render side, meaning not found)
    float cursor_visual_held = 0.f;    // 9745F74AEB5231D5 -> cursor+80 while holding
    float cursor_visual_scale = 0.f;   // 152E78A29D757762 -> cursor+84
    float cursor_visual_free_b = 0.f;  // C425B92F9E0C26C1 -> cursor+88 while nothing is held (1.0 while holding)
    // editor_camera.objectdropper (the instance at camera+0; layout floats at camera+4)
    float camera_min_distance = 0.f;   // 7F9E4FD28E069D0B (0x828769E0)
    float camera_max_distance = 0.f;   // C1D41A1A66112171
    float camera_start_distance = 0.f; // 61D0436EB466B4C3
    float camera_start_pitch_degrees = 0.f; // 93D10E5C9044D9EC
    float camera_smoothing = 0.f;      // F648C92478E50280 layout [0]
    float pitch_min_held_degrees = 0.f; // 2355E78BA27DE039 layout [1]
    float pitch_min_free_degrees = 0.f; // 0F3107CDC2702A9E layout [2]
    float pitch_max_held_degrees = 0.f; // 42414237536F3CDF layout [3]
    float pitch_max_free_degrees = 0.f; // D506436BE5C56398 layout [4]
    // skatepark_presentation (render side; which colour belongs to which state is NOT FOUND)
    std::vector<std::array<float, 4>> selection_colours; // "selection": D6FC.., 89ED.., 68D9.., 9117.., B615..
    std::vector<std::array<float, 4>> axis_colours;      // "axis": 598B.., 3C8F..
};
// Reads one key's values by their 64-bit field hashes; throws std::runtime_error when a collection or field is missing.
GodHandTuning load_godhand_tuning(const AttribDatabase&, GodHandTuningKey);
std::array<GodHandTuning, 4> load_godhand_tunings(const AttribDatabase&); // indexed by GodHandTuningKey

// ---- items, volumes, input, world ----
struct GodHandItem {
    GodHandHandle handle = 0;
    int kind = 0;                      // provider index: 0 object (DMO), 1 terrain piece, 2 group (item vtable +48)
    ParkRows rows{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}; // world transform (RenderWare rows)
    GodHandVec3 bounds_center{};       // local bounds centre (item vt+16); world centre = vt+12
    GodHandVec3 bounds_size{};         // local full size (item vt+20 / GetCurrentItemSizeInfo)
    bool modifier_free_placement = false; // item vt+68: LT held skips the snapping pass
};
// One park volume record (80 bytes in GodHand+32's list): 3 axis rows + centre (rows[3]) and the half extents (+64).
struct GodHandVolume {
    ParkRows rows{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    GodHandVec3 extent{};
};

// The GodHand_* InputManager actions of one tick (input.cfg actions 184..210).
struct GodHandInput {
    float move_left = 0, move_right = 0, move_forward = 0, move_back = 0; // 184..187 LStick^3 (0..1)
    float elevate_up = 0, elevate_down = 0;                               // 188, 189 DPadU/D.held
    bool simple_move_left = false, simple_move_right = false;             // 190, 191 LStick.repeat pulses
    bool simple_move_forward = false, simple_move_back = false;           // 192, 193
    bool simple_elevate_up = false, simple_elevate_down = false;          // 194, 195 DPad.repeat
    float camera_left = 0, camera_right = 0, camera_up = 0, camera_down = 0; // 196..199 RStick^3
    float zoom_in = 0, zoom_out = 0;                                      // 200 DPadR.held, 201 DPadL.held
    float rotate_left = 0, rotate_right = 0, rotate_up = 0, rotate_down = 0; // 202..205 LStick^3
    bool simple_rotate_left = false, simple_rotate_right = false;         // 206, 207 LStick.repeat
    bool simple_rotate_up = false, simple_rotate_down = false;            // 208, 209
    bool advanced_modifier = false;                                       // 210 LTrigger.held
};

struct GodHandPick {
    GodHandItem item;
    float distance = 0.f;
};
// What the snapping pass hands to the matcher (0x8288A5E0 job set-up / 0x82889F58 parameter block).
struct GodHandSnapQuery {
    std::vector<GodHandItem> held;     // held items in world space (base transform, item vt+8)
    ParkRows frame{};                  // the held object's transform
    GodHandVec3 search_min{}, search_max{}; // held world bounds +-0.75: the "Snap To List" box (provider vt+72)
    float distance = 0.f;              // editor_cursor B0C05776CE3E2630
    float angle_radians = 0.f;         // editor_cursor 31255295B85ECC39 * 0.017453292
    float tolerance_a = 0.f, tolerance_b = 0.f, tolerance_c = 0.f, tolerance_d = 0.f; // 0.025, 0.75, 0.0, 0.3 (meaning INFERRED)
    bool modifier_free = false;        // job flag: C+15 (LT not held) && !item vt+68
};
struct GodHandSnapResult {
    ParkRows frame{};                  // the snapped transform of the held object (set through item vt+36)
    int set_index = 0;                 // which list produced it: 0 / 1 the two SnappingBatch jobs, 2 / 3 the procedural passes
};
// A snap-from / snap-to point (piece snap locators, park-editor-ops 2.3): world frame rows, position in rows[3].
struct GodHandSnapPoint {
    ParkRows rows{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
};
// PROVISIONAL default matcher (the SnappingBatch internals 0x8286F7E8..0x82871330 are not ported): the nearest pair within
// query.distance whose forward rows (rows[2]) differ by at most query.angle_radians; the held frame is translated so the
// snap-from point lands on the snap-to point. `from` points are in the held frame's local space.
std::optional<GodHandSnapResult> godhand_provisional_snap(const GodHandSnapQuery&, std::span<const GodHandSnapPoint> from_local,
                                                          std::span<const GodHandSnapPoint> to_world);

struct GodHandWorld {
    // Collision manager sphere cast (acquire vt+60, cast vt+28): hit fraction 0..1 along from -> to, or nullopt. category = the
    // TU3 filter (1 / 3). Radius 0 is a ray. Used by the camera (radius 0.4) and the leash line-of-sight placement test.
    std::function<std::optional<float>(const GodHandVec3& from, const GodHandVec3& to, float radius, int category)> sphere_cast;
    // Provider vt+28: the item hit by a sphere of `radius` swept from `origin` along unit `dir` for `length`, with its distance.
    std::function<std::optional<GodHandPick>(int kind, const GodHandVec3& origin, const GodHandVec3& dir, float length, float radius)> pick;
    // Provider vt+56 (e.g. DMO 0x82883180, terrain 0x8287CF00): may the held items stand at these transforms.
    std::function<bool(std::span<const GodHandItem> held, bool allow_collision)> can_place;
    // Provider vt+48: create the held copy of a hovered item (empty = failed). Default: the hovered item itself.
    std::function<std::vector<GodHandItem>(const GodHandItem& hover)> pick_up;
    std::function<void(std::span<const GodHandItem> held)> commit;  // provider vt+52 (place at the final transforms)
    std::function<void(std::span<const GodHandItem> held)> release; // provider vt+32 (drop the temporary held copy)
    std::function<bool(std::span<const GodHandItem> items)> remove; // provider vt+36 (delete; true = deleted)
    // The snap matcher (SnappingBatch jobs). Default: no snap.
    std::function<std::optional<GodHandSnapResult>(const GodHandSnapQuery&)> snap;
};

// Arguments of Enter 0x8288B708 (FE 0x825C79E0 park editor / 0x825C5B78 spawner in the open world).
struct GodHandEnterParams {
    GodHandVec3 start{};               // a2: cursor start / camera look target (FE: skater position + (0, 1, 0))
    GodHandVec3 saved_eye{};           // a5: profile camera position (P2+3056); all ~0 = none -> start + (8, 8, 0)
    std::vector<GodHandVolume> volumes; // a4: the park's trigger volumes (empty = every position accepted)
    bool fixed_camera = false;         // a9 -> +5864 = camera +136 (look at the cursor from the fixed eye, no orbit / zoom, ratio 0.2)
    // a6 -> G+5866 (camera +138) and f1 -> G+5860 (camera +132), RECOVERED 0x8288B708 (written after the camera init 0x828863A0):
    // 0x82886500 clamps the eye's y down to the ceiling when a6 is set. The park editor (825C79E0) passes a6 = 1 and the world
    // field DDCCAD53668817DD, the open-world spawner (825C5B78) a6 = 0 and 0.0.
    bool camera_ceiling = false;
    float camera_ceiling_y = 0.f;
    std::optional<GodHandVec3> leash_anchor; // a33 / a35 -> cursor+112 / +128 (spawner entry only)
    bool stream_focus = false;         // a3 -> +6076 (host moves the streaming focus to the cursor)
    // a31 -> G+5568..5599 = cursor+368..400 (3 rows): the rotation the L-stick click resets a held item to (0x82888DA8). The park
    // editor passes identity (825C79E0), the open-world spawner the skater's flat heading frame {cross(J, dir), J, dir} (825C5B78).
    std::array<GodHandVec3, 3> frame{{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
};

// 0x8287A750 results, in its test order: already a member (same kind and id), full, outside the +-70 m cube (0x8287B0A8) around the
// group position. Capacity: the entries fill group+32..+4032, 80 bytes each = 50 (INFERRED from the object layout).
inline constexpr int kGodHandGroupAdded = 0, kGodHandGroupMember = 1, kGodHandGroupTooFar = 2, kGodHandGroupFull = 3;
inline constexpr std::size_t kGodHandGroupCapacity = 50;
inline constexpr float kGodHandGroupReach = 70.0f;

// Options byte GodHand+6060 (the high byte of the profile word P2+652).
inline constexpr std::uint8_t kGodHandOptionSnap = 0x80, kGodHandOptionCollision = 0x40, kGodHandOptionInvertX = 0x20,
                              kGodHandOptionInvertY = 0x10, kGodHandOptionAdvancedRotate = 0x08;
// Lock flags GodHand+6000 (FE 0x825C9580).
inline constexpr std::uint32_t kGodHandLockLeftRight = 1, kGodHandLockForwardBack = 2, kGodHandLockElevate = 4,
                               kGodHandLockRotate = 8, kGodHandLockModifier = 0x10;
// Item states (item vt+76): 0 normal, 1 held (no check), 2 valid / snapped, 5 invalid (red, INFERRED), 3 / 4 catalog preview.
inline constexpr int kGodHandSnapNone = 4; // cursor+504 "no snap"

class GodHand {
public:
    struct Camera {                    // GodHand+5728 + 32.. : matrix rows and state
        GodHandVec3 x_axis{1, 0, 0}, y_axis{0, 1, 0}, z_axis{0, 0, 1}, eye{}; // +5760 / +5776 / +5792 (forward) / +5808
        GodHandVec3 flat_forward{0, 0, 1}; // +5824
        float distance = 0.f, target_distance = 0.f; // +5848 / +5852
    };

    GodHand(std::array<GodHandTuning, 4> tunings, GodHandWorld world); // ctor 0x8288B2E8 / cursor ctor 0x828871B8

    void enter(const GodHandEnterParams&);       // 0x8288B708
    void leave();                                // 0x8288B9E8
    bool active() const { return active_; }      // +6013
    void set_mode(int mode);                     // 0x8288B4E0 (0 off, 1 free, 2 rotate, 3 stepped)
    int mode() const { return mode_; }
    void set_tuning(GodHandTuningKey);           // 0x8288B6A0
    GodHandTuningKey tuning_key() const { return key_; }
    const GodHandTuning& tuning() const { return tunings_[static_cast<std::size_t>(key_)]; }
    void set_options(std::uint8_t flags, float cursor_speed); // 0x8288DC58
    void set_lock_flags(std::uint32_t flags) { lock_ = flags; } // FE 0x825C9580 -> +6000
    void set_validity_flags(bool colouring, bool check_always); // 0x8288DBC8 (cursor+12 / +13)
    void set_preview(bool on);                   // 0x8288DB00 (+6048 catalog preview)
    // FE 825CC4F8 (state 53): entering the catalogue writes G+5840 = G+5844 = 0 (the camera's yaw / pitch deltas) and G+5864 = 1,
    // leaving it G+5864 = 0. G+5864 = camera+136: the camera only looks at the cursor from its eye (0x82886B78) and the zoom /
    // orbit input is off (the byte G.Enter's a9 writes).
    void set_fixed_camera(bool on);
    // G+5965 = Feng Shui block (G+0x16F0) +0x5D, RECOVERED: written only by the FE (1 entering the catalogue, 0 leaving it: 825CC4F8
    // and its inlined copies in 825C84A8 / 825C9818 / 825CAC18 / 825CB440 / 825CBB18 / 825CF360, state 55's 825C7480; the ctor
    // 0x8288B2E8 clears it) and read only by 0x8288F048, the candidate list of the bar refresh 0x8288F1B8: set -> the catalogue's
    // last requested item (Cm+32, written by 825D1480 RefreshItem, never cleared) once 8287F178 reports it streamed; clear -> the
    // held records (8288D840) whose record byte +104 is set. So in the catalogue the bars' "new" part is the browsed item's cost.
    void set_catalogue_budget(bool on) { catalogue_budget_ = on; }
    bool catalogue_budget() const { return catalogue_budget_; }
    void set_provider_mask(std::uint32_t mask) { provider_mask_ = mask; } // cursor+512 (bit i = provider i not picked)

    void tick(const GodHandInput&);              // 0x8288BAF0

    // FE actions (park-editor-fe.md 8)
    bool hold_new(std::span<const GodHandItem> items, bool use_list_matrix); // 0x8288D1F0 -> 0x828891B8
    // The catalogue preview (research/park_editor/remaining.md 1.4 Port): 825D15C8's sim part (no leash: the cursor to camera eye +
    // forward * camera distance, 0x82887F38) and 0x82888FE8 (the item held at the cursor with the last placed rotation; the preview
    // pose 0x828877A0 when cursor+272), then G+6049 = unlocked. The FE's A keeps it as the manipulated item.
    bool hold_preview(const GodHandItem& item, bool unlocked);
    bool reset_held();                           // 0x82888DA8 (manipulate L-stick click): rotation = the entry frame
    bool preview_shown() const { return preview_matrix_; }  // cursor+272
    float preview_angle() const { return preview_angle_; }  // cursor+352
    bool preview_unlocked() const { return preview_ui_; }   // G+6049
    bool preview() const { return preview_; }               // G+6048 (= mailbox +300: the FE blur request and its mask, 8288DB00)
    void auto_zoom();                            // 0x8288D488
    bool pick_up_hover();                        // 0x8288D418 -> 0x82889B40 (+ auto-zoom)
    bool place();                                // 0x8288D280 -> 0x828897E8
    void cancel();                               // 0x8288D330 -> 0x82889A98
    bool delete_held();                          // 0x8288D398 -> 0x82889D08
    bool delete_hover();                         // 0x8288D798
    void begin_group_select();                   // 0x82889EA8: explicit membership (research/park_editor/remaining.md 4)
    void end_group_select();                     // 0x82889548 case 0 / 0x82889DA0+0x82889E38
    // 0x82887D50 -> 0x8287A750: kGodHandGroupAdded / ...Member / ...TooFar / ...Full (FE: Full -> 825C8F10 popup); -1 nothing hovered
    int group_add_hover();
    bool group_remove_hover();                   // 0x8287AA70

    // state
    const GodHandVec3& cursor_position() const { return cursor_; } // cursor+96
    const Camera& camera() const { return cam_; }
    bool holding() const { return held_.has_value(); }
    int held_kind() const { return held_ ? held_->kind : -1; }
    std::vector<GodHandItem> held_items() const; // world transforms as displayed (snapped pose when snapped)
    ParkRows held_frame() const;                 // displayed transform of the held object
    const std::optional<GodHandItem>& hover() const { return hover_; } // cursor+4
    const std::optional<GodHandItem>& group_hover() const { return group_hover_; } // cursor+8
    const std::vector<GodHandItem>& group_selection() const { return group_members_; }
    bool group_selecting() const { return group_select_; } // cursor+14
    // cursor+12; 0x8288DBC8 writes the same value to RenderMan+0xDDF, the PostFX edge pass of the held items' outline
    bool validity_colouring() const { return validity_colouring_; }
    int hover_state() const { return hover_state_; }
    int held_state() const { return held_state_; }
    bool cursor_visible() const { return cursor_visible_; } // mailbox +112
    bool snapped() const { return snapped_; }    // cursor+509
    int snap_set() const { return snap_set_; }   // cursor+504
    bool snap_changed() const { return snap_changed_; } // cursor+510
    bool snap_pending() const { return snap_pending_; } // cursor+508
    bool rotation_step_active() const { return rot_active_; } // cursor+416
    float rotation_step_remaining() const { return rot_total_ - rot_progress_; }
    bool move_step_active() const { return move_active_; } // cursor+456
    float move_step_remaining() const { return move_total_ - move_progress_; }
    float elevate_accel() const { return elevate_accel_; } // +6056
    int step_counter() const { return step_counter_; } // +6052
    bool yaw_step_input() const { return yaw_input_; } // +6068
    bool pitch_step_input() const { return pitch_input_; } // +6069
    const GodHandVec3& step_forward_axis() const { return step_fwd_axis_; } // cursor+144
    const GodHandVec3& step_side_axis() const { return step_side_axis_; }   // cursor+160
    const GodHandVec3& pitch_axis() const { return pitch_axis_; }          // cursor+176
    // The axis gizmo's inputs (the render mailbox *(G+4), drawn by 0x8277F838, research/park_editor/remaining.md 6.4, RECOVERED):
    // +144 = mode 2 (0x8288B4E0), +160 / +176 = cursor+176 / +192 (0x8288BF28), +192 / +193 = mode 3, +208 / +224 = cursor+144 /
    // +160 (0x8288B4E0, 0x8288BAF0), +128 = the cursor (0x8288C088), +288 = the largest lane of the held item's vt+20 size (0x8288BAF0).
    const GodHandVec3& rotate_forward_axis() const { return fwd_axis_; }    // cursor+192
    GodHandVec3 held_size() const { return held_ ? held_->size : GodHandVec3{}; } // held vt+20
    std::array<float, 3> cursor_visual() const { return {visual80_, visual84_, visual88_}; } // cursor+80/+84/+88
    bool picked_from_park() const { return picked_; } // +5968
    bool stream_focus() const { return stream_focus_; }
    // options (natives 0x825B5650 .. 0x825B5730)
    std::uint8_t options() const { return options_; }
    bool snap_enabled() const { return (options_ & kGodHandOptionSnap) != 0; }
    bool collision_allowed() const { return (options_ & kGodHandOptionCollision) != 0; }
    bool invert_x() const { return (options_ & kGodHandOptionInvertX) != 0; }
    bool invert_y() const { return (options_ & kGodHandOptionInvertY) != 0; }
    float cursor_speed() const { return speed_; }
    int cursor_speed_level() const;              // GetCurrentCursorSpeed 0x825B5730

private:
    struct Held {                                // the held object (cursor+0)
        int kind = 0;
        ParkRows frame{};                        // base transform (item vt+8 / vt+32)
        std::optional<ParkRows> snap_frame;      // snapped transform (vt+36 sets, vt+40 clears; vt+28 returns it)
        std::vector<GodHandItem> items;          // rows relative to `frame`
        GodHandVec3 center{}, size{};            // bounds in frame space (vt+16 / vt+20)
        bool modifier_free = false;              // vt+68
    };

    void input_driver(const GodHandInput&);      // 0x8288C148
    void cursor_input(const GodHandInput&);      // 0x8288C310
    void camera_input(const GodHandInput&);      // 0x8288CE40
    void cursor_tick();                          // 0x82887568
    void preview_pose(float spin);               // 0x828877A0
    void camera_tick();                          // 0x82886CC8
    bool camera_collision(const GodHandVec3& look, GodHandVec3& eye); // 0x82886500
    void camera_look_at_cursor();                // 0x82886B78
    void pick();                                 // 0x82887B78
    void move_cursor(const GodHandVec3& move, bool animated); // 0x828883D8
    void move_step(bool smooth);                 // 0x82888890
    bool rotate(const GodHandVec3& axis, float angle, bool queue, bool reject_other_axis); // 0x82888990
    void rotation_step(bool smooth);             // 0x82888CE0
    void apply_rotation(const GodHandVec3& axis, float angle);
    bool set_cursor(const GodHandVec3& p, bool force); // 0x82887E88
    bool set_cursor_clamped(const GodHandVec3& p);     // 0x82887F38
    void translate_held(const GodHandVec3& delta);     // 0x82888F28
    bool inside_volumes(const GodHandVec3& p, const GodHandVec3& margin) const; // 0x82885C90
    GodHandVec3 nearest_in_volumes(const GodHandVec3& p, float margin) const;    // 0x82885E80
    GodHandVec3 nearest_item_axis(const GodHandVec3& ref, const GodHandVec3& a, const GodHandVec3& b) const; // 0x82887FA8
    void refresh_step_axes(bool bake);           // 0x828882A8
    void refresh_rotate_axes(bool reset);        // 0x8288BF28
    void bake_snap();                            // 0x8288AB50
    bool test_placement(const ParkRows& frame) const; // 0x82889940
    void release_held();                         // 0x82889A98
    void snap_start();                           // 0x8288A5E0 (outline)
    void snap_apply();                           // 0x82889F58 (outline)
    ParkRows display_frame() const;
    GodHandVec3 held_center(const ParkRows& frame) const;
    std::vector<GodHandItem> world_items(const ParkRows& frame) const;
    Held make_held(std::span<const GodHandItem> items, const ParkRows& frame, int kind) const;

    std::array<GodHandTuning, 4> tunings_;
    GodHandWorld world_;
    GodHandTuningKey key_ = GodHandTuningKey::Default;
    bool active_ = false;                        // +6013
    int mode_ = 0;                               // +5992
    std::uint32_t lock_ = 0;                     // +6000
    float sign_x_ = 1.f, sign_y_ = 1.f;          // +6004 / +6008
    std::uint8_t options_ = 0;                   // +6060
    float speed_ = 1.f;                          // +6064
    int step_counter_ = 0;                       // +6052
    float elevate_accel_ = 0.f;                  // +6056
    bool yaw_input_ = false, pitch_input_ = false; // +6068 / +6069
    bool preview_ = false, preview_ui_ = false;  // +6048 / +6049
    bool fixed_camera_ = false;                  // +5864
    bool catalogue_budget_ = false;              // +5965
    bool picked_ = false;                        // +5968
    bool stream_focus_ = false;                  // +6076
    bool cursor_visible_ = true;                 // mailbox +112
    std::vector<GodHandVolume> volumes_;         // bounds object +48..+52
    // cursor (GodHand+5200)
    std::optional<Held> held_;                   // +0
    std::optional<GodHandItem> hover_;           // +4
    std::optional<GodHandItem> group_hover_;     // +8
    std::vector<GodHandItem> group_members_;     // group item entries (80 bytes each from group+16)
    ParkRows group_frame_{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}; // group+4032: the first member's matrix
    int hover_state_ = 0, held_state_ = 0;
    bool validity_colouring_ = true;             // +12
    bool check_always_ = false;                  // +13
    bool group_select_ = false;                  // +14
    bool modifier_released_ = true;              // +15
    bool snap_on_ = true;                        // +16
    float visual80_ = 0.f, visual84_ = 0.f, visual88_ = 0.f; // +80 / +84 / +88
    GodHandVec3 cursor_{};                       // +96
    GodHandVec3 leash_anchor_{};                 // +112
    bool leash_ = false;                         // +128
    bool axes_valid_ = false;                    // +140
    GodHandVec3 step_fwd_axis_{}, step_side_axis_{}; // +144 / +160
    GodHandVec3 pitch_axis_{}, fwd_axis_{};      // +176 / +192
    bool pitch_axis_locked_ = false;             // +208
    std::array<GodHandVec3, 3> last_rotation_{}; // +224 .. +256
    bool preview_matrix_ = false;                // +272
    GodHandVec3 preview_eye_{};                  // +336 (G+5536): the camera eye of the +288..+351 snapshot (8288DB00 / 8288BAF0)
    float preview_angle_ = 0.f;                  // +352: the preview spin (0x828877A0 adds 0.01 per tick)
    std::array<GodHandVec3, 3> reset_rotation_{{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}}; // +368 .. +400 (Enter a31)
    bool rot_active_ = false;                    // +416
    GodHandVec3 rot_axis_{};                     // +432
    float rot_progress_ = 0.f, rot_total_ = 0.f; // +448 / +452
    bool move_active_ = false;                   // +456
    GodHandVec3 move_dir_{};                     // +464
    float move_progress_ = 0.f, move_total_ = 0.f, move_step_ = 0.f; // +480 / +484 / +488
    bool allow_collision_ = true;                // +492
    int snap_set_ = kGodHandSnapNone;            // +504
    bool snap_pending_ = false, snapped_ = false, snap_changed_ = false; // +508 / +509 / +510
    std::uint32_t provider_mask_ = 0;            // +512
    std::optional<GodHandSnapQuery> snap_query_; // the job set up by 0x8288A5E0
    // camera (GodHand+5728)
    Camera cam_;
    float pitch_delta_ = 0.f, yaw_delta_ = 0.f, zoom_delta_ = 0.f; // camera +112 / +116 / +128
    bool cam_fixed_look_ = false, cam_no_slide_ = true, cam_ceiling_ = false; // camera +136 / +137 / +138
    float cam_ceiling_y_ = 0.f;                  // camera +132
};

} // namespace skate3::assets
