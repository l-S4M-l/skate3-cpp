// `rw::audio::core::Iir2` (`Filter` 0x82be04e0 and the coefficient calculators) and the plug-ins
// built on it: `HighPassIir2` (`Process` 0x82beca08), `LowPassIir2` (0x82bed478),
// `HighShelfIir2` (0x82becb80) and `PeakingIir2` (0x82bf85f8). Every plug-in filters whole
// 256-sample frames, so only the eight-sample unrolled `Filter` path runs.
// C++ port of skate2-audio `rwac/plugins/iir2.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace skate3::viewer::audio::rwac {

// The module-private constants and helpers of iir2.rs.
namespace iir2 {

// `__real_219392ef` (1e-18), added to every feed-forward sum.
inline constexpr float DENORMAL = std::bit_cast<float>(0x219392EFu);
// The w range the plug-ins filter in (`__real_3b4de32f`, `__real_4048dc62`) and 2 pi.
inline constexpr float MIN_W = std::bit_cast<float>(0x3B4DE32Fu);
inline constexpr float MAX_W = std::bit_cast<float>(0x4048DC62u);
inline constexpr float TWO_PI = std::bit_cast<float>(0x40C90FDBu);
// `__real_3f3504ef` (0.70710653).
inline constexpr float HALF_SQRT2 = std::bit_cast<float>(0x3F3504EFu);
// The Q range `PeakingIir2::Process` clamps to (`__real_3e4ccccd`, `__real_41a00000`).
inline constexpr float MIN_Q = std::bit_cast<float>(0x3E4CCCCDu);
inline constexpr float MAX_Q = std::bit_cast<float>(0x41A00000u);

// `fnmsubs`: -(a * c - b) with one rounding.
inline float fnmsubs(float a, float c, float b) { return -std::fmaf(a, c, -b); }

} // namespace iir2

// `Iir2::FilterCoefficients`.
struct Coefficients {
    float a1{};
    float a2{};
    float b0{};
    float b1{};
    float b2{};

    friend constexpr bool operator==(const Coefficients&, const Coefficients&) = default;

    // `Iir2::CalculateLowPassFilterCoefficients` 0x82be0690.
    [[nodiscard]] static Coefficients low_pass(float w) {
        const float s = static_cast<float>(std::sin(static_cast<double>(w)));
        const float c = static_cast<float>(std::cos(static_cast<double>(w)));
        const float alpha = s * 0.5f;
        const float one_minus_c = 1.f - c;
        const float a0 = alpha + 1.f;
        const float inv = 1.f / a0;
        const float twice = a0 * 2.f;
        return {(c * -2.f) * inv, (1.f - alpha) * inv, one_minus_c / twice, one_minus_c * inv, one_minus_c / twice};
    }

    // `Iir2::CalculateHighPassFilterCoefficients` 0x82be0818.
    [[nodiscard]] static Coefficients high_pass(float w) {
        const float s = static_cast<float>(std::sin(static_cast<double>(w)));
        const float c = static_cast<float>(std::cos(static_cast<double>(w)));
        const float alpha = s * 0.5f;
        const float one_plus_c = c + 1.f;
        const float a0 = alpha + 1.f;
        const float inv = 1.f / a0;
        const float twice = a0 * 2.f;
        return {(c * -2.f) * inv, (1.f - alpha) * inv, one_plus_c / twice, -(one_plus_c * inv), one_plus_c / twice};
    }

    // `Iir2::CalculateHighShelfFilterCoefficients` 0x82be08d0.
    [[nodiscard]] static Coefficients high_shelf(float w, float gain) {
        using iir2::fnmsubs;
        const float s = static_cast<float>(std::sin(static_cast<double>(w)));
        const float c = static_cast<float>(std::cos(static_cast<double>(w)));
        const float a = std::sqrt(gain);
        const float plus = a + 1.f;
        const float minus = a - 1.f;
        const float k = std::sqrt(a) * (s * iir2::HALF_SQRT2);
        const float p = fnmsubs(minus, c, plus);
        const float inv = 1.f / std::fmaf(k, 2.f, p);
        const float a1 = (fnmsubs(plus, c, minus) * inv) * 2.f;
        const float a2 = fnmsubs(k, 2.f, p) * inv;
        const float b0 = ((std::fmaf(k, 2.f, minus * c) + plus) * inv) * a;
        const float b1 = ((std::fmaf(plus, c, minus) * inv) * a) * -2.f;
        const float b2 = (fnmsubs(k, 2.f, std::fmaf(minus, c, plus)) * inv) * a;
        return {a1, a2, b0, b1, b2};
    }

    // `PeakingIir2::CalculateFilterCoefficients` 0x82bf04f8: `gain` is linear, its root the shelf
    // amplitude.
    [[nodiscard]] static Coefficients peaking(float w, float gain, float q) {
        const float s = static_cast<float>(std::sin(static_cast<double>(w)));
        const float c = static_cast<float>(std::cos(static_cast<double>(w)));
        const float a = std::sqrt(gain);
        const float alpha = s / (q * 2.f);
        const float c2 = c * -2.f;
        const float over = alpha / a;
        const float under = a * alpha;
        const float inv = 1.f / (over + 1.f);
        return {inv * c2, (1.f - over) * inv, (under + 1.f) * inv, inv * c2, (1.f - under) * inv};
    }
};

// `rw::audio::core::Iir2`: one channel's input and output history.
class Iir2 {
    float in1{};
    float in2{};
    float out1{};
    float out2{};

public:
    // `Iir2::Filter` 0x82be04e0, eight samples per step (the length is a multiple of eight).
    void filter(std::span<float> dst, std::span<const float> src, const Coefficients& c) {
        using iir2::DENORMAL;
        using iir2::fnmsubs;
        const float a1 = c.a1, a2 = c.a2, b0 = c.b0, b1 = c.b1, b2 = c.b2;
        float d1 = in1, d2 = in2, y1 = out1, y2 = out2;
        const std::size_t chunks = std::min(src.size() / 8, dst.size() / 8);
        for (std::size_t chunk = 0; chunk < chunks; ++chunk) {
            const float* x = src.data() + chunk * 8;
            float* y = dst.data() + chunk * 8;
            const float p0 = x[0] * b0;
            const float p26 = x[2] * b1;
            const float p30 = x[1] * b0;
            const float p22 = x[4] * b1;
            const float p20 = x[6] * b1;
            const float p28 = x[1] * b1;
            const float p24 = x[3] * b1;
            const float p21 = x[5] * b1;
            const float s0 = std::fmaf(d2, b2, p0);
            const float s3 = std::fmaf(x[1], b2, p26);
            const float s1 = std::fmaf(x[0], b1, p30);
            const float s5 = std::fmaf(x[3], b2, p22);
            const float s7 = std::fmaf(x[5], b2, p20);
            const float s2 = std::fmaf(x[0], b2, p28);
            const float s4 = std::fmaf(x[2], b2, p24);
            const float s6 = std::fmaf(x[4], b2, p21);
            const float f0 = std::fmaf(d1, b1, s0) + DENORMAL;
            const float f3 = std::fmaf(x[3], b0, s3) + DENORMAL;
            const float f1 = std::fmaf(d1, b2, s1) + DENORMAL;
            const float f7 = std::fmaf(x[7], b0, s7) + DENORMAL;
            const float f2 = std::fmaf(x[2], b0, s2) + DENORMAL;
            const float f4 = std::fmaf(x[4], b0, s4) + DENORMAL;
            const float f5 = std::fmaf(x[5], b0, s5) + DENORMAL;
            const float f6 = std::fmaf(x[6], b0, s6) + DENORMAL;
            d2 = x[6];
            d1 = x[7];
            const float o0 = fnmsubs(y2, a2, fnmsubs(y1, a1, f0));
            const float o1 = fnmsubs(y1, a2, fnmsubs(o0, a1, f1));
            const float o2 = fnmsubs(o0, a2, fnmsubs(o1, a1, f2));
            const float o3 = fnmsubs(o1, a2, fnmsubs(o2, a1, f3));
            const float o4 = fnmsubs(o2, a2, fnmsubs(o3, a1, f4));
            const float o5 = fnmsubs(o3, a2, fnmsubs(o4, a1, f5));
            const float o6 = fnmsubs(o4, a2, fnmsubs(o5, a1, f6));
            const float o7 = fnmsubs(o5, a2, fnmsubs(o6, a1, f7));
            y[0] = o0;
            y[1] = o1;
            y[2] = o2;
            y[3] = o3;
            y[4] = o4;
            y[5] = o5;
            y[6] = o6;
            y[7] = o7;
            y1 = o7;
            y2 = o6;
        }
        in1 = d1;
        in2 = d2;
        out1 = y1;
        out2 = y2;
    }
};

// The w of a cut-off attribute: `(frequency / rate) * 2 pi`.
inline float omega(float frequency, float rate) { return (frequency / rate) * iir2::TWO_PI; }

// Filters every output channel from the current buffer into the scratch buffer, then swaps.
inline void filter_channels(std::span<Iir2> states, const Coefficients& coefficients, std::uint8_t channels, Services& services) {
    for (std::size_t channel = 0; channel < channels; ++channel) {
        const std::span<const float> current = services.mixer.current(channel);
        const std::span<float> scratch = services.mixer.scratch(channel);
        states[channel].filter(scratch, current, coefficients);
    }
    services.mixer.swap();
}

namespace iir2 {
// The six channel histories `PlugIn::Initialize` clears.
inline constexpr std::size_t CHANNELS = 6;
} // namespace iir2

// `rw::audio::core::HighPassIir2` and `LowPassIir2` (`CreateInstance` 0x82bf6ac8).
class PassIir2 : public PlugIn {
    bool high;
    std::array<Iir2, iir2::CHANNELS> states{};
    Coefficients coefficients{};
    // +0xA4: the w of the coefficients (the frequency attribute until the first process).
    float last_w;

public:
    // `CreateInstance`: 450 decay samples.
    PassIir2(VoiceCore& core, bool high_pass, std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(high_pass ? descs::HIGH_PASS_IIR2 : descs::LOW_PASS_IIR2, input_channels, output_channels), high(high_pass) {
        last_w = base.attr(0);
        core.decay_samples += 450.f - base.decay_samples;
        base.decay_samples = 450.f;
    }

    // `HighPassIir2::Process` 0x82beca08 / `LowPassIir2::Process` 0x82bed478.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        using iir2::MAX_W;
        using iir2::MIN_W;
        float w = omega(base.attr(0), services.mixer.params_sample_rate);
        const bool active = high ? w > MIN_W : w < MAX_W;
        if (!active) {
            const bool was_active = high ? last_w > MIN_W : last_w < MAX_W;
            if (was_active) states.fill(Iir2{});
            last_w = w;
            return BufferStatus::Available;
        }
        if (high) {
            if (!(w <= MAX_W)) w = MAX_W;
        } else if (!(w >= MIN_W)) {
            w = MIN_W;
        }
        if (!(w == last_w)) {
            coefficients = high ? Coefficients::high_pass(w) : Coefficients::low_pass(w);
            last_w = w;
        }
        filter_channels(states, coefficients, base.output_channels, services);
        return BufferStatus::Available;
    }
};

// `rw::audio::core::HighShelfIir2` (`CreateInstance` 0x82bf71e0).
class HighShelfIir2 : public PlugIn {
    std::array<Iir2, iir2::CHANNELS> states{};
    // +0x98: set while filtering.
    bool active{false};
    Coefficients coefficients{};
    float last_w;
    float last_gain;

public:
    // `CreateInstance`: 700 decay samples.
    HighShelfIir2(VoiceCore& core, std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::HIGH_SHELF_IIR2, input_channels, output_channels) {
        last_w = base.attr(0);
        last_gain = base.attr(1);
        core.decay_samples += 700.f - base.decay_samples;
        base.decay_samples = 700.f;
    }

    // `HighShelfIir2::Process` 0x82becb80.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        using iir2::MAX_W;
        using iir2::MIN_W;
        float w = omega(base.attr(0), services.mixer.params_sample_rate);
        const float gain = base.attr(1);
        if (!(w < MAX_W) || gain == 1.f) {
            if (active) {
                states.fill(Iir2{});
                active = false;
            }
            last_w = w;
            last_gain = gain;
            return BufferStatus::Available;
        }
        active = true;
        if (!(w >= MIN_W)) w = MIN_W;
        if (!(w == last_w) || !(gain == last_gain)) {
            coefficients = Coefficients::high_shelf(w, gain);
            last_w = w;
            last_gain = gain;
        }
        filter_channels(states, coefficients, base.output_channels, services);
        return BufferStatus::Available;
    }
};

// `rw::audio::core::PeakingIir2` (`CreateInstance` 0x82bf8580): attributes frequency, linear gain
// and Q.
class PeakingIir2 : public PlugIn {
    std::array<Iir2, iir2::CHANNELS> states{};
    // +0xA0: set while filtering.
    bool active{false};
    Coefficients coefficients{};
    // +0xB8..+0xC0: the w, gain and Q of the coefficients (the attributes until the first
    // process).
    float last_w;
    float last_gain;
    float last_q;

public:
    // `CreateInstance`: 1500 decay samples.
    PeakingIir2(VoiceCore& core, std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::PEAKING_IIR2, input_channels, output_channels) {
        last_w = base.attr(0);
        last_gain = base.attr(1);
        last_q = base.attr(2);
        core.decay_samples += 1500.f - base.decay_samples;
        base.decay_samples = 1500.f;
    }

    // `PeakingIir2::Process` 0x82bf85f8: unity gain passes the signal through.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        using iir2::MAX_Q;
        using iir2::MAX_W;
        using iir2::MIN_Q;
        using iir2::MIN_W;
        float w = omega(base.attr(0), services.mixer.params_sample_rate);
        if (w < MIN_W) {
            w = MIN_W;
        } else if (!(w <= MAX_W)) {
            w = MAX_W;
        }
        const float gain = base.attr(1);
        const float q = base.attr(2);
        if (gain == 1.f) {
            if (active) {
                states.fill(Iir2{});
                active = false;
            }
            last_w = w;
            last_gain = gain;
            last_q = q;
            return BufferStatus::Available;
        }
        active = true;
        if (!(w == last_w) || !(gain == last_gain) || !(q == last_q)) {
            const float clamped = q < MIN_Q ? MIN_Q : !(q <= MAX_Q) ? MAX_Q : q;
            coefficients = Coefficients::peaking(w, gain, clamped);
            last_w = w;
            last_gain = gain;
            last_q = q;
        }
        filter_channels(states, coefficients, base.output_channels, services);
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
