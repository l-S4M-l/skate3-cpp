// `rw::audio::core::Mixer`: three 64-channel x 256-sample buffers and the pull model that runs each
// voice's plug-ins. C++ port of skate2-audio `rwac/mixer.rs` (GPL-3.0, see rwac_base.hpp).
//
// Buffer roles (mpSampleBuffer[3]): 0 is the current signal, 1 the scratch a plug-in writes before
// swapping 0 and 1, 2 accumulates chunks of input plug-ins that produce fewer than 256 samples per pass.
#pragma once

#include "rwac_base.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace skate3::viewer::audio::rwac {

class Mixer {
    static constexpr std::size_t kBufferLen = BUFFER_CHANNELS * FRAME_SAMPLES;
    std::array<std::vector<float>, 3> buffers_{std::vector<float>(kBufferLen), std::vector<float>(kBufferLen), std::vector<float>(kBufferLen)};
    std::array<std::size_t, 3> roles_{0, 1, 2};

public:
    double mix_time{};            // mCurrentMixTime: system time of the sample the input plug-ins are at
    std::int32_t src_num_samples{};  // mSrcNumSamples: samples the last plug-in produced
    float src_sample_rate{};      // mSrcSampleRate: rate of those samples
    float total_pitch{1.f};       // mTotalPitch: product of the resample ratios of the input plug-ins
    std::uint8_t src_num_channels{};
    double params_system_time{};  // MixerExecuteParams::systemTime of the frame
    float params_sample_rate{SAMPLE_RATE};
    float world_gain{1.f};        // HOST: the pause gate on world voices this frame (AudioEngine::set_world_open)

    // Channel `channel` of the current buffer (mpSampleBuffer[0]).
    std::span<float> current(std::size_t channel) { return {buffers_[roles_[0]].data() + channel * FRAME_SAMPLES, FRAME_SAMPLES}; }
    std::span<const float> current(std::size_t channel) const { return {buffers_[roles_[0]].data() + channel * FRAME_SAMPLES, FRAME_SAMPLES}; }
    // Channel `channel` of the scratch buffer (mpSampleBuffer[1]).
    std::span<float> scratch(std::size_t channel) { return {buffers_[roles_[1]].data() + channel * FRAME_SAMPLES, FRAME_SAMPLES}; }
    // Swaps current and scratch (mpSampleBuffer[0] <-> [1]).
    void swap() { std::swap(roles_[0], roles_[1]); }
    std::span<float> accumulation(std::size_t channel) { return {buffers_[roles_[2]].data() + channel * FRAME_SAMPLES, FRAME_SAMPLES}; }
    void copy_current_to_accumulation(std::size_t channels, std::size_t offset, std::size_t count) {
        for (std::size_t c = 0; c < channels; ++c) {
            std::array<float, FRAME_SAMPLES> tmp{};
            std::copy_n(current(c).data(), count, tmp.data());
            std::copy_n(tmp.data(), count, accumulation(c).data() + offset);
        }
    }
};

// `Mixer::HandleBufferStatusUnavailable` 0x82be0f18: while the voice still has decay samples to eat,
// output `num_samples` of silence on `output_channels` and carry on.
inline BufferStatus handle_unavailable(VoiceCore& voice, Mixer& mixer, std::uint8_t output_channels, std::int32_t num_samples) {
    if (voice.expel_after_decay_samples < voice.decay_samples) voice.expel_after_decay_samples = voice.decay_samples;
    if (voice.decay_eaten_samples < voice.expel_after_decay_samples) {
        voice.decay_eaten_samples += static_cast<float>(num_samples);
        const auto count = std::min<std::size_t>(static_cast<std::size_t>(std::max(num_samples, 0)), FRAME_SAMPLES);
        for (std::size_t c = 0; c < output_channels; ++c) std::fill_n(mixer.current(c).data(), count, 0.f);
        mixer.src_num_samples = num_samples;
        return BufferStatus::Available;
    }
    voice.discontinuity_plugin = 0;
    return BufferStatus::Unavailable;
}

// `Mixer::ProcessInputPlugIns` 0x82be0ff0: runs the input plug-ins in passes until 256 samples exist
// at the output rate.
inline BufferStatus process_input_plugins(Voice& voice, Services& services) {
    const std::size_t start = voice.core.input_start_point;
    bool direct = false;
    float saved_rate = 0.f;
    std::size_t produced = 0;
    std::uint8_t channels = 0;
    BufferStatus status{};
    auto& mixer = services.mixer;
    for (;;) {
        std::int32_t needed = static_cast<std::int32_t>(FRAME_SAMPLES - produced);
        mixer.total_pitch = 1.f;
        std::int32_t requested_from_source = needed;
        for (std::size_t index = start + 1; index-- > 0;) {
            requested_from_source = needed;
            const bool discontinuity = index > voice.core.discontinuity_plugin;
            needed = voice.plugins[index]->pre_process(mixer, discontinuity, needed);
            if (needed >= static_cast<std::int32_t>(FRAME_SAMPLES)) needed = static_cast<std::int32_t>(FRAME_SAMPLES);
        }
        status = BufferStatus::Available;
        for (std::size_t index = 0; index <= start; ++index) {
            const bool discontinuity = index > voice.core.discontinuity_plugin;
            status = voice.plugins[index]->process(voice.core, services, discontinuity);
            if (status == BufferStatus::Available) {
                if (index == 0) voice.core.decay_eaten_samples = 0.f;
            } else {
                status = handle_unavailable(voice.core, mixer, voice.plugins[index]->base.output_channels, requested_from_source);
                if (status == BufferStatus::Unavailable) break;
            }
        }
        if (status != BufferStatus::Available) {
            if (produced != 0) {
                for (std::size_t c = 0; c < channels; ++c) std::fill(mixer.accumulation(c).begin() + static_cast<std::ptrdiff_t>(produced), mixer.accumulation(c).end(), 0.f);
                mixer.src_num_channels = channels;
                status = BufferStatus::Available;
                mixer.src_sample_rate = saved_rate;
            }
            break;
        }
        const auto count = static_cast<std::size_t>(std::max(mixer.src_num_samples, 0));
        const auto source_channels = mixer.src_num_channels;
        if (produced == 0 && count == FRAME_SAMPLES) direct = true;
        if (direct || count != 0) {
            if (!direct) mixer.copy_current_to_accumulation(source_channels, produced, std::min(count, FRAME_SAMPLES - produced));
            channels = source_channels;
            saved_rate = mixer.src_sample_rate;
            mixer.mix_time += static_cast<double>(static_cast<float>(count) / mixer.params_sample_rate);
        }
        produced += count;
        if (produced >= FRAME_SAMPLES) break;
    }
    if (!direct) {
        for (std::size_t c = 0; c < mixer.src_num_channels; ++c) {
            std::array<float, FRAME_SAMPLES> tmp{};
            std::copy_n(mixer.accumulation(c).data(), FRAME_SAMPLES, tmp.data());
            std::copy_n(tmp.data(), FRAME_SAMPLES, mixer.scratch(c).data());
        }
        mixer.swap();
    }
    mixer.src_num_samples = static_cast<std::int32_t>(FRAME_SAMPLES);
    return status;
}

// One voice of `Mixer::Execute` 0x82be6c90.
inline BufferStatus execute_voice(Voice& voice, Services& services) {
    auto& mixer = services.mixer;
    mixer.total_pitch = 1.f;
    BufferStatus status = BufferStatus::Available;
    std::size_t start = 0;
    if (voice.core.input_start_point != 255) {
        mixer.mix_time = mixer.params_system_time;
        status = process_input_plugins(voice, services);
        start = static_cast<std::size_t>(voice.core.input_start_point) + 1;
        if (status == BufferStatus::Available && voice.core.world && mixer.world_gain < 1.f) // the pause gate, on the voice's input signal
            for (std::size_t c = 0; c < mixer.src_num_channels; ++c)
                for (auto& sample : mixer.current(c)) sample *= mixer.world_gain;
    }
    mixer.mix_time = mixer.params_system_time;
    if (status == BufferStatus::Available) {
        const auto count = voice.plugins.size();
        for (std::size_t index = start; index < count; ++index) {
            const bool discontinuity = index > voice.core.discontinuity_plugin;
            status = voice.plugins[index]->process(voice.core, services, discontinuity);
            if (status == BufferStatus::Available) {
                if (index == 0) voice.core.decay_eaten_samples = 0.f;
            } else {
                status = handle_unavailable(voice.core, mixer, voice.plugins[index]->base.output_channels, static_cast<std::int32_t>(FRAME_SAMPLES));
                if (status == BufferStatus::Unavailable) break;
            }
        }
        if (status == BufferStatus::Available) voice.core.discontinuity_plugin = static_cast<std::uint8_t>(count);
    }
    return status;
}

} // namespace skate3::viewer::audio::rwac
