// `rw::audio::core::DistortionClip` (`Process` 0x82bebd88): hard clipping at the level attribute, bypassed
// from 100 up.
// C++ port of skate2-audio `rwac/plugins/distortion_clip.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <cstddef>
#include <cstdint>

namespace skate3::viewer::audio::rwac {

class DistortionClip : public PlugIn {
public:
    // `CreateInstance` 0x82bf5d00.
    DistortionClip(std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::DISTORTION_CLIP, input_channels, output_channels) {}

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        const float level = base.attr(0);
        if (!(level < 100.f)) {
            return BufferStatus::Available;
        }
        const float floor = level * -1.f;
        for (std::size_t channel = 0; channel < base.output_channels; ++channel) {
            const auto current = services.mixer.current(channel);
            const auto scratch = services.mixer.scratch(channel);
            for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) {
                const float sample = current[i];
                scratch[i] = sample > level ? level : sample < floor ? floor : sample;
            }
        }
        services.mixer.swap();
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
