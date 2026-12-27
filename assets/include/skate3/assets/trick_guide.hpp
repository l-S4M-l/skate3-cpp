// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== trick guide ==== Learn > Trick Guide's demonstration, read from the game data at run time (research/TRICK_GUIDE.md):
//  - the stage: miscload.big data/content/world/models/DIST_TrickGuide.rx2 + DIST_TrickGuide_Textures.rx2, the loose-world model
//    FrontEndState_TrickGuide's OnEnter (0x82618A40) loads, as a render-only map at its authored place (the scene plays at the origin);
//  - the camera: the "ViewScene" ICE camera group (scene hash 0x7F298808) of scene.big data/scene/ice_000.bin, one take per
//    trickbook_camera_tracks number (ICEManager::LoadCameraSet 0x828F51E8, SetPlaybackCamera 0x828F49D0);
//  - the skater's clip: scene.big data/scene/trickguide/<anim>1.abin (AnimPoolLoader::MakeAnimDBName 0x82826488).
#include "skate3/assets/replay_editor.hpp"
#include "skate3/assets/skate_map.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets::trick_guide {

inline constexpr const char* kSetModel = "world/models/DIST_TrickGuide";
inline constexpr const char* kSetTextures = "world/models/DIST_TrickGuide_Textures";
inline constexpr const char* kSetName = "TrickGuide"; // the map stem the viewer keys the stage on

// `big_dir`: the game's data/big folder. The stage's own frames; `rgba`: RGBA8 mip 0 textures instead of the stored originals.
bool set_available(const std::filesystem::path& big_dir);
SkateMap load_set(const std::filesystem::path& big_dir, bool rgba = false, std::size_t* unresolved = nullptr, std::vector<std::string>* notes = nullptr);

// SceneDirectory::ConvertStringToSceneHash: h = 0xFFFFFFFF, h = h * 33 + c per byte (case kept). "ViewScene" -> 0x7F298808.
constexpr std::uint32_t scene_hash(std::string_view name) {
    std::uint32_t h = 0xFFFFFFFFu;
    for (const char c : name) h = h * 33u + static_cast<unsigned char>(c);
    return h;
}
inline constexpr std::uint32_t kViewScene = scene_hash("ViewScene"); // StartSceneCharacterViewMode 0x82820BF0
static_assert(kViewScene == 0x7F298808u);

// "scene/trickguide/" + anim + "1.abin" under data/ (scene.big).
std::string anim_entry(std::string_view anim);

// One camera track: an ICE take (ICETakeData, 37 channels; ICE::RegisterElements 0x82903840 for the elements).
struct CameraTrack {
    double length = 0.0;                                            // pTakeData->Length as authored (seconds)
    replay::Channel<replay::CameraKey, replay::CameraSelectors> camera; // channel 0: EYE / LOOK / DUTCH / LENS; SPACE / AVATAR selectors
    bool cubic = true;                                              // CUBIC_EYE / CUBIC_LOOK on every interval (checked)
    std::optional<replay::Channel<replay::TimeKey>> time;          // channel 5 TIME_SCALE (percent); none: 100
    // ==== cutscenes ==== channel 1 (ICEUserChannelLens::UpdateFrameEnd 0x82676D48: LENS_LENGTH_AUX instead of LENS_LENGTH while the
    // interval's LENS_OVERRIDE is on; the near plane always) and channel 4 (the hand shake: type, strength, speed; UpdateShake 0x828F2410)
    std::optional<replay::Channel<replay::LensKey, replay::OverrideSelector>> lens;
    std::optional<replay::Channel<replay::ShakeKey>> shake;
    std::optional<replay::Channel<replay::FocusKey, replay::FocusSelector>> focus; // channel 3: what the camera is focused on
    // An edited scene (channel 35, an "assembly" take; kept here on the group's first track): the pieces of the group's takes it shows, `from` and
    // `to` in seconds of the take. Empty: the scene is its first take. A cut moves the scene's time, for camera and cast alike, to the next piece's
    // own moment (ICEManager::Update 0x828F4D10); the scene ends with the last piece.
    struct Piece {
        std::size_t track = 0;
        double from = 0.0, to = 0.0;
    };
    std::vector<Piece> edit;
    bool cut(std::size_t& piece, double& moment) const; // past the piece's end: on to the next one, what is over carried along
    double run(std::size_t piece, double moment) const; // how long the scene has run then: its sounds and subtitles, which no cut moves
    std::optional<double> loop_param;                               // channel 34: the FREEZE_CMD 9 (TrickGuideLoop) boundary
    // Channel 7 (ICEUserChannelOverlays::UpdateFrameBegin 0x82675B68): per interval its start parameter (0..1) and element 109, the
    // eSk8HUDNISState id posted to the FE (cMsgNISFEEvent 0x4EB59F71) when it changes (ids below 49): 0 Clear, 2 SpotFound_BottomLeft ...
    std::vector<std::pair<double, int>> overlays;
    // A post-fx channel of the take: per interval its end parameter, first key (the second is the next) and flag elements; per key
    // its element values. Channels 18 ICEUserChannelContrast {53 far, 54 far midpoint, 55 near, 56 near midpoint; flag 120},
    // 19 Saturate {57 far, 58 near; flag 121}, 20 Tint {59-61 near X Y Z, 62-64 far X Y Z; flags 122 near, 123 far, 124 on},
    // 17 Brightness {51 far, 52 near; flag 119}.
    struct PostChannel {
        std::vector<double> ends;
        std::vector<int> key0;
        std::vector<std::vector<std::uint32_t>> flags;
        std::vector<std::vector<float>> keys;
        // The interval holding `param`: its flags and the values between its two keys (straight: no CUBIC_* element, GetSlope 0x828F0990).
        std::pair<std::vector<std::uint32_t>, std::vector<float>> at(double param) const;
    };
    std::optional<PostChannel> contrast, saturate, tint, brightness;
    // ICE channel 13 BLOOM (elements 36 intensity, 37 threshold; interval flag 114; curved) and 15 FISHEYE (46 horizontal, 47 multiplier,
    // 48 vertical; flag 117), as ICE::RegisterElements quantises them (research/PARTY_PLAY.md section 13).
    std::optional<replay::Channel<replay::BloomKey, replay::OverrideSelector>> bloom;
    std::optional<PostChannel> fisheye;
    // ==== cutscenes ==== channels 32 (AUDIO_SPEECH: cmd, id, character) and 33 (AUDIO_POST: cmd, id): the scene's speech
    // (TU3 ICELITEUserChannelAudioSpeech / AudioPost UpdateFrameBegin 8268B108 / 8268B838 fire the command entering the
    // interval; cmd 0 None, 1 Queue, 2 Play; id = the speech id of data/audio/<lang>/nis.big, session notes nis-speech-report.md).
    struct AudioEvent {
        double start = 0.0; // seconds into the take
        int command = 0, id = 0, character = 0;
        bool post = false;  // channel 33
    };
    std::vector<AudioEvent> audio;
    // ==== cutscenes ==== channel 34 FREEZE_CMD token 4 (PhotoShot): the take's photo moments, seconds into the take. TU3
    // NIS.GetPhotoNISCount 0x8285F220 counts them (8 for photo_generic_mid / long / wide; session notes photo-outro-flow.md).
    std::vector<double> photo_marks;
    // Token 5 (PhotoShot_FixedFrame): the moments a "sequence" photo leaves a copy of the skater standing (photo_generic_seq_*: 8). Not
    // counted, so the picker of such a photo has no shots to choose from.
    std::vector<double> copy_marks;
    // Tokens 1 (Timeout) and 3 (Owned): where the scene stands still, seconds into the take, and for how long (element 144, frames of a
    // 30th). Token 7 (Jump): reaching the first, the scene goes back to the second (a celebration, which loops until it is answered).
    std::vector<std::array<double, 2>> stands;
    std::optional<std::array<double, 2>> jump;
};
// ==== cutscenes ==== data/scene/<kind>_NNN.bin with the highest number among `base` and the DLC packs, which is the one the game reads:
// "scene" (the directory, miscboot.big; TU3 FindSceneDataFile 0x82823898) or "ice" (the camera takes, scene.big; FindICEDataFile
// 0x82827DE8). A pack's file holds the base game's and every earlier pack's scenes too. Read once; throws when there is none.
const std::vector<std::uint8_t>& scene_file(const std::filesystem::path& base, const std::string& kind);
// The camera tracks of `scene` in that camera file (index = trickbook_camera_tracks number). Empty when unreadable.
std::vector<CameraTrack> load_camera_tracks(const std::filesystem::path& scene_big, std::uint32_t scene = kViewScene,
                                            std::vector<std::string>* notes = nullptr);

// What the takes are keyed around, skate world space. `player`: the skater's hips; for the trick guide scene entity 0's position (INFERRED
// the clip's trajectory root). `scene`: the scene's frame (X, Y, Z axes and position); without it the scene sits at the world's origin.
struct Avatars {
    std::array<float, 3> player{};
    std::optional<std::array<float, 16>> scene{};
};
struct CameraPose {
    std::array<float, 3> eye{}, look{}; // skate world space
    float dutch = 0.f;                   // turns (ICE DUTCH)
    float lens = 24.f;                   // mm
    float near_plane = 0.05f;            // m (CLIPPING_NEAR)
    struct Blur {
        float from = 0.f, full = 0.f, strength = 0.f;
    };
    std::optional<Blur> blur;            // what lies beyond the focus: blurred from `from` metres on, wholly from `full`; strength 0..1. None: all sharp
    replay::ShakeKey shake{};            // the hand shake: not in eye / look yet (viewer/examples/replay_host.hpp nis_camera)
    float fov_y_radians() const;         // 2 atan(15.960001 / lens) (ICELITEUserChannelLens 0x82684C68; I: ICE the same)
};
// ICECameraMover::UpdateTransformationMatrix / TransformToWorld (0x828F36B0) at take parameter `param` (0..1).
CameraPose evaluate(const CameraTrack&, double param, const Avatars&);
// ICEUserChannelTint::UpdateFrameEnd 0x8267A840: an ICE tint (X, Y, Z) as RGB, ICE::XYZ2HSV 0x828ED5C0 (hue = ICE::ATan(Y, X) as a
// 16-bit turn / 65536, saturation = min(sqrt(X^2 + Y^2), 1), value = Z) then ICELITE::HSV2RGB 0x82C872B8 (the six-sector conversion).
std::array<float, 3> ice_tint_rgb(float x, float y, float z);
// ICECameraMover::UpdateFrameBegin 0x828F1B38: mSimTime = clamp(TIME_SCALE * 0.01, 0.01, 1) (I: the scene's time multiplier).
double time_scale(const CameraTrack&, double param);

} // namespace skate3::assets::trick_guide
