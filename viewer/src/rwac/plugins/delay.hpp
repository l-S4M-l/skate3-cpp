// `rw::audio::core::Delay` (`CreateInstance` 0x82bfd348, `Process` 0x82bfd438,
// `RwacTimerClient` 0x82bebcf8) and its `DelayFilter` (`DelayFilterApplyFunc` 0x82bdd660):
// attribute 0 is the delay in seconds, attribute 1 the feedback. The output is the delayed
// signal alone.
// C++ port of skate2-audio `rwac/plugins/delay.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../delay_line.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace skate3::viewer::audio::rwac {

// The module-private items of delay.rs.
namespace delay {

// `DelayFilter::MAX_FEEDBACK_MAGNITUDE` and `__real_bf7d70a4`.
inline constexpr float MAX_FEEDBACK = std::bit_cast<float>(0x3F7D70A4u);
inline constexpr float MIN_FEEDBACK = std::bit_cast<float>(0xBF7D70A4u);
// The rate the timer sizes the line for (`__real_473b8000`).
inline constexpr float LINE_RATE = 48000.f;

// `DelayFilterCrossFadeFunc` 0x82bdd210 over the samples after a delay change: the output moves
// from the old tap to the new one (`(127 - k) / 128` of the old), the write buffer feeds each back
// with its feedback. With both taps 16-byte aligned in the local buffer (both delays multiples of
// 4) the VMX loop runs 16 samples at a time, its products rounded and every load before the stores
// (a delay under 16 reads unwritten samples there, natively stale scratch memory, here 0);
// otherwise the scalar loop, four-way unrolled, whose first two lanes associate the products
// differently from the rest.
inline void cross_fade(Location& location, std::span<const float> input, std::span<float> output, Chunk chunk, std::int32_t old_delay,
                       float feedback, float old_feedback) {
    const std::size_t vector = chunk.delay % 4 == 0 && old_delay % 4 == 0 ? chunk.count / 16 * 16 : 0;
    const std::size_t unrolled = vector + (chunk.count - vector) / 4 * 4;
    std::size_t k = 0;
    while (k < vector) {
        std::array<std::pair<float, float>, 16> taps{};
        for (std::size_t j = 0; j < taps.size(); ++j) {
            const std::size_t i = chunk.start + k + j;
            taps[j] = {location.tap(i, chunk.delay), location.tap(i, old_delay)};
        }
        for (std::size_t j = 0; j < taps.size(); ++j) {
            const auto [new_tap, old_tap] = taps[j];
            const std::size_t i = chunk.start + k + j;
            const float fade = static_cast<float>(std::size_t{127} - (k + j)) / 128.f;
            const float new_part = (1.f - fade) * new_tap;
            const float old_part = fade * old_tap;
            output[i] = old_part + new_part;
            location.write[i] = fmadd(new_part, feedback, old_part * old_feedback) + input[i];
        }
        k += 16;
    }
    while (k < chunk.count) {
        const std::size_t i = chunk.start + k;
        const float fade = static_cast<float>(std::size_t{127} - k) / 128.f;
        const float rest = 1.f - fade;
        const float new_tap = location.tap(i, chunk.delay);
        const float old_tap = location.tap(i, old_delay);
        const std::size_t lane = k < unrolled ? (k - vector) % 4 : 2;
        float fed;
        switch (lane) {
        case 0:
            fed = fmadd(rest * feedback, new_tap, (fade * old_feedback) * old_tap);
            break;
        case 1:
            fed = fmadd(rest * new_tap, feedback, (fade * old_tap) * old_feedback);
            break;
        default:
            fed = fmadd(rest * feedback, new_tap, (old_tap * fade) * old_feedback);
            break;
        }
        location.write[i] = fed + input[i];
        output[i] = fmadd(rest, new_tap, fade * old_tap);
        k += 1;
    }
}

// `DelayFilterApplyFunc` 0x82bdd660: `DelayFilterFunc` 0x82bdd0b8 writes the input plus the
// fed-back tap and outputs the tap.
inline void filter(Location& location, std::span<const float> input, std::span<float> output, Chunk chunk, float feedback,
                   float old_feedback) {
    if (!chunk.fade) {
        for (std::size_t i = chunk.start; i < chunk.start + chunk.count; ++i) {
            const float tap = location.tap(i, chunk.delay);
            location.write[i] = fmadd(tap, feedback, input[i]);
            output[i] = tap;
        }
        return;
    }
    const std::int32_t old_delay = *chunk.fade;
    cross_fade(location, input, output, chunk, old_delay, feedback, old_feedback);
}

} // namespace delay

class Delay : public PlugIn {
    // +0x38: 0 off, 1 delaying, 2 holding the last delay until the history covers a longer one.
    std::uint32_t state{0};
    // +0x3C.
    float line_rate{delay::LINE_RATE};
    // +0x40: the longest delay in seconds the line holds (the constructor parameter, grown by the
    // timer).
    float max_time;
    // `DelayFilter` +0x10 and +0x14: the feedback and the one before it.
    float feedback{0.f};
    float old_feedback{0.f};
    // +0x5C.
    DelayLine line{};

public:
    // `CreateInstance`: a line for the constructor's time at 48 kHz (`DelayFilter` reads one
    // sample per output).
    Delay(std::uint8_t input_channels, std::uint8_t output_channels, std::optional<float> constructor_max_time)
        : PlugIn(descs::DELAY, input_channels, output_channels), max_time(constructor_max_time.value_or(0.f)) {
        line.init(static_cast<std::int32_t>(input_channels), fctiwz(max_time * delay::LINE_RATE), 1);
    }

private:
    // `DelayFilter::SetFeedback` 0x82bdd6f8: at most 0.99 either way.
    void set_feedback(float requested) {
        const float clamped = std::fabs(requested) <= delay::MAX_FEEDBACK ? requested
                              : requested > 0.f                           ? delay::MAX_FEEDBACK
                                                                          : delay::MIN_FEEDBACK;
        old_feedback = feedback;
        feedback = clamped;
    }

    // `UpdateLatencyAndDecay` 0x82bf5c20: while delaying, the latency is the delay and the decay
    // adds the 100 dB tail of the feedback (`delay - 5 * delay / log10(|feedback|)`).
    void update_latency_and_decay(VoiceCore& voice) {
        if (state == 1) {
            const float latency = static_cast<float>(line.delay());
            float decay = latency;
            if (feedback != 0.f) {
                const float scaled = latency * 5.f;
                decay = latency - scaled / static_cast<float>(std::log10(static_cast<double>(std::fabs(feedback))));
            }
            const float change = decay - base.decay_samples;
            base.latency_samples = latency;
            voice.decay_samples = change + voice.decay_samples;
            base.decay_samples = decay;
        } else {
            base.latency_samples = 0.f;
            voice.decay_samples = -base.decay_samples + voice.decay_samples;
            base.decay_samples = 0.f;
        }
    }

public:
    // `Process`: the delay rounded to whole samples; a longer delay than the history holds keeps
    // the old one (state 2) until the line has filled.
    BufferStatus process(VoiceCore& voice, Services& services, bool /*discontinuity*/) override {
        const float scaled = services.mixer.params_sample_rate * base.attr(0);
        const std::int32_t delay = scaled < 0.f ? fctiwz(scaled - 0.5f) : fctiwz(scaled + 0.5f);
        const float requested_feedback = base.attr(1);
        switch (state) {
        case 0:
            if (delay > 0) {
                feedback = 0.f;
                old_feedback = 0.f;
                set_feedback(requested_feedback);
                line.reset(delay);
                state = 1;
            }
            break;
        case 1:
            if (delay <= 0) {
                state = 0;
            } else if (line.valid_delay_samples() < delay) {
                state = 2;
            } else {
                set_feedback(requested_feedback);
                line.set_delay(delay);
            }
            break;
        case 2:
            if (delay <= 0) {
                state = 0;
            } else if (delay <= line.valid_delay_samples()) {
                set_feedback(requested_feedback);
                line.set_delay(delay);
                state = 1;
            }
            break;
        default:
            break;
        }
        if (state != 0) {
            const float current_feedback = feedback, previous_feedback = old_feedback;
            line.apply_filter(services.mixer, [current_feedback, previous_feedback](Location& location, std::span<const float> input,
                                                                                    std::span<float> output, Chunk chunk) {
                delay::filter(location, input, output, chunk, current_feedback, previous_feedback);
            });
            services.mixer.swap();
        }
        update_latency_and_decay(voice);
        return BufferStatus::Available;
    }

    // `RwacTimerClient`: the line grows to the longest delay asked for.
    void timer(VoiceCore& /*voice*/, Services& /*services*/) override {
        const float time = base.attr(0);
        if (!(max_time >= time)) max_time = time;
        if (line_rate != delay::LINE_RATE) {
            line_rate = delay::LINE_RATE;
            state = 0;
        }
        const std::int32_t samples = fctiwz(max_time * line_rate);
        if (line.max_delay() < samples) line.resize(samples);
    }
};

} // namespace skate3::viewer::audio::rwac
