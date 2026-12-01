// `rw::audio::core::Route` (`Process` 0x82bf1750): mixes some channels of the voice into chosen SubMix
// channels at unity gain (the Splicer's LFE-only samples use it).
// C++ port of skate2-audio `rwac/plugins/route.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"
#include "sub_mix.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace skate3::viewer::audio::rwac {

class Route : public PlugIn {
    std::optional<std::size_t> target;
    std::size_t src_channel{0};
    std::size_t dst_channel{0};
    std::size_t num_channels{0};
    // `mDeClickValue[6]`, indexed by SubMix channel.
    std::array<float, 6> declick_value{};

    void disconnect(Services& services) {
        if (target.has_value()) {
            const std::size_t slot = *target;
            target.reset();
            services.submixes.add_declick(slot, declick_value);
        }
        declick_value = {};
    }

public:
    Route(std::uint8_t input_channels, std::uint8_t output_channels) : PlugIn(descs::ROUTE, input_channels, output_channels) {}

    // `Route::ConnectByPointerHandler` 0x82bf9e90: disconnects, then connects `(src, dst, count)` (floats
    // rounded half away from zero).
    void connect(std::optional<std::size_t> slot, float src, float dst, float count, Services& services) {
        disconnect(services);
        if (slot.has_value()) {
            target = *slot;
            src_channel = static_cast<std::size_t>(std::max(round_half_away(src), 0));
            dst_channel = static_cast<std::size_t>(std::max(round_half_away(dst), 0));
            num_channels = static_cast<std::size_t>(std::max(round_half_away(count), 0));
        }
    }

    // Unlinked by a released SubMix (`SubMix::ReleaseEvent` 0x82bfc2d8): unconnected, no declick.
    void unlink(std::span<const std::size_t> slots) {
        if (target.has_value() && std::find(slots.begin(), slots.end(), *target) != slots.end()) {
            target.reset();
        }
    }

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        if (target.has_value()) {
            const std::size_t slot = *target;
            for (std::size_t i = 0; i < num_channels; ++i) {
                std::array<float, FRAME_SAMPLES> src{};
                std::copy_n(services.mixer.current(src_channel + i).data(), FRAME_SAMPLES, src.data());
                if (SubMixBuffer* buffer = services.submixes.get_mut(slot)) {
                    if (dst_channel + i < static_cast<std::size_t>(buffer->channels)) {
                        kernels::mix_with_gain(buffer->channel_mut(dst_channel + i), src, 1.f);
                    }
                }
                if (dst_channel + i < 6) {
                    declick_value[dst_channel + i] = src[FRAME_SAMPLES - 1];
                }
            }
        }
        return BufferStatus::Available;
    }

    void release(VoiceCore& /*voice*/, Services& services) override {
        disconnect(services);
    }
};

} // namespace skate3::viewer::audio::rwac
