// `rw::audio::core::Gain` (`Process` 0x82bec150): gain ramped over 64 samples on change.
// C++ port of skate2-audio `rwac/plugins/gain.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <cstddef>
#include <cstdint>

namespace skate3::viewer::audio::rwac {

class Gain : public PlugIn {
    float previous_gain;

public:
    // `Gain::CreateInstance` 0x82bf60d0: the previous gain starts at the attribute.
    Gain(std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::GAIN, input_channels, output_channels), previous_gain(base.attr(0)) {}

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool discontinuity) override {
        const float gain = base.attr(0);
        if (discontinuity) {
            previous_gain = gain;
        }
        const float inc = (gain - previous_gain) * 0.015625f;
        for (std::size_t channel = 0; channel < base.output_channels; ++channel) {
            kernels::copy_with_gain_ramp(services.mixer.scratch(channel), services.mixer.current(channel), previous_gain, inc);
        }
        services.mixer.swap();
        previous_gain = gain;
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
