// TU3's `Sk8::Audio::SFXObj_Wheels` on the audio engine: the wheels spinning in the air, in a manual and in the local
// skater's hands. A kind that begins plays the Jump or the Man spin-down sample of `data\audio\wheels.big`
// (alternately) through a voice of its own, from further into the sample the slower the skater rolls, into the Wheels
// sub mix: a peaking and a high-shelf filter the game speed and the wheel occlusion steer, the flange and environment
// sends, and the pan into a TU3 effect sub mix.
//
// C++ port of skate2-audio `player/wheels.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt), line by line, with TU3's differences applied. RECOVERED from the TU3
// image (IDB copy sk83_tu3-wheelsrail; dumps research/private/tu3/symbols/sounds/{air1,air8,env8,skate1,wheelsrail1}):
//  * constructor 0x824CD6F8: the two samples (`AudioAssetManager::SyncLoad("data\\audio/wheels.big|%s", eAssetType_Data)`,
//    whole into memory) and seek tables (`xcore::FileLoader::SyncLoad`), named by the aud_general `wheels` collection
//    (GlobalAttributeCollection +0x50), and their lengths; then CreateWheelsSubmix. Skate 2 builds the sub mix on the
//    first InitSFX instead.
//  * InitSFX 0x824CDC38 (vtable 0x822FC848 slot 7): the MixMap output on and mbPlayData1 (+0x60) = 1: the first start
//    plays the Jump spin. (Same as Skate 2 InitSFX 0x825151b0.)
//  * ProcessUpdate 0x824CDC70: ProcessWheels for InAir (PlayerPhysics +0x14C), InManual (+0x154) and HoldingBoard (local
//    player, and +0x2CC with +0x134, or +0x2F8), then UpdateSubmix. Skate 2's HoldingBoard is off-board + holding or a
//    hand plant.
//  * ProcessWheels 0x824CDD28: the start offset is mSampleLength x (1 - fsel-limited((PlayerPhysics +0xD0 / MaxSpeed) x
//    3.6)), HoldingBoard capped at 0.26 (k5_OMaxDeckUp); the local player's start posts the flange send (Wheels output
//    4); while the kind lasts the voice follows output 1, or 5 when +0x154 (manual balance), 6 when +0x134 (board in
//    hand), 7 when +0x2F8 (skitching), and pitch output 2; an expelled voice (state 2, +0x47) is freed and not started
//    again until the kind ends. Skate 2 picks 5 / 6 / 7 by manual / holding / hand plant.
//  * StartWheelVoice 0x824CEAF0: stage 1, SnP1 -> Rch0 -> Rsp0 -> Gai0 -> Sen0 (all mono); SnP1 event 5 with the seek time,
//    the RAM sample, the seek table and expel mode 1.0; UpdateWheelsVoice(0, 1); the Send into the sub mix.
//  * UpdateWheelsVoice 0x824CEE00: Gai0 attribute 0 = volume, Rsp0 attribute 0 = pitch. FreeWheelVoice 0x824CEF60.
//  * CreateWheelsSubmix 0x824CE108: stage 2, Sub0, PI20, HS20, Sen0, Sen0 (mono), Pn21, Sen0 (six channels); plug-in 6 ->
//    the effect sub mix of effects-collection (+0x8C) key 55E6488906A2E330 with local = 0 (Skate 2: the master sub mix),
//    plug-in 4 -> GlobalEffects' environment send, plug-in 3 -> flange 0 (mpFlangeSubPluginPtrs[0]) at level 0.
//  * UpdateSubmix 0x824CE488 while a wheel voice exists: Pn21 = output 0 x 0.005493248; for the local player PI20 =
//    fmadd(fmsub(x, occluded, x open), y, x open) Hz, gain, Q and HS20 = x shelf Hz, fmadd(occluded - open gain, y, open
//    gain) with x = min(PlayerPhysics +0xDC, 1) (a NaN is kept: fcmpu / ble), y = +0x2A8 (wheel occlusion), and the
//    flange send = output 4; the environment send = output 3. Same as Skate 2.
//  * Destroy 0x824CDBF0: the three voices; the sub mix stays.
// HOST: one instance (the port's one local skater); the voices and the sub mix are released when the owner goes
// (TU3's ~SFXObj_Wheels is not traced: INFERRED that it frees the sub mix). The caller holds the engine lock for every
// call except WheelsData::load, which only reads files.
#pragma once

#include "skate3/io/long_path.hpp"
#include "audio_engine.hpp"

#include "skate3/assets/big_archive.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

namespace wheels_detail {
// `GlobalAttributeCollection::aud_general_wheels` (+0x50): aud_general "wheels" (skate2-audio WHEELS).
inline constexpr Collection WHEELS{0xC1831BDB6CB1B1EAull, 0x03B710C80E1AC13Eull};
// The Jump and Man spins: sample and seek-table names (`char*`), lengths in seconds.
inline constexpr std::array<std::uint64_t, 2> SAMPLE_NAME{0x044FB3ECB9FCB35Full, 0x243117D2CD2EDC70ull};
inline constexpr std::array<std::uint64_t, 2> SEEK_TABLE_NAME{0x82F1E6D5A0300576ull, 0x6CD2B3AB6ACF77C4ull};
inline constexpr std::array<std::uint64_t, 2> SAMPLE_LENGTH{0xFD874514FD49261Eull, 0x8CC31309D10F1763ull};
// ProcessWheels' board speed divisor.
inline constexpr std::uint64_t MAX_SPEED = 0x4890392C91829954ull;
// UpdateSubmix: the peaking frequency occluded and open (`int`), its gain and Q; the high-shelf frequency (`int`) and
// its gain occluded and open.
inline constexpr std::uint64_t PEAK_FREQUENCY_OCCLUDED = 0xCB85086FA8B931A1ull;
inline constexpr std::uint64_t PEAK_FREQUENCY = 0x5DDF8C07AC1D35C4ull;
inline constexpr std::uint64_t PEAK_GAIN = 0x3EC2F1716EF20A56ull;
inline constexpr std::uint64_t PEAK_Q = 0xCF8F01B573765924ull;
inline constexpr std::uint64_t SHELF_FREQUENCY = 0xE7759E1A690900F2ull;
inline constexpr std::uint64_t SHELF_GAIN_OCCLUDED = 0x28F57A87418A5CF3ull;
inline constexpr std::uint64_t SHELF_GAIN = 0x23B41479F58EFF7Full;
// GlobalAttributeCollection +0x8C (the effects collection) and the Wheels sub mix's effect.
inline constexpr Collection EFFECTS{0x42AFE160E647167Cull, 0xD7EDBD362D7D2152ull};
inline constexpr std::uint64_t WHEELS_EFFECT = 0x55E6488906A2E330ull;

// `eWheelsType`.
inline constexpr std::size_t IN_AIR = 0;
inline constexpr std::size_t IN_MANUAL = 1;
inline constexpr std::size_t HOLDING_BOARD = 2;

// flt_822F8628 (3.6) and k5_OMaxDeckUp (0.26): the board speed scale and the cap the held board's fraction keeps.
inline const float SPEED_SCALE = std::bit_cast<float>(0x40666666u);
inline const float HOLDING_MAX = std::bit_cast<float>(0x3E851EB8u);
// The mixer scales (0x38000100 = 1/32767, 0x39800000 = 2^-12, 0x3BB400B4 = 180/32767).
inline const float VOLUME_SCALE = std::bit_cast<float>(0x38000100u);
inline const float PITCH_SCALE = std::bit_cast<float>(0x39800000u);
inline const float AZIMUTH_SCALE = std::bit_cast<float>(0x3BB400B4u);

// A voice's plug-ins (StartWheelVoice): SndPlayer1, Rechannel, Resample, Gain, Send.
inline constexpr std::uint8_t VOICE_RESAMPLE = 2;
inline constexpr std::uint8_t VOICE_GAIN = 3;
inline constexpr std::uint8_t VOICE_SEND = 4;
// The sub mix's (CreateWheelsSubmix): SubMix, PeakingIir2, HighShelfIir2, the flange Send, the environment Send,
// Pan2D1 (six channels), the effect Send.
inline constexpr std::uint8_t SUBMIX_PEAKING = 1;
inline constexpr std::uint8_t SUBMIX_HIGH_SHELF = 2;
inline constexpr std::uint8_t SUBMIX_FLANGE_SEND = 3;
inline constexpr std::uint8_t SUBMIX_REVERB_SEND = 4;
inline constexpr std::uint8_t SUBMIX_PAN = 5;
inline constexpr std::uint8_t SUBMIX_EFFECT_SEND = 6;

// `fsel d, a, c, b`: c when a >= 0 (-0 included), else b (a NaN picks b).
inline float fsel(float a, float c, float b) { return a >= 0.f ? c : b; }
} // namespace wheels_detail

// The files the constructor 0x824CD6F8 loads: the Jump and Man samples (whole, as TU3's eAssetType_Data load) and their
// seek tables, read from the retail wheels.big at run time. Needs no engine lock.
struct WheelsData {
    std::array<std::optional<DataRef>, 2> samples, seek_tables;

    bool complete() const { return samples[0] && samples[1] && seek_tables[0] && seek_tables[1]; }

    // `names` / `seek_names`: the aud_general `wheels` texts (SAMPLE_NAME / SEEK_TABLE_NAME). A missing archive or member
    // leaves its slot empty.
    static WheelsData load(const std::filesystem::path& wheels_big, const std::array<std::string, 2>& names,
                           const std::array<std::string, 2>& seek_names) {
        WheelsData out;
        if (!skate3::io::is_regular_file(wheels_big)) return out;
        const skate3::assets::BigArchive archive(wheels_big);
        const auto read = [&](const std::string& name) -> std::optional<DataRef> {
            if (name.empty()) return std::nullopt;
            const auto* entry = archive.find(name);
            if (!entry) return std::nullopt;
            return DataRef{std::make_shared<const std::vector<std::uint8_t>>(archive.read(*entry)), 0};
        };
        for (std::size_t i = 0; i < 2; ++i) {
            out.samples[i] = read(names[i]);
            out.seek_tables[i] = read(seek_names[i]);
        }
        return out;
    }
};

// The PlayerPhysics (SFXCTL_PlayerPhysics) fields and the player state ProcessUpdate reads.
struct WheelsInputs {
    float player_speed{};   // +0xD0 (m/s)
    bool in_air{};          // +0x14C
    bool manual{};          // +0x154 (manual balance: InManual, and output 5)
    bool holding{};         // +0x134 (board in hand: output 6)
    bool off_board{};       // +0x2CC (with +0x134: HoldingBoard)
    bool skitching{};       // +0x2F8 (HoldingBoard, output 7)
    float time_scale{1.f};  // +0xDC
    float occlusion{};      // +0x2A8 (sub_824B2088)
    bool local{true};       // CSTATE_Player +0x48
};

// The SFXObj_Wheels MixMap object's outputs (state 1 object 2, 0x40010020): GetAzimuthFromMixer(0),
// GetVolumeFromMixer(1, 3, 4, 5, 6, 7), GetPitchFromMixer(2).
struct WheelsOutputs {
    std::int32_t azimuth0{}, volume1{}, pitch2{4096}, volume3{}, volume4{}, volume5{}, volume6{}, volume7{};
};

class Skate3Wheels {
    // mpWheelsData / mpSeekTable, mSampleLength: Jump, Man.
    WheelsData data_;
    std::array<float, 2> sample_length_{};
    // mbPlayingAirWheels, mbPlayingManualWheels, mbPlayingHoldingBoardWheels.
    std::array<bool, 3> playing_{};
    // mpWheelsSubmix.
    VoiceId submix_{};
    // mpWheelsVoice.
    std::array<std::optional<VoiceId>, 3> voices_{};
    // mbPlayData1: the next start plays the Jump spin.
    bool play_data_1_{};
    std::uint64_t starts_{};
    // HOST: the player's volume sliders, multiplying the Gain volume UpdateWheelsVoice posts (TU3 drives them through the
    // MixMap Master inputs; 1 leaves TU3's value), as rwac/fe_hud.hpp does for the FE splices.
    float host_gain_{1.f};

    PluginRef submix(std::uint8_t index) const { return PluginRef{submix_, index}; }

public:
    // The constructor 0x824CD6F8 with `data` already loaded: the lengths, then CreateWheelsSubmix 0x824CE108. nullopt when
    // the sub mix cannot be built. Caller holds the engine lock.
    static std::optional<Skate3Wheels> create(AudioEngine& e, WheelsData data) {
        namespace wd = wheels_detail;
        Skate3Wheels w;
        w.data_ = std::move(data);
        for (std::size_t i = 0; i < 2; ++i) w.sample_length_[i] = e.vault.f32(wd::WHEELS, wd::SAMPLE_LENGTH[i]);
        const auto voice = e.core.create_voice(2, "Wheels", {
            PlugInConfig{kind::SubMix{""}, 1},
            PlugInConfig{kind::PeakingIir2{}, 1},
            PlugInConfig{kind::HighShelfIir2{}, 1},
            PlugInConfig{kind::Send{}, 1},
            PlugInConfig{kind::Send{}, 1},
            PlugInConfig{kind::Pan2D1{std::nullopt}, 6},
            PlugInConfig{kind::Send{}, 6},
        });
        if (!voice) return std::nullopt;
        w.submix_ = *voice;
        // sub_82491108(GlobalEffects, index, 0): the effect's sub mix, its attributes left alone (local = 0).
        const auto effect = e.global_effects.skate3_effect(e.core, e.vault.i32(wd::EFFECTS, wd::WHEELS_EFFECT), false, e.vault, e.rng);
        e.core.connect_send(w.submix(wd::SUBMIX_EFFECT_SEND), effect);
        e.core.connect_send(w.submix(wd::SUBMIX_REVERB_SEND), e.global_effects.reverb_sub_mix());
        e.core.connect_send(w.submix(wd::SUBMIX_FLANGE_SEND), e.global_effects.flange_sub_mix(0));
        e.core.set_attribute(w.submix(wd::SUBMIX_FLANGE_SEND), 0, 0.f);
        return w;
    }

    // InitSFX 0x824CDC38: the Jump spin next. (Its MixMap output switch is the owner's.)
    void init_sfx() { play_data_1_ = true; }

    // Destroy 0x824CDBF0: the voices; the sub mix and the playing flags stay. Caller holds the engine lock.
    void destroy(AudioEngine& e) {
        for (std::size_t type = 0; type < voices_.size(); ++type) free_wheel_voice(e, type);
    }

    // HOST: the voices and the sub mix (the owner is going). Caller holds the engine lock.
    void release(AudioEngine& e) {
        destroy(e);
        if (submix_.valid()) e.core.release_voice(submix_);
        submix_ = VoiceId{};
    }

    // ProcessUpdate 0x824CDC70 (the object has no UpdateParams). Caller holds the engine lock.
    void process_update(AudioEngine& e, const WheelsInputs& in, const WheelsOutputs& out) {
        namespace wd = wheels_detail;
        process_wheels(e, wd::IN_AIR, in.in_air, in, out);
        process_wheels(e, wd::IN_MANUAL, in.manual, in, out);
        const bool holding = in.local && ((in.off_board && in.holding) || in.skitching);
        process_wheels(e, wd::HOLDING_BOARD, holding, in, out);
        update_submix(e, in, out);
    }

    // HOST: the sliders' gain for the next voice updates. Caller holds the engine lock.
    void set_host_gain(float gain) { host_gain_ = gain; }

    std::uint64_t starts() const { return starts_; }
    bool any_voice() const { return voices_[0] || voices_[1] || voices_[2]; }

private:
    // ProcessWheels 0x824CDD28: a kind starts its voice when it begins, follows mixer output 1 (or 5 in a manual
    // balance, 6 with the board in hand, 7 skitching) and pitch output 2 while it lasts, and frees the voice when the
    // kind ends or the voice is expelled.
    void process_wheels(AudioEngine& e, std::size_t type, bool play, const WheelsInputs& in, const WheelsOutputs& out) {
        namespace wd = wheels_detail;
        if (!playing_[type]) {
            if (!play) return;
            playing_[type] = true;
            const float scaled = (in.player_speed / e.vault.f32(wd::WHEELS, wd::MAX_SPEED)) * wd::SPEED_SCALE;
            const float low = wd::fsel(-scaled, 0.f, scaled);
            float speed = wd::fsel(1.f - low, low, 1.f);
            if (type == wd::HOLDING_BOARD && speed > wd::HOLDING_MAX) speed = wd::HOLDING_MAX;
            const std::size_t data = play_data_1_ ? 0 : 1;
            const float time = sample_length_[data] * (1.f - speed);
            play_data_1_ = !play_data_1_;
            start_wheel_voice(e, type, data, time);
            if (in.local) {
                const float flange = static_cast<float>(out.volume4) * wd::VOLUME_SCALE;
                e.core.set_attribute(submix(wd::SUBMIX_FLANGE_SEND), 0, flange);
            }
            return;
        }
        if (!play) {
            if (voices_[type]) free_wheel_voice(e, type);
            playing_[type] = false;
            return;
        }
        const auto voice = voices_[type];
        if (!voice) return;
        if (e.core.voice_state(*voice) == VoiceState::Expelled) {
            free_wheel_voice(e, type);
            return;
        }
        float volume = static_cast<float>(out.volume1) * wd::VOLUME_SCALE;
        if (in.manual) volume = static_cast<float>(out.volume5) * wd::VOLUME_SCALE;
        else if (in.holding) volume = static_cast<float>(out.volume6) * wd::VOLUME_SCALE;
        else if (in.skitching) volume = static_cast<float>(out.volume7) * wd::VOLUME_SCALE;
        const float pitch = static_cast<float>(out.pitch2) * wd::PITCH_SCALE;
        update_wheels_voice(e, type, volume, pitch);
    }

    // StartWheelVoice 0x824CEAF0: the spin from `time` seconds (SnP1 event 5 with the seek table, expelled once it ends),
    // silent until the next update, sent into the sub mix.
    void start_wheel_voice(AudioEngine& e, std::size_t type, std::size_t data, float time) {
        namespace wd = wheels_detail;
        if (voices_[type]) return;
        voices_[type] = e.core.create_voice(1, "Wheels", {
            PlugInConfig{kind::SndPlayer1{1.0f}, 1},
            PlugInConfig{kind::Rechannel{}, 1},
            PlugInConfig{kind::Resample{}, 1},
            PlugInConfig{kind::Gain{}, 1},
            PlugInConfig{kind::Send{}, 1},
        });
        const auto voice = voices_[type];
        if (!voice) return;
        PlayParams params;
        params.seek_time = static_cast<double>(time);
        params.ram_sample = data_.samples[data];
        params.seek_table = data_.seek_tables[data];
        params.expel_mode = 1.f;
        e.core.play(PluginRef{*voice, 0}, std::move(params));
        update_wheels_voice(e, type, 0.f, 1.f);
        e.core.connect_send(PluginRef{*voice, wd::VOICE_SEND}, submix(0));
        ++starts_;
    }

    // UpdateWheelsVoice 0x824CEE00: the Gain's volume (HOST: times the sliders' gain) and the Resample's pitch.
    void update_wheels_voice(AudioEngine& e, std::size_t type, float volume, float pitch) {
        namespace wd = wheels_detail;
        if (const auto voice = voices_[type]) {
            e.core.set_attribute(PluginRef{*voice, wd::VOICE_GAIN}, 0, volume * host_gain_);
            e.core.set_attribute(PluginRef{*voice, wd::VOICE_RESAMPLE}, 0, pitch);
        }
    }

    // FreeWheelVoice 0x824CEF60.
    void free_wheel_voice(AudioEngine& e, std::size_t type) {
        if (const auto voice = voices_[type]) e.core.release_voice(*voice);
        voices_[type].reset();
    }

    // UpdateSubmix 0x824CE488 while a voice exists: the pan (output 0); for the local player the filters (the game
    // speed, at most 1, scales their frequencies and the wheel occlusion blends to the occluded values) and the flange
    // send (output 4); the environment send (output 3).
    void update_submix(AudioEngine& e, const WheelsInputs& in, const WheelsOutputs& out) {
        namespace wd = wheels_detail;
        if (!submix_.valid() || !any_voice()) return;
        e.core.set_attribute(submix(wd::SUBMIX_PAN), 0, static_cast<float>(out.azimuth0) * wd::AZIMUTH_SCALE);
        if (in.local) {
            const auto& v = e.vault;
            const float occluded = static_cast<float>(v.i32(wd::WHEELS, wd::PEAK_FREQUENCY_OCCLUDED));
            const float open = static_cast<float>(v.i32(wd::WHEELS, wd::PEAK_FREQUENCY));
            const float peak_gain = v.f32(wd::WHEELS, wd::PEAK_GAIN);
            const float peak_q = v.f32(wd::WHEELS, wd::PEAK_Q);
            const float shelf_frequency = static_cast<float>(v.i32(wd::WHEELS, wd::SHELF_FREQUENCY));
            const float shelf_occluded = v.f32(wd::WHEELS, wd::SHELF_GAIN_OCCLUDED);
            const float shelf_open = v.f32(wd::WHEELS, wd::SHELF_GAIN);
            float speed = in.time_scale;
            if (speed > 1.f) speed = 1.f;
            const float occlusion = in.occlusion;
            const float base = speed * open;
            const float frequency = fmadd(std::fmaf(speed, occluded, -base), occlusion, base);
            const float shelf_gain = fmadd(shelf_occluded - shelf_open, occlusion, shelf_open);
            e.core.set_attribute(submix(wd::SUBMIX_PEAKING), 0, frequency);
            e.core.set_attribute(submix(wd::SUBMIX_PEAKING), 1, peak_gain);
            e.core.set_attribute(submix(wd::SUBMIX_PEAKING), 2, peak_q);
            const float flange = static_cast<float>(out.volume4) * wd::VOLUME_SCALE;
            e.core.set_attribute(submix(wd::SUBMIX_HIGH_SHELF), 0, speed * shelf_frequency);
            e.core.set_attribute(submix(wd::SUBMIX_HIGH_SHELF), 1, shelf_gain);
            e.core.set_attribute(submix(wd::SUBMIX_FLANGE_SEND), 0, flange);
        }
        e.core.set_attribute(submix(wd::SUBMIX_REVERB_SEND), 0, static_cast<float>(out.volume3) * wd::VOLUME_SCALE);
    }
};

} // namespace skate3::viewer::audio::rwac
