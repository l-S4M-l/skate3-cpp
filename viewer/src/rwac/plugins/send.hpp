// `rw::audio::core::Send`: mixes the voice's signal into a SubMix with a gain that ramps when it changes
// (`Process` 0x82bf1910); the signal itself passes on unchanged.
// C++ port of skate2-audio `rwac/plugins/send.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../../audio_capture.hpp"
#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "sub_mix.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// HOST diagnostics: SKATE3_ENGINE_MUTE=<voice name> silences that voice's Sends (A/B level measurements of one sound
// object in a capture). Never destroyed: read on the engine worker, which may outlive the statics at exit.
inline const std::string& engine_mute_voice() {
    static const std::string* const name = [] {
        char* v = nullptr;
        std::size_t n = 0;
        auto* s = new std::string();
        if (_dupenv_s(&v, &n, "SKATE3_ENGINE_MUTE") == 0 && v) *s = v;
        std::free(v);
        return s;
    }();
    return *name;
}

class Send : public PlugIn {
    // `mSubMixConnector`: the SubMix slot and its channel count.
    std::optional<std::pair<std::size_t, std::uint8_t>> target;
    // The gain of the previous frame (initially 1.0).
    float previous_gain{1.f};
    // Set while unconnected so the next connected frame starts without a ramp.
    bool reset_ramp{false};
    // `mDeClickValue[6]`: last sample of each input channel times the gain.
    std::array<float, 6> declick_value{};

public:
    // `Send::CreateInstance` 0x82bfaa10.
    Send(std::uint8_t input_channels, std::uint8_t output_channels) : PlugIn(descs::SEND, input_channels, output_channels) {}

    // `Send::DisconnectImmediate` 0x82bfaaa0: hands the last values, folded to the SubMix's channels, to
    // the SubMix's declick.
    void disconnect(Services& services) {
        if (target.has_value()) {
            const auto [slot, channels] = *target;
            target.reset();
            const std::size_t inputs = std::min<std::size_t>(base.input_channels, 6);
            std::array<std::array<float, 1>, 6> src_values{};
            std::array<std::span<const float>, 6> src{};
            for (std::size_t c = 0; c < inputs; ++c) {
                src_values[c][0] = declick_value[c];
                src[c] = src_values[c];
            }
            std::array<std::array<float, 1>, 6> dst_values{};
            {
                const std::size_t outputs = std::min<std::size_t>(channels, 6);
                std::array<std::span<float>, 6> dst{};
                for (std::size_t c = 0; c < outputs; ++c) dst[c] = dst_values[c];
                kernels::rechannel_gain_write(std::span<const std::span<float>>(dst.data(), outputs),
                                              std::span<const std::span<const float>>(src.data(), inputs), 1.f);
            }
            std::array<float, 6> folded{};
            for (std::size_t c = 0; c < folded.size(); ++c) {
                folded[c] = dst_values[c][0];
            }
            services.submixes.add_declick(slot, folded);
            declick_value = {};
        }
    }

    // `Send::ConnectByPointerHandler` 0x82bfabe0.
    void connect(std::optional<std::size_t> slot, Services& services) {
        disconnect(services);
        if (slot.has_value()) {
            const std::uint8_t channels = services.submixes.channels(*slot);
            target = std::pair<std::size_t, std::uint8_t>{*slot, channels};
        }
    }

    // `mSubMixConnector.mpSubMix` set.
    [[nodiscard]] bool is_connected() const {
        return target.has_value();
    }

    // Unlinked by a released SubMix (`SubMix::ReleaseEvent` 0x82bfc2d8): unconnected, no declick.
    void unlink(std::span<const std::size_t> slots) {
        if (target.has_value() && std::find(slots.begin(), slots.end(), target->first) != slots.end()) {
            target.reset();
        }
    }

    BufferStatus process(VoiceCore& voice, Services& services, bool discontinuity) override {
        const float gain = !engine_mute_voice().empty() && engine_mute_voice() == voice.name ? 0.f : base.attr(0);
        if (discontinuity || reset_ramp) {
            previous_gain = gain;
            reset_ramp = false;
        }
        if (target.has_value() && target->second != 0) {
            const auto [slot, channels] = *target;
            const std::size_t inputs = base.input_channels;
            std::vector<float> source(inputs * FRAME_SAMPLES, 0.f);
            for (std::size_t c = 0; c < inputs; ++c) {
                std::copy_n(services.mixer.current(c).data(), FRAME_SAMPLES, source.data() + c * FRAME_SAMPLES);
            }
            if (SubMixBuffer* buffer = services.submixes.get_mut(slot)) {
                std::vector<std::span<const float>> src;
                src.reserve(inputs);
                for (std::size_t c = 0; c < inputs; ++c) src.emplace_back(source.data() + c * FRAME_SAMPLES, FRAME_SAMPLES);
                const std::size_t outputs = std::min<std::size_t>(channels, buffer->data.size() / FRAME_SAMPLES);
                std::vector<std::span<float>> dst;
                dst.reserve(outputs);
                for (std::size_t c = 0; c < outputs; ++c) dst.push_back(buffer->channel_mut(c));
                if (gain == previous_gain) {
                    kernels::rechannel_gain_mix(dst, src, gain);
                } else {
                    kernels::rechannel_gain_mix_ramp(dst, src, gain, previous_gain);
                }
            }
            if (AudioCapture::get().stems_enabled() && gain != 0.f) {
                // HOST diagnostics: this voice's contribution to the sub mix as a capture track.
                std::array<float, FRAME_SAMPLES> mono{};
                const float w = gain * (inputs > 1 ? 0.5f : 1.f);
                for (std::size_t c = 0; c < inputs; ++c)
                    for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) mono[i] += source[c * FRAME_SAMPLES + i] * w;
                AudioCapture::get().engine_stem(std::string("eng:") + voice.name + ">" + std::to_string(slot),
                                                static_cast<std::size_t>(services.system_time * 48000.0 + 0.5), mono.data(),
                                                FRAME_SAMPLES);
            }
            previous_gain = gain;
            for (std::size_t c = 0; c < std::min<std::size_t>(inputs, 6); ++c) {
                declick_value[c] = source[c * FRAME_SAMPLES + FRAME_SAMPLES - 1] * gain;
            }
        } else {
            reset_ramp = true;
        }
        return BufferStatus::Available;
    }

    void release(VoiceCore& /*voice*/, Services& services) override {
        disconnect(services);
    }
};

} // namespace skate3::viewer::audio::rwac
