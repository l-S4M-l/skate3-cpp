// One XMA stream (one or two channels), ported from FFmpeg's libavcodec/wmaprodec.c
// (`WMAProDecodeCtx` with the XMA2 configuration: decode flags 0x10d6, 16-bit scaling,
// 512 samples per frame, 2048-byte packets). Function names follow the C source.
//
// Difference from FFmpeg: `skip_frame` is not applied. The Xbox 360 XMA hardware writes the
// first frame of a stream like every other one, and the game's decoder skips the codec
// delay itself.
//
// C++ port of skate2-xma `src/decoder.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The skate2-xma crate itself is LGPL-2.1-or-later, like
// the FFmpeg code it derives from:
// Copyright (c) 2007 Baptiste Coudurier, Benjamin Larsson, Ulion
// Copyright (c) 2008 - 2011 Sascha Sommer, Benjamin Larsson
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Float policy: every product and sum is the plain f32 / f64 operation the Rust writes (no fused
// multiply-add); the project compiles with /fp:strict (MSVC) or -ffp-contract=off. The window and IMDCT
// tables use the C runtime's sinf / sin / cos / sqrt / pow like the Rust std on the same target.
#pragma once

#include "bits.hpp"
#include "mdct.hpp"
#include "tables.hpp"
#include "vlc.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac::xma {

inline constexpr std::size_t MAX_SUBFRAMES = 32;
inline constexpr std::size_t MAX_BANDS = 29;
inline constexpr std::size_t MAX_FRAMESIZE = 32768;
inline constexpr std::size_t INPUT_PADDING = 64;
inline constexpr std::uint32_t BLOCK_MIN_BITS = 6;
inline constexpr std::size_t BLOCK_SIZES = 8;
inline constexpr std::size_t MAX_CHANNELS = 2;
inline constexpr std::int32_t HUFF_VEC1_SIZE = 101;

inline constexpr std::uint32_t DECODE_FLAGS = 0x10d6;
inline constexpr std::int32_t BITS_PER_SAMPLE = 16;
// Samples per channel in every XMA frame.
inline constexpr std::size_t SAMPLES_PER_FRAME = 512;
// Bytes in one XMA packet (`block_align`).
inline constexpr std::size_t PACKET_BYTES = 2048;
inline constexpr std::uint32_t LOG2_FRAME_SIZE = 15;
inline constexpr std::size_t OUT_LEN = SAMPLES_PER_FRAME + SAMPLES_PER_FRAME / 2;

struct Error {
    enum class Kind {
        // Only one- and two-channel XMA streams exist.
        Channels,
        // The context's decoder table is a two-bit field.
        DecoderTable,
    };
    Kind kind;
    std::uint64_t value;
    friend bool operator==(const Error&, const Error&) = default;
};

// The `emit` callback of the Rust (`&mut dyn FnMut(&[&[f32]])`): one slice per channel.
using Emit = std::function<void(std::span<const std::span<const float>>)>;

struct Codes {
    Vlc sf;
    Vlc sf_rl;
    std::array<Vlc, 2> coef;
    Vlc vec4;
    Vlc vec2;
    Vlc vec1;
    std::vector<std::vector<float>> windows;
    std::vector<Imdct> imdct;
};

// `decode_init_static`, plus the IMDCT contexts and windows shared by every stream (all
// XMA streams scale their IMDCT output for 16-bit samples). Built once and never destroyed: the engine's worker
// may still decode while the process's statics are torn down.
inline const Codes& codes() {
    static const Codes* const instance = new Codes([] {
        using Entries = std::vector<std::pair<std::uint8_t, std::int32_t>>;
        const auto pairs = [](const auto& table) {
            Entries entries;
            for (const SymLen& e : table) entries.emplace_back(e.len, std::int32_t{e.sym});
            return entries;
        };
        const auto zip = [](const auto& lens, const auto& syms) {
            Entries entries;
            for (std::size_t i = 0; i < lens.size() && i < syms.size(); ++i)
                entries.emplace_back(lens[i], static_cast<std::int32_t>(syms[i]));
            return entries;
        };
        Vlc sf = Vlc::from_lengths(pairs(SCALE_TABLE), -60);
        Vlc sf_rl = Vlc::from_lengths(pairs(SCALE_RL_TABLE), 0);
        Vlc coef0 = Vlc::from_lengths(zip(COEF0_LENS, COEF0_SYMS), 0);
        Vlc coef1 = Vlc::from_lengths(pairs(COEF1_TABLE), 0);
        Vlc vec4 = Vlc::from_lengths(zip(VEC4_LENS, VEC4_SYMS), -1);
        Vlc vec2 = Vlc::from_lengths(pairs(VEC2_TABLE), -1);
        Vlc vec1 = Vlc::from_lengths(pairs(VEC1_TABLE), 0);
        // ff_sine_window_init for 2^6..2^13; index = log2(size) - BLOCK_MIN_BITS.
        std::vector<std::vector<float>> windows;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(BLOCK_SIZES); ++i) {
            const std::size_t n = std::size_t{1} << (BLOCK_MIN_BITS + i);
            std::vector<float> window;
            window.reserve(n);
            for (std::size_t k = 0; k < n; ++k)
                window.push_back(std::sin(static_cast<float>(
                    (static_cast<double>(k) + 0.5) * (std::numbers::pi / (2.0 * static_cast<double>(n))))));
            windows.push_back(std::move(window));
        }
        std::vector<Imdct> imdct;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(BLOCK_SIZES); ++i) {
            const double scale = 1.0 / static_cast<double>(1u << (BLOCK_MIN_BITS + i - 1)) /
                                 static_cast<double>(1u << (BITS_PER_SAMPLE - 1));
            imdct.emplace_back(BLOCK_MIN_BITS + 1 + i, scale);
        }
        return Codes{std::move(sf),   std::move(sf_rl), {std::move(coef0), std::move(coef1)}, std::move(vec4),
                     std::move(vec2), std::move(vec1),  std::move(windows),                    std::move(imdct)};
    }());
    return *instance;
}

struct Channel {
    std::int32_t prev_block_len{static_cast<std::int32_t>(SAMPLES_PER_FRAME)};
    bool transmit_coefs{false};
    std::size_t num_subframes{0};
    std::array<std::uint16_t, MAX_SUBFRAMES> subframe_len{};
    std::array<std::uint16_t, MAX_SUBFRAMES> subframe_offset{};
    std::size_t cur_subframe{0};
    std::uint16_t decoded_samples{0};
    bool grouped{false};
    std::int32_t quant_step{0};
    bool reuse_sf{false};
    std::int32_t scale_factor_step{0};
    std::int32_t max_scale_factor{0};
    std::array<std::array<std::int32_t, MAX_BANDS>, 2> saved_scale_factors{};
    std::size_t scale_factor_idx{0};
    // Which of `saved_scale_factors` `scale_factors` points at.
    std::size_t scale_factors{0};
    std::size_t table_idx{0};
    // Offset of `coeffs` in `out`.
    std::size_t coeffs{0};
    std::uint16_t num_vec_coeffs{0};
    std::array<float, OUT_LEN> out{};
};

struct ChannelGroup {
    std::size_t num_channels{0};
    bool transform{false};
    std::array<std::uint8_t, MAX_BANDS> transform_band{};
    std::array<float, MAX_CHANNELS * MAX_CHANNELS> decorrelation_matrix{};
    std::array<std::size_t, MAX_CHANNELS> channel_data{};
};

inline std::uint32_t av_log2(std::uint32_t value) {
    return 31u - static_cast<std::uint32_t>(std::countl_zero(value | 1u));
}

// The rate whose critical frequencies split the scale factor bands, by the XMA context's
// decoder table (`XMACONTEXTINIT::DecoderTable`, two bits). FFmpeg's `get_rate` picks the same
// classes from the sample rate: 24000, 32000, 44100, 48000.
inline std::uint32_t rate(std::uint32_t decoder_table) {
    static constexpr std::array<std::uint32_t, 4> kRates{24000, 32000, 44100, 48000};
    return kRates[decoder_table];
}

// `ff_wma_get_large_val`.
inline std::uint32_t get_large_val(BitReader& gb) {
    std::uint32_t n_bits = 8;
    if (gb.get_bits1() != 0) {
        n_bits += 8;
        if (gb.get_bits1() != 0) {
            n_bits += 8;
            if (gb.get_bits1() != 0) n_bits += 7;
        }
    }
    return gb.get_bits(n_bits);
}

// One XMA stream: one or two channels decoded from consecutive 2048-byte packets.
class XmaStream {
    std::size_t nb_channels_{};
    std::size_t max_num_subframes_{};
    std::uint32_t subframe_len_bits_{};
    bool max_subframe_len_bit_{};
    std::size_t min_samples_per_subframe_{};
    std::array<std::size_t, BLOCK_SIZES> num_sfb_{};
    std::array<std::array<std::int16_t, MAX_BANDS>, BLOCK_SIZES> sfb_offsets_{};
    std::array<std::array<std::array<std::int8_t, MAX_BANDS>, BLOCK_SIZES>, BLOCK_SIZES> sf_offsets_{};

    BitWriter pb_{MAX_FRAMESIZE + INPUT_PADDING};
    std::size_t num_saved_bits_{0};
    std::size_t frame_offset_{0};
    std::size_t packet_offset_{0};
    bool packet_loss_{true};
    bool packet_done_{false};
    bool eof_done_{false};
    std::uint32_t skip_packets_{0};

    std::uint32_t drc_gain_{0};
    std::uint32_t trim_start_{0};
    std::uint32_t trim_end_{0};
    bool parsed_all_subframes_{false};

    std::size_t subframe_len_{0};
    std::size_t channels_for_cur_subframe_{0};
    std::array<std::size_t, MAX_CHANNELS> channel_indexes_for_cur_subframe_{};
    std::size_t num_bands_{0};
    bool transmit_num_vec_coeffs_{false};
    std::size_t table_idx_{0};
    std::uint32_t esc_len_{0};
    std::size_t num_chgroups_{0};
    std::array<ChannelGroup, MAX_CHANNELS> chgroup_{};
    std::vector<Channel> channel_;
    std::array<float, SAMPLES_PER_FRAME> tmp_{};

    XmaStream() = default;

public:
    // `decode_init` for an XMA2 stream of `channels` channels whose context uses
    // `decoder_table` (0..=3). The Rust `XmaStream::new` -> Result: nullopt with `*error` set on failure.
    static std::optional<XmaStream> create(std::size_t channels, std::uint32_t decoder_table, Error* error = nullptr) {
        if (channels == 0 || channels > MAX_CHANNELS) {
            if (error) *error = Error{Error::Kind::Channels, channels};
            return std::nullopt;
        }
        if (decoder_table > 3) {
            if (error) *error = Error{Error::Kind::DecoderTable, decoder_table};
            return std::nullopt;
        }
        const std::uint32_t log2_max_num_subframes = (DECODE_FLAGS & 0x38) >> 3;
        const std::size_t max_num_subframes = std::size_t{1} << log2_max_num_subframes;
        const bool max_subframe_len_bit = max_num_subframes == 16 || max_num_subframes == 4;
        const std::uint32_t subframe_len_bits = av_log2(log2_max_num_subframes) + 1;
        const std::size_t num_possible_block_sizes = static_cast<std::size_t>(log2_max_num_subframes) + 1;
        const std::size_t min_samples_per_subframe = SAMPLES_PER_FRAME / max_num_subframes;

        std::array<std::size_t, BLOCK_SIZES> num_sfb{};
        std::array<std::array<std::int16_t, MAX_BANDS>, BLOCK_SIZES> sfb_offsets{};
        const std::uint32_t rate_value = rate(decoder_table);
        for (std::size_t i = 0; i < num_possible_block_sizes; ++i) {
            const auto subframe_len = static_cast<std::int32_t>(SAMPLES_PER_FRAME >> i);
            std::size_t band = 1;
            sfb_offsets[i][0] = 0;
            for (std::size_t f = 0; f < CRITICAL_FREQ.size() && f < MAX_BANDS - 1; ++f) {
                const std::int32_t freq = CRITICAL_FREQ[f];
                if (std::int32_t{sfb_offsets[i][band - 1]} >= subframe_len) break;
                std::int32_t offset = (subframe_len * 2 * freq) / static_cast<std::int32_t>(rate_value) + 2;
                offset &= ~3;
                if (offset > std::int32_t{sfb_offsets[i][band - 1]}) {
                    sfb_offsets[i][band] = static_cast<std::int16_t>(offset);
                    band += 1;
                }
                if (offset >= subframe_len) break;
            }
            sfb_offsets[i][band - 1] = static_cast<std::int16_t>(subframe_len);
            num_sfb[i] = band - 1;
        }

        std::array<std::array<std::array<std::int8_t, MAX_BANDS>, BLOCK_SIZES>, BLOCK_SIZES> sf_offsets{};
        for (std::size_t i = 0; i < num_possible_block_sizes; ++i) {
            for (std::size_t b = 0; b < num_sfb[i]; ++b) {
                const std::int32_t offset =
                    ((std::int32_t{sfb_offsets[i][b]} + std::int32_t{sfb_offsets[i][b + 1]} - 1) << i) >> 1;
                for (std::size_t x = 0; x < num_possible_block_sizes; ++x) {
                    std::size_t v = 0;
                    while ((std::int32_t{sfb_offsets[x][v + 1]} << x) < offset) v += 1;
                    sf_offsets[i][x][b] = static_cast<std::int8_t>(v);
                }
            }
        }

        XmaStream stream;
        stream.nb_channels_ = channels;
        stream.max_num_subframes_ = max_num_subframes;
        stream.subframe_len_bits_ = subframe_len_bits;
        stream.max_subframe_len_bit_ = max_subframe_len_bit;
        stream.min_samples_per_subframe_ = min_samples_per_subframe;
        stream.num_sfb_ = num_sfb;
        stream.sfb_offsets_ = sfb_offsets;
        stream.sf_offsets_ = sf_offsets;
        stream.channel_.assign(channels, Channel{});
        return stream;
    }

    std::size_t channels() const { return nb_channels_; }

    // The packet-skip count of the last packet header (packets of other streams to pass
    // before this stream's next packet).
    std::uint32_t skip_packets() const { return skip_packets_; }

    // `flush`: clears the overlap and waits for the next packet header.
    void reset() {
        for (auto& channel : channel_) std::fill_n(channel.out.begin(), SAMPLES_PER_FRAME, 0.f);
        packet_loss_ = true;
        skip_packets_ = 0;
        eof_done_ = false;
    }

    // Decodes one 2048-byte packet. `emit` receives every decoded frame: one slice of
    // 512 samples per channel, scaled to [-1, 1).
    void decode_packet(std::span<const std::uint8_t> packet, const Emit& emit) {
        decode_packet_from(packet, std::nullopt, emit);
    }

    // As `decode_packet`, with decoding resuming at the frame `frame_offset_bits` after
    // the packet header, as the hardware does when the context's input read offset is set: the
    // bits before it are dropped like a frame cut off by a lost packet. The overlap with the
    // previous frame is kept.
    void decode_packet_at(std::span<const std::uint8_t> packet, std::size_t frame_offset_bits, const Emit& emit) {
        packet_loss_ = true;
        decode_packet_from(packet, frame_offset_bits, emit);
    }

    // `decode_packet` called with an empty packet: the second half of the last frame.
    void drain(const Emit& emit) {
        packet_done_ = false;
        if (eof_done_) return;
        std::vector<std::vector<float>> tails;
        tails.reserve(channel_.size());
        for (const auto& channel : channel_) {
            std::vector<float> frame(SAMPLES_PER_FRAME, 0.f);
            std::copy_n(channel.out.begin(), SAMPLES_PER_FRAME / 2, frame.begin());
            tails.push_back(std::move(frame));
        }
        std::vector<std::span<const float>> slices;
        for (const auto& tail : tails) slices.emplace_back(tail);
        emit(slices);
        eof_done_ = true;
        packet_done_ = true;
    }

private:
    void decode_packet_from(std::span<const std::uint8_t> packet, std::optional<std::size_t> frame_offset_bits,
                            const Emit& emit) {
        const std::size_t size = std::min(packet.size(), PACKET_BYTES);
        BitReader pgb(packet.first(size), size << 3);
        bool first = true;
        for (;;) {
            const std::optional<std::size_t> override_bits = first ? frame_offset_bits : std::nullopt;
            if (!decode_packet_step(pgb, first, override_bits, emit)) return;
            first = false;
            if (pgb.position() >> 3 >= size) return;
        }
    }

    // One call of `decode_packet` on the rest of the packet; false once it returns an error.
    bool decode_packet_step(BitReader& gb, bool first, std::optional<std::size_t> frame_offset_bits, const Emit& emit) {
        const auto buf_bit_size = static_cast<std::ptrdiff_t>(gb.data().size() << 3);
        const auto remaining = [&](const BitReader& r) {
            return buf_bit_size - static_cast<std::ptrdiff_t>(r.position());
        };
        if (first && (packet_done_ || packet_loss_)) {
            packet_done_ = false;
            [[maybe_unused]] const std::uint32_t num_frames = gb.get_bits(6);
            const auto header_bits = static_cast<std::ptrdiff_t>(gb.get_bits(LOG2_FRAME_SIZE));
            std::ptrdiff_t num_bits_prev_frame =
                frame_offset_bits ? static_cast<std::ptrdiff_t>(*frame_offset_bits) : header_bits;
            gb.skip_bits(3);
            skip_packets_ = gb.get_bits(8);
            if (num_bits_prev_frame > 0) {
                const std::ptrdiff_t remaining_packet_bits = remaining(gb);
                if (num_bits_prev_frame >= remaining_packet_bits) {
                    num_bits_prev_frame = remaining_packet_bits;
                    packet_done_ = true;
                }
                save_bits(gb, num_bits_prev_frame, true);
                if (!packet_loss_) decode_frame(emit);
            }
            if (packet_loss_) {
                num_saved_bits_ = 0;
                packet_loss_ = false;
            }
        } else {
            if (first) gb.skip_bits(packet_offset_);
            const std::ptrdiff_t rest = remaining(gb);
            const std::ptrdiff_t frame_size =
                rest > static_cast<std::ptrdiff_t>(LOG2_FRAME_SIZE) ? static_cast<std::ptrdiff_t>(gb.show_bits(LOG2_FRAME_SIZE)) : 0;
            if (frame_size != 0 && frame_size <= rest) {
                save_bits(gb, frame_size, false);
                if (!packet_loss_) packet_done_ = !decode_frame(emit);
            } else {
                packet_done_ = true;
            }
        }

        if (remaining(gb) < 0) packet_loss_ = true;
        if (packet_done_ && !packet_loss_ && remaining(gb) > 0) {
            const std::ptrdiff_t rest = remaining(gb);
            save_bits(gb, rest, false);
        }
        packet_offset_ = gb.position() & 7;
        return !packet_loss_;
    }

    // `save_bits`: copies `len` bits of the packet into the frame reservoir.
    void save_bits(BitReader& gb, std::ptrdiff_t len_bits, bool append) {
        std::ptrdiff_t buflen;
        if (append) {
            buflen = (static_cast<std::ptrdiff_t>(pb_.count()) + len_bits + 7) >> 3;
        } else {
            frame_offset_ = gb.position() & 7;
            num_saved_bits_ = frame_offset_;
            pb_.reset();
            buflen = (static_cast<std::ptrdiff_t>(num_saved_bits_) + len_bits + 7) >> 3;
        }
        if (len_bits <= 0 || buflen > static_cast<std::ptrdiff_t>(MAX_FRAMESIZE)) {
            packet_loss_ = true;
            return;
        }
        auto len = static_cast<std::size_t>(len_bits);
        num_saved_bits_ += len;
        const auto data = gb.data();
        if (append) {
            const std::size_t align = std::min<std::size_t>(8 - (gb.position() & 7), len);
            const std::uint32_t bits = gb.get_bits(static_cast<std::uint32_t>(align));
            pb_.put_bits(static_cast<std::uint32_t>(align), bits);
            len -= align;
            const std::size_t start = std::min(gb.position() >> 3, data.size());
            pb_.copy_bits(data.subspan(start), len);
        } else {
            const std::size_t start = std::min(gb.position() >> 3, data.size());
            pb_.copy_bits(data.subspan(start), num_saved_bits_);
        }
        gb.skip_bits(len);
    }

    // `decode_frame`: true when the trailer bit says more frames follow in the packet.
    bool decode_frame(const Emit& emit) {
        BitReader gb(pb_.buffer, num_saved_bits_);
        gb.skip_bits(frame_offset_);
        return decode_frame_bits(gb, emit);
    }

    bool decode_frame_bits(BitReader& gb, const Emit& emit) {
        const auto len = static_cast<std::ptrdiff_t>(gb.get_bits(LOG2_FRAME_SIZE));

        if (!decode_tilehdr(gb)) {
            packet_loss_ = true;
            return false;
        }

        if (nb_channels_ > 1 && gb.get_bits1() != 0 && gb.get_bits1() != 0) {
            for (std::size_t i = 0; i < nb_channels_ * nb_channels_; ++i) gb.skip_bits(4);
        }

        drc_gain_ = gb.get_bits(8);

        if (gb.get_bits1() != 0) {
            const std::uint32_t bits = av_log2(static_cast<std::uint32_t>(SAMPLES_PER_FRAME * 2));
            if (gb.get_bits1() != 0) trim_start_ = gb.get_bits(bits);
            if (gb.get_bits1() != 0) trim_end_ = gb.get_bits(bits);
        } else {
            trim_start_ = 0;
            trim_end_ = 0;
        }

        parsed_all_subframes_ = false;
        for (auto& channel : channel_) {
            channel.decoded_samples = 0;
            channel.cur_subframe = 0;
            channel.reuse_sf = false;
        }

        while (!parsed_all_subframes_) {
            if (!decode_subframe(gb)) {
                packet_loss_ = true;
                return false;
            }
        }

        {
            std::array<std::span<const float>, MAX_CHANNELS> slices{};
            for (std::size_t c = 0; c < channel_.size(); ++c)
                slices[c] = std::span<const float>(channel_[c].out.data(), SAMPLES_PER_FRAME);
            emit(std::span<const std::span<const float>>(slices.data(), channel_.size()));
        }

        for (auto& channel : channel_)
            std::copy(channel.out.begin() + SAMPLES_PER_FRAME, channel.out.begin() + SAMPLES_PER_FRAME + SAMPLES_PER_FRAME / 2,
                      channel.out.begin());

        const std::ptrdiff_t consumed = static_cast<std::ptrdiff_t>(gb.position()) - static_cast<std::ptrdiff_t>(frame_offset_);
        if (len != consumed + 2) {
            packet_loss_ = true;
            return false;
        }
        gb.skip_bits(static_cast<std::size_t>(len - consumed - 1));

        return gb.get_bits1() != 0;
    }

    // `decode_tilehdr` (the Rust Result<(), ()>: false for Err).
    bool decode_tilehdr(BitReader& gb) {
        std::array<std::uint16_t, MAX_CHANNELS> num_samples{};
        std::array<bool, MAX_CHANNELS> contains_subframe{};
        std::size_t channels_for_cur_subframe = nb_channels_;
        std::size_t min_channel_len = 0;

        for (auto& channel : channel_) channel.num_subframes = 0;

        const bool fixed_channel_layout = max_num_subframes_ == 1 || gb.get_bits1() != 0;

        for (;;) {
            for (std::size_t c = 0; c < nb_channels_; ++c) {
                if (std::size_t{num_samples[c]} == min_channel_len) {
                    if (fixed_channel_layout || channels_for_cur_subframe == 1 ||
                        min_channel_len == SAMPLES_PER_FRAME - min_samples_per_subframe_)
                        contains_subframe[c] = true;
                    else
                        contains_subframe[c] = gb.get_bits1() != 0;
                } else {
                    contains_subframe[c] = false;
                }
            }

            const auto subframe_len = decode_subframe_length(gb, min_channel_len);
            if (!subframe_len) return false;

            min_channel_len += *subframe_len;
            for (std::size_t c = 0; c < nb_channels_; ++c) {
                Channel& chan = channel_[c];
                if (contains_subframe[c]) {
                    if (chan.num_subframes >= MAX_SUBFRAMES) return false;
                    chan.subframe_len[chan.num_subframes] = static_cast<std::uint16_t>(*subframe_len);
                    num_samples[c] = static_cast<std::uint16_t>(num_samples[c] + static_cast<std::uint16_t>(*subframe_len));
                    chan.num_subframes += 1;
                    if (std::size_t{num_samples[c]} > SAMPLES_PER_FRAME) return false;
                } else if (std::size_t{num_samples[c]} <= min_channel_len) {
                    if (std::size_t{num_samples[c]} < min_channel_len) {
                        channels_for_cur_subframe = 0;
                        min_channel_len = std::size_t{num_samples[c]};
                    }
                    channels_for_cur_subframe += 1;
                }
            }
            if (min_channel_len >= SAMPLES_PER_FRAME) break;
        }

        for (auto& channel : channel_) {
            std::uint16_t offset = 0;
            for (std::size_t i = 0; i < channel.num_subframes; ++i) {
                channel.subframe_offset[i] = offset;
                offset = static_cast<std::uint16_t>(offset + channel.subframe_len[i]);
            }
        }
        return true;
    }

    // `decode_subframe_length`.
    std::optional<std::size_t> decode_subframe_length(BitReader& gb, std::size_t offset) const {
        if (offset == SAMPLES_PER_FRAME - min_samples_per_subframe_) return min_samples_per_subframe_;
        if (gb.bits_left() < 1) return std::nullopt;
        std::uint32_t frame_len_shift = 0;
        if (max_subframe_len_bit_) {
            if (gb.get_bits1() != 0) frame_len_shift = 1 + gb.get_bits(subframe_len_bits_ - 1);
        } else {
            frame_len_shift = gb.get_bits(subframe_len_bits_);
        }
        const std::size_t subframe_len = SAMPLES_PER_FRAME >> frame_len_shift;
        if (subframe_len < min_samples_per_subframe_ || subframe_len > SAMPLES_PER_FRAME) return std::nullopt;
        return subframe_len;
    }

    // `decode_channel_transform` (one or two channels).
    bool decode_channel_transform(BitReader& gb) {
        num_chgroups_ = 0;
        if (nb_channels_ > 1) {
            std::size_t remaining_channels = channels_for_cur_subframe_;
            if (gb.get_bits1() != 0) return false;
            while (remaining_channels != 0 && num_chgroups_ < channels_for_cur_subframe_) {
                ChannelGroup group{};
                group.transform_band = chgroup_[num_chgroups_].transform_band;
                group.decorrelation_matrix = chgroup_[num_chgroups_].decorrelation_matrix;
                std::size_t data_count = 0;
                group.num_channels = remaining_channels;
                for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
                    const std::size_t channel_idx = channel_indexes_for_cur_subframe_[i];
                    if (!channel_[channel_idx].grouped) {
                        group.channel_data[data_count] = channel_idx;
                        data_count += 1;
                    }
                    channel_[channel_idx].grouped = true;
                }

                if (group.num_channels == 2) {
                    if (gb.get_bits1() != 0) {
                        if (gb.get_bits1() != 0) return false;
                    } else {
                        group.transform = true;
                        group.decorrelation_matrix = {1.0f, -1.0f, 1.0f, 1.0f};
                    }
                }

                if (group.transform) {
                    if (gb.get_bits1() == 0) {
                        for (std::size_t b = 0; b < num_bands_; ++b)
                            group.transform_band[b] = static_cast<std::uint8_t>(gb.get_bits1());
                    } else {
                        std::fill_n(group.transform_band.begin(), num_bands_, std::uint8_t{1});
                    }
                }
                remaining_channels -= group.num_channels;
                chgroup_[num_chgroups_] = group;
                num_chgroups_ += 1;
            }
        }
        return true;
    }

    // `decode_coeffs` with `ff_wma_run_level_decode`.
    void decode_coeffs(BitReader& gb, std::size_t c) {
        static constexpr std::array<std::uint32_t, 16> FVAL_TAB{
            0x0000'0000, 0x3f80'0000, 0x4000'0000, 0x4040'0000, 0x4080'0000, 0x40a0'0000,
            0x40c0'0000, 0x40e0'0000, 0x4100'0000, 0x4110'0000, 0x4120'0000, 0x4130'0000,
            0x4140'0000, 0x4150'0000, 0x4160'0000, 0x4170'0000,
        };
        const Codes& tables = codes();
        const auto vlctable = static_cast<std::size_t>(gb.get_bits1());
        const Vlc& vlc = tables.coef[vlctable];
        const std::span<const std::uint16_t> run = vlctable != 0 ? std::span<const std::uint16_t>(COEF1_RUN)
                                                                  : std::span<const std::uint16_t>(COEF0_RUN);
        const std::span<const float> level =
            vlctable != 0 ? std::span<const float>(COEF1_LEVEL) : std::span<const float>(COEF0_LEVEL);
        const std::size_t subframe_len = subframe_len_;
        const bool transmit_num_vec_coeffs = transmit_num_vec_coeffs_;
        Channel& ci = channel_[c];
        const std::size_t base = ci.coeffs;
        const std::size_t num_vec_coeffs = std::size_t{ci.num_vec_coeffs};
        bool rl_mode = false;
        std::size_t cur_coeff = 0;
        std::size_t num_zeros = 0;

        while ((transmit_num_vec_coeffs || !rl_mode) && cur_coeff + 3 < num_vec_coeffs) {
            std::array<std::uint32_t, 4> vals{};
            const std::int32_t idx = tables.vec4.decode(gb);
            if (idx < 0) {
                for (std::size_t i = 0; i < 4; i += 2) {
                    const std::int32_t idx2 = tables.vec2.decode(gb);
                    if (idx2 < 0) {
                        auto v0 = static_cast<std::uint32_t>(tables.vec1.decode(gb));
                        if (static_cast<std::int32_t>(v0) == HUFF_VEC1_SIZE - 1) v0 = v0 + get_large_val(gb);
                        auto v1 = static_cast<std::uint32_t>(tables.vec1.decode(gb));
                        if (static_cast<std::int32_t>(v1) == HUFF_VEC1_SIZE - 1) v1 = v1 + get_large_val(gb);
                        vals[i] = std::bit_cast<std::uint32_t>(static_cast<float>(v0));
                        vals[i + 1] = std::bit_cast<std::uint32_t>(static_cast<float>(v1));
                    } else {
                        vals[i] = FVAL_TAB[static_cast<std::size_t>(idx2 >> 4) & 0xF];
                        vals[i + 1] = FVAL_TAB[static_cast<std::size_t>(idx2) & 0xF];
                    }
                }
            } else {
                vals[0] = FVAL_TAB[static_cast<std::size_t>(idx >> 12) & 0xF];
                vals[1] = FVAL_TAB[static_cast<std::size_t>(idx >> 8) & 0xF];
                vals[2] = FVAL_TAB[static_cast<std::size_t>(idx >> 4) & 0xF];
                vals[3] = FVAL_TAB[static_cast<std::size_t>(idx) & 0xF];
            }

            for (const std::uint32_t value : vals) {
                if (value != 0) {
                    const std::uint32_t sign = gb.get_bits1() - 1u;
                    ci.out[base + cur_coeff] = std::bit_cast<float>(value ^ (sign << 31));
                    num_zeros = 0;
                } else {
                    ci.out[base + cur_coeff] = 0.f;
                    num_zeros += 1;
                    rl_mode |= num_zeros > (subframe_len >> 8);
                }
                cur_coeff += 1;
            }
        }

        if (cur_coeff < subframe_len) {
            std::fill(ci.out.begin() + static_cast<std::ptrdiff_t>(base + cur_coeff),
                      ci.out.begin() + static_cast<std::ptrdiff_t>(base + subframe_len), 0.f);
            const std::size_t coef_mask = subframe_len - 1;
            std::size_t offset = cur_coeff;
            while (offset < subframe_len) {
                const std::int32_t code = vlc.decode(gb);
                if (code > 1) {
                    offset += std::size_t{run[static_cast<std::size_t>(code)]};
                    const std::uint32_t sign = gb.get_bits1() - 1u;
                    ci.out[base + (offset & coef_mask)] = std::bit_cast<float>(
                        std::bit_cast<std::uint32_t>(level[static_cast<std::size_t>(code)]) ^ (sign & 0x8000'0000u));
                } else if (code == 1) {
                    break;
                } else {
                    const auto level_value = static_cast<std::int32_t>(get_large_val(gb));
                    if (gb.get_bits1() != 0) {
                        if (gb.get_bits1() != 0) {
                            if (gb.get_bits1() != 0) return;
                            offset += static_cast<std::size_t>(gb.get_bits(esc_len_)) + 4;
                        } else {
                            offset += static_cast<std::size_t>(gb.get_bits(2)) + 1;
                        }
                    }
                    const std::int32_t sign = static_cast<std::int32_t>(gb.get_bits1()) - 1;
                    ci.out[base + (offset & coef_mask)] = static_cast<float>((level_value ^ sign) - sign);
                }
                offset += 1;
            }
        }
    }

    // `decode_scale_factors`.
    bool decode_scale_factors(BitReader& gb) {
        const Codes& tables = codes();
        for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
            const std::size_t c = channel_indexes_for_cur_subframe_[i];
            const std::size_t num_bands = num_bands_;
            const std::size_t table_idx = table_idx_;
            const auto sf_offsets = sf_offsets_[table_idx][channel_[c].table_idx];
            Channel& chan = channel_[c];
            chan.scale_factors = chan.scale_factor_idx == 0 ? 1 : 0;
            const std::size_t sf = chan.scale_factors;

            if (chan.reuse_sf) {
                for (std::size_t b = 0; b < num_bands; ++b)
                    chan.saved_scale_factors[sf][b] =
                        chan.saved_scale_factors[chan.scale_factor_idx][static_cast<std::size_t>(sf_offsets[b])];
            }

            if (chan.cur_subframe == 0 || gb.get_bits1() != 0) {
                if (chan.reuse_sf) {
                    std::size_t b = 0;
                    while (b < num_bands) {
                        const std::int32_t idx = tables.sf_rl.decode(gb);
                        std::size_t skip;
                        std::int32_t val;
                        std::int32_t sign;
                        if (idx == 0) {
                            const std::uint32_t code = gb.get_bits(14);
                            val = static_cast<std::int32_t>(code >> 6);
                            sign = static_cast<std::int32_t>(code & 1) - 1;
                            skip = static_cast<std::size_t>((code & 0x3f) >> 1);
                        } else if (idx == 1) {
                            break;
                        } else {
                            skip = std::size_t{SCALE_RL_RUN[static_cast<std::size_t>(idx)]};
                            val = std::int32_t{SCALE_RL_LEVEL[static_cast<std::size_t>(idx)]};
                            sign = static_cast<std::int32_t>(gb.get_bits1()) - 1;
                        }
                        b += skip;
                        if (b >= num_bands) return false;
                        chan.saved_scale_factors[sf][b] += (val ^ sign) - sign;
                        b += 1;
                    }
                } else {
                    chan.scale_factor_step = static_cast<std::int32_t>(gb.get_bits(2)) + 1;
                    std::int32_t val = 45 / chan.scale_factor_step;
                    for (std::size_t b = 0; b < num_bands; ++b) {
                        val += tables.sf.decode(gb);
                        chan.saved_scale_factors[sf][b] = val;
                    }
                }
                chan.scale_factor_idx = chan.scale_factor_idx == 0 ? 1 : 0;
                chan.table_idx = table_idx;
                chan.reuse_sf = true;
            }

            chan.max_scale_factor = chan.saved_scale_factors[sf][0];
            for (std::size_t b = 1; b < num_bands; ++b)
                chan.max_scale_factor = std::max(chan.max_scale_factor, chan.saved_scale_factors[sf][b]);
        }
        return true;
    }

    // `inverse_channel_transform`.
    void inverse_channel_transform() {
        const auto sfb = sfb_offsets_[table_idx_];
        for (std::size_t g = 0; g < num_chgroups_; ++g) {
            const ChannelGroup group = chgroup_[g];
            if (!group.transform) continue;
            const std::size_t num_channels = group.num_channels;
            for (std::size_t b = 0; b < num_bands_; ++b) {
                const auto start = static_cast<std::size_t>(sfb[b]);
                const std::size_t end = std::min(static_cast<std::size_t>(sfb[b + 1]), subframe_len_);
                if (group.transform_band[b] == 1) {
                    for (std::size_t y = start; y < end; ++y) {
                        std::array<float, MAX_CHANNELS> data{};
                        for (std::size_t k = 0; k < num_channels; ++k) {
                            const std::size_t ch = group.channel_data[k];
                            data[k] = channel_[ch].out[channel_[ch].coeffs + y];
                        }
                        std::size_t mat = 0;
                        for (std::size_t k = 0; k < num_channels; ++k) {
                            const std::size_t ch = group.channel_data[k];
                            float sum = 0.f;
                            for (std::size_t v = 0; v < num_channels; ++v) {
                                sum += data[v] * group.decorrelation_matrix[mat];
                                mat += 1;
                            }
                            const std::size_t coeffs = channel_[ch].coeffs;
                            channel_[ch].out[coeffs + y] = sum;
                        }
                    }
                } else if (nb_channels_ == 2) {
                    for (std::size_t k = 0; k < 2; ++k) {
                        const std::size_t ch = group.channel_data[k];
                        const std::size_t coeffs = channel_[ch].coeffs;
                        for (std::size_t y = coeffs + start; y < coeffs + end; ++y) channel_[ch].out[y] *= 181.0f / 128.0f;
                    }
                }
            }
        }
    }

    // `wmapro_window`: `vector_fmul_window` over the previous block's tail.
    void wmapro_window() {
        const Codes& tables = codes();
        for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
            const std::size_t c = channel_indexes_for_cur_subframe_[i];
            Channel& chan = channel_[c];
            auto winlen = static_cast<std::size_t>(chan.prev_block_len);
            std::size_t start = chan.coeffs - (winlen >> 1);
            if (subframe_len_ < winlen) {
                start += (winlen - subframe_len_) >> 1;
                winlen = subframe_len_;
            }
            const auto& window = tables.windows[av_log2(static_cast<std::uint32_t>(winlen)) - BLOCK_MIN_BITS];
            const std::size_t len = winlen >> 1;
            const std::size_t dst = start + len;
            for (std::size_t step = 0; step < len; ++step) {
                const std::size_t j = len - 1 - step;
                const std::ptrdiff_t ii = static_cast<std::ptrdiff_t>(step) - static_cast<std::ptrdiff_t>(len);
                const auto at_i = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(dst) + ii);
                const float s0 = chan.out[at_i];
                const float s1 = chan.out[dst + j];
                const float wi = window[static_cast<std::size_t>(static_cast<std::ptrdiff_t>(len) + ii)];
                const float wj = window[len + j];
                chan.out[at_i] = s0 * wj - s1 * wi;
                chan.out[dst + j] = s0 * wi + s1 * wj;
            }
            chan.prev_block_len = static_cast<std::int32_t>(subframe_len_);
        }
    }

    // `decode_subframe` (the Rust Result<(), ()>: false for Err).
    bool decode_subframe(BitReader& gb) {
        std::size_t offset = SAMPLES_PER_FRAME;
        std::size_t subframe_len = SAMPLES_PER_FRAME;
        auto total_samples = static_cast<std::ptrdiff_t>(SAMPLES_PER_FRAME * nb_channels_);
        bool transmit_coeffs = false;

        for (auto& chan : channel_) {
            chan.grouped = false;
            if (offset > std::size_t{chan.decoded_samples}) {
                offset = std::size_t{chan.decoded_samples};
                subframe_len = std::size_t{chan.subframe_len[chan.cur_subframe]};
            }
        }

        channels_for_cur_subframe_ = 0;
        for (std::size_t i = 0; i < channel_.size(); ++i) {
            Channel& chan = channel_[i];
            const std::size_t cur_subframe = chan.cur_subframe;
            total_samples -= static_cast<std::ptrdiff_t>(chan.decoded_samples);
            if (offset == std::size_t{chan.decoded_samples} && subframe_len == std::size_t{chan.subframe_len[cur_subframe]}) {
                total_samples -= static_cast<std::ptrdiff_t>(chan.subframe_len[cur_subframe]);
                chan.decoded_samples = static_cast<std::uint16_t>(chan.decoded_samples + chan.subframe_len[cur_subframe]);
                channel_indexes_for_cur_subframe_[channels_for_cur_subframe_] = i;
                channels_for_cur_subframe_ += 1;
            }
        }

        if (total_samples == 0) parsed_all_subframes_ = true;

        table_idx_ = static_cast<std::size_t>(av_log2(static_cast<std::uint32_t>(SAMPLES_PER_FRAME / subframe_len)));
        num_bands_ = num_sfb_[table_idx_];

        offset += SAMPLES_PER_FRAME >> 1;
        for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
            const std::size_t c = channel_indexes_for_cur_subframe_[i];
            channel_[c].coeffs = offset;
        }

        subframe_len_ = subframe_len;
        esc_len_ = av_log2(static_cast<std::uint32_t>(subframe_len) - 1) + 1;

        if (gb.get_bits1() != 0) {
            auto num_fill_bits = static_cast<std::size_t>(gb.get_bits(2));
            if (num_fill_bits == 0) {
                const std::uint32_t len = gb.get_bits(4);
                num_fill_bits = static_cast<std::size_t>(gb.get_bitsz(len)) + 1;
            }
            if (gb.position() + num_fill_bits > num_saved_bits_) return false;
            gb.skip_bits(num_fill_bits);
        }

        if (gb.get_bits1() != 0) return false;

        if (!decode_channel_transform(gb)) return false;

        for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
            const std::size_t c = channel_indexes_for_cur_subframe_[i];
            channel_[c].transmit_coefs = gb.get_bits1() != 0;
            if (channel_[c].transmit_coefs) transmit_coeffs = true;
        }

        if (transmit_coeffs) {
            std::int32_t quant_step = (90 * BITS_PER_SAMPLE) >> 4;
            transmit_num_vec_coeffs_ = gb.get_bits1() != 0;
            if (transmit_num_vec_coeffs_) {
                const std::uint32_t num_bits = av_log2(static_cast<std::uint32_t>((subframe_len_ + 3) / 4)) + 1;
                for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
                    const std::size_t c = channel_indexes_for_cur_subframe_[i];
                    const auto num_vec_coeffs = static_cast<std::size_t>(gb.get_bits(num_bits) << 2);
                    if (num_vec_coeffs > subframe_len_) return false;
                    channel_[c].num_vec_coeffs = static_cast<std::uint16_t>(num_vec_coeffs);
                }
            } else {
                for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
                    const std::size_t c = channel_indexes_for_cur_subframe_[i];
                    channel_[c].num_vec_coeffs = static_cast<std::uint16_t>(subframe_len_);
                }
            }
            std::int32_t step = gb.get_sbits(6);
            quant_step += step;
            if (step == -32 || step == 31) {
                const std::int32_t sign = (step == 31 ? 1 : 0) - 1;
                std::int32_t quant = 0;
                while (gb.position() + 5 < num_saved_bits_) {
                    step = static_cast<std::int32_t>(gb.get_bits(5));
                    if (step != 31) break;
                    quant += 31;
                }
                quant_step += ((quant + step) ^ sign) - sign;
            }

            if (channels_for_cur_subframe_ == 1) {
                const std::size_t c = channel_indexes_for_cur_subframe_[0];
                channel_[c].quant_step = quant_step;
            } else {
                const std::uint32_t modifier_len = gb.get_bits(3);
                for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
                    const std::size_t c = channel_indexes_for_cur_subframe_[i];
                    channel_[c].quant_step = quant_step;
                    if (gb.get_bits1() != 0) {
                        if (modifier_len != 0)
                            channel_[c].quant_step += static_cast<std::int32_t>(gb.get_bits(modifier_len)) + 1;
                        else
                            channel_[c].quant_step += 1;
                    }
                }
            }

            if (!decode_scale_factors(gb)) return false;
        }

        for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
            const std::size_t c = channel_indexes_for_cur_subframe_[i];
            if (channel_[c].transmit_coefs && gb.position() < num_saved_bits_) {
                decode_coeffs(gb, c);
            } else {
                const std::size_t coeffs = channel_[c].coeffs;
                std::fill_n(channel_[c].out.begin() + static_cast<std::ptrdiff_t>(coeffs), subframe_len, 0.f);
            }
        }

        if (transmit_coeffs) {
            const Codes& tables = codes();
            const Imdct& imdct = tables.imdct[av_log2(static_cast<std::uint32_t>(subframe_len)) - BLOCK_MIN_BITS];
            inverse_channel_transform();
            const auto sfb = sfb_offsets_[table_idx_];
            for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
                const std::size_t c = channel_indexes_for_cur_subframe_[i];
                Channel& chan = channel_[c];
                const auto sf = chan.saved_scale_factors[chan.scale_factors];
                for (std::size_t b = 0; b < num_bands_; ++b) {
                    const std::size_t end = std::min(static_cast<std::size_t>(sfb[b + 1]), subframe_len_);
                    const std::int32_t exp = chan.quant_step - (chan.max_scale_factor - sf[b]) * chan.scale_factor_step;
                    const auto quant = static_cast<float>(std::pow(10.0, static_cast<double>(exp) / 20.0));
                    const auto start = static_cast<std::size_t>(sfb[b]);
                    for (std::size_t k = start; k < end; ++k) tmp_[k] = chan.out[chan.coeffs + k] * quant;
                }
                const std::size_t coeffs = chan.coeffs;
                imdct.half(std::span<float>(chan.out.data() + coeffs, subframe_len),
                           std::span<const float>(tmp_.data(), subframe_len));
            }
        }

        wmapro_window();

        for (std::size_t i = 0; i < channels_for_cur_subframe_; ++i) {
            const std::size_t c = channel_indexes_for_cur_subframe_[i];
            if (channel_[c].cur_subframe >= channel_[c].num_subframes) return false;
            channel_[c].cur_subframe += 1;
        }
        return true;
    }
};

} // namespace skate3::viewer::audio::rwac::xma
