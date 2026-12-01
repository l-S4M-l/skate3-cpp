// `rw::audio::core::Decoder` (feed slots) and `EaXmaDec`, the EA-XMA codec ('EXm0').
//
// On the 360 each stereo pair of channels owns an XMA hardware context. `Service` copies
// 2048-byte packets into the context's two input buffers, the hardware decodes them into a
// 6144-byte ring of 16-bit samples, and `DecodeEvent` reads the ring. Here the hardware is an
// `xma::XmaStream` that runs whenever the code looks at it, as if it were infinitely
// fast: it fills the ring as far as input and ring space allow, in whole 128-sample subframes.
//
// The hardware writes each sample 192 samples earlier than the WMA Pro decoder does: with the
// game's 384-sample skip, every bank sample's audio starts at the window's first sample and
// ends at its last only on the hardware's timing. A fresh context therefore drops the
// decoder's first 192 samples, and once a stream's data is exhausted the decoder's final
// overlap is drained for the samples the hardware had already written.
//
// C++ port of skate2-audio `rwac/decoder.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The Rust-private items are in `rwac::decoder_detail`.
#pragma once

#include "seek.hpp"
#include "xma/xma.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// Shared bytes plus an offset: the `void*` into a bank or stream the native code passes around
// (`bytes` is the Rust `Arc<[u8]>`).
struct DataRef {
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    std::size_t offset{0};

    DataRef at(std::size_t more) const { return DataRef{bytes, offset + more}; }

    std::span<const std::uint8_t> slice() const {
        if (!bytes || offset > bytes->size()) return {};
        return std::span<const std::uint8_t>(*bytes).subspan(offset);
    }

    std::uint32_t u32_be(std::size_t at) const {
        const auto s = slice();
        if (at > s.size() || s.size() - at < 4) return 0;
        return (std::uint32_t{s[at]} << 24) | (std::uint32_t{s[at + 1]} << 16) | (std::uint32_t{s[at + 2]} << 8) |
               std::uint32_t{s[at + 3]};
    }
};

// `EaXmaDec::mNumContexts`: the XMA hardware contexts shared by every decoder.
inline constexpr std::uint32_t XMA_CONTEXTS = 256;

class Decoder;

// `mXmaContextFreeList`.
class XmaContextPool {
    friend class Decoder;
    std::uint32_t free_{XMA_CONTEXTS};

public:
    XmaContextPool() = default;
};

namespace decoder_detail {

using xma::PACKET_BYTES;

// Output ring of a context: `XMAInitializeContext` with 0x18 blocks of 256 bytes.
inline constexpr std::size_t RING_BYTES = 0x1800;
// The hardware writes the ring in subframes of 128 samples.
inline constexpr std::size_t SUBFRAME = 128;
// The read offset the decoder hands back is rounded down to whole 512-sample frames.
inline constexpr std::size_t FRAME = 512;
// How many samples the hardware's output leads the WMA Pro decoder's.
inline constexpr std::size_t HARDWARE_LEAD = 192;

// `Decoder::RequestDesc`.
struct RequestDesc {
    std::optional<DataRef> src{};
    std::optional<DataRef> seek_data{};
    std::int32_t decoder_skip{0};
    std::int32_t num_samples{0};
    std::uint8_t feed_type{0};
};

// A valid input buffer: a packet and the read offset `XMASetInputBufferReadOffset` gave it.
struct InputBuffer {
    std::unique_ptr<std::array<std::uint8_t, PACKET_BYTES>> packet;
    std::optional<std::size_t> read_offset_bits;
};

// The hardware's 16-bit output: nearest, saturated (Rust `round_ties_even`, `clamp`, `as i16`).
inline std::int16_t to_s16(float sample) {
    const float scaled = std::nearbyint(sample * 32768.0f);
    if (std::isnan(scaled)) return 0;
    return static_cast<std::int16_t>(std::clamp(scaled, -32768.0f, 32767.0f));
}

// `SndXmaContext` with the state of the hardware context behind it.
struct Context {
    std::size_t channels;
    std::optional<xma::XmaStream> stream;
    // Valid input buffers in the order the hardware reads them (at most 2).
    std::deque<InputBuffer> inputs;
    // Samples decoded from consumed input but not yet written to the ring (interleaved).
    std::deque<std::int16_t> pending;
    std::vector<std::int16_t> ring;
    // `XMAGetOutputBufferWriteOffset`, in sample frames.
    std::size_t write;
    // The output read offset last given to the hardware, in sample frames.
    std::size_t hardware_read;
    // `XMAIsOutputBufferValid`: false once the hardware has filled the ring.
    bool output_valid;
    // Decoder samples (per channel) still to drop to reach the hardware's timing.
    std::size_t lead_to_drop;
    // Whether the decoder's final overlap was drained.
    bool drained;

    explicit Context(std::size_t channel_count)
        : channels(channel_count), stream(std::nullopt), ring(RING_BYTES / 2, 0), write(0), hardware_read(0),
          output_valid(true), lead_to_drop(HARDWARE_LEAD), drained(false) {}
    // Move-only (it owns its input packets), so containers move it rather than try to copy.
    Context(Context&&) = default;
    Context& operator=(Context&&) = default;
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    // Ring capacity in sample frames.
    std::size_t capacity() const { return RING_BYTES / 2 / channels; }

    // `XMADisableContext` + `XMAInitializeContext` + `XMASetOutputBufferValid`.
    void initialize(std::uint32_t decoder_table) {
        stream = xma::XmaStream::create(channels, decoder_table);
        inputs.clear();
        pending.clear();
        write = 0;
        hardware_read = 0;
        output_valid = true;
        lead_to_drop = HARDWARE_LEAD;
        drained = false;
    }

    // The `emit` both `drain` and `run` give the stream: interleaves a frame into `pending`.
    xma::Emit pending_emit() {
        return [this](std::span<const std::span<const float>> frame) {
            for (std::size_t i = 0; i < frame[0].size(); ++i)
                for (std::size_t c = 0; c < frame.size() && c < channels; ++c) pending.push_back(to_s16(frame[c][i]));
        };
    }

    // The samples the hardware wrote from the stream's last frame: the decoder's overlap,
    // once all input is consumed. False when already drained.
    bool drain() {
        if (!stream) return false;
        if (drained) return false;
        drained = true;
        stream->drain(pending_emit());
        return true;
    }

    // The hardware catching up: decode input and write subframes while the ring has room.
    void run() {
        const std::size_t cap = capacity();
        const std::size_t subframe = SUBFRAME * channels;
        while (output_valid) {
            if (lead_to_drop != 0 && !pending.empty()) {
                const std::size_t dropped = std::min(lead_to_drop * channels, pending.size());
                pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(dropped));
                lead_to_drop -= dropped / channels;
                continue;
            }
            if (pending.size() < subframe) {
                if (inputs.empty()) break;
                InputBuffer input = std::move(inputs.front());
                inputs.pop_front();
                if (!stream) break;
                const xma::Emit emit = pending_emit();
                if (input.read_offset_bits)
                    stream->decode_packet_at(*input.packet, *input.read_offset_bits, emit);
                else
                    stream->decode_packet(*input.packet, emit);
                continue;
            }
            const std::size_t at = write * channels;
            std::copy_n(pending.begin(), subframe, ring.begin() + static_cast<std::ptrdiff_t>(at));
            pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(subframe));
            write = (write + SUBFRAME) % cap;
            if (write == hardware_read) output_valid = false;
        }
    }
};

// Sample frames between a read offset and the hardware's write offset.
inline std::ptrdiff_t ring_available(const Context& context, std::size_t output_offset, bool uninitialised) {
    std::ptrdiff_t available = static_cast<std::ptrdiff_t>(context.write) - static_cast<std::ptrdiff_t>(output_offset);
    if (available <= 0 && !uninitialised && (available != 0 || !context.output_valid))
        available += static_cast<std::ptrdiff_t>(context.capacity());
    return available;
}

// `EaXmaDec::StereoPair`.
struct Pair {
    Context context;
    // `pFeedData`.
    std::optional<DataRef> feed;
    std::int32_t bytes_remaining;
    // `outputBufferByteOffset`, in sample frames.
    std::size_t output_offset;
    std::int32_t num_samples_to_skip;
    std::int32_t seek_frame_offset_bits;
};

// `EaXmaDec::ParseToNextFrame` 0x82c0e8a0: steps (packet, frame bit offset) over one frame by
// its 15-bit length, which may continue in the next packet's data.
inline void parse_to_next_frame(std::span<const std::uint8_t> data, std::size_t& packet, std::int32_t& frame_offset) {
    const auto bit = [&](std::int64_t position) -> std::uint32_t {
        if (position < 0) return 0;
        const auto p = static_cast<std::size_t>(position);
        if ((p >> 3) >= data.size()) return 0;
        return static_cast<std::uint32_t>((data[p >> 3] >> (7 - (p & 7))) & 1u);
    };
    const auto read = [&](std::int64_t start, std::int32_t count) -> std::uint32_t {
        std::uint32_t v = 0;
        for (std::int64_t i = 0; i < std::int64_t{count}; ++i) v = (v << 1) | bit(start + i);
        return v;
    };
    const std::int32_t offset = frame_offset;
    const std::int32_t over = offset > 0x3FD1 ? offset - 0x3FD1 : 0;
    const std::int32_t here = 15 - over;
    const auto base = static_cast<std::int64_t>(packet * 8);
    std::uint32_t length = here > 0 ? read(base + std::int64_t{offset} + 32, here) : 0;
    if (over > 0) length = (length << over) | read(base + std::int64_t{offset + here + 64}, over);
    const auto next = static_cast<std::int32_t>(static_cast<std::uint32_t>(offset) + length);
    if (static_cast<std::uint32_t>(next) < 0x3FE0) {
        frame_offset = next;
    } else {
        packet += PACKET_BYTES;
        frame_offset = static_cast<std::int32_t>(static_cast<std::uint32_t>(next) - 0x3FE0u);
    }
}

} // namespace decoder_detail

// `rw::audio::core::Decoder` with the `EaXmaDec` instance data.
class Decoder {
    using RequestDesc = decoder_detail::RequestDesc;
    using Pair = decoder_detail::Pair;

public:
    std::uint8_t num_channels;

private:
    std::vector<RequestDesc> slots_;
    std::size_t feed_slot_{0};
    std::size_t prepare_slot_{0};
    std::size_t decode_slot_{0};
    std::int32_t decode_slot_samples_decoded_{0};
    std::vector<Pair> pairs_;
    std::size_t current_request_{0};
    std::int32_t total_bytes_remaining_{0};
    std::int32_t samples_left_this_feed_desc_{0};
    std::int32_t num_padding_samples_{0};
    std::uint32_t current_decoder_table_{0};
    bool failed_{false};
    bool uninitialised_{true};

    Decoder(std::uint8_t channels, std::size_t max_slots, std::vector<Pair> pairs)
        : num_channels(channels), slots_(max_slots), pairs_(std::move(pairs)) {}

public:
    // `DecoderRegistry::DecoderFactory` 0x82be3ee8 with `EaXmaDec::CreateInstanceEvent`
    // 0x82c13f88: one context per pair from the pool, all or nothing (the Rust `Decoder::new`).
    static std::optional<Decoder> create(XmaContextPool& pool, std::uint8_t channels, std::size_t max_slots) {
        const std::uint32_t num_pairs = (std::uint32_t{channels} + 1) / 2;
        if (pool.free_ < num_pairs) return std::nullopt;
        pool.free_ -= num_pairs;
        std::uint8_t remaining = channels;
        std::vector<Pair> pairs;
        pairs.reserve(num_pairs);
        for (std::uint32_t i = 0; i < num_pairs; ++i) {
            std::size_t pair_channels;
            if (remaining > 1) {
                remaining = static_cast<std::uint8_t>(remaining - 2);
                pair_channels = 2;
            } else {
                pair_channels = 1;
            }
            pairs.push_back(Pair{decoder_detail::Context(pair_channels), std::nullopt, 0, 0, 0, 0});
        }
        return Decoder(channels, max_slots, std::move(pairs));
    }

    // `Decoder::Release` 0x82be3dd0 / `EaXmaDec::ReleaseEvent` 0x82c0e548. The Rust consumes the
    // decoder; drop it after this call.
    void release(XmaContextPool& pool) { pool.free_ += static_cast<std::uint32_t>(pairs_.size()); }

    // `Decoder::Feed` 0x82bdcb68: queues a chunk and returns its slot. A full queue returns 0,
    // which is also the first slot's handle. The request also records the seek data version and
    // byte count, which `EaXmaDec` never reads.
    std::uint8_t feed(DataRef src, std::int32_t num_samples, std::uint8_t feed_type, std::int32_t decoder_skip,
                      std::optional<DataRef> seek_data, std::uint8_t /*seek_data_version*/, std::int32_t /*num_bytes*/) {
        const std::size_t slot = feed_slot_;
        if (slots_[slot].num_samples != 0) return 0;
        slots_[slot] = RequestDesc{std::move(src), std::move(seek_data), decoder_skip, num_samples, feed_type};
        // `EaXmaDec::FeedEvent` 0x82c16478.
        service();
        if (feed_slot_ == decode_slot_) decode_slot_samples_decoded_ = decoder_skip;
        feed_slot_ += 1;
        if (feed_slot_ >= slots_.size()) feed_slot_ = 0;
        return static_cast<std::uint8_t>(slot);
    }

    // `Decoder::GetSamplesRemaining` 0x82bf61a0.
    std::int32_t samples_remaining(std::uint8_t slot_handle) const {
        const auto slot = std::size_t{slot_handle};
        const RequestDesc& desc = slots_[slot];
        if (desc.num_samples == 0) return 0;
        if (slot == decode_slot_) return desc.num_samples - decode_slot_samples_decoded_;
        return desc.num_samples - desc.decoder_skip;
    }

    // `Decoder::Decode` 0x82bdccb0, the path for decoders that are not block based. Each slot's
    // samples are written from index 0 of `out`, so callers stay within one slot per call.
    std::int32_t decode(std::span<const std::span<float>> out, std::int32_t count) {
        std::int32_t produced = 0;
        if (count <= 0) return produced;
        while (slots_[decode_slot_].num_samples != 0) {
            const std::int32_t n =
                std::min(count - produced, slots_[decode_slot_].num_samples - decode_slot_samples_decoded_);
            decode_event(out, n);
            produced += n;
            decode_slot_samples_decoded_ += n;
            if (decode_slot_samples_decoded_ == slots_[decode_slot_].num_samples) {
                slots_[decode_slot_].num_samples = 0;
                decode_slot_ += 1;
                if (decode_slot_ >= slots_.size()) decode_slot_ = 0;
                decode_slot_samples_decoded_ = slots_[decode_slot_].decoder_skip;
            }
            if (produced >= count) break;
        }
        return produced;
    }

private:
    // `EaXmaDec::Reset` 0x82c0e650.
    void reset(std::uint32_t decoder_table) {
        current_decoder_table_ = decoder_table;
        for (auto& pair : pairs_) pair.context.initialize(decoder_table);
    }

    // `EaXmaDec::StartPair` 0x82c14200: positions a pair at the frame its part of the request
    // starts with; returns the size of the pair's block.
    static std::int32_t start_pair(Pair& pair, std::size_t pair_index, const RequestDesc& desc, const DataRef& block) {
        const auto size = static_cast<std::int32_t>(block.u32_be(0) >> 2);
        std::int32_t frames = desc.decoder_skip / 512;
        if (desc.feed_type == 0) frames = (desc.decoder_skip + 0x180) / 512;
        const DataRef packets = block.at(4);
        const auto data = packets.slice();
        const auto header = [&](std::size_t packet) -> std::int32_t {
            std::uint32_t word = 0;
            if (packet <= data.size() && data.size() - packet >= 4)
                word = (std::uint32_t{data[packet]} << 24) | (std::uint32_t{data[packet + 1]} << 16) |
                       (std::uint32_t{data[packet + 2]} << 8) | std::uint32_t{data[packet + 3]};
            const auto offset = static_cast<std::int32_t>((word >> 11) & 0x7FFF);
            return offset >= 0x3FE0 ? -1 : offset;
        };
        std::size_t packet = 0;
        std::int32_t frame_offset = header(packet);
        if (desc.seek_data) {
            const auto table = desc.seek_data->slice();
            std::uint32_t entry_word = 0;
            if (pair_index * 4 + 4 <= table.size()) {
                const std::size_t e = pair_index * 4;
                entry_word = (std::uint32_t{table[e]} << 24) | (std::uint32_t{table[e + 1]} << 16) |
                             (std::uint32_t{table[e + 2]} << 8) | std::uint32_t{table[e + 3]};
            }
            std::size_t cursor = static_cast<std::size_t>(entry_word);
            const auto unpack = [&](std::size_t& at) {
                const auto [value, used] =
                    seek::unpack_uint32(at <= table.size() ? table.subspan(at) : std::span<const std::uint8_t>{});
                at += used;
                return static_cast<std::int32_t>(value);
            };
            std::int32_t skipped = 0;
            std::int32_t per_packet = unpack(cursor);
            if (frames >= per_packet) {
                for (;;) {
                    packet += decoder_detail::PACKET_BYTES;
                    skipped += per_packet;
                    per_packet = unpack(cursor);
                    if (frames < per_packet + skipped) break;
                }
            }
            frames -= skipped;
            frame_offset = header(packet);
        }
        for (std::int32_t i = 0; i < std::max(frames, 0); ++i) decoder_detail::parse_to_next_frame(data, packet, frame_offset);
        pair.feed = packets.at(packet);
        pair.seek_frame_offset_bits = frame_offset;
        pair.bytes_remaining = size - 4 - static_cast<std::int32_t>(packet);
        return size;
    }

    // `EaXmaDec::Service` 0x82c161b0: refills the input buffers; once every packet of the
    // prepared request is in, prepares the next fed request.
    void service() {
        for (;;) {
            for (auto& pair : pairs_) {
                pair.context.run();
                while (pair.bytes_remaining != 0 && pair.context.inputs.size() < 2) {
                    if (!pair.feed) break;
                    const DataRef feed_ref = *pair.feed;
                    const auto bytes = static_cast<std::size_t>(
                        std::min(static_cast<std::uint32_t>(pair.bytes_remaining), static_cast<std::uint32_t>(decoder_detail::PACKET_BYTES)));
                    auto packet = std::make_unique<std::array<std::uint8_t, decoder_detail::PACKET_BYTES>>();
                    packet->fill(0);
                    const auto src = feed_ref.slice();
                    const std::size_t copy = std::min(bytes, src.size());
                    std::copy_n(src.begin(), copy, packet->begin());
                    std::optional<std::size_t> read_offset_bits;
                    if (pair.seek_frame_offset_bits > 0) {
                        read_offset_bits = static_cast<std::size_t>(pair.seek_frame_offset_bits);
                        pair.seek_frame_offset_bits = 0;
                    }
                    pair.context.inputs.push_back(decoder_detail::InputBuffer{std::move(packet), read_offset_bits});
                    pair.bytes_remaining -= static_cast<std::int32_t>(bytes);
                    total_bytes_remaining_ -= static_cast<std::int32_t>(bytes);
                    pair.feed = feed_ref.at(bytes);
                }
            }
            if (total_bytes_remaining_ != 0) return;
            const RequestDesc desc = slots_[prepare_slot_];
            if (desc.num_samples == 0) return;
            prepare_slot_ += 1;
            if (prepare_slot_ >= slots_.size()) prepare_slot_ = 0;
            if (!desc.src) return;
            DataRef block = *desc.src;
            if (uninitialised_) {
                reset(block.u32_be(0) & 3);
                uninitialised_ = false;
            }
            for (std::size_t index = 0; index < pairs_.size(); ++index) {
                const std::int32_t size = start_pair(pairs_[index], index, desc, block);
                block = block.at(static_cast<std::size_t>(size));
                total_bytes_remaining_ += pairs_[index].bytes_remaining;
            }
        }
    }

    // `EaXmaDec::EnterRecoveryMode` 0x82c16480: the hardware stalled; the rest of this request
    // is silence and decoding restarts at the next one on reset contexts.
    void enter_recovery_mode() {
        failed_ = true;
        reset(current_decoder_table_);
        for (auto& pair : pairs_) {
            pair.bytes_remaining = 0;
            pair.output_offset = 0;
            pair.num_samples_to_skip = 0;
            pair.feed = std::nullopt;
        }
        prepare_slot_ = decode_slot_ + 1;
        if (prepare_slot_ >= slots_.size()) prepare_slot_ = 0;
        total_bytes_remaining_ = 0;
        service();
    }

    // `EaXmaDec::DecodeEvent` 0x82c169f8.
    std::int32_t decode_event(std::span<const std::span<float>> out, std::int32_t count) {
        std::int32_t written = 0;
        std::int32_t left = count;
        if (count == 0) return 0;
        for (;;) {
            if (samples_left_this_feed_desc_ == 0) {
                const std::size_t slot = decode_slot_;
                const RequestDesc& desc = slots_[slot];
                const std::int32_t extra = desc.feed_type == 0 ? 0x180 : 0;
                const std::int32_t skip =
                    desc.decoder_skip - ((desc.decoder_skip + extra) / 512) * 512 + num_padding_samples_ + extra;
                for (auto& pair : pairs_) pair.num_samples_to_skip += skip;
                num_padding_samples_ = 0;
                samples_left_this_feed_desc_ = desc.num_samples - desc.decoder_skip;
                current_request_ = slot;
                failed_ = false;
            }
            const std::int32_t n = std::min(left, samples_left_this_feed_desc_);
            std::int32_t done = 0;
            if (!failed_) {
                const bool exhausted = total_bytes_remaining_ == 0 && slots_[prepare_slot_].num_samples == 0;
                for (std::size_t index = 0; index < pairs_.size(); ++index) {
                    const bool uninitialised = uninitialised_;
                    Pair& pair = pairs_[index];
                    pair.context.run();
                    const std::size_t capacity = pair.context.capacity();
                    // The hardware had written the stream's last samples with its last frame;
                    // the decoder gives them up once the data is used up.
                    if (exhausted && pair.bytes_remaining == 0 && pair.context.inputs.empty() &&
                        decoder_detail::ring_available(pair.context, pair.output_offset, uninitialised) <
                            static_cast<std::ptrdiff_t>(pair.num_samples_to_skip) + static_cast<std::ptrdiff_t>(n) &&
                        pair.context.drain()) {
                        pair.context.run();
                    }
                    std::ptrdiff_t available = decoder_detail::ring_available(pair.context, pair.output_offset, uninitialised);
                    if (pair.num_samples_to_skip != 0 && available != 0) {
                        const std::size_t skip =
                            std::min(static_cast<std::size_t>(available), static_cast<std::size_t>(pair.num_samples_to_skip));
                        pair.output_offset += skip;
                        if (pair.output_offset >= capacity) pair.output_offset -= capacity;
                        available -= static_cast<std::ptrdiff_t>(skip);
                        pair.num_samples_to_skip -= static_cast<std::int32_t>(skip);
                    }
                    const bool stalled = available < static_cast<std::ptrdiff_t>(n) || n == 0;
                    if (!stalled) {
                        const auto un = static_cast<std::size_t>(n);
                        const std::size_t channels = pair.context.channels;
                        const std::size_t first = std::min(un, capacity - pair.output_offset);
                        for (std::size_t i = 0; i < un; ++i) {
                            const std::size_t frame = i < first ? pair.output_offset + i : i - first;
                            for (std::size_t c = 0; c < channels; ++c) {
                                if (index * 2 + c < out.size())
                                    out[index * 2 + c][i] =
                                        static_cast<float>(pair.context.ring[frame * channels + c]) * (1.0f / 32768.0f);
                            }
                        }
                        pair.output_offset = un > first ? un - first : pair.output_offset + un;
                        done = n;
                    } else {
                        service();
                    }
                    Pair& again = pairs_[index];
                    std::size_t read;
                    if (again.output_offset == again.context.capacity()) {
                        again.output_offset = 0;
                        read = 0;
                    } else {
                        read = again.output_offset / decoder_detail::FRAME * decoder_detail::FRAME;
                    }
                    if (read != again.context.hardware_read) {
                        again.context.hardware_read = read;
                        again.context.output_valid = true;
                    }
                    if (stalled) {
                        enter_recovery_mode();
                        break;
                    }
                }
            }
            if (failed_) {
                const std::size_t channels = std::min<std::size_t>(out.size(), num_channels);
                for (std::size_t c = 0; c < channels; ++c)
                    std::fill(out[c].begin() + written, out[c].begin() + written + n, 0.f);
                done = n;
            }
            written += done;
            left -= n;
            samples_left_this_feed_desc_ -= n;
            if (samples_left_this_feed_desc_ == 0 && n != 0) {
                const RequestDesc& desc = slots_[current_request_];
                std::int32_t end = desc.num_samples;
                if (desc.feed_type == 0) end += 0x180;
                const std::int32_t tail = end & 0x1FF;
                if (tail != 0) num_padding_samples_ = 0x200 - tail;
                if (failed_) num_padding_samples_ = 0;
            }
            service();
            if (left == 0) return written;
        }
    }
};

// The decoder `DecoderRegistry::DecoderFactory` makes for an EAAC codec (`SndPlayer1::sDecoderGuidLut`
// 0x822af934): 3 (`EXm0`) is `EaXmaDec`; 5, 6 and 7 (`EL31`, `L32P`, `L32S`) are `EaLayer3DecBase`
// versions 0 to 2. PCM (2, `P6B0`) and XAS (4, `Xas1`) are not ported, so their factory call fails
// as for an unregistered GUID.
} // namespace skate3::viewer::audio::rwac

// ==== career story ==== EALayer3 (codecs 5 / 6 / 7: the main cast's speech bank). A C++ port of the Rust engine's
// `rwac/ealayer3` (session notes of 2026-11-15: every sample of a 1561-sample sweep of maincastspeech.big decodes to its
// declared length). It uses DataRef above.
#include "ealayer3.hpp"

namespace skate3::viewer::audio::rwac {

class CodecDecoder {
    // The Rust enum `CodecDecoder { EaXma(Decoder), EaLayer3(EaLayer3Decoder) }`: exactly one of the two is set.
    std::optional<Decoder> ea_xma_;
    std::optional<el3::EaLayer3Decoder> layer3_;

    explicit CodecDecoder(Decoder decoder) : ea_xma_(std::move(decoder)) {}
    explicit CodecDecoder(el3::EaLayer3Decoder decoder) : layer3_(std::move(decoder)) {}

public:
    // The Rust `CodecDecoder::new`.
    static std::optional<CodecDecoder> create(std::uint8_t codec, XmaContextPool& pool, std::uint8_t num_channels,
                                              std::size_t max_slots) {
        switch (codec) {
        case 3: {
            auto decoder = Decoder::create(pool, num_channels, max_slots);
            if (!decoder) return std::nullopt;
            return CodecDecoder(std::move(*decoder));
        }
        case 5:
        case 6:
        case 7:
            // `EaLayer3Decoder::new(codec - 5, num_channels, max_slots)`
            return CodecDecoder(el3::EaLayer3Decoder(static_cast<std::uint8_t>(codec - 5), num_channels, max_slots));
        default: return std::nullopt;
        }
    }

    // Drop the decoder after this call (the Rust consumes it).
    void release(XmaContextPool& pool) { if (ea_xma_) ea_xma_->release(pool); }

    std::uint8_t feed(DataRef src, std::int32_t num_samples, std::uint8_t feed_type, std::int32_t decoder_skip,
                      std::optional<DataRef> seek_data, std::uint8_t seek_data_version, std::int32_t num_bytes) {
        if (layer3_) return layer3_->feed(std::move(src), num_samples, feed_type, decoder_skip, std::move(seek_data), seek_data_version, num_bytes);
        return ea_xma_->feed(std::move(src), num_samples, feed_type, decoder_skip, std::move(seek_data), seek_data_version,
                             num_bytes);
    }

    [[nodiscard]] std::int32_t samples_remaining(std::uint8_t slot) const { return layer3_ ? layer3_->samples_remaining(slot) : ea_xma_->samples_remaining(slot); }

    std::int32_t decode(std::span<const std::span<float>> out, std::int32_t count) { return layer3_ ? layer3_->decode(out, count) : ea_xma_->decode(out, count); }
};

} // namespace skate3::viewer::audio::rwac
