// The MAIN-state mixer objects' frame on the game's MixMap, for the sounds on the audio engine: TU3's SFXObj_Jitter
// (object 14), SFXObj_VU (object 10) and the combo-multiplier inputs of SFXObj_Music (object 1, inputs 3 and 6), which
// live in the engine (rwac/skate3_main_objects.hpp), stepped once per audio update and written to the MixMap as DMix
// inputs before its tick. TU3 runs UpdateParams in one of the two
// alternating update groups (AudioSystem::Update 0x82485190: a frame over 0.02 s runs both), so at 60 Hz the jitterers
// step 30 times a second, as BoardRollingAudio's SkateBoard port does.
#pragma once

#include "grain_audio_output.hpp"
#include "rwac/audio_engine.hpp"

#include <array>
#include <cstdint>

namespace skate3::viewer::audio {

class MainMixObjects {
    bool toggle_{};
    float pending_dt_{};

public:
    // `music_vu`: the Music Master VuMeter's RMS averaged over channels 0..4 (MusicStream::vu), 0 with no music.
    // `combo_flags`: the game's combo multiplier word (0x8000 = x1.5, 0x4000 = x2, 0x2000 = x3; 0 with no multiplier).
    // `lesson_slowed`: a lesson's slowed time gives the board the weight of a x3 line (824898C8: audio state 8).
    void update(BoardRollingAudio& mixer, float dt, float music_vu, std::uint32_t combo_flags, bool lesson_slowed = false) {
        if (!rwac::AudioEngine::enabled()) return;
        pending_dt_ += dt > 0.f ? dt : 0.f;
        if (!(static_cast<double>(dt) > 0.02)) {
            toggle_ = !toggle_;
            if (!toggle_) return;
        } else {
            toggle_ = false;
        }
        const float group_dt = pending_dt_; // the time since this update group last ran
        pending_dt_ = 0.f;
        std::array<std::int32_t, 16> jitter;
        jitter.fill(-1);
        std::array<std::int32_t, 2> vu{};
        std::array<std::int32_t, 7> music;
        music.fill(-1);
        {
            auto& e = rwac::AudioEngine::get();
            auto guard = e.lock();
            if (!e.jitter.init(e.vault)) return; // db.big not open yet
            e.jitter.update(e.rng, [&](std::int32_t index, std::int32_t value) {
                if (index >= 0 && static_cast<std::size_t>(index) < jitter.size()) jitter[static_cast<std::size_t>(index)] = value;
            });
            // HOST: the speech master's VU is 0 (the voices are host sources); input 1 changes no output of the retail MixMap.
            e.vu.update(e.vault, music_vu, 0.f, [&](std::int32_t index, std::int32_t value) { vu[static_cast<std::size_t>(index)] = value; });
            e.combo.update(e.vault, combo_flags, group_dt, [&](std::int32_t index, std::int32_t value) { music[static_cast<std::size_t>(index)] = value; });
        }
        constexpr auto jitter_object = mixmap_keys::obj(0, 14), vu_object = mixmap_keys::obj(0, 10);
        for (std::size_t i = 0; i < jitter.size(); ++i)
            if (jitter[i] >= 0) mixer.mix_input(jitter_object, i, jitter[i]);
        mixer.mix_input(vu_object, 0, vu[0]);
        mixer.mix_input(vu_object, 1, vu[1]);
        constexpr auto music_object = mixmap_keys::obj(0, 1);
        mixer.mix_input(music_object, 3, lesson_slowed ? 32767 : music[3]);
        mixer.mix_input(music_object, 6, music[6]);
    }
};

} // namespace skate3::viewer::audio
