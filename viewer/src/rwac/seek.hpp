// `rw::audio::core::SeekTableParser` and `Unpack0`: where to start decoding to reach a sample.
// C++ port of skate2-audio `rwac/seek.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The Rust module `seek` is namespace `rwac::seek`.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace skate3::viewer::audio::rwac::seek {

// `Unpack0::UnpackUInt32` 0x82c0e1f0: 1 to 5 byte unsigned varint; returns (value, bytes).
inline std::pair<std::uint32_t, std::size_t> unpack_uint32(std::span<const std::uint8_t> src) {
    const auto b = [&](std::size_t i) -> std::uint32_t { return i < src.size() ? src[i] : 0u; };
    const std::uint32_t b0 = b(0);
    if (b0 < 0xC0) return {b0, 1};
    if (b0 < 0xF0) return {(((b0 << 8) | b(1)) & 0x3FFFu) + 192u, 2};
    if (b0 < 0xFC) return {(((b0 << 16) | (b(1) << 8) | b(2)) & 0x0F'FFFFu) + 12480u, 3};
    if (b0 < 0xFF)
        return {((((b(1) << 16) | (b(2) << 8) | b(3)) & 0x3FF'FFFFu) | ((b0 << 24) & 0x300'0000u)) + 798'912u, 4};
    return {(b(1) << 24) | (b(2) << 16) | (b(3) << 8) | b(4), 5};
}

// `Unpack0::UnpackInt32` 0x82be2fa8: zig-zag style signed varint (bit 0 of the last byte is
// the sign, value `-1 - v` when set); returns (value, bytes).
inline std::pair<std::int32_t, std::size_t> unpack_int32(std::span<const std::uint8_t> src) {
    const auto b = [&](std::size_t i) -> std::uint32_t { return i < src.size() ? src[i] : 0u; };
    const std::uint32_t b0 = b(0);
    std::uint32_t value;
    std::uint32_t sign;
    std::size_t len;
    if (b0 < 0xC0) {
        value = b0 >> 1;
        sign = b0 & 1;
        len = 1;
    } else if (b0 < 0xF0) {
        const std::uint32_t v = (b0 << 8) | b(1);
        value = ((v >> 1) & 0xFFFF'9FFFu) + 96u;
        sign = b(1) & 1;
        len = 2;
    } else if (b0 < 0xFC) {
        const std::uint32_t v = (((b(1) | (b0 << 8)) << 8) & 0xFF0F'FFFFu) | b(2);
        value = (v >> 1) + 6240u;
        sign = b(2) & 1;
        len = 3;
    } else if (b0 < 0xFF) {
        const std::uint32_t high = (b0 << 16) & 0x30000u;
        const std::uint32_t v = (((((b(1) << 8) | b(2)) & 0x3FFFFu) | high) << 8) | (b(3) & 0xFEu);
        value = (v >> 1) + 393'216u + 6240u;
        sign = b(3) & 1;
        len = 4;
    } else {
        return {static_cast<std::int32_t>((b(1) << 24) | (b(2) << 16) | (b(3) << 8) | b(4)), 5};
    }
    const auto signed_value = static_cast<std::int32_t>(value);
    return {sign != 0 ? static_cast<std::int32_t>(0xFFFF'FFFFu - static_cast<std::uint32_t>(signed_value)) : signed_value, len};
}

// `PackedColumnReader`: run-length coded deltas; all columns share one byte cursor.
struct Column {
    std::int32_t prev{0};
    std::int32_t run_remaining{0};
    bool like_run{false};

    std::int32_t next(std::span<const std::uint8_t> data, std::size_t& cursor) {
        const auto read = [&](std::size_t& at) {
            const auto [v, n] = unpack_int32(at <= data.size() ? data.subspan(at) : std::span<const std::uint8_t>{});
            at += n;
            return v;
        };
        if (run_remaining <= 0) {
            const std::int32_t k = read(cursor);
            run_remaining = static_cast<std::int32_t>(static_cast<std::uint32_t>(k) + 1u);
            like_run = true;
            if (k < 0) {
                like_run = false;
                run_remaining = static_cast<std::int32_t>(1u - static_cast<std::uint32_t>(k));
            }
            if (like_run) prev = static_cast<std::int32_t>(static_cast<std::uint32_t>(prev) + static_cast<std::uint32_t>(read(cursor)));
        }
        if (!like_run) prev = static_cast<std::int32_t>(static_cast<std::uint32_t>(prev) + static_cast<std::uint32_t>(read(cursor)));
        run_remaining -= 1;
        return prev;
    }
};

// The result of `SeekTableParser::Parse` 0x82bea880.
struct SeekPosition {
    std::int32_t decoder_skip{0};
    std::int32_t stream_skip{0};
    std::int32_t player_skip{0};
    std::uint32_t chunk_offset{0};
    // Offset of this chunk's seek data within the table.
    std::optional<std::size_t> seek_data{};
    std::int32_t seek_data_version{0};
    bool is_new_feed_chunk{false};
    friend bool operator==(const SeekPosition&, const SeekPosition&) = default;
};

struct Parser {
    // (accumulated bytes, seek data bytes, samples) and one chunk row.
    using Acc = std::tuple<std::uint32_t, std::size_t, std::int32_t>;
    using Row = std::tuple<std::int32_t, std::int32_t, std::int32_t, std::int32_t>;

    std::int32_t latency;
    std::optional<std::size_t> seek_data;
    SeekPosition out;

    // Applies one chunk record; true when `sample` lies before its end.
    bool record(std::int32_t sample, std::int32_t target, Acc acc, Row row) {
        const auto [acc_bytes, acc_seek, acc_samples] = acc;
        const auto [unused, seek_bytes, samples, new_feed] = row;
        (void)unused;
        if ((acc_samples <= target && target < samples + acc_samples) || new_feed == 1) {
            out.seek_data = seek_bytes != 0 && seek_data ? std::optional<std::size_t>(*seek_data + acc_seek) : std::nullopt;
            out.stream_skip = acc_samples;
            const std::int32_t player_skip = std::min(sample - acc_samples, latency);
            out.player_skip = player_skip;
            out.chunk_offset = acc_bytes;
            out.decoder_skip = sample - player_skip - acc_samples;
            out.is_new_feed_chunk = new_feed == 1;
        }
        return sample < samples + acc_samples;
    }

    // `ParseChunkSection0` 0x82be7618 (16-byte records) and `ParseChunkSection1` 0x82be8c90
    // (packed columns). Returns true on failure.
    bool sections(std::span<const std::uint8_t> table, std::size_t start, bool packed, std::int32_t sample) {
        const std::int32_t target = std::max(sample - latency, 0);
        Acc acc{0u, 0u, 0};
        std::array<Column, 4> columns{};
        std::size_t cursor = start;
        std::size_t index = 0;
        const auto read_row = [&](std::size_t& row_cursor, std::size_t& row_index) -> Row {
            if (packed) {
                const std::int32_t c0 = columns[0].next(table, row_cursor);
                const std::int32_t c1 = columns[1].next(table, row_cursor);
                const std::int32_t c2 = columns[2].next(table, row_cursor);
                const std::int32_t c3 = columns[3].next(table, row_cursor);
                return {c0, c1, c2, c3};
            }
            const std::size_t at = start + row_index * 16;
            row_index += 1;
            const auto word = [&](std::size_t o) -> std::int32_t {
                if (at + o + 4 > table.size()) return -1;
                return static_cast<std::int32_t>((std::uint32_t{table[at + o]} << 24) | (std::uint32_t{table[at + o + 1]} << 16) |
                                                 (std::uint32_t{table[at + o + 2]} << 8) | std::uint32_t{table[at + o + 3]});
            };
            return {word(0), word(4), word(8), word(12)};
        };
        Row row = read_row(cursor, index);
        if (std::get<2>(row) < 0) return true;
        for (;;) {
            if (record(sample, target, acc, row)) return false;
            std::get<0>(acc) = std::get<0>(acc) + static_cast<std::uint32_t>(std::get<0>(row));
            std::get<1>(acc) += static_cast<std::size_t>(std::max(std::get<1>(row), 0));
            std::get<2>(acc) = static_cast<std::int32_t>(static_cast<std::uint32_t>(std::get<2>(acc)) +
                                                         static_cast<std::uint32_t>(std::get<2>(row)));
            row = read_row(cursor, index);
            if (std::get<2>(row) < 0) return true;
        }
    }
};

// `SeekTableParser::Parse` 0x82bea880 for the first chunk that holds `sample`.
inline SeekPosition parse(std::span<const std::uint8_t> table, std::int32_t sample) {
    const auto byte = [&](std::size_t i) -> std::uint8_t { return i < table.size() ? table[i] : std::uint8_t{0}; };
    const auto word = [&](std::size_t i) -> std::uint32_t {
        if (i + 4 > table.size()) return 0;
        return (std::uint32_t{table[i]} << 24) | (std::uint32_t{table[i + 1]} << 16) | (std::uint32_t{table[i + 2]} << 8) |
               std::uint32_t{table[i + 3]};
    };
    const std::uint8_t format = byte(0);
    const std::int32_t version = std::int32_t{static_cast<std::uint8_t>(byte(1) & 0xF)};
    const std::uint8_t packed = static_cast<std::uint8_t>(byte(1) >> 4);
    const std::int32_t latency = static_cast<std::int32_t>((std::uint32_t{byte(2)} << 8) | std::uint32_t{byte(3)});
    Parser parser{latency, std::nullopt, SeekPosition{}};
    parser.out.seek_data_version = version;
    bool failed;
    switch (format) {
    case 0: {
        const auto offset = static_cast<std::size_t>(word(4));
        parser.seek_data = offset != 0 ? std::optional<std::size_t>(offset) : std::nullopt;
        failed = packed > 1 || parser.sections(table, 8, packed == 1, sample);
        break;
    }
    case 1: {
        const auto section = static_cast<std::size_t>(word(4));
        const auto offset = static_cast<std::size_t>(word(8));
        parser.seek_data = offset != 0 ? std::optional<std::size_t>(offset) : std::nullopt;
        failed = packed > 1 || parser.sections(table, section, packed == 1, sample);
        break;
    }
    default: failed = true; break;
    }
    if (failed) {
        parser.out.seek_data = std::nullopt;
        parser.out.stream_skip = 0;
        parser.out.decoder_skip = 0;
        parser.out.chunk_offset = 0;
        parser.out.seek_data_version = 0;
    }
    return parser.out;
}

} // namespace skate3::viewer::audio::rwac::seek
