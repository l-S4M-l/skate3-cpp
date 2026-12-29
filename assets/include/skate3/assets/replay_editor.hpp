// SPDX-License-Identifier: GPL-3.0-only
// Create > Replay Editor (TU3 FE state 12 FrontEndState_Replay2, BE::ReplayEditorBackEnd, the ICELITE take and camera).
// Evidence: research/REPLAY_EDITOR.md (addresses, RECOVERED / INFERRED labels). The host records the presentation and
// shows the take at `take().param`; this file is the edit model, the editor cameras, the movie natives and the pad.
#pragma once

#include "skate3/assets/retail_screen.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace skate3::assets {
class ConfirmPopup;
namespace replay {

// ICE axes (RECOVERED, ConvertMatrix4ToSkate 0x8267FCB0): ICE (x, y, z) = skate (z, x, y); z is up.
struct V3 {
    float x{}, y{}, z{};
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float length(V3);
inline V3 ice_from_skate(float x, float y, float z) { return {z, x, y}; }
inline std::array<float, 3> skate_from_ice(V3 v) { return {v.y, v.z, v.x}; }

// The scene avatars the camera elements refer to, at one take parameter (GetAvatarPosition 0x82681870, ICE world):
// 1 ReplayCamera = the recorded game camera, 2 ReplayLookat = 3 m along its forward, 3 FocusPlayer = the skater's hips.
struct Avatars {
    V3 replay_camera, replay_lookat, hips;
};

// Element values of one key per channel (ICELITE RegisterElements 0x82C8FAD8; channel 0 camera, 4 shake, 5 time).
struct CameraKey {
    V3 eye{};          // 0..2 EYE_X/Y/Z
    V3 look{};         // 3..5 LOOK_X/Y/Z
    float dutch = 0.f; // 6 DUTCH (turns)
    float lens = 24.f; // 9 LENS_LENGTH (mm)
    float tangent_eye = 1.f, tangent_look = 1.f; // 7 TANGENT_EYE (eye, dutch, lens), 8 TANGENT_LOOK: a scene's takes only, the editor never writes them
};
// Per-interval camera selectors (ICEElementDesc::SetValue(ElementData[id], interval)): 86 SPACE_EYE, 87 SPACE_LOOK
// (0 player, 1 world), 88 AVATAR_EYE, 89 AVATAR_LOOK, 90 AVATAR_ORBIT, 92 AVOID_STATIC_OBJECTS. Default = the game camera.
struct CameraSelectors {
    int eye_space = 0, look_space = 0, eye_avatar = 2, look_avatar = 3, orbit_avatar = 2, avoid_static = 0;
};
struct NoSelectors {};
struct TimeKey {
    float scale = 100.f; // 25 TIME_SCALE (percent)
};
struct ShakeKey {
    float type = 0.f, amplitude = 0.f, frequency = 0.f; // 102 SHAKE_TYPE, 23 SHAKE_AMPLITUDE, 24 SHAKE_FREQUENCY
};
// ==== replay-camera-menu ==== the colour channels only the Skate.Create ("CCF0007") editor edits. Element ids, channel numbers
// and defaults from RegisterElements 0x82C8FAD8 (RECOVERED); the setters 0x82C81750 / 0x82C810A8 / 0x82C813B0 / 0x82C81AC8 write
// the near and far element alike and set the interval's *_OVERRIDE element (113 / 114 / 116 / 119) to 1.
struct BrightnessKey {
    float near_value = 0.f, far_value = 0.f; // 56 BRIGHTNESS_NEAR, 55 BRIGHTNESS_FAR (channel 18, default 0, -1..1)
};
struct ContrastKey {
    float near_value = 1.f, far_value = 1.f; // 59 CONTRAST_NEAR, 57 CONTRAST_FAR (channel 19, default 1, 0..50; the midpoints 60 / 58 stay 0.5)
};
struct SaturateKey {
    float near_value = 0.f, far_value = 0.f; // 64 SATURATE_NEAR, 63 SATURATE_FAR (channel 21, default 0, 0..1)
};
struct TintKey {
    float near_x = 0.f, near_y = 0.f, far_x = 0.f, far_y = 0.f; // 65 / 66 / 68 / 69 TINT_* (channel 22, default 0, -1..1)
};
struct OverrideSelector {
    int on = 0; // the interval's *_OVERRIDE element (default 0)
};
// ==== cutscenes ==== three more channels of a scene's camera take (ICE::RegisterElements 0x82903840, whose element numbers these are)
struct LensKey {
    float lens = 24.f, near_plane = 0.05f, tangent = 1.f; // 10 LENS_LENGTH_AUX (mm), 14 CLIPPING_NEAR (m), 12 TANGENT_LENS (channel 1)
};
struct BloomKey {
    float intensity = 1.f, threshold = 1.4f; // 36 BLOOM_INTENSITY, 37 BLOOM_THRESHOLD (channel 13)
};
struct FocusKey {
    float nearest = 0.f, farthest = 0.f;                 // 18 NEAR_FOCUS, 19 FAR_FOCUS (m; channel 3)
    float falloff = 0.f, intensity = 0.f, tangent = 1.f; // 20 BLUR_FALLOFF, 21 BLUR_INTENSITY, 22 TANGENT_RAWFOCUS
};
struct FocusSelector {
    int on = 0, relative = 0; // 105 RAWFOCUS_OVERRIDE, 106 RAWFOCUS_RELATIVE
};

// ICELITEChannel: intervals over the take parameter 0..1 (ends stored as u16 / 65535, GetIntervalParameter 0x82C87B28),
// each between two keys; a hard cut (clip marker) is a boundary where the neighbours do not share a key (IsHardCut
// 0x82C879D8), a soft marker (key) is a shared one.
template <class Key, class Selectors = NoSelectors>
struct Channel {
    struct Interval {
        std::uint16_t end = 65535;
        int key0 = 0, key1 = 1;
        Selectors selectors{};
    };
    std::vector<Key> keys{Key{}, Key{}};
    std::vector<Interval> intervals{Interval{}};

    int count() const { return static_cast<int>(intervals.size()); }
    double start(int i) const { return i <= 0 ? 0.0 : intervals[static_cast<std::size_t>(i - 1)].end / 65535.0; }
    double end(int i) const { return intervals[static_cast<std::size_t>(i)].end / 65535.0; }
    int at(double param) const;                 // the interval holding param (a boundary belongs to the next interval)
    bool hard_cut_after(int i) const;           // boundary between i and i + 1
    Key value(double param) const { return value_in(at(param), param); } // ICELITETake::SetParameter (channel) 0x82C89A50
    Key value_in(int interval, double param) const;
    bool insert(double param, bool hard, double frame_delta); // ICELITETake::Insert 0x82C892D8
    void harden(int i);                         // ICELITETake::Harden 0x82C89698: interval i shares no key
    void remove_boundary(int i);                // the boundary between i and i + 1
    void reset(const Key& k);                   // one interval
    // TU3's key count (nKeys): ICELITETake::Delete 0x82C89528 removes a deleted boundary's keys with it (ChangeSize new_keys -1 /
    // -2, RECOVERED); remove_boundary leaves them in `keys` unused, so the count is the keys the intervals still use.
    int live_keys() const {
        std::vector<bool> used(keys.size());
        int n = 0;
        for (const auto& in : intervals)
            for (const int k : {in.key0, in.key1})
                if (k >= 0 && k < static_cast<int>(keys.size()) && !used[static_cast<std::size_t>(k)]) { used[static_cast<std::size_t>(k)] = true; ++n; }
        return n;
    }
};

struct Take {
    double length = 0.0;                       // seconds (pTakeData->Length)
    double param = 0.0;                        // playhead fParameter 0..1
    double start_head = 0.0, end_head = 1.0;   // mStartHeadFrame / mEndHeadFrame (LoadCurrentTake 0x82C84130 defaults)
    Channel<CameraKey, CameraSelectors> camera;
    Channel<TimeKey> time;
    Channel<ShakeKey> shake;
    // Skate.Create only (each channel has its own clips there: Insert 0x825083E0 cuts the current channel alone).
    Channel<BrightnessKey, OverrideSelector> brightness; // ICE channel 18
    Channel<ContrastKey, OverrideSelector> contrast;     // 19
    Channel<SaturateKey, OverrideSelector> saturation;   // 21
    Channel<TintKey, OverrideSelector> tint;             // 22
};

enum class CameraType { follow = 0, tripod = 1, free = 2, game = 3 }; // eReplayCameraType
CameraType camera_type(const CameraSelectors&);                      // GetCamera 0x82508CE8

struct CameraPose {
    V3 eye, look; // ICE world
    float dutch = 0.f, lens = 24.f;
    bool avoid_static = false;
};
// The mover's UpdateTransformationMatrix 0x82C8B9F8 (interval >= 0: that interval, the one being edited).
CameraPose evaluate_camera(const Take&, double param, const Avatars&, int interval = -1);
float lens_fov_degrees(float lens);                                   // 2 atan(15.960001 / lens) (0x82684C68)

// One recorded shake take (UpdateShake 0x82C8AF50): per frame quaternion xyz and position xyz in ICE camera axes.
struct ShakeTake {
    std::vector<std::array<float, 6>> frames;
    double fps = 30.0;
};
// The retail shake takes, read at runtime from data/scene/ICELite.bin in the game's big/scene.big (context 1000 "Shake",
// group k = SHAKE_TYPE k; ICELITEManager::LoadCameraSet 0x82C8DCB0). Empty when the archive or the entry is missing.
std::vector<ShakeTake> load_shake_takes(const std::filesystem::path& scene_big);

} // namespace replay

// Host <-> editor wiring.
struct ReplaySweepHit {
    float fraction = 0.f; // 0..1 along from -> to (the sphere centre's first contact)
    replay::V3 normal{};  // ICE axes
};
struct ReplayModel {
    double seconds = 0.0;                                     // recorded footage (take length)
    std::function<replay::Avatars(double param)> avatars;     // the recording at a take parameter
    // World collision for the editing cameras (User_ICELITEWorldManager, Presentation::AddLineTest): a fat line (swept sphere)
    // from -> to in ICE axes.
    std::function<std::optional<ReplaySweepHit>(replay::V3 from, replay::V3 to, float radius)> sweep;
    std::function<void()> exit_editor;                        // Flow message 145: leave the editor and resume the game
};

// Pad state as cXenonPadDevice reads it (wButtons bits, triggers 0..255, sticks -32768..32767).
struct ReplayPad {
    std::uint16_t buttons = 0;
    std::uint8_t left_trigger = 0, right_trigger = 0;
    std::int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

class ReplayEditorScreen final : public RetailScreen {
public:
    // skate_create: the Skate.Create DLC product "CCF0007" is granted (sub_82518AD0: unlockable category 12 DLC_PRODUCT from the
    // pack's data/unlocks/*.unlock). TU3 then runs a different editor throughout: OnEnter 0x826102A8 loads screen 71
    // replay2/replay_editor3 (else 72 replay_editor2), help 0x82616AD0 screen 74 replay_help2 (else 73), and every
    // `sub_82518AD0(.., "CCF0007")` branch below (channels on Y, the Camera / Speed / Shake / colour panels, X = the editor
    // menu, B = the quit popup). The host passes the movie that matches.
    ReplayEditorScreen(std::shared_ptr<const AptMovieContext>, ReplayModel&, bool skate_create = false);
    const bool skate_create;
    ConfirmPopup* popup_screen = nullptr; // popup/sk8popup (OpenPopup)
    RetailScreen* help_screen = nullptr;  // replay2/replay_help (FE state 13), replay_help2 with Skate.Create
    std::function<const AptTextureBinding*(std::string_view)> marker_textures; // marker_default / _glow, key_default / _glow

    void pad(const ReplayPad&, double seconds); // one display frame of pad input (FE ReceiveInput + OnUpdate, BE SimUpdate / UpdateCameras)
    void hold_buttons(const ReplayPad&);       // right after opening: these buttons are already down (no press edge in the editor)
    void update(double seconds) override;
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const override;
    bool input(FeInput) override { return false; } // the editor reads the pad itself (pad())
    // mCustomRender's "CustomTimeline": DrawHardCuts / DrawMarkers in the control's slot of the movie (under mReplay).
    bool custom_control(std::string_view type, const CustomControlDraw&) const override;

    const replay::Take& take() const { return take_; }
    int mode() const { return mode_; }
    int channel_tab() const { return tab_; }                           // BE+620 (Skate.Create; 0 = Camera otherwise)
    // Replay Mode (menu id 4, popup callback 0x82615728): [0] green screen, [1] player visible, [2] skaters visible. Each pick posts
    // the flag flipped (Hermes 0x6BD9CB5A / 0xF81BE84E / 0x02217C9B, handlers 0x8279EBD8 / 0x8279EC38 / 0x8279EC98 store it in RenderMan).
    const std::array<bool, 3>& replay_mode_flags() const { return replay_mode_; }
    int help_mode_value() const;                                       // GetHelpMode 0x82613FE8 (replay_help pages)
    bool camera_edit_active() const { return camera_edit_active_; }   // byte_83037414: collision on
    replay::CameraPose camera_pose(const replay::Avatars&) const;
    // User_ICELITEWorldManager::ResolveAgainstStaticObjects + HandlePostCollisionOrbitCam: the corrected eye moves the keys.
    replay::V3 resolve_collision(const replay::CameraPose&, const replay::Avatars&);
    std::vector<replay::ShakeTake> shake_takes; // indexed by SHAKE_TYPE (host loads private/replay/shake.txt)

protected:
    void on_open() override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;

private:
    void tick(const ReplayPad&);              // one 60 Hz FE / BE tick (OnUpdate dT = 16, FrontEndManager::Update 0x825D8B50)
    struct ButtonEdges { std::array<bool, 56> pressed{}, released{}, repeat{}; std::array<float, 56> value{}; };
    ButtonEdges update_buttons(const ReplayPad&); // cInputPad::Update 0x82966F30: the per-button records (held / debounce / repeat)
    void end_orbit();                         // 0x82613988: the instant replay's follow camera off (+176, EndSetup)
    void key(int keycode);                   // FrontEndState_Replay2::ReceiveInput 0x826127B8 (FE keycode 0..55)
    void timeline_key(int keycode);           // ProcessEditTimeLineInput 0x82612C28 / instant variant 0x82613988
    void effects_key(int keycode);            // 0x82612038 (stock)
    void effects_key_create(int keycode);     // 0x82612328 (Skate.Create)
    void editor_menu();                       // 0x82614F38: the editor menu popup (the quit popup when it has nothing to offer)
    void quit_or_menu();                      // 0x82614E58: Skate.Create the quit popup, else the editor menu
    void quit_popup();                        // ID_REPLAY_EDITOR_QUIT No / Yes (callback 0x82616798)
    void reset_channels(bool all);            // 0x82C7F728: every key deleted, one fresh interval (the current channel / all)
    void apply_channel(bool soft);            // 0x82507438 Skate.Create branch: the current channel's value at the cursor
    void set_mode(int mode);                  // ReplayEditorBackEnd::SetCurrentEditorMode 0x82508930
    void movie_state(int state);
    void refresh_cursor();                    // RefreshCursor 0x826144C0
    void return_to_timeline();                // 0x82615648
    void show_hide_ui(bool shown);            // 0x82615560
    void show_cursor(bool shown);             // 0x826155E8
    void open_popup(std::vector<std::string> options, std::string description, std::function<void(int)> chosen, bool cancelable);
    void open_help();
    // backend / controller
    int over_marker() const;                  // IsOverMarker 0x82508D88: 0 none, 1 clip, 2 key
    int marker_at_cursor() const;             // sub_825084C8
    bool marker_limit() const;                // 0x82613500
    void insert_clip_marker();                // ICELITEController::InsertKeys 0x82C7F610
    void delete_marker();                     // 0x825086F0 / DeleteMarker 0x82C7FD60
    void jump_key(int direction);             // JumpToPreviousKey 0x825088B8 / JumpToNextKey 0x82C7F378
    void move_cursor(double delta);           // ICELITEController::MoveCursor 0x82C7EF90
    void check_camera_overwrite();            // 0x82614148
    void set_new_camera(bool overwrite);      // 0x82614330
    bool setup_camera(replay::CameraType, bool advanced, bool edit); // ICELITEController::Setup*Cam 0x82C7FFB8 / 0x82C80298 / 0x82C80540 / 0x82C807F0
    void end_setup();
    void to_bubble();                         // 0x82C82A50
    void from_bubble();                       // 0x82C82E40
    void change_key(int index, float delta);  // ChangeKeyElementValue 0x82C826D0
    void update_cameras(double render_frames); // ReplayEditorBackEnd::UpdateCameras 0x82509558 (render thread)
    void read_effects();                      // 0x825079A0
    void apply_simple_effects();              // 0x82507438 (stock branch)
    int footage_seconds() const;              // CalculateFootageLengthInSeconds 0x8250B590
    int camera_edit_index() const;            // GetCameraEditIndex 0x8250A8E8
    int selected_row() const;                 // sub_8250B218: the effects row id
    template <class F> void edit_camera_keys(F&&);
    replay::Avatars avatars_now() const;

    ReplayModel& model_;
    replay::Take take_;
    int mode_ = 0, last_mode_ = 0;
    // FE state (ST+...)
    bool ui_visible_ = true, instant_ = true, ready_ = false, input_active_ = false, pending_orbit_edit_ = false;
    bool orbit_active_ = false, exiting_ = false;
    float trigger_v_ = 0.f, start_v_ = 0.f, end_v_ = 0.f, free_height_ = 0.f;
    // BE fields
    double cursor_v_ = 0.0;                    // +0x34 (take parameter per tick)
    float cam_a_ = 0.f, cam_b_ = 0.f, cam_c_ = 0.f, cam_height_ = 0.f; // +0x50 +0x54 +0x58 +0x70
    float free_d_ = 0.f, free_e_ = 0.f, free_f_ = 0.f, free_g_ = 0.f; // +0x60 +0x64 +0x68 +0x6C
    float zoom_delta_ = 0.f;                   // ST+120 (applied by the FE through UpdateCameraZoom)
    int edit_index_ = 0;                       // +0x198 / GetEditIndex (internal 0..8)
    int speed_ = 100, shake_ = 0;              // +0x19C / +0x1B8
    // Skate.Create (ReadEffects 0x825079A0 / the steps 0x8250AB28 / 0x8250ADF8): the channel tab, the colour values, the tint row
    int tab_ = 0;                              // +620: 0 Camera, 1 Speed, 2 Shake, 3 Brightness, 4 Contrast, 5 Saturate, 6 Tint
    int brightness_ = 0, saturation_ = 0, contrast_ = 10; // +416 (x100, -100..100) / +420 (x100, 0..100) / +424 (x10, 10..30)
    std::array<int, 4> tint_{};                // +624..+636 R G B A (x255, 0..250 in steps of 25)
    int tint_row_ = 0;                         // +640 (0..3)
    // Replay Mode: RenderMan +0x347AC green screen, +0x347B4 player visible, +0x347B0 skaters visible. The RenderMan ctor 0x827FDAE8
    // sets 0 / 1 / 1; the editor's entry and exit do not reset them (they persist for the process, RECOVERED).
    std::array<bool, 3> replay_mode_{false, true, true};
    int marker_ = 0;                           // +508 (0 none, 1 clip, 2 key, 3 reset, 4 out of bounds)
    bool show_markers_ = false;                // +0x23C
    bool camera_edit_active_ = false;          // byte_83037414
    // ICELITEController: the edit bubble (mBubbleSpin / mBubbleTilt in 65536-per-turn units, kept unquantised here)
    float bubble_spin_ = 0.f, bubble_tilt_ = 0.f;
    float bubble_size_ = 1.f, height_offset_ = 0.f;
    bool shift_ = false, advanced_ = false;
    int edit_interval_ = -1;                   // the interval a camera edit writes (selectors, keys)
    int edit_key_ = -1;                        // the key the edit moves (state 16: the left part's END key; state 15: the key at the cursor)
    double setup_param_ = 0.0;                 // the cursor of the Setup (EndSetup re-seats it)
    bool setup_inserted_ = false;              // EndSetup has a Setup to finish
    replay::V3 collide_prev_{};                // User_ICELITEWorldManager: the previous post-collision camera position
    bool collide_first_ = true;                // mIsInFirstFrame (Reset 0x82682A40)
    void clear_soft_markers();                 // ICELITEController::ClearSoftMarkers
    void reset_to_game_cam();                  // ResetToGameCam 0x82C7FE88
    void enable_camera(replay::CameraType, bool advanced, bool overwrite, bool edit); // EnableOrbitCamera 0x82614658 / 0x82614A18 / 0x82614B70 / 0x82614C78
    void tripod_position(float a, float b, float c); // UpdateTripodCamPosition 0x82C80A78
    void tripod_height(float d);               // UpdateTripodCamHeight 0x82C80EA0
    void free_height(float d);                 // 0x82C80DE0
    void strafe(float lateral, float forward); // ChangeKeyElementValue 3 / 4
    void zoom(float delta);                    // UpdateCameraZoom 0x82C80B48
    bool any_soft_markers_in_clip() const;     // 0x82508828
    replay::CameraKey edit_key_value() const;
    const replay::CameraSelectors& edit_selectors() const;
    void show_marker_limit();
    // pad
    ReplayPad previous_{};
    double tick_clock_ = 0.0, camera_clock_ = 0.0;
    std::array<int, 56> repeat_counter_{}, debounce_{};
    std::array<bool, 56> held_{};
    double last_cursor_ = -1.0;
};

// replay2/replay_help (FE state 13): FEReplayMenu.GetHelpMode chooses the pages; B closes, A pages.
class ReplayHelpScreen final : public RetailScreen {
public:
    explicit ReplayHelpScreen(std::shared_ptr<const AptMovieContext>);
    std::function<int()> help_mode;
protected:
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
};

} // namespace skate3::assets
