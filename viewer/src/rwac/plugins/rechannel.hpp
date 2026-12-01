// `rw::audio::core::Rechannel` (`Process` 0x82bf05d0, pre-process `MapChannels::PreProcess` 0x82bed798): an
// input plug-in that maps the source channels to its output channels through `ReChannelGainWrite` at
// unity gain.
// C++ port of skate2-audio `rwac/plugins/rechannel.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace skate3::viewer::audio::rwac {

class Rechannel : public PlugIn {
public:
    Rechannel(std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::RECHANNEL, input_channels, output_channels) {}

    // `MapChannels::PreProcess`: the samples asked for.
    std::int32_t pre_process(Mixer& /*mixer*/, bool /*discontinuity*/, std::int32_t requested) override {
        return requested;
    }

    // `Process`: the source's channel count becomes the input count while no samples came; another count
    // than the output's is rewritten into the scratch buffer (at most six source channels), which becomes
    // current.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        Mixer& mixer = services.mixer;
        const std::uint8_t src_channels = mixer.src_num_channels;
        const std::size_t samples =
            std::min<std::size_t>(mixer.src_num_samples < 0 ? 0 : static_cast<std::size_t>(mixer.src_num_samples), FRAME_SAMPLES);
        if (samples == 0) {
            base.input_channels = src_channels;
        }
        if (src_channels != base.output_channels) {
            if (samples != 0) {
                const std::size_t src_count = std::min<std::size_t>(std::min<std::size_t>(src_channels, 6), BUFFER_CHANNELS);
                std::vector<std::span<const float>> src;
                src.reserve(src_count);
                for (std::size_t c = 0; c < src_count; ++c) src.push_back(mixer.current(c).first(samples));
                const std::size_t dst_count = std::min<std::size_t>(base.output_channels, BUFFER_CHANNELS);
                std::vector<std::span<float>> dst;
                dst.reserve(dst_count);
                for (std::size_t c = 0; c < dst_count; ++c) dst.push_back(mixer.scratch(c).first(samples));
                kernels::rechannel_gain_write(dst, src, 1.f);
            }
            mixer.swap();
            mixer.src_num_channels = base.output_channels;
        }
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
