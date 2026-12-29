// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== career story ==== what a challenge and its cutscenes tell the game's mixer: the inputs of SFXObj_Announcer (MixMap object 0 of the MAIN state), SFXObj_CameraMan
// (3), SFXObj_NIS (6) and SFXObj_Challenge (11) as their UpdateParams write them (824CF218, 824D0720, 824E1230, 824EE198), and the Master's game speed (824D5160). The
// MixMap does the rest: the world steps back while an announcer talks, the board is silent under a story scene, every sound sinks in slow motion
// (research/CAREER_STORY.md 71). Inputs that change nothing one can hear in the port are left out.

#include "mixmap_runtime.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace skate3::viewer::audio {

// SFXObj_NIS::GetNISType 824E1950: 0 a photo, 1 a pro's scene, 2 a race's start or end, 3 a fly-through, 4 Own the Spot, 5 story, 6 a contest's best moments, 7 a film's, 8 a
// lesson's start, 9 its end, 10 a win or a team's introduction, 11 anything else or no scene. `type`: the scene directory's, `challenge`: the running one's (55 none).
constexpr int nis_kind(int type, bool replay, int challenge) {
    const auto is = [&](auto... types) { return ((challenge == types) || ...); };
    switch (type) {
    case 2: case 5: case 26: return 3;
    case 3: return 2;
    case 4: return is(7, 39, 40, 41, 46, 48) ? 7 : is(2, 8, 15) ? 6 : 1;
    case 6: return 0;
    case 12: case 13: return 4;
    case 15: case 18: return 5;
    case 16: return 1;
    case 19: case 21: return 8;
    case 20: return 9;
    case 23: return replay ? 7 : 3;
    case 24: return replay ? 1 : 3;
    case 25: return replay ? 6 : 3;
    case 27: return 10;
    default: return 11;
    }
}
// GetNISVol 824E1868: the NIS object's output that is the volume of the scene's own sound track, by nis_kind.
inline constexpr std::array<std::size_t, 12> kNisTrackOutput{3, 4, 5, 6, 7, 2, 8, 9, 13, 14, 15, 1};
// UpdateVoiceInfo 824A7FA0: the object and its output that are a voice's volume: 0 the main cast and 1 the living world as voice-overs, 2 the camera man, 3 the announcers, 4 a
// recording (nis.big).
inline constexpr std::array<std::array<std::uint32_t, 2>, 5> kVoiceOutput{{{6, 11}, {6, 10}, {3, 2}, {0, 2}, {6, 0}}};

struct StoryMix {
    int scene = 11;                             // nis_kind of the cutscene on show
    bool announcer = false, camera_man = false; // one of them is speaking
    bool contest = false, maloof = false;       // the challenge: a contest or a demo; one of the Maloof park's two (local data F80366582AB8737F)
    int lesson_time = 0;                        // how a lesson holds the time: 0 it runs, 1 slowed, 2 frozen, 3 paused
    float speed = 1.f;                          // the game's clock against the real one
    bool operator==(const StoryMix&) const = default;
};
// `set(object key, input, value)`
template <class SetInput> void story_inputs(const StoryMix& s, SetInput&& set) {
    using mixmap_keys::obj;
    const auto on = [](bool yes) { return yes ? 32767 : 0; };
    set(obj(0, 0), 0, on(s.announcer));
    set(obj(0, 3), 0, on(s.camera_man));
    static constexpr std::array<int, 12> kInput{2, 3, 4, 5, 6, 0, 7, 8, 10, 11, 13, -1}; // by nis_kind
    for (const int input : {0, 2, 3, 4, 5, 6, 7, 8, 10, 11, 13}) set(obj(0, 6), static_cast<std::size_t>(input), on(kInput[static_cast<std::size_t>(s.scene)] == input));
    set(obj(0, 6), 12, on(s.scene == 0 || s.scene == 7));
    set(obj(0, 11), 1, on(s.contest));
    set(obj(0, 11), 6, on(s.maloof));
    for (const int time : {1, 2, 3}) set(obj(0, 11), static_cast<std::size_t>(6 + time), on(s.lesson_time == time));
    set(mixmap_keys::master, 4, static_cast<int>(std::clamp(s.speed * 32767.f, 100.f, 32767.f)));
}

} // namespace skate3::viewer::audio
