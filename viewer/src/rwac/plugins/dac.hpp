// `rw::audio::core::Dac` (`Process` 0x82bebc70 -> `XenonDownMix` 0x82bebb98): the end of the mastering
// voice. Writes the frame in WAVE channel order, ramps the first 128 samples after a start and clips to
// [-1, 1].
// C++ port of skate2-audio `rwac/plugins/dac.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace skate3::viewer::audio::rwac {

// The module-private helpers of dac.rs.
namespace plugins::dac {

// `Dac::RampOutput` 0x82beb5e8 (ramp up): frame `i` scaled by `i * (1 / n)`.
inline void ramp_up(std::span<float> data, std::size_t frames) {
    const float reciprocal = 1.f / static_cast<float>(frames);
    const std::size_t count = std::min(data.size() / MASTER_CHANNELS, frames);
    for (std::size_t i = 0; i < count; ++i) {
        const float scale = static_cast<float>(i) * reciprocal;
        for (std::size_t c = 0; c < MASTER_CHANNELS; ++c) {
            data[i * MASTER_CHANNELS + c] *= scale;
        }
    }
}

} // namespace plugins::dac

class Dac : public PlugIn {
public:
    Dac(std::uint8_t input_channels, std::uint8_t output_channels) : PlugIn(descs::DAC, input_channels, output_channels) {}

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        std::array<std::array<float, FRAME_SAMPLES>, MASTER_CHANNELS> channels{};
        for (std::size_t c = 0; c < MASTER_CHANNELS; ++c) {
            std::copy_n(services.mixer.current(c).data(), FRAME_SAMPLES, channels[c].data());
        }
        std::array<std::span<const float>, MASTER_CHANNELS> refs{};
        for (std::size_t c = 0; c < MASTER_CHANNELS; ++c) refs[c] = channels[c];
        kernels::reorder_to_wave(services.dac_out.first(FRAME_SAMPLES * MASTER_CHANNELS), refs);
        if (services.dac_start_requested) {
            plugins::dac::ramp_up(services.dac_out, 128);
            services.dac_start_requested = false;
        }
        kernels::clip_floats(services.dac_out, -1.f, 1.f);
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
