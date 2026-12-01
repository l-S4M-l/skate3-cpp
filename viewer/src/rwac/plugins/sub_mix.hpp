// `rw::audio::core::SubMix`: the bus Send and Route plug-ins of earlier voices mix into; the first plug-in
// of a bus voice outputs it (`Process` 0x82bf2ad0).
// C++ port of skate2-audio `rwac/plugins/sub_mix.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained
// in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// `mpSubMixBuffer` plus the declick totals of one SubMix.
struct SubMixBuffer {
    std::string name;
    std::uint8_t channels{};
    std::vector<float> data;
    // `mDeClickValueTotal[6]`.
    std::array<float, 6> declick_total{};
    // `mDeClickRequired`.
    bool declick_required{false};

    std::span<float> channel_mut(std::size_t channel) {
        return std::span<float>(data).subspan(channel * FRAME_SAMPLES, FRAME_SAMPLES);
    }
};

class SubMix;

// The SubMix buffers of all live SubMix plug-ins, newest first in `order` (`sSubMixList`).
class SubMixArena {
    std::vector<std::optional<SubMixBuffer>> slots;
    std::vector<std::size_t> order;

    friend class SubMix;

    std::size_t allocate(std::string name, std::uint8_t channels) {
        SubMixBuffer buffer{
            std::move(name),
            channels,
            std::vector<float>(static_cast<std::size_t>(channels) * FRAME_SAMPLES, 0.f),
            {},
            false,
        };
        std::size_t slot = 0;
        const auto free_slot = std::find_if(slots.begin(), slots.end(), [](const auto& s) { return !s.has_value(); });
        if (free_slot != slots.end()) {
            slot = static_cast<std::size_t>(free_slot - slots.begin());
            slots[slot] = std::move(buffer);
        } else {
            slots.push_back(std::move(buffer));
            slot = slots.size() - 1;
        }
        order.insert(order.begin(), slot);
        return slot;
    }

    void free(std::size_t slot) {
        slots[slot] = std::nullopt;
        std::erase(order, slot);
    }

public:
    SubMixBuffer* get_mut(std::size_t slot) {
        if (slot >= slots.size() || !slots[slot].has_value()) return nullptr;
        return &*slots[slot];
    }

    std::uint8_t channels(std::size_t slot) const {
        if (slot >= slots.size() || !slots[slot].has_value()) return 0;
        return slots[slot]->channels;
    }

    // `Send::ConnectByNameHandler`: the newest SubMix with this name.
    std::optional<std::size_t> find(std::string_view name) const {
        for (const std::size_t slot : order) {
            if (slots[slot].has_value() && slots[slot]->name == name) return slot;
        }
        return std::nullopt;
    }

    // `SubMixConnector::Disconnect` 0x82bf2a10 with declick values: adds them to the totals.
    void add_declick(std::size_t slot, const std::array<float, 6>& values) {
        if (SubMixBuffer* buffer = get_mut(slot)) {
            buffer->declick_required = true;
            const std::size_t channels_ = std::min<std::size_t>(buffer->channels, 6);
            for (std::size_t c = 0; c < channels_; ++c) {
                buffer->declick_total[c] += values[c];
            }
        }
    }
};

class SubMix : public PlugIn {
public:
    std::size_t slot;

    // `SubMix::CreateInstance` 0x82bfc1e0; the buffer is registered by name at once (the native
    // `CreateInstanceHandler` command runs before any command that could look it up).
    SubMix(SubMixArena& arena, std::string name, std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::SUB_MIX, input_channels, output_channels), slot(arena.allocate(std::move(name), output_channels)) {}

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        const std::size_t channels = base.output_channels;
        SubMixBuffer* buffer = services.submixes.get_mut(slot);
        if (buffer == nullptr) {
            return BufferStatus::Available;
        }
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const std::size_t source = channel * FRAME_SAMPLES;
            std::copy_n(buffer->data.data() + source, FRAME_SAMPLES, services.mixer.scratch(channel).data());
        }
        if (buffer->declick_required) {
            std::array<float, 6> totals = buffer->declick_total;
            {
                const std::size_t view_count = std::min(channels, BUFFER_CHANNELS);
                std::vector<std::span<float>> views;
                views.reserve(view_count);
                for (std::size_t channel = 0; channel < view_count; ++channel) {
                    views.push_back(services.mixer.scratch(channel));
                }
                kernels::declick(views, std::span<float>(totals).first(std::min<std::size_t>(channels, 6)));
            }
            buffer->declick_total = totals;
            buffer->declick_required = false;
        }
        std::fill(buffer->data.begin(), buffer->data.end(), 0.f);
        services.mixer.swap();
        return BufferStatus::Available;
    }

    void release(VoiceCore& /*voice*/, Services& services) override {
        services.submixes.free(slot);
    }
};

} // namespace skate3::viewer::audio::rwac
