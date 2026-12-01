// `rw::audio::core::GainFader` (`Process` 0x82bebe90, `StartFadeHandler` 0x82bf6128): a gain that fades
// to a target over a time from a start time, with the gain-vector kernels `GainVectorLinearAmplitude`
// 0x82bdeea8 and `GainVectorLinearPower` 0x82bdf368.
//
// The game's only fades are `GrainPlayer::AudBoard::SampleDef::FadeIn`/`FadeOut` (0x829c9210,
// 0x829c9290: start 0, curve 1). `GainVectorSine` 0x82bdfa10 (curve 2) is not ported; curve 2 runs as
// the linear-amplitude curve.
//
// C++ port of skate2-audio `rwac/plugins/gain_fader.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace skate3::viewer::audio::rwac {

// The module-private helpers of gain_fader.rs.
namespace plugins::gain_fader {

// The i32 arithmetic below wraps where Rust release builds wrap (a far-past start time makes the wait
// INT32_MIN samples) instead of being undefined.
inline std::int32_t wrapping_neg(std::int32_t value) {
    return static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(value));
}

inline std::int32_t wrapping_add(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}

// `fnmsubs`: -(a * c - b) with one rounding.
inline float fnmsubs(float a, float c, float b) {
    return -std::fmaf(a, c, -b);
}

// `fctiwz` of a double: truncation, saturating, NaN to `i32::MIN`.
inline std::int32_t fctiwz_f64(double value) {
    if (std::isnan(value)) return INT32_MIN;
    if (value >= 2147483648.0) return INT32_MAX;
    if (value <= -2147483648.0) return INT32_MIN;
    return static_cast<std::int32_t>(value);
}

// One lane of the kernels' square root: `vrsqrtefp` (seeded exactly) with one Newton step, then
// `x * y`; a lane whose step turns NaN without the estimate being NaN (0, infinity) keeps `x`.
inline float vmx_sqrt(float x) {
    const float y0 = 1.f / std::sqrt(x);
    const float t = fnmsubs(x * 0.5f, y0 * y0, 0.5f);
    const float y1 = std::fmaf(y0, t, y0);
    if (std::isnan(t) != std::isnan(y0)) return x;
    return x * y1;
}

// The part every kernel shares: the samples before the fade starts get `start` and the scalar head up to
// vector alignment uses the linear formulas. Returns (first unwritten sample, position reached).
inline std::pair<std::size_t, std::int32_t> lead_in(std::span<float> out, float start, float end, std::int32_t offset,
                                                    std::int32_t limit, float slope, float length) {
    if (offset >= 0) {
        return {0, offset};
    }
    const std::int32_t lead = wrapping_neg(offset);
    std::int32_t head = 4 - lead % 4;
    if (head == 4) {
        head = 0;
    }
    std::size_t k = 0;
    for (std::int32_t i = 0; i < lead; ++i) {
        out[k] = start;
        k += 1;
    }
    std::int32_t p = 0;
    if (p <= limit) {
        const bool increasing = !(end - start < 0.f);
        while (head > 0) {
            p += 1;
            out[k] = increasing ? std::fmaf(static_cast<float>(p), slope, start)
                                : fnmsubs(length - static_cast<float>(p), slope, end);
            k += 1;
            head -= 1;
            if (p > limit) {
                break;
            }
        }
    }
    return {k, p};
}

// `GainVectorLinearAmplitude` 0x82bdeea8: `start + q * (end - start) / length` at fade position `q`
// (1-based; `offset` is the position before the first sample).
inline void linear_amplitude(std::span<float> out, float start, float end, std::int32_t offset, std::int32_t length) {
    const std::int32_t last = static_cast<std::int32_t>(out.size()) + offset - 1;
    const std::int32_t limit = last > length - 1 ? length - 1 : last;
    const float length_f = static_cast<float>(length);
    const float slope = (end - start) / length_f;
    auto [k, p] = lead_in(out, start, end, offset, limit, slope, length_f);
    const std::int32_t groups = (limit - p + 1) / 4;
    for (std::int32_t i = 0; i < 4 * groups; ++i) {
        p += 1;
        out[k] = std::fmaf(slope, static_cast<float>(p), start);
        k += 1;
    }
    while (p <= limit) {
        p += 1;
        out[k] = std::fmaf(static_cast<float>(p), slope, start);
        k += 1;
    }
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(k), out.end(), end);
}

// `GainVectorLinearPower` 0x82bdf368: `start + sqrt(q) * (end - start) / sqrt(length)` rising,
// `end + sqrt(length - q) * (start - end) / sqrt(length)` falling (the scalar head before vector
// alignment uses the linear formulas, as natively).
inline void linear_power(std::span<float> out, float start, float end, std::int32_t offset, std::int32_t length) {
    const std::int32_t last = static_cast<std::int32_t>(out.size()) + offset - 1;
    const std::int32_t limit = last > length - 1 ? length - 1 : last;
    const float length_f = static_cast<float>(length);
    const float slope = (end - start) / std::sqrt(length_f);
    auto [k, p] = lead_in(out, start, end, offset, limit, slope, length_f);
    const bool increasing = !(end - start < 0.f);
    const std::int32_t groups = (limit - p + 1) / 4;
    for (std::int32_t i = 0; i < 4 * groups; ++i) {
        p += 1;
        out[k] = increasing ? std::fmaf(slope, vmx_sqrt(static_cast<float>(p)), start)
                            : std::fmaf(slope * -1.f, vmx_sqrt(length_f - static_cast<float>(p)), end);
        k += 1;
    }
    while (p <= limit) {
        p += 1;
        out[k] = increasing ? std::fmaf(std::sqrt(static_cast<float>(p)), slope, start)
                            : fnmsubs(std::sqrt(length_f - static_cast<float>(p)), slope, end);
        k += 1;
    }
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(k), out.end(), end);
}

} // namespace plugins::gain_fader

// `rw::audio::core::GainFader`.
class GainFader : public PlugIn {
    // +0x30..+0x40: the fade `StartFadeHandler` queued.
    double pending_start{0.0};
    float pending_duration{0.f};
    float pending_target{0.f};
    std::int32_t pending_curve{0};
    // +0x48..+0x60: the fade in progress.
    double start_time{0.0};
    float duration{0.f};
    std::int32_t length{0};
    std::int32_t offset{0};
    float start_gain{0.f};
    float end_gain{0.f};
    // +0x64.
    float gain{1.f};
    // +0x68, +0x69 (0 idle, 1 waiting for the start time, 2 fading), +0x6A.
    bool pending{false};
    std::uint8_t state{0};
    std::uint8_t curve{0};

public:
    // `CreateInstance` 0x82bfd640: gain 1.
    GainFader(std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::GAIN_FADER, input_channels, output_channels) {
        base.attributes[0] = 1.0;
    }

    // `StartFadeHandler` 0x82bf6128 (event 0; `EventEvent` 0x82bfd6b8 truncates the curve): a fade
    // starting now with no duration sets the gain at once.
    void start_fade(double start, float duration_, float target, std::int32_t curve_) {
        if (start == 0.0 && duration_ == 0.f) {
            gain = target;
            state = 0;
            pending = false;
            return;
        }
        pending_start = start;
        pending_duration = duration_;
        pending_target = target;
        pending_curve = curve_;
        pending = true;
    }

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        using namespace plugins::gain_fader;
        const float rate = services.mixer.params_sample_rate;
        if (pending) {
            start_gain = gain;
            start_time = pending_start;
            curve = static_cast<std::uint8_t>(pending_curve);
            duration = pending_duration;
            end_gain = pending_target;
            length = fctiwz(pending_duration * rate);
            if (length <= 0) {
                length = 1;
            }
            state = 1;
            pending = false;
        }
        if (state == 1) {
            const double wait = start_time == 0.0 ? 0.0 : start_time - services.mixer.mix_time;
            const std::int32_t samples = fctiwz_f64(static_cast<double>(rate) * wait);
            if (samples < static_cast<std::int32_t>(FRAME_SAMPLES)) {
                const std::int32_t offset_ = wrapping_neg(samples);
                offset = offset_;
                if (offset_ > length - 1) {
                    state = 0;
                } else {
                    if (offset_ > 0) {
                        offset = 0;
                    }
                    state = 2;
                }
            }
        }
        std::array<float, FRAME_SAMPLES> gains{};
        if (state == 2) {
            switch (curve) {
            case 1: linear_power(gains, start_gain, end_gain, offset, length); break;
            default: linear_amplitude(gains, start_gain, end_gain, offset, length); break;
            }
            offset = wrapping_add(offset, static_cast<std::int32_t>(FRAME_SAMPLES));
            if (offset >= length) {
                state = 0;
            }
        } else {
            if (gain == 1.f) {
                return BufferStatus::Available;
            }
            gains.fill(gain);
        }
        for (std::size_t channel = 0; channel < base.input_channels; ++channel) {
            const auto samples = services.mixer.current(channel);
            for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) {
                samples[i] *= gains[i];
            }
        }
        gain = gains[FRAME_SAMPLES - 1];
        base.attributes[0] = static_cast<double>(gain);
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
