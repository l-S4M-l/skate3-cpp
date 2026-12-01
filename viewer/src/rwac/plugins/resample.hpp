// `rw::audio::core::Resample`: linear interpolation in 16.16 fixed point from the source rate times the
// pitch attribute to the mixer rate, keeping up to 6 history samples per channel.
// C++ port of skate2-audio `rwac/plugins/resample.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace skate3::viewer::audio::rwac {

class Resample : public PlugIn {
    static constexpr std::size_t HISTORY = 6;

    float actual_ratio{0.f};
    float requested_ratio{-1.f};
    float previous_sample_rate{48000.f};
    std::uint32_t incr{0};
    std::uint32_t acc{0};
    std::vector<std::array<float, HISTORY>> history;
    std::uint16_t output_samples_requested{0};
    std::uint8_t current_history_samples{0};
    std::uint8_t target_history_samples{2};

    // `SetResampleIncrement` 0x82bf0f00.
    void set_increment(float ratio) {
        const std::int32_t increment = round_half_away(ratio * 65536.f);
        requested_ratio = ratio;
        if (increment <= 0x40000) {
            actual_ratio = ratio;
            incr = static_cast<std::uint32_t>(increment);
        } else {
            incr = 0x40000;
            actual_ratio = 4.f;
        }
    }

public:
    // `Resample::CreateInstance` 0x82bf8828; adds 6 decay samples to the voice.
    Resample(VoiceCore& voice, std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::RESAMPLE, input_channels, output_channels), history(output_channels, std::array<float, HISTORY>{}) {
        voice.decay_samples += 6.f - base.decay_samples;
        base.decay_samples = 6.f;
        base.latency_samples = 6.f;
    }

    // `Resample::PreProcess` 0x82bf0f80.
    std::int32_t pre_process(Mixer& mixer, bool /*discontinuity*/, std::int32_t requested) override {
        const float ratio = (previous_sample_rate / mixer.params_sample_rate) * base.attr(0);
        if (requested_ratio != ratio) {
            set_increment(ratio);
        }
        const std::uint32_t position = (incr * static_cast<std::uint32_t>(requested) + acc) >> 16;
        const std::int32_t needed = static_cast<std::int32_t>(position) - static_cast<std::int32_t>(current_history_samples) +
                                    static_cast<std::int32_t>(target_history_samples);
        output_samples_requested = static_cast<std::uint16_t>(requested);
        mixer.total_pitch *= actual_ratio;
        return std::max(needed, 0);
    }

    // `Resample::Process` 0x82bf8e78.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        Mixer& mixer = services.mixer;
        if (mixer.src_sample_rate != previous_sample_rate) {
            previous_sample_rate = mixer.src_sample_rate;
            mixer.src_sample_rate = mixer.params_sample_rate;
            return BufferStatus::Available;
        }
        const std::size_t input = static_cast<std::size_t>(std::max(mixer.src_num_samples, 0));
        const std::size_t current_history = current_history_samples;
        const std::size_t total = current_history + input;
        const std::int64_t available = static_cast<std::int64_t>(total) - static_cast<std::int64_t>(target_history_samples) + 1;
        std::uint32_t outputs32 = 0;
        if (available <= 0) {
            outputs32 = 0;
        } else {
            const std::uint32_t numerator = (static_cast<std::uint32_t>(available) << 16) - acc - 1u;
            outputs32 = incr == 0 ? 0x2000u : numerator / incr;
        }
        outputs32 = std::min(outputs32, static_cast<std::uint32_t>(output_samples_requested));
        const std::size_t outputs = outputs32;
        std::size_t remaining = 0;
        std::uint32_t frac = acc;
        std::vector<float> work(total + 2, 0.f);
        for (std::size_t channel = 0; channel < base.output_channels; ++channel) {
            std::copy_n(history[channel].data(), current_history, work.data());
            std::copy_n(mixer.current(channel).data(), input, work.data() + current_history);
            const auto [whole, end_frac] = kernels::linear_interpolate(mixer.scratch(channel).first(outputs), work, 0, acc, incr);
            remaining = total - static_cast<std::size_t>(whole);
            const std::size_t keep = std::min(remaining, HISTORY);
            std::copy_n(work.data() + whole, keep, history[channel].data());
            frac = end_frac;
        }
        current_history_samples = static_cast<std::uint8_t>(remaining);
        acc = frac;
        mixer.swap();
        mixer.src_num_samples = static_cast<std::int32_t>(outputs);
        mixer.src_sample_rate = mixer.params_sample_rate;
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
