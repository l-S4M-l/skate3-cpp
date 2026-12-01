// `rw::audio::core::DelayLine` (`Init` 0x82be4108, `Resize` 0x82be41e0, `Reset` 0x82bdd978,
// `SetDelay` 0x82bdd790, `ApplyFilter` 0x82be7f68): the per-channel history `Delay` and
// `ReverbModel1` filter through.
//
// `ApplyFilter` marshals each channel's taps into a local buffer whose tap region runs straight
// into the samples the filter writes back, so a tap shorter than the frame reads this frame's
// own output (`LoadTaps` 0x82be45b8, `UnmarshalDelayData` 0x82be4828), and zeroes what lies
// behind the samples written since `Reset` (`IncrementalClean` 0x82bdd7d8). `Location::tap`
// reads the history in place with the same values. The pad (+0x18) is always 0.
// C++ port of skate2-audio `rwac/delay_line.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "mixer.hpp"
#include "rwac_base.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// The samples a changed delay cross-fades over (`ApplyFilter`'s 128-entry ramp).
inline constexpr std::size_t CROSS_FADE = 128;

class DelayLine;

// One channel's history and this frame's write buffer while a filter runs.
class Location {
    friend class DelayLine;

    std::span<const float> history;
    std::size_t position;
    std::int32_t cleaned;

    Location(std::span<const float> history_samples, std::size_t write_position, std::int32_t cleaned_samples,
             std::array<float, FRAME_SAMPLES>& write_buffer)
        : history(history_samples), position(write_position), cleaned(cleaned_samples), write(write_buffer) {}

public:
    std::array<float, FRAME_SAMPLES>& write;

    // The sample `delay` behind write index `index`: the write buffer from the write position on, 0
    // behind the samples written since `Reset`.
    [[nodiscard]] float tap(std::size_t index, std::int32_t delay) const {
        const std::int32_t behind = delay - static_cast<std::int32_t>(index);
        if (behind <= 0) {
            return write[static_cast<std::size_t>(-behind)];
        } else if (behind > cleaned) {
            return 0.f;
        } else {
            const std::size_t len = history.size();
            return history[(position + len - static_cast<std::size_t>(behind)) % len];
        }
    }

    // A store through the tap pointer: only the write-buffer part outlives the filter call.
    void set_tap(std::size_t index, std::int32_t delay, float value) {
        const std::int32_t behind = delay - static_cast<std::int32_t>(index);
        if (behind <= 0) write[static_cast<std::size_t>(-behind)] = value;
    }
};

// One filter call of `ApplyFilter`: samples `start..start + count` at `delay`, the first
// `CROSS_FADE` after `SetDelay` also reading the replaced delay.
struct Chunk {
    std::size_t start;
    std::size_t count;
    std::int32_t delay;
    std::optional<std::int32_t> fade;
};

// The Rust fields keep their names with a trailing underscore: `delay` and `max_delay` are also
// accessor methods, which C++ cannot overload with a data member.
class DelayLine {
    // +0x00: `channels * len` samples, empty until `Init`.
    std::vector<float> buffer_;
    // +0x0C.
    std::int32_t max_delay_{};
    // +0x10: samples the filter reads per output sample.
    std::int32_t max_read_{};
    // +0x14.
    std::int32_t len_{};
    // +0x20: delays the history can serve.
    std::int32_t valid_{};
    // +0x24: samples written since `Reset`.
    std::int32_t cleaned_{};
    // +0x28.
    std::int32_t delay_{};
    // +0x2C: the delay `SetDelay` replaced.
    std::int32_t old_delay_{};
    // +0x30.
    std::int32_t channels_{};
    // +0x34.
    std::int32_t position_{};
    // +0x38.
    bool cross_fade_{};

public:
    // `Init`: at least `max_read + 255` samples of delay, the length rounded up to 32 plus the read
    // margin.
    void init(std::int32_t channels, std::int32_t max_delay, std::int32_t max_read) {
        max_delay = std::max(max_delay, max_read + 0xFF);
        const std::int32_t len = ((max_delay + 0x20) & ~0x1F) + ((max_read + 0x1E) & ~0x1F);
        buffer_.assign(static_cast<std::size_t>(len * channels), 0.f);
        max_delay_ = max_delay;
        max_read_ = max_read;
        position_ = 0;
        channels_ = channels;
        len_ = len;
        valid_ = len;
    }

    // `Resize`: a longer line keeps the samples written since `Reset`, ending where the next write
    // goes (`len` rounds up without the read margin).
    void resize(std::int32_t max_delay) {
        if (buffer_.empty()) {
            init(channels_, max_delay, max_read_);
            return;
        }
        const std::int32_t len = (max_delay + 0x20) & ~0x1F;
        if (len_ < len) {
            const auto old_len = static_cast<std::size_t>(len_);
            const auto new_len = static_cast<std::size_t>(len);
            const auto kept = static_cast<std::size_t>(cleaned_);
            std::vector<float> buffer(new_len * static_cast<std::size_t>(channels_), 0.f);
            for (std::size_t channel = 0; channel < static_cast<std::size_t>(channels_); ++channel) {
                const float* old = buffer_.data() + channel * old_len;
                float* fresh = buffer.data() + channel * new_len;
                for (std::size_t i = 0; i < kept; ++i)
                    fresh[new_len - kept + i] = old[(static_cast<std::size_t>(position_) + old_len - kept + i) % old_len];
            }
            buffer_ = std::move(buffer);
            len_ = len;
            position_ = 0;
        }
        max_delay_ = max_delay;
    }

    // `ResizeNeeded` 0x82be48d8.
    [[nodiscard]] bool resize_needed(std::int32_t max_delay) const { return len_ < ((max_delay + 0x20) & ~0x1F); }

    // `Reset`: the history counts as silent again.
    void reset(std::int32_t delay) {
        cleaned_ = 0;
        delay_ = delay;
        cross_fade_ = false;
        valid_ = len_;
        position_ = 0;
    }

    // `SetDelay`: a change cross-fades from the old delay in the next frame.
    void set_delay(std::int32_t delay) {
        if (delay != delay_) {
            old_delay_ = delay_;
            delay_ = delay;
            cross_fade_ = true;
        }
    }

    // `GetValidDelaySamples` 0x82bdd7c0.
    [[nodiscard]] std::int32_t valid_delay_samples() const { return std::min(valid_, max_delay_); }

    [[nodiscard]] std::int32_t delay() const { return delay_; }

    [[nodiscard]] std::int32_t max_delay() const { return max_delay_; }

    // `ApplyFilter` over one 256-sample frame from the mixer's current buffer into its scratch
    // buffer (channel by channel), then the write buffer goes into the history. `filter` is called
    // as filter(Location&, std::span<const float> input, std::span<float> output, Chunk).
    template <class Filter>
    void apply_filter(Mixer& mixer, Filter&& filter) {
        const auto len = static_cast<std::size_t>(len_);
        for (std::size_t channel = 0; channel < static_cast<std::size_t>(channels_); ++channel) {
            std::array<float, FRAME_SAMPLES> write{};
            {
                const std::span<const float> history{buffer_.data() + channel * len, len};
                Location location{history, static_cast<std::size_t>(position_), cleaned_, write};
                const std::span<const float> input = mixer.current(channel);
                const std::span<float> output = mixer.scratch(channel);
                std::size_t start = 0;
                if (cross_fade_) {
                    start = std::min(CROSS_FADE, FRAME_SAMPLES);
                    filter(location, input, output, Chunk{0, start, delay_, old_delay_});
                }
                if (start < FRAME_SAMPLES) filter(location, input, output, Chunk{start, FRAME_SAMPLES - start, delay_, std::nullopt});
            }
            float* history = buffer_.data() + channel * len;
            for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) history[(static_cast<std::size_t>(position_) + i) % len] = write[i];
        }
        const auto frame = static_cast<std::int32_t>(FRAME_SAMPLES);
        position_ = (position_ + frame) % len_;
        cleaned_ = std::min(cleaned_ + frame, len_);
        valid_ = std::min(valid_ + frame, len_);
        cross_fade_ = false;
    }
};

} // namespace skate3::viewer::audio::rwac
