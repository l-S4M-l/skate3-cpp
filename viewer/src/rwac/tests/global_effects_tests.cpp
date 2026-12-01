// Tests of the GlobalEffects, VMX and vault ports (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt).
//
// Ported #[cfg(test)] tests: skate2-audio `vmx.rs` (acos_matches_libm_closely, guarded_length).
// `global_effects.rs` and `vault.rs` have no tests of their own; the GlobalEffects / vault checks below
// are this port's, written against the Rust behaviour (voice layout, SetupReverb clamps, the LFO
// timer, the TU3 effect sub mixes), plus a real-data check of the eight TU3 effect collections
// (class 0xAA801D9FC0ADBBBF) in the retail db.big.
//
// Usage: global_effects_tests [db.big] (default: the retail db.big path of this machine; the real-data
// check is skipped when the file is missing). Exit code 0 when every check passes.
#include "../global_effects.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>

namespace skate3::viewer::audio::rwac {

struct GlobalEffectsTestAccess {
    static VoiceId env_send_sub(const GlobalEffects& e) { return e.env_send_sub_; }
    static const std::array<VoiceId, 2>& env_sub(const GlobalEffects& e) { return e.env_sub_; }
    static const std::array<VoiceId, 2>& rvrb(const GlobalEffects& e) { return e.rvrb_; }
    static const std::array<VoiceId, 4>& rvrb_filt(const GlobalEffects& e) { return e.rvrb_filt_; }
    static const std::array<VoiceId, 4>& rvrb_delay(const GlobalEffects& e) { return e.rvrb_delay_; }
    static const std::array<VoiceId, 2>& flange_sub(const GlobalEffects& e) { return e.flange_sub_; }
    static const std::array<LfoParms, 14>& lfos(const GlobalEffects& e) { return e.lfos_; }
    static float global_reverb_volume(const GlobalEffects& e) { return e.global_reverb_volume_; }
    static const std::optional<global_effects::Skate3Effects>& skate3_effects(const GlobalEffects& e) { return e.skate3_effects_; }
};

} // namespace skate3::viewer::audio::rwac

namespace {

namespace rwac = skate3::viewer::audio::rwac;
using Access = rwac::GlobalEffectsTestAccess;

int g_failures = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

bool same_bits(float a, float b) { return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b); }

// The mastering voice the Rust tests build (reverb.rs `Rig::new`).
rwac::PluginRef make_master(rwac::AudioCore& core) {
    const std::array<rwac::PlugInConfig, 3> configs{
        rwac::PlugInConfig{rwac::kind::SubMix{"Master"}, 6},
        rwac::PlugInConfig{rwac::kind::SampleCapture{}, 6},
        rwac::PlugInConfig{rwac::kind::Dac{}, 6},
    };
    const auto master = core.create_voice(255, "Mastering", configs);
    check(master.has_value(), "master voice");
    return rwac::PluginRef{*master, 0};
}

// ---- vmx.rs #[cfg(test)] ----

void acos_matches_libm_closely() {
    for (int i = -100; i <= 100; ++i) {
        const float x = static_cast<float>(i) / 100.f;
        const float ours = rwac::vmx::xm_acos(x);
        const float libm = std::acos(x);
        check(std::fabs(ours - libm) < 2e-4f, "acos " + std::to_string(x) + ": " + std::to_string(ours) + " vs " + std::to_string(libm));
    }
}

void guarded_length() {
    check(rwac::vmx::length(rwac::vmx::ZERO) == 0.f, "length(ZERO) == 0");
    check(std::fabs(rwac::vmx::length({3.f, 4.f, 0.f, 0.f}) - 5.f) < 1e-6f, "length(3,4,0) == 5");
}

// ---- GlobalEffects (this port's checks) ----

void voice_layout() {
    rwac::AudioCore core;
    const auto master = make_master(core);
    const rwac::GlobalEffects effects(core, master);
    const auto stage = [&](rwac::VoiceId id) { return core.voice(id) ? int(core.voice(id)->core.processing_stage) : -1; };
    const auto name = [&](rwac::VoiceId id) { return core.voice(id) ? std::string(core.voice(id)->core.name) : std::string(); };
    const auto count = [&](rwac::VoiceId id) { return core.voice(id) ? core.voice(id)->plugins.size() : std::size_t{0}; };
    const auto env_send_sub = Access::env_send_sub(effects);
    check(stage(env_send_sub) == 199 && name(env_send_sub) == "EnvSendSub" && count(env_send_sub) == 3, "EnvSendSub 199, 3 plug-ins");
    for (const auto v : Access::env_sub(effects)) check(stage(v) == 200 && name(v) == "EnvSub" && count(v) == 6, "EnvSub 200, 6 plug-ins");
    for (const auto v : Access::rvrb(effects)) check(stage(v) == 201 && name(v) == "RvrbSub" && count(v) == 6, "RvrbSub 201, 6 plug-ins");
    for (const auto v : Access::rvrb_filt(effects)) check(stage(v) == 202 && name(v) == "rvrbfiltsub" && count(v) == 6, "rvrbfiltsub 202");
    for (const auto v : Access::rvrb_delay(effects)) check(stage(v) == 201 && name(v) == "rvrbdelaysub" && count(v) == 7, "rvrbdelaysub 201");
    for (const auto v : Access::flange_sub(effects)) check(stage(v) == 150 && name(v) == "FlangeSub" && count(v) == 7, "FlangeSub 150");
    // Voice ids follow the creation order of CreateReverbVoice / CreateFlangeVoice (the master is 0).
    check(env_send_sub.value == 1 && Access::env_sub(effects)[1].value == 3 && Access::rvrb(effects)[1].value == 5 &&
              Access::rvrb_filt(effects)[3].value == 9 && Access::rvrb_delay(effects)[3].value == 13 && Access::flange_sub(effects)[1].value == 15,
          "voice creation order");
    // The plug-in kinds in each chain.
    const auto env_sub0 = Access::env_sub(effects)[0];
    check(core.plugin<rwac::SubMix>({env_sub0, 0}) && core.plugin<rwac::Gain>({env_sub0, 1}) && core.plugin<rwac::PeakingIir2>({env_sub0, 2}) &&
              core.plugin<rwac::Send>({env_sub0, 5}),
          "EnvSub chain");
    const auto rvrb0 = Access::rvrb(effects)[0];
    check(core.plugin<rwac::Delay>({rvrb0, 1}) && core.plugin<rwac::ReverbModel1>({rvrb0, 2}) && core.plugin<rwac::Gain>({rvrb0, 3}), "RvrbSub chain");
    const auto filt0 = Access::rvrb_filt(effects)[0];
    check(core.plugin<rwac::PassIir2>({filt0, 1}) && core.plugin<rwac::PassIir2>({filt0, 2}) && core.plugin<rwac::Pan2D1>({filt0, 4}) &&
              core.voice(filt0)->plugins[4]->base.output_channels == 6,
          "rvrbfiltsub chain");
    const auto delay0 = Access::rvrb_delay(effects)[0];
    check(core.plugin<rwac::Delay>({delay0, 1}) && core.plugin<rwac::Pan2D1>({delay0, 5}) && core.plugin<rwac::Send>({delay0, 6}), "rvrbdelaysub chain");
    check(effects.reverb_sub_mix() == rwac::PluginRef{env_send_sub, 0}, "reverb_sub_mix");
    check(effects.flange_sub_mix(0x4000) == rwac::PluginRef{Access::flange_sub(effects)[1], 0}, "flange_sub_mix 0x4000");
    check(effects.flange_sub_mix(0x2000) == rwac::PluginRef{Access::flange_sub(effects)[0], 0}, "flange_sub_mix 0x2000");
    check(Access::global_reverb_volume(effects) == 1.f, "global reverb volume 1");
    // CreateLFOs: cycle 1, depth 0.5, max range = base.
    const auto& lfos = Access::lfos(effects);
    check(lfos[0].base == 1.f && lfos[1].base == 0.3f && lfos[10].base == std::bit_cast<float>(0x3BC49BA6u) && lfos[13].base == 1.f, "LFO bases");
    check(lfos[3].plugin == rwac::PluginRef{delay0, 5} && lfos[5].plugin == rwac::PluginRef{Access::env_sub(effects)[1], 2}, "LFO targets");
    // Commands run without a mix failure (no sources: silence).
    const auto frame = core.render_frame();
    bool silent = true;
    for (const float s : frame) silent = silent && s == 0.f;
    check(silent, "an empty frame is silent");
}

void setup_reverb_clamps_and_sends() {
    rwac::AudioCore core;
    const auto master = make_master(core);
    rwac::GlobalEffects effects(core, master);
    const auto env_sub = Access::env_sub(effects);
    const auto run = [&] { core.render_frame(); };
    const auto attr = [&](rwac::VoiceId v, std::uint8_t p, std::size_t i) { return core.attribute(rwac::PluginRef{v, p}, i); };

    struct Case { float gain, q, want_gain, want_q; };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::array<Case, 6> cases{{
        {5.f, 3.f, 5.f, 3.f},
        {25.f, 30.f, 0.1f, 0.2f},
        {0.05f, 0.1f, 0.1f, 0.2f},
        {20.f, 20.f, 20.f, 20.f},
        {0.1f, 0.2f, 0.1f, 0.2f},
        {nan, nan, 0.1f, nan}, // NaN gain -> 0.1 (`!(gain <= 20)`); NaN Q passes (`q < 0.2 || q > 20` both false)
    }};
    for (const auto& c : cases) {
        rwac::EnvRvrbPresetParms tpp{};
        tpp.inst = 0;
        tpp.fxlevel = 0.75f;
        tpp.fxgain = 0.5f;
        tpp.notch_freq = 1000.f;
        tpp.notch_gain = c.gain;
        tpp.notch_q = c.q;
        tpp.send_reverb = 0.8f;
        tpp.send_delay = {0.4f, 0.2f};
        effects.setup_reverb(core, tpp);
        run();
        const float got_gain = attr(env_sub[0], 2, 1), got_q = attr(env_sub[0], 2, 2);
        check(same_bits(got_gain, c.want_gain) && (std::isnan(c.want_q) ? std::isnan(got_q) : same_bits(got_q, c.want_q)),
              "notch clamp gain " + std::to_string(c.gain) + " q " + std::to_string(c.q) + " -> " + std::to_string(got_gain) + ", " + std::to_string(got_q));
    }
    check(attr(Access::env_send_sub(effects), 1, 0) == 0.75f, "EnvSendSub Send 1 = fxlevel (instance 0)");
    check(attr(env_sub[0], 1, 0) == 0.5f, "EnvSub Gain = fxgain");
    check(attr(env_sub[0], 3, 0) == 0.8f && attr(env_sub[0], 4, 0) == 0.4f && attr(env_sub[0], 5, 0) == 0.2f, "sends at volume 1");
    // UpdateGain re-posts the last SetupReverb sends scaled by the global volume (the same tpp for either instance).
    effects.set_global_reverb_volume(0.5f);
    effects.update_gain(core, 1);
    run();
    check(attr(env_sub[1], 3, 0) == 0.4f && attr(env_sub[1], 4, 0) == 0.2f && attr(env_sub[1], 5, 0) == 0.1f, "update_gain(1) uses the last tpp x 0.5");
    // Instance 1 goes to Send 2; the delay pan LFOs restart: side 0 at 0 around 270, side 1 half a cycle on around 90.
    rwac::EnvRvrbPresetParms tpp{};
    tpp.inst = 1;
    tpp.fxlevel = 0.25f;
    tpp.notch_freq_lfofreq = 0.05f; // under 0.1 Hz: 10 s
    tpp.delay[0] = rwac::DelayParms{.time = 0.1f, .time_lfofreq = 2.f, .panazimuth = 10.f, .panradius = 1.f, .lfe_level = 0.5f, .pan_lfodepth = 0.25f, .pan_lfofreq = 0.5f};
    tpp.delay[1] = rwac::DelayParms{.time = 0.2f, .time_lfofreq = 0.005f, .pan_lfodepth = 0.75f, .pan_lfofreq = 0.25f};
    tpp.filter[1] = rwac::FilterParms{.lpf_freq = 8000.f, .hpf_freq = 100.f, .gain = 0.9f, .panazimuth = 90.f, .panradius = 1.f, .lfe_level = 0.5f};
    effects.setup_reverb(core, tpp);
    run();
    check(attr(Access::env_send_sub(effects), 2, 0) == 0.25f, "EnvSendSub Send 2 = fxlevel (instance 1)");
    const auto& lfos = Access::lfos(effects);
    check(lfos[5].cycle_time == 10.f && lfos[5].plugin == rwac::PluginRef{env_sub[1], 2}, "notch LFO 10 s under 0.1 Hz");
    check(lfos[6].cycle_time == 0.5f && lfos[6].base == 0.1f && lfos[7].cycle_time == 10.f, "delay time LFOs (0.01 Hz floor)");
    check(lfos[8].cur_time == 0.f && lfos[8].base == 270.f && lfos[8].max_range == 90.f && lfos[8].depth == 0.25f && lfos[8].cycle_time == 2.f,
          "pan LFO side 0");
    check(lfos[9].cur_time == 2.f && lfos[9].base == 90.f && lfos[9].max_range == 90.f && lfos[9].depth == 0.75f && lfos[9].cycle_time == 4.f,
          "pan LFO side 1 half a cycle on");
    const auto filt3 = Access::rvrb_filt(effects)[3];
    check(attr(filt3, 1, 0) == 100.f && attr(filt3, 2, 0) == 8000.f && attr(filt3, 3, 0) == 0.9f && attr(filt3, 4, 0) == 90.f && attr(filt3, 4, 6) == 0.5f,
          "right filter of instance 1");
    const auto delay2 = Access::rvrb_delay(effects)[2];
    check(attr(delay2, 1, 0) == 0.1f && attr(delay2, 5, 0) == 10.f && attr(delay2, 5, 1) == 1.f, "delay 0 of instance 1");
    // UpdateReverb.
    rwac::EnvRvrbRuntimeParms runtime{};
    runtime.inst = 1;
    runtime.fxlevel = 0.6f;
    runtime.left_gain = 0.3f;
    runtime.right_panazimuth = 45.f;
    runtime.delay_time = {0.05f, 0.07f};
    effects.update_reverb(core, runtime);
    run();
    check(attr(Access::env_send_sub(effects), 2, 0) == 0.6f && attr(Access::rvrb_filt(effects)[2], 3, 0) == 0.3f && attr(filt3, 4, 0) == 45.f &&
              attr(Access::rvrb_delay(effects)[3], 1, 0) == 0.07f,
          "update_reverb");
}

void lfo_timer_sweeps() {
    rwac::AudioCore core;
    const auto master = make_master(core);
    rwac::GlobalEffects effects(core, master);
    const auto timer = [&](rwac::AudioCore& c, std::uint32_t id, float period) {
        if (id == rwac::LFO_TIMER_ID) effects.lfo_timer(c, period);
    };
    const float period = 256.f / 48000.f;
    core.render_frame_with(timer);
    const auto& lfos = Access::lfos(effects);
    // First frame: cur_time = period; out = fmadd(max_range * depth, sin((t / cycle) * 2pi), base).
    const float phase = (period / 1.f) * std::bit_cast<float>(0x40C90FDBu);
    const float want = std::fmaf(1.f * 0.5f, static_cast<float>(std::sin(static_cast<double>(phase))), 1.f);
    check(same_bits(lfos[0].cur_time, period), "LFO time after one frame");
    check(same_bits(lfos[0].out, want), "LFO 0 output");
    check(same_bits(core.attribute(rwac::PluginRef{Access::env_sub(effects)[0], 2}, 0), want), "notch frequency attribute = LFO 0 (same frame)");
    // The time stays inside one cycle (VMX reciprocal, trunc, fnmsub): a 0.1 s flange cycle over 100 frames.
    rwac::FlangePresetParms flange{};
    flange.patch_id = 0x4000;
    flange.delay_lfo = rwac::LfoShape{.cycle_time = 0.1f, .depth = 1.f, .base = 0.004f, .max_range = 0.002f};
    flange.notch_lfo = rwac::LfoShape{.cycle_time = 3.f, .depth = 0.5f, .base = 2000.f, .max_range = 1000.f};
    effects.set_flange_parms(flange);
    check(lfos[12].cycle_time == 0.1f && lfos[13].base == 2000.f && lfos[12].plugin == rwac::PluginRef{Access::flange_sub(effects)[1], 1}, "set_flange_parms 0x4000 -> flange 1");
    bool inside = true;
    float lo = 1e9f, hi = -1e9f;
    for (int frame = 0; frame < 100; ++frame) {
        core.render_frame_with(timer);
        inside = inside && lfos[12].cur_time >= 0.f && lfos[12].cur_time < 0.1f;
        lo = std::min(lo, lfos[12].out);
        hi = std::max(hi, lfos[12].out);
    }
    check(inside, "LFO time wraps inside the cycle");
    check(lo >= 0.002f - 1e-6f && hi <= 0.006f + 1e-6f && hi - lo > 0.003f, "flange delay LFO sweeps 0.004 +- 0.002");
    // A reference loop over the same arithmetic gives the same bits after 101 frames.
    float t = 0.f;
    for (int frame = 0; frame < 101; ++frame) {
        const float time = t + period;
        const float cycles = std::trunc(rwac::vmx::recip(1.f) * time);
        t = std::fmaf(-cycles, 1.f, time);
    }
    check(same_bits(lfos[0].cur_time, t), "LFO 0 time after 101 frames");
    // UpdateFlange: pan to both, wet / dry to the patch's flange.
    effects.set_flange_azimuth(0, 33.f);
    effects.set_flange_wet(0x2000, 0.7f);
    effects.set_flange_dry(0x4000, 0.4f);
    effects.update_flange(core);
    core.render_frame();
    const auto f0 = Access::flange_sub(effects)[0], f1 = Access::flange_sub(effects)[1];
    check(core.attribute({f0, 5}, 0) == 33.f && core.attribute({f1, 5}, 0) == 33.f && core.attribute({f0, 3}, 0) == 0.7f &&
              core.attribute({f1, 3}, 0) == 0.f && core.attribute({f1, 4}, 0) == 0.4f && core.attribute({f0, 4}, 0) == 0.f,
          "update_flange");
}

void skate3_effects_without_vault() {
    rwac::AudioCore core;
    const auto master = make_master(core);
    rwac::GlobalEffects effects(core, master);
    const rwac::Vault vault;
    rwac::RwRandom rng(0);
    check(effects.skate3_effect(core, -1, true, vault, rng) == master, "effect -1 -> master");
    check(!Access::skate3_effects(effects).has_value(), "out of range builds nothing");
    check(effects.skate3_effect(core, 8, true, vault, rng) == master, "effect 8 -> master");
    const auto target = effects.skate3_effect(core, 3, false, vault, rng);
    const auto& built = Access::skate3_effects(effects);
    check(built.has_value() && target == rwac::PluginRef{built->voices[3], 0} && !built->active[3], "remote sound: the sub mix, effect stays off");
    check(core.voice(built->voices[0])->core.processing_stage == 253 && core.voice(built->voices[7])->plugins.size() == 5 &&
              core.plugin<rwac::DistortionClip>({built->voices[0], 1}) && core.plugin<rwac::PeakingIir2>({built->voices[0], 3}) &&
              core.voice(built->voices[0])->plugins[1]->base.output_channels == 6,
          "eight stage-253 six-channel effect voices");
    effects.skate3_effect(core, 3, true, vault, rng);
    check(built->active[3], "local sound switches the effect on");
    core.render_frame();
    // No attributes (DefaultDataArea false): nothing is set, the clip stays at its 100 default.
    check(core.attribute({built->voices[3], 1}, 0) == 100.f && core.attribute({built->voices[3], 2}, 0) == 96000.f, "defaults without attributes");
    effects.reset_skate3_effects();
    check(!built->active[3], "reset switches every effect off");
}

void skate3_effects_from_db(const std::filesystem::path& db_big) {
    if (!std::filesystem::exists(db_big)) {
        std::printf("SKIP real-data check: %s missing\n", db_big.string().c_str());
        return;
    }
    using namespace rwac::global_effects;
    const auto db = std::make_shared<const skate3::assets::AttribDatabase>(skate3::assets::load_attrib_database(db_big));
    const rwac::Vault vault(db);
    // `reverb.rs` `VerbInit` reads its aud_reverb presets by layout offset (`layout_f32(offset / 4)`); the old
    // aems_env_bus.hpp reads the same 44 words by field key. Every preset's words agree both ways.
    {
        constexpr std::uint64_t AUD_REVERB = 0x204CAC1FD77088B8ull;
        constexpr std::array<std::uint64_t, 44> fields{
            0x48376C6D695CDDBBull, 0x4E7CDD2F6C41296Full, 0x22FB428A30D3602Cull, 0x66588E403F254F64ull, 0x8968075E7CBACC4Eull,
            0xFA81EA055905EB17ull, 0x2490987C531FB4E9ull, 0x5075CFC3C70ACB30ull, 0x1812369BC788F71Full, 0xD548E99383500988ull,
            0x4C50D4334042E446ull, 0x4ABF29854AA8167Aull, 0x3F9A78465CFFC183ull, 0x578AB8D6BF494236ull, 0xC8A4239F7CBBF072ull,
            0xB3BB9F5129BBCFB5ull, 0x2EBE3CBF5E339625ull, 0x533ED00D3783EF02ull, 0x8249454FFE32EA2Bull, 0xDECBDDB58AC61519ull,
            0x2DA3FDBA90F64924ull, 0xC76E3B36EC05F9E0ull, 0x27D28928F58346B1ull, 0x30DCBFB636929C6Aull, 0x103E1FD179ADA674ull,
            0xF38B7E9560E0AA84ull, 0xC7F29E4229F528B6ull, 0x3E80A0539763F3DFull, 0xEDA35434B3617A0Aull, 0x024737095437438Aull,
            0xE9E26ECCA2D28D11ull, 0x81504B05719020A0ull, 0x433B43350289C6CEull, 0xFC50736430148B30ull, 0x35B87D3598BAD8E5ull,
            0x58C65800CA17ACD9ull, 0x9BAA927DA7AA8970ull, 0x7492F9438252B839ull, 0x843273C75A0984F5ull, 0x7B2416B80E3BA149ull,
            0xD6812FA712AACD13ull, 0x796D8327E0995ECCull, 0xB388DAFB738410FCull, 0xEECADFA12642D9F3ull};
        int presets = 0, mismatches = 0;
        for (const auto& c : db->collections()) {
            if (c.class_key != AUD_REVERB) continue;
            ++presets;
            const rwac::Collection collection{AUD_REVERB, c.key};
            for (std::uint32_t i = 0; i < fields.size(); ++i)
                if (vault.layout_word(collection, i) != static_cast<std::uint32_t>(vault.i32(collection, fields[i]))) ++mismatches;
        }
        const rwac::Collection reverb01{AUD_REVERB, 0xA2782D75A971CC8Cull};
        std::printf("aud_reverb: %d presets, %d layout/field mismatches; reverb01 send_reverb %g send_delay %g %g fxgain %g reverb_time %g\n", presets,
                    mismatches, vault.layout_f32(reverb01, 0x34 / 4), vault.layout_f32(reverb01, 0x3C / 4), vault.layout_f32(reverb01, 0x38 / 4),
                    vault.layout_f32(reverb01, 0x54 / 4), vault.layout_f32(reverb01, 0x14 / 4));
        check(presets > 0 && mismatches == 0, "aud_reverb layout words = the env bus's field reads");
    }
    std::printf("TU3 effect collections (class %016llX) from %s:\n", static_cast<unsigned long long>(SKATE3_EFFECT_CLASS), db_big.string().c_str());
    int found = 0;
    for (std::size_t index = 0; index < SKATE3_EFFECTS.size(); ++index) {
        const rwac::Collection collection{SKATE3_EFFECT_CLASS, SKATE3_EFFECTS[index]};
        const bool has = vault.has_collection(collection);
        found += has ? 1 : 0;
        std::printf("  effect %zu %016llX: %s use_attributes=%d clip=%g\n", index, static_cast<unsigned long long>(SKATE3_EFFECTS[index]),
                    has ? "found" : "MISSING", vault.boolean(collection, SKATE3_USE_ATTRIBUTES) ? 1 : 0, vault.f32(collection, SKATE3_CLIP_LEVEL));
        for (std::size_t filter = 0; filter < 2; ++filter) {
            const char* names[3] = {"freq", "gain", "q"};
            std::printf("    peaking %zu:", filter);
            for (std::size_t attribute = 0; attribute < 3; ++attribute) {
                const auto [high, low] = SKATE3_FILTERS[filter][attribute];
                std::printf(" %s %g..%g", names[attribute], vault.f32(collection, low), vault.f32(collection, high));
            }
            std::printf("\n");
        }
    }
    check(found == 8, "all eight TU3 effect collections are in db.big");
    // The local player's sound switches each effect on with those values (seeded generator).
    rwac::AudioCore core;
    const auto master = make_master(core);
    rwac::GlobalEffects effects(core, master);
    rwac::RwRandom rng(0);
    for (std::int32_t index = 0; index < 8; ++index) effects.skate3_effect(core, index, true, vault, rng);
    core.render_frame();
    const auto& built = Access::skate3_effects(effects);
    std::printf("  set with RwRandom(0):\n");
    for (std::size_t index = 0; index < 8; ++index) {
        const rwac::Collection collection{SKATE3_EFFECT_CLASS, SKATE3_EFFECTS[index]};
        const auto voice = built->voices[index];
        std::printf("    effect %zu: clip %g peaking0 %g/%g/%g peaking1 %g/%g/%g\n", index, core.attribute({voice, 1}, 0), core.attribute({voice, 2}, 0),
                    core.attribute({voice, 2}, 1), core.attribute({voice, 2}, 2), core.attribute({voice, 3}, 0), core.attribute({voice, 3}, 1),
                    core.attribute({voice, 3}, 2));
        if (!vault.boolean(collection, SKATE3_USE_ATTRIBUTES)) continue;
        check(core.attribute({voice, 1}, 0) == vault.f32(collection, SKATE3_CLIP_LEVEL), "effect clip level from its attribute");
        for (std::size_t filter = 0; filter < 2; ++filter) {
            for (std::size_t attribute = 0; attribute < 3; ++attribute) {
                const auto [high_key, low_key] = SKATE3_FILTERS[filter][attribute];
                const float high = vault.f32(collection, high_key), low = vault.f32(collection, low_key);
                const float got = core.attribute({voice, static_cast<std::uint8_t>(2 + filter)}, attribute);
                // low + step * (high - low) / 10, step 0..10.
                bool on_step = false;
                for (int step = 0; step <= 10 && !on_step; ++step)
                    on_step = low == high ? got == low : same_bits(got, std::fmaf(static_cast<float>(step) * (high - low), 0.1f, low));
                check(on_step, "effect " + std::to_string(index) + " filter value on a tenth step");
            }
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::filesystem::path db_big =
        argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path(R"(M:\Skate 3 Modding and saves\Native build\skate 3 data\game\data\big\db.big)");
    acos_matches_libm_closely();
    guarded_length();
    voice_layout();
    setup_reverb_clamps_and_sends();
    lfo_timer_sweeps();
    skate3_effects_without_vault();
    try {
        skate3_effects_from_db(db_big);
    } catch (const std::exception& error) {
        check(false, std::string("db.big: ") + error.what());
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
