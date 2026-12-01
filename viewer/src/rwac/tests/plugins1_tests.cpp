// Tests for the RWAC plug-ins Gain, GainFader, Send, SubMix (+SubMixArena), Route, Rechannel, Resample,
// Dac, SampleCapture and DistortionClip.
//
// The skate2-audio sources of these plug-ins (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt) carry no #[cfg(test)] tests of their own. Two kinds of
// checks stand in for them:
// - named behaviour checks written from the Rust code (unity paths, routing, rounding, slot reuse);
// - golden scenarios: fixed inputs run through the plug-ins, every output bit hashed (FNV-1a, 64 bit).
//   The expected hashes come from the Rust plug-in files compiled unchanged in a scratch harness
//   (2026-11-13) running the very same scenarios, so a match means the C++ port is bit-exact with the
//   Rust on these inputs, fused multiply-adds and rounding included.
//
// Plain main(): exits nonzero on failure and prints every failed check. `--dump <file>` writes each hashed
// value as "<scenario> <index> <hex bits>", the format the Rust harness dumps, for diffing.
#include "../plugins/dac.hpp"
#include "../plugins/distortion_clip.hpp"
#include "../plugins/gain.hpp"
#include "../plugins/gain_fader.hpp"
#include "../plugins/rechannel.hpp"
#include "../plugins/resample.hpp"
#include "../plugins/route.hpp"
#include "../plugins/sample_capture.hpp"
#include "../plugins/send.hpp"
#include "../plugins/sub_mix.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace skate3::viewer::audio::rwac;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

// xorshift32; samples in [-1.5, 1.5) computed exactly as the Rust harness does.
struct Rng {
    std::uint32_t state;
    std::uint32_t next() {
        std::uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }
    float sample() {
        return static_cast<float>(next() >> 8) * (1.f / 16777216.f) * 3.f - 1.5f;
    }
};

struct Result {
    std::string name;
    std::uint64_t hash;
    std::uint64_t count;
};

struct Dump {
    std::string name;
    std::uint64_t hash{};
    std::uint64_t count{};
    std::FILE* out{};
    std::vector<Result> results;

    void begin(const char* n) {
        name = n;
        hash = 0xcbf29ce484222325ull;
        count = 0;
    }
    void u(std::uint32_t v) {
        for (int b = 0; b < 4; ++b) {
            hash ^= static_cast<std::uint64_t>((v >> (8 * b)) & 0xFFu);
            hash *= 0x00000100000001b3ull;
        }
        if (out) std::fprintf(out, "%s %llu %08x\n", name.c_str(), static_cast<unsigned long long>(count), v);
        ++count;
    }
    void f(float v) { u(std::bit_cast<std::uint32_t>(v)); }
    void i(std::int64_t v) { u(static_cast<std::uint32_t>(v)); }
    void fs(std::span<const float> s) {
        for (const float v : s) f(v);
    }
    void end() { results.push_back({name, hash, count}); }
};

// The plug-ins under test never touch the XMA context pool (an incomplete type here); Services only
// needs a reference to one.
struct World {
    Mixer mixer;
    SubMixArena arena;
    alignas(std::max_align_t) std::array<std::byte, 64> xma_storage{};
    std::vector<float> dac = std::vector<float>(FRAME_SAMPLES * MASTER_CHANNELS, 0.f);
    bool start = false;
    VoiceCore voice{};

    Services services() {
        return Services{mixer, arena, *reinterpret_cast<XmaContextPool*>(xma_storage.data()), 0.0, dac, start};
    }
};

std::int64_t run(World& w, PlugIn& p, bool disc) {
    Services s = w.services();
    return static_cast<std::int64_t>(p.process(w.voice, s, disc));
}

void fill(World& w, Rng& rng, std::size_t channels) {
    for (std::size_t c = 0; c < channels; ++c)
        for (float& v : w.mixer.current(c)) v = rng.sample();
}

void dump_channels(Dump& d, World& w, std::size_t channels) {
    for (std::size_t c = 0; c < channels; ++c) d.fs(w.mixer.current(c));
}

std::int64_t opt(std::optional<std::size_t> v) {
    return v.has_value() ? static_cast<std::int64_t>(*v) : -1;
}

void fader_frames(Dump& d, World& w, GainFader& f, int frames, bool constant, Rng& rng) {
    for (int k = 0; k < frames; ++k) {
        if (constant) {
            for (float& v : w.mixer.current(0)) v = 1.f;
        } else {
            fill(w, rng, 1);
        }
        d.i(run(w, f, false));
        d.fs(w.mixer.current(0));
        d.f(f.base.attr(0));
        w.mixer.mix_time += static_cast<double>(256.f / 48000.f);
    }
}

// ---- golden scenarios (mirror the Rust harness step for step) ----

void golden(Dump& d) {
    // Gain.
    {
        d.begin("gain");
        World w;
        Rng rng{0x12345678u};
        Gain g(2, 2);
        const std::array<std::pair<double, bool>, 6> frames{{{0.5, true}, {0.8, false}, {0.8, false}, {-0.3, false}, {1.7, true}, {0.0, false}}};
        for (const auto& [a, disc] : frames) {
            g.base.attributes[0] = a;
            fill(w, rng, 2);
            d.i(run(w, g, disc));
            dump_channels(d, w, 2);
        }
        Gain g2(1, 1);
        d.f(g2.base.attr(0));
        g2.base.attributes[0] = 0.25;
        fill(w, rng, 1);
        d.i(run(w, g2, false));
        dump_channels(d, w, 1);
        d.end();
    }

    // GainFader.
    {
        Rng rng{0x2468ACE1u};
        d.begin("fader_power_down");
        {
            World w;
            GainFader f(1, 1);
            d.f(f.base.attr(0));
            f.start_fade(0.0, 0.02f, 0.f, 1);
            fader_frames(d, w, f, 6, true, rng);
        }
        d.end();

        d.begin("fader_power_up");
        {
            World w;
            GainFader f(1, 1);
            f.start_fade(0.0, 0.f, 0.1f, 1);
            fader_frames(d, w, f, 1, true, rng);
            f.start_fade(0.0, 0.0123f, 0.9f, 1);
            fader_frames(d, w, f, 5, true, rng);
        }
        d.end();

        d.begin("fader_linear");
        {
            World w;
            GainFader f(1, 1);
            f.start_fade(0.0, 0.01f, 0.3f, 0);
            fader_frames(d, w, f, 4, true, rng);
            f.start_fade(0.0, 0.007f, 1.2f, 2);
            fader_frames(d, w, f, 4, false, rng);
        }
        d.end();

        d.begin("fader_delayed");
        for (const std::int32_t curve : {0, 1}) {
            for (const float target : {0.2f, 1.6f}) {
                for (std::int32_t lead = 1; lead <= 9; ++lead) {
                    for (const float dur : {2.f / 48000.f, 0.004f}) {
                        World w;
                        w.mixer.mix_time = 2.0;
                        GainFader f(1, 1);
                        f.start_fade(2.0 + static_cast<double>(lead) / 48000.0, dur, target, curve);
                        fader_frames(d, w, f, 3, true, rng);
                    }
                }
            }
        }
        d.end();

        d.begin("fader_waits");
        {
            World w;
            w.mixer.mix_time = 2.0;
            GainFader f(1, 1);
            f.start_fade(2.0 + 300.0 / 48000.0, 0.003f, 0.5f, 0);
            fader_frames(d, w, f, 4, true, rng);
        }
        d.end();

        d.begin("fader_past");
        {
            World w;
            w.mixer.mix_time = 2.0;
            GainFader f(1, 1);
            f.start_fade(1.99, 0.005f, 0.5f, 1);
            fader_frames(d, w, f, 2, true, rng);
        }
        {
            World w;
            w.mixer.mix_time = 2.0;
            GainFader f(1, 1);
            f.start_fade(1.999, 0.1f, 0.5f, 1);
            fader_frames(d, w, f, 3, false, rng);
        }
        d.end();

        d.begin("fader_far_past");
        {
            World w;
            w.mixer.mix_time = 50000.0;
            GainFader f(1, 1);
            f.start_fade(1.0, 0.01f, 0.5f, 1);
            fader_frames(d, w, f, 1, true, rng);
        }
        d.end();
    }

    // Send + SubMix, then SubMixArena lookups on the same arena.
    {
        d.begin("send_submix");
        World w;
        Rng rng{0xBEEF1234u};
        SubMix bus(w.arena, "Bus", 2, 2);
        Send s1(1, 1);
        Send s2(6, 6);
        Send s3(2, 2);
        const std::size_t slot = bus.slot;
        {
            Services s = w.services();
            s1.connect(slot, s);
            s2.connect(slot, s);
            s3.connect(std::nullopt, s);
        }
        const double gains[6][3] = {{0.7, 1.0, 0.9}, {0.7, 0.5, 0.9}, {0.2, 0.5, 0.3}, {0.2, 0.25, 0.3}, {0.9, 0.25, 1.1}, {0.9, 0.6, 1.1}};
        const bool discs[6][3] = {{true, false, false}, {false, false, false}, {false, false, true}, {false, false, false}, {false, false, false}, {false, false, false}};
        for (int frame = 0; frame < 6; ++frame) {
            if (frame == 2) {
                Services s = w.services();
                s3.connect(slot, s);
            }
            if (frame == 3) {
                Services s = w.services();
                s1.connect(std::nullopt, s);
            }
            if (frame == 4) {
                Services s = w.services();
                s2.release(w.voice, s);
            }
            if (frame == 5) {
                const std::array<std::size_t, 1> slots{slot};
                s3.unlink(slots);
            }
            s1.base.attributes[0] = gains[frame][0];
            fill(w, rng, 1);
            d.i(run(w, s1, discs[frame][0]));
            s2.base.attributes[0] = gains[frame][1];
            fill(w, rng, 6);
            d.i(run(w, s2, discs[frame][1]));
            s3.base.attributes[0] = gains[frame][2];
            fill(w, rng, 2);
            d.i(run(w, s3, discs[frame][2]));
            d.i(s1.is_connected() ? 1 : 0);
            d.i(s2.is_connected() ? 1 : 0);
            d.i(s3.is_connected() ? 1 : 0);
            d.i(run(w, bus, false));
            dump_channels(d, w, 2);
        }
        d.end();

        d.begin("submix_find");
        SubMix bus_b(w.arena, "Bus", 2, 2);
        d.i(static_cast<std::int64_t>(bus_b.slot));
        d.i(opt(w.arena.find("Bus")));
        d.i(opt(w.arena.find("Nope")));
        {
            Services s = w.services();
            bus_b.release(w.voice, s);
        }
        d.i(opt(w.arena.find("Bus")));
        {
            Services s = w.services();
            bus.release(w.voice, s);
        }
        d.i(opt(w.arena.find("Bus")));
        SubMix bus_c(w.arena, "C", 1, 1);
        d.i(static_cast<std::int64_t>(bus_c.slot));
        d.i(w.arena.channels(bus_c.slot));
        d.i(w.arena.channels(99));
        d.i(opt(w.arena.find("C")));
        d.end();
    }

    // Send into a six-channel SubMix.
    {
        d.begin("send_bus6");
        World w;
        Rng rng{0x600DCAFEu};
        SubMix bus(w.arena, "Bus6", 6, 6);
        const std::size_t slot = bus.slot;
        std::array<Send, 5> sends{Send(2, 2), Send(4, 4), Send(1, 1), Send(3, 3), Send(6, 6)};
        {
            Services s = w.services();
            for (Send& send : sends) send.connect(slot, s);
        }
        const double gains[4][5] = {{0.5, 0.6, 0.7, 0.8, 0.9}, {0.4, 0.6, 1.3, 0.8, 0.3}, {0.4, 0.1, 1.3, 0.2, 0.3}, {1.0, 0.1, 0.7, 0.2, 0.75}};
        for (int frame = 0; frame < 4; ++frame) {
            if (frame == 2) {
                Services s = w.services();
                sends[1].connect(std::nullopt, s);
            }
            if (frame == 3) {
                Services s = w.services();
                sends[4].connect(slot, s);
            }
            for (std::size_t k = 0; k < sends.size(); ++k) {
                sends[k].base.attributes[0] = gains[frame][k];
                fill(w, rng, sends[k].base.input_channels);
                d.i(run(w, sends[k], false));
            }
            d.i(run(w, bus, false));
            dump_channels(d, w, 6);
        }
        d.end();
    }

    // Route.
    {
        d.begin("route");
        World w;
        Rng rng{0xC0FFEE11u};
        SubMix bus(w.arena, "R", 6, 6);
        const std::size_t slot = bus.slot;
        Route r(4, 4);
        Route r2(4, 4);
        {
            Services s = w.services();
            r.connect(slot, 0.4f, 1.6f, 2.5f, s);
            r2.connect(slot, -0.7f, 4.49f, 2.5f, s);
        }
        for (int frame = 0; frame < 4; ++frame) {
            if (frame == 2) {
                Services s = w.services();
                r.connect(std::nullopt, 0.f, 0.f, 0.f, s);
            }
            if (frame == 3) {
                const std::array<std::size_t, 1> slots{slot};
                r2.unlink(slots);
                Services s = w.services();
                r.release(w.voice, s);
            }
            fill(w, rng, 4);
            d.i(run(w, r, false));
            d.i(run(w, r2, false));
            d.i(run(w, bus, false));
            dump_channels(d, w, 6);
        }
        d.end();
    }

    // Rechannel.
    {
        d.begin("rechannel");
        World w;
        Rng rng{0x0BADF00Du};
        struct Case { std::uint8_t out, src; std::int32_t samples; };
        const std::array<Case, 12> cases{{
            {2, 1, 256}, {2, 6, 100}, {2, 3, 256}, {2, 2, 256}, {2, 4, 0}, {2, 6, -5},
            {6, 2, 256}, {1, 4, 256}, {4, 6, 200}, {6, 1, 17}, {2, 5, 256}, {6, 6, 64},
        }};
        for (const Case& c : cases) {
            Rechannel r(0, c.out);
            fill(w, rng, 6);
            w.mixer.src_num_channels = c.src;
            w.mixer.src_num_samples = c.samples;
            d.i(r.pre_process(w.mixer, false, 77));
            d.i(run(w, r, false));
            d.i(w.mixer.src_num_channels);
            d.i(r.base.input_channels);
            dump_channels(d, w, c.out);
        }
        d.end();
    }

    // Resample.
    {
        d.begin("resample");
        Rng rng{0x5EED0001u};
        struct Combo { float rate; double pitch; std::int32_t requested; };
        const std::array<Combo, 7> combos{{
            {32000.f, 1.0, 256}, {44100.f, 1.0, 256}, {48000.f, 1.0, 256}, {22050.f, 1.37, 256},
            {48000.f, 5.0, 256}, {24000.f, 0.5, 100}, {11025.f, 0.25, 256},
        }};
        for (const Combo& combo : combos) {
            World w;
            Resample r(w.voice, 2, 2);
            d.f(w.voice.decay_samples);
            d.f(r.base.latency_samples);
            d.f(r.base.decay_samples);
            d.f(r.base.attr(0));
            r.base.attributes[0] = combo.pitch;
            for (int frame = 0; frame < 8; ++frame) {
                if (frame == 4) r.base.attributes[0] = combo.pitch * 0.9;
                w.mixer.total_pitch = 1.f;
                const std::int32_t needed = r.pre_process(w.mixer, false, combo.requested);
                d.i(needed);
                d.f(w.mixer.total_pitch);
                const std::int32_t input = std::min(needed, 256);
                fill(w, rng, 2);
                w.mixer.src_num_samples = input;
                w.mixer.src_sample_rate = combo.rate;
                w.mixer.src_num_channels = 2;
                d.i(run(w, r, false));
                d.i(w.mixer.src_num_samples);
                d.f(w.mixer.src_sample_rate);
                const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(std::max(w.mixer.src_num_samples, 0)), 256);
                for (std::size_t c = 0; c < 2; ++c) d.fs(w.mixer.current(c).first(n));
            }
        }
        d.end();
    }

    // Dac.
    {
        d.begin("dac");
        World w;
        Rng rng{0xDAC00001u};
        Dac dac(6, 6);
        w.start = true;
        fill(w, rng, 6);
        d.i(run(w, dac, false));
        d.fs(w.dac);
        d.i(w.start ? 1 : 0);
        fill(w, rng, 6);
        d.i(run(w, dac, false));
        d.fs(w.dac);
        d.i(w.start ? 1 : 0);
        d.end();
    }

    // DistortionClip.
    {
        d.begin("distortion_clip");
        World w;
        Rng rng{0xD1570001u};
        DistortionClip dc(2, 2);
        d.f(dc.base.attr(0));
        for (const double level : {0.4, 100.0, std::numeric_limits<double>::quiet_NaN(), 99.9, -0.5, 1.0}) {
            dc.base.attributes[0] = level;
            fill(w, rng, 2);
            d.i(run(w, dc, false));
            dump_channels(d, w, 2);
        }
        d.end();
    }

    // SampleCapture.
    {
        d.begin("sample_capture");
        World w;
        Rng rng{0x5A3C0001u};
        SampleCapture sc(2, 2);
        d.f(sc.base.attr(0));
        fill(w, rng, 2);
        d.i(run(w, sc, false));
        dump_channels(d, w, 2);
        d.end();
    }
}

// Hashes of the Rust plug-ins on the scenarios above (scratch harness over the unchanged skate2-audio
// files rwac/plugins/{gain,gain_fader,send,sub_mix,route,rechannel,resample,dac,sample_capture,
// distortion_clip}.rs with rwac/{kernels,mixer,plugin,voice}.rs and math.rs).
const Result kExpected[] = {
    {"gain", 0x8cd5de5c1c21d556ull, 3336u},
    {"fader_power_down", 0x2a9b5944c94e1ddeull, 1549u},
    {"fader_power_up", 0x81e79c47f61912d6ull, 1548u},
    {"fader_linear", 0x5bc019df9fcde5eaull, 2064u},
    {"fader_delayed", 0x780d188e05a65c22ull, 55728u},
    {"fader_waits", 0xde71ebb97beb295eull, 1032u},
    {"fader_past", 0xb8c8b103d662a841ull, 1290u},
    {"fader_far_past", 0xa3fab08a975359e9ull, 258u},
    {"send_submix", 0xcb927f3af8f18e12ull, 3114u},
    {"submix_find", 0x8a25772825703f6cull, 9u},
    {"send_bus6", 0x2e3ec8ed379eeaeaull, 6168u},
    {"route", 0x3e6abd7294d43234ull, 6156u},
    {"rechannel", 0x48f1df2d5acc8d7full, 9520u},
    {"resample", 0xf190efde4ad8572cull, 22930u},
    {"dac", 0xfa5bfc238e76a466ull, 3076u},
    {"distortion_clip", 0x2b4184eeafa1b191ull, 3079u},
    {"sample_capture", 0x621bb8abd3f5e745ull, 514u},
};

// ---- named behaviour checks ----

void gain_checks() {
    World w;
    Rng rng{1u};
    Gain g(1, 1);
    check(g.base.attr(0) == 1.f, "Gain: attribute default 1");
    g.base.attributes[0] = 0.5;
    fill(w, rng, 1);
    std::array<float, FRAME_SAMPLES> src{};
    std::copy_n(w.mixer.current(0).data(), FRAME_SAMPLES, src.data());
    check(run(w, g, true) == 1, "Gain: process available");
    bool exact = true;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) exact = exact && w.mixer.current(0)[i] == src[i] * 0.5f;
    check(exact, "Gain: a discontinuity applies the new gain without a ramp");
    // A change ramps over 64 samples and holds at gain + 64 * inc.
    g.base.attributes[0] = 1.0;
    for (float& v : w.mixer.current(0)) v = 1.f;
    run(w, g, false);
    check(w.mixer.current(0)[0] == 0.5f, "Gain: ramp starts at the previous gain");
    check(w.mixer.current(0)[200] == fmadd(0.5f * 0.015625f, 64.f, 0.5f), "Gain: ramp holds at gain + 64 * inc");
}

void gain_fader_checks() {
    World w;
    GainFader f(1, 1);
    check(f.base.attr(0) == 1.f, "GainFader: attribute starts at 1");
    for (float& v : w.mixer.current(0)) v = 2.f;
    run(w, f, false);
    check(w.mixer.current(0)[17] == 2.f, "GainFader: idle at unity leaves the signal alone");
    f.start_fade(0.0, 0.f, 0.5f, 1);
    run(w, f, false);
    check(w.mixer.current(0)[17] == 1.f && f.base.attr(0) == 0.5f, "GainFader: start 0 duration 0 sets the gain at once");
    // A linear fade 0.5 -> 0 over exactly one frame ends on the target.
    f.start_fade(0.0, 256.f / 48000.f, 0.f, 0);
    for (float& v : w.mixer.current(0)) v = 1.f;
    run(w, f, false);
    check(w.mixer.current(0)[255] == 0.f && f.base.attr(0) == 0.f, "GainFader: linear fade ends on the target");
    check(w.mixer.current(0)[0] == fmadd(-0.5f / 256.f, 1.f, 0.5f), "GainFader: linear fade position 1 = start + slope");

    using namespace plugins::gain_fader;
    check(fctiwz_f64(std::numeric_limits<double>::quiet_NaN()) == INT32_MIN, "GainFader: fctiwz_f64(NaN) = INT32_MIN");
    check(fctiwz_f64(-1e300) == INT32_MIN && fctiwz_f64(1e300) == INT32_MAX, "GainFader: fctiwz_f64 saturates");
    check(fctiwz_f64(-37.9) == -37, "GainFader: fctiwz_f64 truncates toward zero");
    check(vmx_sqrt(0.f) == 0.f, "GainFader: vmx_sqrt(0) keeps x");
    check(vmx_sqrt(std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity(), "GainFader: vmx_sqrt(inf) keeps x");
    check(std::fabs(vmx_sqrt(16.f) - 4.f) < 1e-5f, "GainFader: vmx_sqrt(16) ~ 4");
    // fnmsubs is -(a * c - b): an exact cancellation gives -0, unlike fnmsub's +0.
    check(std::signbit(fnmsubs(2.f, 3.f, 6.f)) && !std::signbit(fnmsub(2.f, 3.f, 6.f)), "GainFader: fnmsubs keeps the native -0");
}

void send_sub_mix_checks() {
    World w;
    Rng rng{7u};
    SubMix bus(w.arena, "Bus", 2, 2);
    check(w.arena.find("Bus") == bus.slot, "SubMixArena: find returns the bus");
    check(w.arena.channels(bus.slot) == 2, "SubMixArena: channels");
    check(!w.arena.find("Other").has_value(), "SubMixArena: unknown name");
    Send send(1, 1);
    check(send.base.attr(0) == 1.f, "Send: attribute default 1");
    check(!send.is_connected(), "Send: starts unconnected");
    {
        Services s = w.services();
        send.connect(bus.slot, s);
    }
    check(send.is_connected(), "Send: connected");
    fill(w, rng, 1);
    std::array<float, FRAME_SAMPLES> src{};
    std::copy_n(w.mixer.current(0).data(), FRAME_SAMPLES, src.data());
    run(w, send, true);
    bool passes = true;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) passes = passes && w.mixer.current(0)[i] == src[i];
    check(passes, "Send: the voice's signal passes on unchanged");
    run(w, bus, false);
    bool folded = true;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i)
        folded = folded && w.mixer.current(0)[i] == src[i] * 0.707f && w.mixer.current(1)[i] == src[i] * 0.707f;
    check(folded, "Send/SubMix: mono into stereo folds at 0.707 into both channels");
    // The bus buffer is cleared after it is output.
    for (std::size_t c = 0; c < 2; ++c) std::fill(w.mixer.current(c).begin(), w.mixer.current(c).end(), 9.f);
    run(w, bus, false);
    check(w.mixer.current(0)[3] == 0.f && w.mixer.current(1)[250] == 0.f, "SubMix: buffer cleared after output");
    // Disconnecting hands the last value to the bus declick: 16 decaying samples then silence.
    {
        Services s = w.services();
        send.connect(std::nullopt, s);
    }
    check(!send.is_connected(), "Send: disconnected");
    run(w, bus, false);
    const float last = src[FRAME_SAMPLES - 1] * 1.f * 0.707f;
    check(w.mixer.current(0)[0] == fmadd(last, 0.9411765f, 0.f), "SubMix: declick first step 16/17");
    check(w.mixer.current(0)[16] == 0.f, "SubMix: declick lasts 16 samples");
    // A released SubMix: unlink leaves the Send unconnected; the slot is reused.
    {
        Services s = w.services();
        send.connect(bus.slot, s);
    }
    const std::array<std::size_t, 1> slots{bus.slot};
    send.unlink(slots);
    check(!send.is_connected(), "Send: unlink");
    const std::size_t old_slot = bus.slot;
    {
        Services s = w.services();
        bus.release(w.voice, s);
    }
    check(!w.arena.find("Bus").has_value() && w.arena.get_mut(old_slot) == nullptr, "SubMix: release frees the slot");
    SubMix again(w.arena, "Again", 6, 6);
    check(again.slot == old_slot && w.arena.channels(again.slot) == 6, "SubMixArena: freed slot reused");
}

void route_checks() {
    World w;
    Rng rng{11u};
    SubMix bus(w.arena, "R", 6, 6);
    Route r(4, 4);
    {
        Services s = w.services();
        r.connect(bus.slot, 0.4f, 1.6f, 2.5f, s); // src 0, dst 2, count 3
    }
    fill(w, rng, 4);
    std::array<std::array<float, FRAME_SAMPLES>, 3> src{};
    for (std::size_t c = 0; c < 3; ++c) std::copy_n(w.mixer.current(c).data(), FRAME_SAMPLES, src[c].data());
    run(w, r, false);
    run(w, bus, false);
    bool routed = true;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) {
        routed = routed && w.mixer.current(0)[i] == 0.f && w.mixer.current(1)[i] == 0.f && w.mixer.current(5)[i] == 0.f;
        for (std::size_t c = 0; c < 3; ++c) routed = routed && w.mixer.current(2 + c)[i] == src[c][i];
    }
    check(routed, "Route: (0.4, 1.6, 2.5) rounds half away to src 0, dst 2, count 3 at unity gain");
}

void rechannel_checks() {
    World w;
    Rng rng{13u};
    Rechannel r(0, 2);
    check(r.pre_process(w.mixer, false, 123) == 123, "Rechannel: pre-process asks for the samples requested");
    fill(w, rng, 1);
    std::array<float, FRAME_SAMPLES> src{};
    std::copy_n(w.mixer.current(0).data(), FRAME_SAMPLES, src.data());
    w.mixer.src_num_channels = 1;
    w.mixer.src_num_samples = 256;
    run(w, r, false);
    bool ok = w.mixer.src_num_channels == 2;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) ok = ok && w.mixer.current(0)[i] == src[i] * 0.707f && w.mixer.current(1)[i] == src[i] * 0.707f;
    check(ok, "Rechannel: mono to stereo at 0.707");
    w.mixer.src_num_channels = 4;
    w.mixer.src_num_samples = 0;
    run(w, r, false);
    check(r.base.input_channels == 4, "Rechannel: no samples -> input channels follow the source");
}

void resample_checks() {
    World w;
    w.voice.decay_samples = 10.f;
    Resample r(w.voice, 2, 2);
    check(w.voice.decay_samples == 16.f, "Resample: adds 6 decay samples to the voice");
    check(r.base.latency_samples == 6.f && r.base.decay_samples == 6.f, "Resample: 6 samples latency and decay");
    w.mixer.total_pitch = 1.f;
    check(r.pre_process(w.mixer, false, 256) == 258, "Resample: unity ratio needs 256 + 2 history samples");
    check(w.mixer.total_pitch == 1.f, "Resample: unity ratio keeps the total pitch");
    r.base.attributes[0] = 9.0;
    w.mixer.total_pitch = 1.f;
    r.pre_process(w.mixer, false, 256);
    check(w.mixer.total_pitch == 4.f, "Resample: ratio clamps to 4");
}

void dac_checks() {
    World w;
    Rng rng{17u};
    Dac dac(6, 6);
    check(dac.base.attr(0) == 3.f && dac.base.attr(1) == 48000.f, "Dac: attribute defaults");
    fill(w, rng, 6);
    std::array<std::array<float, FRAME_SAMPLES>, 6> src{};
    for (std::size_t c = 0; c < 6; ++c) std::copy_n(w.mixer.current(c).data(), FRAME_SAMPLES, src[c].data());
    w.start = true;
    run(w, dac, false);
    check(!w.start, "Dac: start request consumed");
    bool first_zero = true;
    for (std::size_t c = 0; c < 6; ++c) first_zero = first_zero && w.dac[c] == 0.f;
    check(first_zero, "Dac: ramp starts from silence");
    const auto clip = [](float v) { return v >= -1.f ? (v > 1.f ? 1.f : v) : -1.f; };
    const std::size_t i = 200;
    const float* frame = w.dac.data() + i * 6;
    check(frame[0] == clip(src[0][i]) && frame[1] == clip(src[2][i]) && frame[2] == clip(src[1][i]) &&
              frame[3] == clip(src[5][i]) && frame[4] == clip(src[3][i]) && frame[5] == clip(src[4][i]),
          "Dac: WAVE order FL, FR, C, LFE, SL, SR, clipped to [-1, 1]");
    check(w.dac[64 * 6] == clip(src[0][64] * (64.f * (1.f / 128.f))), "Dac: ramp i / 128");
}

void distortion_clip_checks() {
    World w;
    Rng rng{19u};
    DistortionClip dc(1, 1);
    check(dc.base.attr(0) == 100.f, "DistortionClip: attribute default 100");
    fill(w, rng, 1);
    std::array<float, FRAME_SAMPLES> src{};
    std::copy_n(w.mixer.current(0).data(), FRAME_SAMPLES, src.data());
    run(w, dc, false);
    bool bypass = true;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) bypass = bypass && w.mixer.current(0)[i] == src[i];
    check(bypass, "DistortionClip: level 100 bypasses");
    dc.base.attributes[0] = 0.25;
    run(w, dc, false);
    bool clipped = true;
    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) clipped = clipped && w.mixer.current(0)[i] == std::clamp(src[i], -0.25f, 0.25f);
    check(clipped, "DistortionClip: hard clip at +-level");
}

void sample_capture_checks() {
    World w;
    Rng rng{23u};
    SampleCapture sc(2, 2);
    fill(w, rng, 2);
    std::array<float, FRAME_SAMPLES> src{};
    std::copy_n(w.mixer.current(1).data(), FRAME_SAMPLES, src.data());
    check(run(w, sc, false) == 1, "SampleCapture: available");
    check(std::equal(src.begin(), src.end(), w.mixer.current(1).begin()), "SampleCapture: passes the signal on");
}

} // namespace

int main(int argc, char** argv) {
    gain_checks();
    gain_fader_checks();
    send_sub_mix_checks();
    route_checks();
    rechannel_checks();
    resample_checks();
    dac_checks();
    distortion_clip_checks();
    sample_capture_checks();

    Dump d;
    if (argc >= 3 && std::strcmp(argv[1], "--dump") == 0) {
#ifdef _MSC_VER
        if (fopen_s(&d.out, argv[2], "w") != 0) d.out = nullptr;
#else
        d.out = std::fopen(argv[2], "w");
#endif
    }
    golden(d);
    if (d.out) std::fclose(d.out);
    check(d.results.size() == std::size(kExpected), "golden: scenario count");
    for (std::size_t k = 0; k < std::min(d.results.size(), std::size(kExpected)); ++k) {
        const Result& got = d.results[k];
        const Result& want = kExpected[k];
        if (got.name != want.name || got.hash != want.hash || got.count != want.count) {
            ++g_failures;
            std::printf("FAIL: golden scenario %s: hash 0x%016llx over %llu values, Rust 0x%016llx over %llu (%s)\n",
                        got.name.c_str(), static_cast<unsigned long long>(got.hash), static_cast<unsigned long long>(got.count),
                        static_cast<unsigned long long>(want.hash), static_cast<unsigned long long>(want.count), want.name.c_str());
        }
    }

    if (g_failures != 0) {
        std::printf("plugins1_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("plugins1_tests: all checks passed (%zu golden scenarios bit-exact with the Rust)\n", d.results.size());
    return 0;
}
