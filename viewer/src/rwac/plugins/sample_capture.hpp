// `rw::audio::core::SampleCapture` (`Process` 0x82bfa338): records the signal only while a capture is
// running (a debug feature the game never starts); otherwise passes it on.
// C++ port of skate2-audio `rwac/plugins/sample_capture.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <cstdint>

namespace skate3::viewer::audio::rwac {

class SampleCapture : public PlugIn {
public:
    SampleCapture(std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::SAMPLE_CAPTURE, input_channels, output_channels) {}

    BufferStatus process(VoiceCore& /*voice*/, Services& /*services*/, bool /*discontinuity*/) override {
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
