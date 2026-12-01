// `rw::audio::core::PacketPlayer` ('PPl0', `Process` 0x82bf7710): plays the sample packets its
// owner submits through a decoder of the `DecoderRegistry`. `rw::movie::AudioRenderer_Rwac` is
// its only user: 16-bit packets for `Pcm16LittleDec` ('P6L0', `DecodeEvent` 0x82c14780), whose
// samples become floats times 1/32767 (`0x38000100`).
//
// Events (`EventEvent` 0x82c012a0): 0 play (sample format, rate, channels), 1 stop and 2 submit go
// through the command buffer; 3 answers at once whether a packet is still in use. Attribute 0 is
// the time played, which `RwacTimerClient` (0x82c00918) sets before each mix: the samples decoded
// over the rate.
//
// C++ port of skate2-audio `rwac/plugins/packet_player.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt). The Rust-private items are in
// `rwac::packet_player_detail`.
#pragma once

#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace skate3::viewer::audio::rwac {

// `rw::audio::core::Packet`: `mNumSamples` samples per channel, interleaved.
struct Packet {
    // The owner's name for the packet, which event 3 asks about.
    std::uint32_t id{0};
    std::int32_t num_samples{0};
    // The Rust `Arc<[i16]>`.
    std::shared_ptr<const std::vector<std::int16_t>> data{};
};

namespace packet_player_detail {

// The feed descriptors (`mFeedDesc`) and the decoder's request slots, filled in step.
inline constexpr std::size_t FEED_SLOTS = 20;
// `StopHandler` (0x82bf75a0) arms a declick of this many samples.
inline constexpr std::uint8_t DECLICK_SAMPLES = 16;
// `Pcm16LittleDec::DecodeEvent`'s scale.
inline constexpr std::uint32_t PCM16_SCALE = 0x3800'0100;

// One feed descriptor: the packet, how much of it the decoder has produced, and its state
// (0 free, 1 with the decoder, 2 decoded and waiting for `FeedCleanup`).
struct Feed {
    std::optional<Packet> packet{};
    std::int32_t decoded{0};
    std::uint8_t state{0};
};

// Rust's `x as i64` from an f32: truncate, saturate out of range, NaN -> 0.
inline std::int64_t as_i64(float x) {
    if (std::isnan(x)) return 0;
    if (x >= 9223372036854775808.0f) return std::numeric_limits<std::int64_t>::max();
    if (x <= -9223372036854775808.0f) return std::numeric_limits<std::int64_t>::min();
    return static_cast<std::int64_t>(x);
}

} // namespace packet_player_detail

class PacketPlayer : public PlugIn {
    using Feed = packet_player_detail::Feed;
    static constexpr std::size_t FEED_SLOTS = packet_player_detail::FEED_SLOTS;

    // `mSubmittedPackets`: submitted and not yet fed.
    std::deque<Packet> submitted_;
    std::array<Feed, FEED_SLOTS> feed_{};
    // The next descriptor to feed and the one the decoder reads.
    std::size_t fill_slot_{0};
    std::size_t decode_slot_{0};
    // 0 idle, 1 play requested, 2 playing, 4 stopped.
    std::uint8_t state_{0};
    // The play request's rate and channels; the format reported to the mixer follows them.
    float request_rate_{0.f};
    std::uint8_t request_channels_{0};
    float current_rate_{48000.f};
    // A decoder exists (`StartPlaying` made one).
    bool decoder_{false};
    // The samples decoded since the play request.
    std::uint32_t samples_played_{0};
    // `PreProcess`'s request.
    std::uint16_t samples_requested_{0};
    // The last value of each channel and whether one was gathered, for the declick.
    std::vector<float> last_values_;
    bool dc_gathered_{false};
    std::uint8_t declick_samples_{0};

public:
    // `CreateInstance` 0x82c01198: idle at 48 kHz; its timer is added at once.
    PacketPlayer(std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::PACKET_PLAYER, input_channels, output_channels), last_values_(std::size_t{output_channels}, 0.f) {}

private:
    bool playing() const { return state_ != 0 && state_ != 4; }

public:
    // `PlayHandler` 0x82c00878: the request is kept; `RwacTimerClient` starts it.
    void play_handler(float rate, float channels) {
        decoder_ = false;
        request_rate_ = rate;
        state_ = 1;
        request_channels_ = static_cast<std::uint8_t>(packet_player_detail::as_i64(channels));
    }

    // `SubmitHandler` 0x82bf7648.
    void submit_handler(Packet packet) { submitted_.push_back(std::move(packet)); }

    // `StopHandler` 0x82bf75a0: the decoder released, the request cleared, every packet dropped
    // and a declick armed.
    void stop_handler() {
        decoder_ = false;
        request_rate_ = 0.f;
        request_channels_ = 0;
        state_ = 4;
        submitted_.clear();
        feed_ = {};
        fill_slot_ = 0;
        decode_slot_ = 0;
        declick_samples_ = packet_player_detail::DECLICK_SAMPLES;
    }

    // Event 3: a packet still submitted, or fed and not yet decoded, is in use.
    [[nodiscard]] bool packet_in_use(std::uint32_t id) const {
        return std::any_of(submitted_.begin(), submitted_.end(), [&](const Packet& p) { return p.id == id; }) ||
               std::any_of(feed_.begin(), feed_.end(), [&](const Feed& f) { return f.packet && f.packet->id == id && f.state != 2; });
    }

private:
    // `FeedCleanup` 0x82bf7690: decoded descriptors are freed.
    void feed_cleanup() {
        for (auto& feed : feed_) {
            if (feed.state == 2) {
                feed.state = 0;
                feed.packet = std::nullopt;
            }
        }
    }

    // `StartPlaying` 0x82bfe9b8: the decoder, then the first packets with a reset.
    bool start_playing() {
        decoder_ = true;
        submit_next_packet();
        return true;
    }

    // `SubmitNextPacket` 0x82bfe860: submitted packets into free descriptors, in order.
    bool submit_next_packet() {
        bool submitted = false;
        while (!submitted_.empty()) {
            if (feed_[fill_slot_].state != 0) break;
            const std::size_t slot = fill_slot_;
            fill_slot_ = (fill_slot_ + 1) % FEED_SLOTS;
            Packet packet = std::move(submitted_.front());
            submitted_.pop_front();
            feed_[slot] = Feed{std::move(packet), 0, 1};
            submitted = true;
        }
        return submitted;
    }

    // `Decoder::GetSamplesRemaining` of a descriptor's request.
    std::int32_t remaining(std::size_t slot) const {
        return feed_[slot].packet ? feed_[slot].packet->num_samples - feed_[slot].decoded : 0;
    }

    // `Declick` 0x82bedb18: each channel's last value ramps to zero.
    BufferStatus declick(Mixer& mixer) {
        const std::uint8_t requested =
            samples_requested_ <= 0xFF ? static_cast<std::uint8_t>(samples_requested_) : std::uint8_t{0xFF};
        const std::uint8_t count = std::min(declick_samples_, requested);
        const float scale = 1.0f / static_cast<float>(declick_samples_);
        for (std::size_t channel = 0; channel < std::size_t{base.output_channels}; ++channel) {
            float value = channel < last_values_.size() ? last_values_[channel] : 0.f;
            const float step = value * scale;
            const auto out = mixer.scratch(channel);
            for (std::size_t i = 0; i < std::min<std::size_t>(count, out.size()); ++i) {
                value -= step;
                out[i] = value;
            }
            if (channel < last_values_.size()) last_values_[channel] = value;
        }
        declick_samples_ = static_cast<std::uint8_t>(declick_samples_ - count);
        mixer.swap();
        mixer.src_num_channels = base.output_channels;
        mixer.src_sample_rate = current_rate_;
        mixer.src_num_samples = std::int32_t{count};
        if (declick_samples_ == 0) dc_gathered_ = false;
        return BufferStatus::Available;
    }

public:
    // `PreProcess` 0x82bedca0.
    std::int32_t pre_process(Mixer& /*mixer*/, bool /*discontinuity*/, std::int32_t requested) override {
        samples_requested_ = static_cast<std::uint16_t>(requested);
        return 0;
    }

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        Mixer& mixer = services.mixer;
        if (declick_samples_ != 0 && dc_gathered_) return declick(mixer);
        std::int32_t produced = 0;
        if (playing()) {
            if (request_rate_ != current_rate_ || request_channels_ != base.output_channels) {
                mixer.src_num_samples = 0;
                mixer.src_num_channels = request_channels_;
                mixer.src_sample_rate = request_rate_;
                base.output_channels = request_channels_;
                last_values_.resize(std::size_t{request_channels_}, 0.f);
                current_rate_ = request_rate_;
                return BufferStatus::Available;
            }
            if (feed_[decode_slot_].state == 0) {
                while (decode_slot_ != fill_slot_) {
                    decode_slot_ = (decode_slot_ + 1) % FEED_SLOTS;
                    if (feed_[decode_slot_].state != 0) break;
                }
            }
            if (feed_[decode_slot_].state == 1) {
                const std::size_t slot = decode_slot_;
                const std::int32_t left_before = remaining(slot);
                const std::int32_t count = std::max(std::min(std::int32_t{samples_requested_}, left_before), 0);
                const auto channels = std::size_t{base.output_channels};
                if (feed_[slot].packet) {
                    const Packet& packet = *feed_[slot].packet;
                    const float scale = std::bit_cast<float>(packet_player_detail::PCM16_SCALE);
                    const std::size_t start = feed_[slot].decoded >= 0 ? static_cast<std::size_t>(feed_[slot].decoded) : 0;
                    for (std::size_t channel = 0; channel < channels; ++channel) {
                        const auto out = mixer.scratch(channel);
                        for (std::size_t i = 0; i < std::min<std::size_t>(static_cast<std::size_t>(count), out.size()); ++i) {
                            const std::size_t at = (start + i) * channels + channel;
                            const std::int16_t value = packet.data && at < packet.data->size() ? (*packet.data)[at] : std::int16_t{0};
                            out[i] = static_cast<float>(value) * scale;
                        }
                    }
                }
                produced = count;
                mixer.swap();
                mixer.src_num_samples = produced;
                samples_played_ = samples_played_ + static_cast<std::uint32_t>(produced);
                feed_[slot].decoded += produced;
                std::int32_t left = left_before - produced;
                while (left == 0 && feed_[decode_slot_].state == 1) {
                    feed_[decode_slot_].state = 2;
                    decode_slot_ = (decode_slot_ + 1) % FEED_SLOTS;
                    if (decoder_ && feed_[decode_slot_].state == 1) left = remaining(decode_slot_);
                }
            }
        }
        mixer.src_num_channels = base.output_channels;
        mixer.src_sample_rate = current_rate_;
        if (produced != 0) {
            const auto channels = std::size_t{std::min(mixer.src_num_channels, request_channels_)};
            for (std::size_t channel = 0; channel < channels; ++channel)
                last_values_[channel] = mixer.current(channel)[static_cast<std::size_t>(produced) - 1];
            dc_gathered_ = true;
            return BufferStatus::Available;
        }
        if (samples_requested_ != 0) return BufferStatus::Unavailable;
        mixer.src_num_samples = 0;
        return BufferStatus::Available;
    }

    // `RwacTimerClient` 0x82c00918.
    void timer(VoiceCore& voice, Services& /*services*/) override {
        if (voice.state == VoiceState::Expelled) return;
        feed_cleanup();
        if (!playing()) {
            base.attributes[0] = 0.0;
            return;
        }
        base.attributes[0] = static_cast<double>(static_cast<std::int32_t>(samples_played_)) / static_cast<double>(request_rate_);
        for (;;) {
            if (!playing() || feed_[fill_slot_].state != 0) break;
            if (state_ == 1) {
                if (!start_playing()) return;
                state_ = 2;
            }
            if (state_ == 2 && feed_[fill_slot_].state == 0 && !submit_next_packet()) break;
        }
    }
};

} // namespace skate3::viewer::audio::rwac
