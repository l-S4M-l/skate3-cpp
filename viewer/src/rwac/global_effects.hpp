// `Sk8::Audio::GlobalEffects` (0x43C bytes, constructor 0x82505c10): the two environment
// reverbs every wet send feeds, the two flanges, and the LFO task that sweeps them.
//
// `CreateReverbVoice` 0x824f3618 (one channel up to the six-channel pans):
// - "EnvSendSub" (stage 199): SubMix, Send 1 and Send 2 at each instance's `fxlevel`. Its
//   SubMix is `GetReverbSubMix`, the bus of every wet send.
// - "EnvSub" per instance (200): SubMix, Gain (`fxgain`), PeakingIir2 (the notch), three Sends
//   into the instance's reverb and its two delays.
// - "RvrbSub" per instance (201): SubMix, Delay (pre-delay), ReverbModel1, Gain, two Sends into
//   the instance's left and right "rvrbfiltsub".
// - "rvrbfiltsub" (202) and "rvrbdelaysub" (201), two each per instance: SubMix, (Delay,)
//   HighPassIir2, LowPassIir2, Gain, Pan2D1 (6), Send (6) to the master mix.
//
// `CreateFlangeVoice` 0x824f44a0: "FlangeSub" (150) twice, index 0 for patches 0x2000/0x3000
// and 1 for 0x4000: SubMix, Delay, PeakingIir2, Send (wet, into "EnvSendSub"), Gain (dry),
// Pan2D1 (6), Send (6) to the master mix.
//
// TU3 adds eight effect sub mixes (0x82490CA0, after `CreateLFOs`), stage 253, six channels:
// SubMix, DistortionClip, two PeakingIir2, Send to the master mix. Its darkcatch sounds play into
// the one `GlobalAttributeCollection` +0x8C names, and the local player's sound sets its filters from that
// effect's attributes (0x824916E8); every audio update switches them all off again
// (0x82491180). Built only when a Skate 3 sound first asks for one.
//
// Every Delay reads its constructor parameter one word past the float the creators store (the
// debug `Param` is {tag, value}): the assert path pointer there is a tiny negative number, so
// every line starts at its 256-sample minimum and its timer grows it to the delay asked for.
//
// C++ port of skate2-audio `global_effects.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "core.hpp"
#include "random.hpp"
#include "rwac_math.hpp"
#include "vault.hpp"
#include "vmx.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace skate3::viewer::audio::rwac {

// The module-private items of `global_effects.rs`.
namespace global_effects {

// TU3's effect class and its eight collections (`qword_8224DC78`).
inline constexpr std::uint64_t SKATE3_EFFECT_CLASS = 0xAA801D9FC0ADBBBFull;
inline constexpr std::array<std::uint64_t, 8> SKATE3_EFFECTS{
    0x42DDFA3F5011BAB4ull, 0xDA24A51DDC51EDF3ull, 0x201C88714085E3C3ull,0x8AF23914D89E4AF0ull,
    0xF7CFA0A8D2F98BDEull, 0x8AA93567C056736Bull, 0x87D5F21D9A71736Aull, 0xBFA2D9D8C138F925ull,
};
// Whether the effect takes its own attributes (otherwise its jitter values, not ported).
inline constexpr std::uint64_t SKATE3_USE_ATTRIBUTES = 0xC6DA68C12A3822D2ull;
// Each PeakingIir2's frequency, gain and Q: (high, low) attribute pairs.
inline constexpr std::array<std::array<std::pair<std::uint64_t, std::uint64_t>, 3>, 2> SKATE3_FILTERS{{
    {{
        {0x5B48CBEB3EB440D2ull, 0x2B77D4F58AF71CCFull},
        {0x7317CC02098BDFF6ull, 0x90A94DDDA5F804CBull},
        {0xF30B7500D67E206Bull, 0xB4190B5C42432FA2ull},
    }},
    {{
        {0x3264F689300A522Aull, 0x1DA611DA4DE5A67Aull},
        {0x54868EDE952EF581ull, 0x25853859640A3796ull},
        {0x594D91B30B95483Aull, 0xCDF599CDEC9C7C64ull},
    }},
}};
// The DistortionClip's level.
inline constexpr std::uint64_t SKATE3_CLIP_LEVEL = 0x2086A0CE99C39A86ull;

struct Skate3Effects {
    std::array<VoiceId, 8> voices{};
    // `+0x47C`: switched on this update.
    std::array<bool, 8> active{};
};

// `TWO_PI_3`.
inline constexpr float TWO_PI = std::bit_cast<float>(0x40C90FDBu);
// `kEnableReverb` (`Audio_Debug` "Enable Reverb", default on).
inline constexpr bool ENABLE_REVERB = true;

} // namespace global_effects

// The id `RWAudioLFOTask::AddTimer` 0x824f4920 registers its `TIMERSTAGE_BEFORECOMMANDS` timer
// under.
inline constexpr std::uint32_t LFO_TIMER_ID = 0x4C464F20u;
// The patch of flange 1 (`patchID == 0x4000` picks it).
inline constexpr std::uint32_t FLANGE_PATCH_1 = 0x4000u;

// `Sk8::Audio::LFOParms` (0x20 bytes): `out = maxrange * depth * sin(2 pi t / cycletime) + base`.
struct LfoParms {
    float cycle_time{};
    float cur_time{};
    float depth{};
    float base{};
    float max_range{};
    float out{};
    PluginRef plugin{};
    // Never set by `SetFlangeParms` (taken as 0).
    std::size_t attribute{};
};

// The LFO fields of `tFlangePresetParms` `SetFlangeParms` copies (the plug-in is the flange's).
struct LfoShape {
    float cycle_time{};
    float depth{};
    float base{};
    float max_range{};
    friend bool operator==(const LfoShape&, const LfoShape&) = default;
};

// The `left_*` / `right_*` fields of `tEnvRvrbPresetParms`.
struct FilterParms {
    float lpf_freq{};
    float hpf_freq{};
    float gain{};
    float panazimuth{};
    float panradius{};
    float lfe_level{};
    friend bool operator==(const FilterParms&, const FilterParms&) = default;
};

// The `delay_0_*` / `delay_1_*` fields of `tEnvRvrbPresetParms`.
struct DelayParms {
    float time{};
    float fbgain{};
    float time_lfodepth{};
    float time_lfofreq{};
    float lpf_freq{};
    float hpf_freq{};
    float gain{};
    float panazimuth{};
    float panradius{};
    float lfe_level{};
    float pan_lfodepth{};
    float pan_lfofreq{};
    friend bool operator==(const DelayParms&, const DelayParms&) = default;
};

// `Sk8::Audio::tEnvRvrbPresetParms` (0xD4 bytes).
struct EnvRvrbPresetParms {
    std::size_t inst{};
    float fxlevel{};
    float fxgain{};
    float notch_freq{};
    float notch_gain{};
    float notch_q{};
    float notch_freq_lfodepth{};
    float notch_freq_lfofreq{};
    float send_reverb{};
    std::array<float, 2> send_delay{};
    float predelay_time{};
    float predelay_fbgain{};
    float reverb_time{};
    float reverb_size{};
    float reverb_brightness{};
    float reverb_gain{};
    // Left then right.
    std::array<FilterParms, 2> filter{};
    std::array<DelayParms, 2> delay{};
    friend bool operator==(const EnvRvrbPresetParms&, const EnvRvrbPresetParms&) = default;
};

// `Sk8::Audio::tEnvRvrbRuntimeParms` (0x54 bytes) as `UpdateReverb` reads it.
struct EnvRvrbRuntimeParms {
    std::size_t inst{};
    float fxlevel{};
    float notch_freq{};
    float notch_freqlfodepth{};
    float notch_freqlfofreq{};
    float left_gain{};
    float left_panazimuth{};
    float right_gain{};
    float right_panazimuth{};
    std::array<float, 2> delay_time{};
    std::array<float, 2> delay_panazimuth{};
    std::array<float, 2> delay_timelfodepth{};
    std::array<float, 2> delay_timelfofreq{};
    std::array<float, 2> delay_panlfodepth{};
    std::array<float, 2> delay_panlfofreq{};
    friend bool operator==(const EnvRvrbRuntimeParms&, const EnvRvrbRuntimeParms&) = default;
};

// `Sk8::Audio::tFlangePresetParms` (0x60 bytes). Only the LFOs reach the plug-ins.
struct FlangePresetParms {
    std::uint32_t patch_id{};
    float delay_time{};
    float delay_feedback{};
    float notch_freq{};
    float notch_gain{};
    float notch_q{};
    float wet_depth{};
    float dry_depth{};
    LfoShape delay_lfo{};
    LfoShape notch_lfo{};
    friend bool operator==(const FlangePresetParms&, const FlangePresetParms&) = default;
};

namespace global_effects {

// `Sk8::Audio::tFlangeRuntimeParms` (0x24 bytes); the attribute indices are never set (0).
struct FlangeRuntimeParms {
    float pan{};
    float wet_depth{};
    float dry_depth{};
    PluginRef pan_plugin{};
    PluginRef wet_send{};
    PluginRef dry_gain{};
};

// `SKATE2_TRACE_SKATE3_DARKCATCH`: an effect switched on, with the values it was given.
inline void trace_skate3_effect(std::size_t index, bool attributes, float clip, const std::array<std::array<float, 3>, 2>& filters) {
    static const bool TRACE = [] {
#ifdef _MSC_VER
        char* value = nullptr;
        std::size_t length = 0;
        const bool set = _dupenv_s(&value, &length, "SKATE2_TRACE_SKATE3_DARKCATCH") == 0 && value != nullptr;
        std::free(value);
        return set;
#else
        return std::getenv("SKATE2_TRACE_SKATE3_DARKCATCH") != nullptr;
#endif
    }();
    if (TRACE) {
        const auto list = [](const std::array<float, 3>& f) { return std::format("[{}, {}, {}]", f[0], f[1], f[2]); };
        std::fputs(std::format("skate 3 darkcatch audio: effect {} attributes {}: clip {} filters {} {}\n", index, attributes, clip,
                               list(filters[0]), list(filters[1]))
                       .c_str(),
                   stderr);
    }
}

} // namespace global_effects

struct GlobalEffectsTestAccess;

class GlobalEffects {
    // The tests read the private fields (the Rust tests sit in the module).
    friend struct GlobalEffectsTestAccess;

    // +0x000..+0x024: the voices.
    VoiceId env_send_sub_{};
    std::array<VoiceId, 2> env_sub_{};
    std::array<VoiceId, 2> rvrb_{};
    std::array<VoiceId, 4> rvrb_filt_{};
    std::array<VoiceId, 4> rvrb_delay_{};
    // +0x068.
    float global_reverb_volume_{};
    // +0x06C.
    std::array<VoiceId, 2> flange_sub_{};
    // +0x07C, +0x0C4.
    std::array<global_effects::FlangeRuntimeParms, 2> flange_runtime_{};
    std::array<FlangePresetParms, 2> flange_preset_{};
    // +0x18C: `mLFOTaskObject.mLFOParms`.
    std::array<LfoParms, 14> lfos_{};
    // +0x364, +0x438: the last `SetupReverb` parameters.
    EnvRvrbPresetParms tpp_{};
    bool tpp_set_{};
    PluginRef master_{};
    std::optional<global_effects::Skate3Effects> skate3_effects_;
    // What sub_82491180 reads from each effect's collection every update (read once here).
    struct Skate3Static { std::array<bool, 8> attributes{}, present{}; std::array<float, 8> clip{}; };
    std::optional<Skate3Static> skate3_static_;

    static PluginRef plugin(VoiceId voice, std::uint8_t index) { return PluginRef{voice, index}; }

    static VoiceId create_voice(AudioCore& core, std::uint8_t stage, const char* name, std::span<const PlugInConfig> configs) {
        const auto voice = core.create_voice(stage, name, configs);
        if (!voice) throw std::logic_error("GlobalEffects voice");
        return *voice;
    }

    // The reverb sends of instance `inst`, scaled by the global volume (all off without
    // `kEnableReverb`).
    void set_sends(AudioCore& core, std::size_t inst, const EnvRvrbPresetParms& tpp) const {
        const VoiceId env_sub = env_sub_.at(inst);
        const std::array<float, 3> levels = global_effects::ENABLE_REVERB
                                                ? std::array<float, 3>{tpp.send_reverb * global_reverb_volume_,
                                                                       tpp.send_delay[0] * global_reverb_volume_,
                                                                       tpp.send_delay[1] * global_reverb_volume_}
                                                : std::array<float, 3>{0.f, 0.f, 0.f};
        std::uint8_t index = 3;
        for (const float level : levels) {
            core.set_attribute(plugin(env_sub, index), 0, level);
            ++index;
        }
    }

public:
    // The constructor: `CreateReverbVoice`, `CreateFlangeVoice`, then `CreateLFOs` 0x825009c8
    // (cycle 1 s, depth 0.5, each sweeping one attribute 0 around its base) with the timer.
    //
    // Throws (std::logic_error where the Rust panics): never, the core builds these plug-ins.
    GlobalEffects(AudioCore& core, PluginRef master) {
        const auto mono = [](PlugInKind kind) { return PlugInConfig{std::move(kind), 1}; };
        const auto six = [](PlugInKind kind) { return PlugInConfig{std::move(kind), 6}; };
        const auto sub_mix = [&](const char* name) { return mono(kind::SubMix{name}); };
        const std::array<PlugInConfig, 3> env_send_sub_configs{sub_mix("EnvSendSub"), mono(kind::Send{}), mono(kind::Send{})};
        const VoiceId env_send_sub = create_voice(core, 199, "EnvSendSub", env_send_sub_configs);
        const std::array<PlugInConfig, 6> env_sub_configs{
            sub_mix("EnvSub"),
            mono(kind::Gain{}),
            mono(kind::PeakingIir2{}),
            mono(kind::Send{}),
            mono(kind::Send{}),
            mono(kind::Send{}),
        };
        const std::array<VoiceId, 2> env_sub{create_voice(core, 200, "EnvSub", env_sub_configs), create_voice(core, 200, "EnvSub", env_sub_configs)};
        const std::array<PlugInConfig, 6> rvrb_configs{
            sub_mix("RvrbSub"),
            mono(kind::Delay{std::nullopt}),
            mono(kind::ReverbModel1{std::nullopt}),
            mono(kind::Gain{}),
            mono(kind::Send{}),
            mono(kind::Send{}),
        };
        const std::array<VoiceId, 2> rvrb{create_voice(core, 201, "RvrbSub", rvrb_configs), create_voice(core, 201, "RvrbSub", rvrb_configs)};
        const std::array<PlugInConfig, 6> filt_configs{
            sub_mix("rvrbfiltsub"),
            mono(kind::HighPassIir2{}),
            mono(kind::LowPassIir2{}),
            mono(kind::Gain{}),
            six(kind::Pan2D1{std::nullopt}),
            six(kind::Send{}),
        };
        std::array<VoiceId, 4> rvrb_filt{};
        for (auto& voice : rvrb_filt) voice = create_voice(core, 202, "rvrbfiltsub", filt_configs);
        const std::array<PlugInConfig, 7> delay_configs{
            sub_mix("rvrbdelaysub"),
            mono(kind::Delay{std::nullopt}),
            mono(kind::HighPassIir2{}),
            mono(kind::LowPassIir2{}),
            mono(kind::Gain{}),
            six(kind::Pan2D1{std::nullopt}),
            six(kind::Send{}),
        };
        std::array<VoiceId, 4> rvrb_delay{};
        for (auto& voice : rvrb_delay) voice = create_voice(core, 201, "rvrbdelaysub", delay_configs);
        core.connect_send(plugin(env_send_sub, 1), plugin(env_sub[0], 0));
        core.connect_send(plugin(env_send_sub, 2), plugin(env_sub[1], 0));
        for (std::size_t inst = 0; inst < 2; ++inst) {
            const std::size_t filt = 2 * inst, delay = 2 * inst;
            core.connect_send(plugin(env_sub[inst], 3), plugin(rvrb[inst], 0));
            core.connect_send(plugin(env_sub[inst], 4), plugin(rvrb_delay[delay], 0));
            core.connect_send(plugin(env_sub[inst], 5), plugin(rvrb_delay[delay + 1], 0));
            core.connect_send(plugin(rvrb[inst], 4), plugin(rvrb_filt[filt], 0));
            core.connect_send(plugin(rvrb[inst], 5), plugin(rvrb_filt[filt + 1], 0));
            core.connect_send(plugin(rvrb_filt[filt], 5), master);
            core.connect_send(plugin(rvrb_filt[filt + 1], 5), master);
            core.connect_send(plugin(rvrb_delay[delay], 6), master);
            core.connect_send(plugin(rvrb_delay[delay + 1], 6), master);
        }
        const std::array<PlugInConfig, 7> flange_configs{
            sub_mix("FlangeSub"),
            mono(kind::Delay{std::nullopt}),
            mono(kind::PeakingIir2{}),
            mono(kind::Send{}),
            mono(kind::Gain{}),
            six(kind::Pan2D1{std::nullopt}),
            six(kind::Send{}),
        };
        const std::array<VoiceId, 2> flange_sub{create_voice(core, 150, "FlangeSub", flange_configs),
                                                create_voice(core, 150, "FlangeSub", flange_configs)};
        for (const VoiceId flange : flange_sub) {
            core.connect_send(plugin(flange, 3), plugin(env_send_sub, 0));
        }
        for (const VoiceId flange : flange_sub) {
            core.connect_send(plugin(flange, 6), master);
        }
        std::array<global_effects::FlangeRuntimeParms, 2> flange_runtime{};
        for (std::size_t index = 0; index < 2; ++index) {
            const VoiceId flange = flange_sub[index];
            flange_runtime[index] = global_effects::FlangeRuntimeParms{
                .pan = 0.f,
                .wet_depth = 0.f,
                .dry_depth = 0.f,
                .pan_plugin = plugin(flange, 5),
                .wet_send = plugin(flange, 3),
                .dry_gain = plugin(flange, 4),
            };
        }
        const auto lfo = [](PluginRef target, float base) {
            return LfoParms{.cycle_time = 1.f, .cur_time = 0.f, .depth = 0.5f, .base = base, .max_range = base, .out = 0.f, .plugin = target, .attribute = 0};
        };
        const std::array<LfoParms, 14> lfos{
            lfo(plugin(env_sub[0], 2), 1.f),
            lfo(plugin(rvrb_delay[0], 1), 0.3f),
            lfo(plugin(rvrb_delay[1], 1), 0.3f),
            lfo(plugin(rvrb_delay[0], 5), 0.3f),
            lfo(plugin(rvrb_delay[1], 5), 0.3f),
            lfo(plugin(env_sub[1], 2), 0.3f),
            lfo(plugin(rvrb_delay[2], 1), 0.3f),
            lfo(plugin(rvrb_delay[3], 1), 0.3f),
            lfo(plugin(rvrb_delay[2], 5), 0.3f),
            lfo(plugin(rvrb_delay[3], 5), 0.3f),
            lfo(plugin(flange_sub[0], 1), std::bit_cast<float>(0x3BC49BA6u)),
            lfo(plugin(flange_sub[0], 2), 1.f),
            lfo(plugin(flange_sub[1], 1), std::bit_cast<float>(0x3BC49BA6u)),
            lfo(plugin(flange_sub[1], 2), 1.f),
        };
        core.add_before_commands_timer(LFO_TIMER_ID);
        env_send_sub_ = env_send_sub;
        env_sub_ = env_sub;
        rvrb_ = rvrb;
        rvrb_filt_ = rvrb_filt;
        rvrb_delay_ = rvrb_delay;
        global_reverb_volume_ = 1.f;
        flange_sub_ = flange_sub;
        flange_runtime_ = flange_runtime;
        flange_preset_ = {FlangePresetParms{}, FlangePresetParms{}};
        lfos_ = lfos;
        tpp_ = EnvRvrbPresetParms{};
        tpp_set_ = false;
        master_ = master;
        skate3_effects_ = std::nullopt;
    }

    // TU3 `sub_82491108`: the sub mix a sound routed to effect `index` plays into (the master mix
    // for 8 and out of range), and for the local player `sub_824916E8` switching the effect on:
    // with its attributes, each PeakingIir2's frequency, gain and Q (a pair's low end plus a
    // random tenth step of 0..10 toward its high end when they differ) and the clip level.
    PluginRef skate3_effect(AudioCore& core, std::int32_t index, bool local, const Vault& vault, RwRandom& rng) {
        using namespace global_effects;
        if (!(index >= 0 && index < 8)) return master_;
        const auto effect = static_cast<std::size_t>(index);
        if (!skate3_effects_) {
            const auto six = [](PlugInKind kind) { return PlugInConfig{std::move(kind), 6}; };
            const std::array<PlugInConfig, 5> configs{
                six(kind::SubMix{"Skate3FxSub"}),
                six(kind::DistortionClip{}),
                six(kind::PeakingIir2{}),
                six(kind::PeakingIir2{}),
                six(kind::Send{}),
            };
            Skate3Effects built{};
            for (auto& voice : built.voices) voice = create_voice(core, 253, "Skate3FxSub", configs);
            for (const VoiceId voice : built.voices) {
                core.connect_send(plugin(voice, 4), master_);
            }
            built.active = {};
            skate3_effects_ = built;
        }
        auto& effects = *skate3_effects_;
        const VoiceId voice = effects.voices[effect];
        if (local && !effects.active[effect]) {
            effects.active[effect] = true;
            const Collection collection{SKATE3_EFFECT_CLASS, SKATE3_EFFECTS[effect]};
            const bool attributes = vault.boolean(collection, SKATE3_USE_ATTRIBUTES);
            std::array<std::array<float, 3>, 2> set{};
            float clip = 100.f;
            if (attributes) {
                for (std::size_t filter = 0; filter < SKATE3_FILTERS.size(); ++filter) {
                    const auto& keys = SKATE3_FILTERS[filter];
                    for (std::size_t attribute = 0; attribute < keys.size(); ++attribute) {
                        const float high = vault.f32(collection, keys[attribute].first);
                        const float low = vault.f32(collection, keys[attribute].second);
                        float value;
                        if (low == high) {
                            value = low;
                        } else {
                            const float step = static_cast<float>(rng.next_u32() % 11u);
                            value = fmadd(step * (high - low), 0.1f, low);
                        }
                        core.set_attribute(plugin(voice, static_cast<std::uint8_t>(2 + filter)), attribute, value);
                        set[filter][attribute] = value;
                    }
                }
                clip = vault.f32(collection, SKATE3_CLIP_LEVEL);
                core.set_attribute(plugin(voice, 1), 0, clip);
            }
            trace_skate3_effect(effect, attributes, clip, set);
        }
        return plugin(voice, 0);
    }

    // TU3 `sub_82491180`, each audio update: every effect off again.
    void reset_skate3_effects() {
        if (skate3_effects_) {
            skate3_effects_->active = {};
        }
    }

    // The whole of TU3 `sub_82491180`: before the effects go off again, each one that does not take its own attributes
    // (effects 5, 6 and 7 in the retail db: the wheels sub mix, the grind class) gets its two PeakingIir2s from the
    // jitter object's chain (`chain[filter]` = the frequency, gain and Q jitterers; frequency held in 0..96000, gain in
    // 0.1..20, Q in 0.2..20) and its DistortionClip level (0..1000) from its collection. `jitter(key)` is
    // SFXObj_Jitter's value lookup sub_824EF458.
    template <class Jitter>
    void update_skate3_effects(AudioCore& core, const Vault& vault, const std::array<std::array<std::uint64_t, 3>, 2>& chain,
                               Jitter&& jitter) {
        using namespace global_effects;
        if (!skate3_effects_) return;
        auto& effects = *skate3_effects_;
        if (!skate3_static_) {
            Skate3Static values{};
            for (std::size_t effect = 0; effect < values.attributes.size(); ++effect) {
                const Collection collection{SKATE3_EFFECT_CLASS, SKATE3_EFFECTS[effect]};
                values.attributes[effect] = vault.boolean(collection, SKATE3_USE_ATTRIBUTES);
                values.clip[effect] = vault.f32(collection, SKATE3_CLIP_LEVEL);
                values.present[effect] = vault.has_collection(collection);
            }
            skate3_static_ = values;
        }
        const auto held = [](float value, float low, float high) {
            const float floor = low - value >= 0.f ? low : value;
            return high - floor >= 0.f ? floor : high;
        };
        for (std::size_t effect = 0; effect < effects.voices.size(); ++effect) {
            if (skate3_static_->attributes[effect] || !skate3_static_->present[effect]) continue;
            const VoiceId voice = effects.voices[effect];
            for (std::size_t filter = 0; filter < chain.size(); ++filter) {
                const auto target = plugin(voice, static_cast<std::uint8_t>(2 + filter));
                core.set_attribute(target, 0, held(jitter(chain[filter][0]), 0.f, 96000.f));
                core.set_attribute(target, 1, held(jitter(chain[filter][1]), 0.1f, 20.f));
                core.set_attribute(target, 2, held(jitter(chain[filter][2]), 0.2f, 20.f));
            }
            core.set_attribute(plugin(voice, 1), 0, held(skate3_static_->clip[effect], 0.f, 1000.f));
        }
        effects.active = {};
    }

    // `GetReverbSubMix` 0x824e8668: the "EnvSendSub" SubMix.
    [[nodiscard]] PluginRef reverb_sub_mix() const {
        return plugin(env_send_sub_, 0);
    }

    // `GetFlangeSubMix` 0x824e8678: flange 1's SubMix for patch 0x4000, flange 0's otherwise.
    [[nodiscard]] PluginRef flange_sub_mix(std::uint32_t patch_id) const {
        return plugin(flange_sub_[static_cast<std::size_t>(patch_id == FLANGE_PATCH_1)], 0);
    }

    // `SetGlobalReverbVolume` 0x824e8660.
    void set_global_reverb_volume(float volume) {
        global_reverb_volume_ = volume;
    }

    // `SetFlangeAzimuth` 0x824e86a0: both flanges, whatever the patch.
    void set_flange_azimuth(std::uint32_t /*patch_id*/, float pan) {
        for (auto& runtime : flange_runtime_) {
            runtime.pan = pan;
        }
    }

    // `SetFlangeWet` 0x824e86b0.
    void set_flange_wet(std::uint32_t patch_id, float wet) {
        flange_runtime_[static_cast<std::size_t>(patch_id == FLANGE_PATCH_1)].wet_depth = wet;
    }

    // `SetFlangeDry` 0x824e86c8.
    void set_flange_dry(std::uint32_t patch_id, float dry) {
        flange_runtime_[static_cast<std::size_t>(patch_id == FLANGE_PATCH_1)].dry_depth = dry;
    }

    // `SetupReverb` 0x824f2ef8: instance `inst` takes the preset (the notch gain 0.1..20, else
    // 0.1; Q 0.2..20, else 0.2), and its notch, delay time and delay pan LFOs restart (a rate
    // under 0.1 Hz for the notch, 0.01 Hz for the delays, gives a 10 s cycle; the pans swing
    // 90 degrees around 270 and 90, the second half a cycle on).
    void setup_reverb(AudioCore& core, const EnvRvrbPresetParms& tpp) {
        tpp_ = tpp;
        tpp_set_ = true;
        const std::size_t inst = tpp.inst;
        core.set_attribute(plugin(env_send_sub_, inst != 0 ? 2 : 1), 0, tpp.fxlevel);
        const VoiceId env_sub = env_sub_.at(inst);
        core.set_attribute(plugin(env_sub, 1), 0, tpp.fxgain);
        core.set_attribute(plugin(env_sub, 2), 0, tpp.notch_freq);
        const float gain = tpp.notch_gain < 0.1f || !(tpp.notch_gain <= 20.f) ? 0.1f : tpp.notch_gain;
        core.set_attribute(plugin(env_sub, 2), 1, gain);
        const float q = tpp.notch_q < 0.2f || tpp.notch_q > 20.f ? 0.2f : tpp.notch_q;
        core.set_attribute(plugin(env_sub, 2), 2, q);
        const auto cycle = [](float frequency, float minimum) { return frequency < minimum ? 10.f : 1.f / frequency; };
        const auto lfo = [](PluginRef target, float cycle_time, float cur_time, float depth, float base, float max_range) {
            return LfoParms{
                .cycle_time = cycle_time,
                .cur_time = cur_time,
                .depth = depth,
                .base = base,
                .max_range = max_range,
                .out = 0.f,
                .plugin = target,
                .attribute = 0,
            };
        };
        const std::size_t first = 5 * inst;
        lfos_[first] = lfo(
            plugin(env_sub, 2),
            cycle(tpp.notch_freq_lfofreq, 0.1f),
            0.f,
            tpp.notch_freq_lfodepth,
            tpp.notch_freq,
            tpp.notch_freq);
        set_sends(core, inst, tpp);
        const VoiceId rvrb = rvrb_[inst];
        core.set_attribute(plugin(rvrb, 1), 0, tpp.predelay_time);
        core.set_attribute(plugin(rvrb, 1), 1, tpp.predelay_fbgain);
        core.set_attribute(plugin(rvrb, 2), 0, tpp.reverb_time);
        core.set_attribute(plugin(rvrb, 2), 1, tpp.reverb_size);
        core.set_attribute(plugin(rvrb, 2), 2, tpp.reverb_brightness);
        core.set_attribute(plugin(rvrb, 3), 0, tpp.reverb_gain);
        for (std::size_t side = 0; side < tpp.filter.size(); ++side) {
            const FilterParms& filter = tpp.filter[side];
            const VoiceId filt = rvrb_filt_[2 * inst + side];
            core.set_attribute(plugin(filt, 1), 0, filter.hpf_freq);
            core.set_attribute(plugin(filt, 2), 0, filter.lpf_freq);
            core.set_attribute(plugin(filt, 3), 0, filter.gain);
            core.set_attribute(plugin(filt, 4), 0, filter.panazimuth);
            core.set_attribute(plugin(filt, 4), 1, filter.panradius);
            core.set_attribute(plugin(filt, 4), 6, filter.lfe_level);
        }
        for (std::size_t side = 0; side < tpp.delay.size(); ++side) {
            const DelayParms& parms = tpp.delay[side];
            const VoiceId delay = rvrb_delay_[2 * inst + side];
            core.set_attribute(plugin(delay, 1), 0, parms.time);
            core.set_attribute(plugin(delay, 1), 1, parms.fbgain);
            core.set_attribute(plugin(delay, 2), 0, parms.hpf_freq);
            core.set_attribute(plugin(delay, 3), 0, parms.lpf_freq);
            core.set_attribute(plugin(delay, 4), 0, parms.gain);
            core.set_attribute(plugin(delay, 5), 0, parms.panazimuth);
            core.set_attribute(plugin(delay, 5), 1, parms.panradius);
            core.set_attribute(plugin(delay, 5), 6, parms.lfe_level);
            lfos_[first + 1 + side] = lfo(plugin(delay, 1), cycle(parms.time_lfofreq, 0.01f), 0.f, parms.time_lfodepth, parms.time, parms.time);
            const float pan_cycle = cycle(parms.pan_lfofreq, 0.01f);
            const auto [pan_start, pan_base] = side == 0 ? std::pair{0.f, 270.f} : std::pair{pan_cycle * 0.5f, 90.f};
            lfos_[first + 3 + side] = lfo(plugin(delay, 5), pan_cycle, pan_start, parms.pan_lfodepth, pan_base, 90.f);
        }
    }

    // `UpdateReverb` 0x824f2c20: the level, notch, filter gains and pans, and delay times and
    // pans of instance `inst` (the LFOs take the delays and the notch over again).
    void update_reverb(AudioCore& core, const EnvRvrbRuntimeParms& parms) const {
        const std::size_t inst = parms.inst;
        core.set_attribute(plugin(env_send_sub_, inst != 0 ? 2 : 1), 0, parms.fxlevel);
        core.set_attribute(plugin(env_sub_.at(inst), 2), 0, parms.notch_freq);
        const VoiceId left = rvrb_filt_[2 * inst], right = rvrb_filt_[2 * inst + 1];
        core.set_attribute(plugin(left, 4), 0, parms.left_panazimuth);
        core.set_attribute(plugin(left, 3), 0, parms.left_gain);
        core.set_attribute(plugin(right, 4), 0, parms.right_panazimuth);
        core.set_attribute(plugin(right, 3), 0, parms.right_gain);
        for (std::size_t side = 0; side < 2; ++side) {
            const VoiceId delay = rvrb_delay_[2 * inst + side];
            core.set_attribute(plugin(delay, 1), 0, parms.delay_time[side]);
            core.set_attribute(plugin(delay, 5), 0, parms.delay_panazimuth[side]);
        }
    }

    // `UpdateGain` 0x824f2db0: instance `index`'s sends from the last `SetupReverb` parameters
    // and the global volume.
    void update_gain(AudioCore& core, std::size_t index) const {
        if (tpp_set_) {
            set_sends(core, index, tpp_);
        }
    }

    // `SetFlangeParms` 0x824f4220: flange 1 for patch 0x4000, flange 0 otherwise; its delay time
    // and notch frequency LFOs restart from the preset. The other fields reach no plug-in.
    void set_flange_parms(const FlangePresetParms& parms) {
        const auto index = static_cast<std::size_t>(parms.patch_id == FLANGE_PATCH_1);
        flange_preset_[index] = parms;
        const VoiceId flange = flange_sub_[index];
        const auto lfo = [](LfoShape shape, PluginRef target) {
            return LfoParms{
                .cycle_time = shape.cycle_time,
                .cur_time = 0.f,
                .depth = shape.depth,
                .base = shape.base,
                .max_range = shape.max_range,
                .out = 0.f,
                .plugin = target,
                .attribute = 0,
            };
        };
        lfos_[10 + 2 * index] = lfo(parms.delay_lfo, plugin(flange, 1));
        lfos_[11 + 2 * index] = lfo(parms.notch_lfo, plugin(flange, 2));
    }

    // `UpdateFlange` 0x824f43b0: each flange's pan, wet send and dry gain.
    void update_flange(AudioCore& core) const {
        for (const auto& runtime : flange_runtime_) {
            core.set_attribute(runtime.pan_plugin, 0, runtime.pan);
            core.set_attribute(runtime.wet_send, 0, runtime.wet_depth);
            core.set_attribute(runtime.dry_gain, 0, runtime.dry_depth);
        }
    }

    // `RWAudioLFOTask::RwAudioCoreTimer` 0x824e86e0, each frame: the time wraps by the cycle
    // (VMX reciprocal, truncation and a fused subtract), then the sine sets the attribute.
    void lfo_timer(AudioCore& core, float period) {
        for (auto& lfo : lfos_) {
            const float time = lfo.cur_time + period;
            const float cycles = std::trunc(vmx::recip(lfo.cycle_time) * time);
            lfo.cur_time = fnmsub(cycles, lfo.cycle_time, time);
            const float phase = (lfo.cur_time / lfo.cycle_time) * global_effects::TWO_PI;
            const auto sine = static_cast<float>(std::sin(static_cast<double>(phase)));
            lfo.out = fmadd(lfo.max_range * lfo.depth, sine, lfo.base);
            core.set_attribute(lfo.plugin, lfo.attribute, lfo.out);
        }
    }
};

} // namespace skate3::viewer::audio::rwac
