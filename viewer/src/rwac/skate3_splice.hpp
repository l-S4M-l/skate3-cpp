// TU3's splice voice (16 bytes, vtable 0x822fbf3c, constructor 0x82497f48): a splice playing into a voice of its
// own (0x82498248): processing stage 1, a stereo SubMix and two stereo Sends, the first into GlobalEffects'
// environment send at the level each update sets (0 until then), the second into the sub mix the sound was made
// for (a TU3 effect sub mix or the mastering mix). C++ port of `Skate3Splice` / `follow` in skate2-audio
// `player/skate3_mix.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt).
#pragma once

#include "audio_engine.hpp"

#include <bit>
#include <optional>

namespace skate3::viewer::audio::rwac {

class Skate3Splice {
    std::optional<SpliceId> splice_;
    VoiceId voice_{};

public:
    // The constructor 0x82497f48: the voice, then `new Splice(bank, index, the voice's SubMix)` and its Play (no
    // time stretch) with a silent update of zero delta. Caller holds the engine lock.
    static std::optional<Skate3Splice> create(AudioEngine& e, std::size_t bank, std::int32_t index, PluginRef target) {
        const auto voice = e.core.create_voice(1, "Skate3Splice", {
            PlugInConfig{kind::SubMix{""}, 2},
            PlugInConfig{kind::Send{}, 2},
            PlugInConfig{kind::Send{}, 2},
        });
        if (!voice) return std::nullopt;
        e.core.connect_send(PluginRef{*voice, 1}, e.global_effects.reverb_sub_mix());
        e.core.set_attribute(PluginRef{*voice, 1}, 0, 0.f);
        e.core.connect_send(PluginRef{*voice, 2}, target);
        Skate3Splice s;
        s.voice_ = *voice;
        s.splice_ = e.splicer.create_splice(e.core, bank, index, PluginRef{*voice, 0});
        if (s.splice_) {
            SpliceUpdateParams update{};
            update.vol = 0.f; update.pitch = 1.f; update.az = 0.f; update.delta = 0.f; update.spread = 1.f; update.time_stretch = 1.f;
            e.splicer.play_splice(e.core, *s.splice_, SplicePlayParams{}, update);
        }
        return s;
    }

    // Splicer::Splice::IsPlaying of the splice.
    bool is_playing(const AudioEngine& e) const { return splice_ && e.splicer.is_playing(*splice_); }

    // 0x82498140: Splice::Update with `update`, then the environment send's level (the first Send's attribute 0).
    void update(AudioEngine& e, SpliceUpdateParams update, float wet) {
        if (splice_) e.splicer.update_splice(e.core, *splice_, update);
        e.core.set_attribute(PluginRef{voice_, 1}, 0, wet);
    }

    // The destructor 0x82498068: the splice deleted, then the voice released.
    void destroy(AudioEngine& e) {
        if (splice_) e.splicer.release_splice(e.core, *splice_);
        splice_.reset();
        e.core.release_voice(voice_);
    }
};

// TU3 `AudioSystem::CreateSplicerReverbVoice` 0x82488dd0 and the splice playing into it (the wheel hits, the ollie
// and the out-of-manual landing of SFXObj_Contacts): processing stage 4, a six-channel SubMix "Splicer Wet SubMix"
// and two Sends, the first into GlobalEffects' environment send at the level fixed at creation, the second into the
// sub mix the sound was made for. Freed with `AudioSystem::FreeSubmixVoice`. Port of skate2-audio
// `collision::create_splicer_reverb_voice` / `Contacts::play_voiced` (Wispp, GPL-3.0).
class WetSplice {
    std::optional<SpliceId> splice_;
    VoiceId voice_{};

public:
    static std::optional<WetSplice> create(AudioEngine& e, std::size_t bank, std::int32_t index, float wet, PluginRef target) {
        const auto voice = e.core.create_voice(4, "Splicer Wet SubMix", {
            PlugInConfig{kind::SubMix{"Splicer Wet SubMix"}, 6},
            PlugInConfig{kind::Send{}, 6},
            PlugInConfig{kind::Send{}, 6},
        });
        if (!voice) return std::nullopt;
        e.core.connect_send(PluginRef{*voice, 1}, e.global_effects.reverb_sub_mix());
        e.core.set_attribute(PluginRef{*voice, 1}, 0, wet);
        e.core.connect_send(PluginRef{*voice, 2}, target);
        WetSplice s;
        s.voice_ = *voice;
        s.splice_ = e.splicer.create_splice(e.core, bank, index, PluginRef{*voice, 0});
        if (s.splice_) {
            SpliceUpdateParams update{};
            update.vol = 0.f; update.pitch = 1.f; update.az = 0.f; update.delta = 0.f; update.spread = 1.f; update.time_stretch = 1.f;
            e.splicer.play_splice(e.core, *s.splice_, SplicePlayParams{}, update);
        }
        return s;
    }

    bool is_playing(const AudioEngine& e) const { return splice_ && e.splicer.is_playing(*splice_); }

    void update(AudioEngine& e, SpliceUpdateParams update) {
        if (splice_) e.splicer.update_splice(e.core, *splice_, update);
    }

    void destroy(AudioEngine& e) {
        if (splice_) e.splicer.release_splice(e.core, *splice_);
        splice_.reset();
        e.core.release_voice(voice_);
    }
};

// A splice with no voice of its own (`new Splice(bank, index, subMix)` and its Play: no time stretch, volume 0,
// pitch 1, azimuth 0, spread 1, delta 0), playing straight into `target`. Caller holds the engine lock.
inline std::optional<SpliceId> play_splice(AudioEngine& e, std::size_t bank, std::int32_t index, PluginRef target) {
    auto splice = e.splicer.create_splice(e.core, bank, index, target);
    if (splice) {
        SpliceUpdateParams update{};
        update.vol = 0.f; update.pitch = 1.f; update.az = 0.f; update.delta = 0.f; update.spread = 1.f; update.time_stretch = 1.f;
        e.splicer.play_splice(e.core, *splice, SplicePlayParams{}, update);
    }
    return splice;
}

// The owner's mixer outputs as a Splice::Update: volume / 32767, pitch / 4096, azimuth x 180 / 32767 (VOLUME_SCALE
// 0x38000100, PITCH_SCALE 0x39800000, AZIMUTH_SCALE 0x3BB400B4, player/mod.rs), the state's delta time, `spread`
// and time stretch 1.
inline SpliceUpdateParams mixer_update(std::int32_t volume, std::int32_t pitch_4096, std::int32_t azimuth_raw, float delta,
                                       float spread = 0.f) {
    SpliceUpdateParams update{};
    update.vol = static_cast<float>(volume) * std::bit_cast<float>(0x38000100u);
    update.pitch = static_cast<float>(pitch_4096) * std::bit_cast<float>(0x39800000u);
    update.az = static_cast<float>(azimuth_raw) * std::bit_cast<float>(0x3BB400B4u);
    update.delta = delta;
    update.spread = spread;
    update.time_stretch = 1.f;
    return update;
}

// One update of a sound in a splice voice (TU3 0x824f0038, 0x824bebd8 and UpdateJumpsAndLands 0x824be900): deleted
// once it stops playing, else volume / 32767, pitch / 4096, azimuth x 360 / 65536 from the owner's mixer outputs,
// the state's delta time, spread 0 and time stretch 1, with the env send at `wet` / 32767. Returns false once the
// slot is empty. Caller holds the engine lock.
inline bool follow(AudioEngine& e, std::optional<Skate3Splice>& sound, std::int32_t volume, std::int32_t pitch_4096,
                   std::int32_t azimuth_raw, std::int32_t wet, float delta) {
    if (!sound) return false;
    if (!sound->is_playing(e)) {
        sound->destroy(e);
        sound.reset();
        return false;
    }
    sound->update(e, mixer_update(volume, pitch_4096, azimuth_raw, delta), static_cast<float>(wet) * std::bit_cast<float>(0x38000100u));
    return true;
}

// The same for a sound in a "Splicer Wet SubMix" voice (its wet level stays as created): the voice is freed with the
// splice once it ends.
inline bool follow(AudioEngine& e, std::optional<WetSplice>& sound, std::int32_t volume, std::int32_t pitch_4096,
                   std::int32_t azimuth_raw, float delta, float spread = 0.f) {
    if (!sound) return false;
    if (!sound->is_playing(e)) {
        sound->destroy(e);
        sound.reset();
        return false;
    }
    sound->update(e, mixer_update(volume, pitch_4096, azimuth_raw, delta, spread));
    return true;
}

// The same for a splice with no voice (SFXObj_Contacts' plain `Splice::Update` with spread 0).
inline bool follow(AudioEngine& e, std::optional<SpliceId>& sound, std::int32_t volume, std::int32_t pitch_4096,
                   std::int32_t azimuth_raw, float delta, float spread = 0.f) {
    if (!sound) return false;
    if (!e.splicer.is_playing(*sound)) {
        e.splicer.release_splice(e.core, *sound);
        sound.reset();
        return false;
    }
    auto update = mixer_update(volume, pitch_4096, azimuth_raw, delta, spread);
    e.splicer.update_splice(e.core, *sound, update);
    return true;
}

// Releases whatever a slot holds.
inline void release(AudioEngine& e, std::optional<Skate3Splice>& sound) { if (sound) sound->destroy(e); sound.reset(); }
inline void release(AudioEngine& e, std::optional<WetSplice>& sound) { if (sound) sound->destroy(e); sound.reset(); }
inline void release(AudioEngine& e, std::optional<SpliceId>& sound) { if (sound) e.splicer.release_splice(e.core, *sound); sound.reset(); }

} // namespace skate3::viewer::audio::rwac
