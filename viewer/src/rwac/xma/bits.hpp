// Bit reader and writer with the semantics of FFmpeg's checked GetBitContext and
// PutBitContext (libavcodec/get_bits.h, put_bits.h): big-endian, most significant bit
// first; reads past the end return zero bits and the position stops 8 bits past the end.
// C++ port of skate2-xma `src/bits.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The skate2-xma crate itself is LGPL-2.1-or-later, like
// the FFmpeg code it derives from:
// Copyright (c) 2004 Michael Niedermayer
// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace skate3::viewer::audio::rwac::xma {

class BitReader {
    std::span<const std::uint8_t> data_;
    std::size_t index_;
    std::size_t size_in_bits_;
    std::size_t size_in_bits_plus8_;

    std::uint32_t bit(std::size_t position) const {
        const std::size_t byte = position >> 3;
        if (byte >= data_.size()) return 0;
        return static_cast<std::uint32_t>((data_[byte] >> (7 - (position & 7))) & 1u);
    }

    std::uint32_t peek(std::uint32_t count) const {
        if (count == 0) return 0;
        return show_bits32() >> (32 - count);
    }

public:
    BitReader(std::span<const std::uint8_t> data, std::size_t size_in_bits)
        : data_(data), index_(0), size_in_bits_(size_in_bits), size_in_bits_plus8_(size_in_bits + 8) {}

    std::uint32_t show_bits(std::uint32_t count) const { return peek(count); }

    // The next 32 bits, left aligned (for VLC lookup).
    std::uint32_t show_bits32() const {
        const std::size_t byte = index_ >> 3;
        if (byte + 5 <= data_.size()) {
            const std::uint64_t word = (std::uint64_t{data_[byte]} << 56) | (std::uint64_t{data_[byte + 1]} << 48) |
                                       (std::uint64_t{data_[byte + 2]} << 40) | (std::uint64_t{data_[byte + 3]} << 32) |
                                       (std::uint64_t{data_[byte + 4]} << 24);
            return static_cast<std::uint32_t>((word << (index_ & 7)) >> 32);
        }
        std::uint32_t value = 0;
        for (std::size_t offset = 0; offset < 32; ++offset) value = (value << 1) | bit(index_ + offset);
        return value;
    }

    std::uint32_t get_bits(std::uint32_t count) {
        const std::uint32_t value = peek(count);
        skip_bits(static_cast<std::size_t>(count));
        return value;
    }

    std::uint32_t get_bits1() { return get_bits(1); }

    // `get_sbits`: a two's complement field.
    std::int32_t get_sbits(std::uint32_t count) {
        const std::uint32_t value = get_bits(count);
        return static_cast<std::int32_t>(value << (32 - count)) >> (32 - count);
    }

    // `get_bitsz`: zero bits read as 0.
    std::uint32_t get_bitsz(std::uint32_t count) { return count == 0 ? 0 : get_bits(count); }

    void skip_bits(std::size_t count) { index_ = std::min(index_ + count, size_in_bits_plus8_); }

    std::size_t position() const { return index_; }

    std::ptrdiff_t bits_left() const {
        return static_cast<std::ptrdiff_t>(size_in_bits_) - static_cast<std::ptrdiff_t>(index_);
    }

    std::span<const std::uint8_t> data() const { return data_; }
};

// Big-endian bit writer over a fixed buffer (`PutBitContext` with `ff_copy_bits`).
class BitWriter {
public:
    std::vector<std::uint8_t> buffer;

private:
    std::size_t count_;

public:
    explicit BitWriter(std::size_t bytes) : buffer(bytes, 0), count_(0) {}

    void reset() { count_ = 0; }

    std::size_t count() const { return count_; }

    void put_bits(std::uint32_t count, std::uint32_t value) {
        for (std::uint32_t offset = count; offset-- > 0;) {
            const std::uint32_t bit = (value >> offset) & 1u;
            const std::size_t byte = count_ >> 3;
            const unsigned shift = static_cast<unsigned>(7 - (count_ & 7));
            if (byte < buffer.size()) {
                auto& slot = buffer[byte];
                slot = static_cast<std::uint8_t>((slot & ~(1u << shift)) | (bit << shift));
            }
            count_ += 1;
        }
    }

    // `ff_copy_bits`: the first `length` bits of `source`, zero past its end.
    void copy_bits(std::span<const std::uint8_t> source, std::size_t length) {
        const std::size_t words = length >> 4;
        const auto bits = static_cast<std::uint32_t>(length & 15);
        const auto read16 = [&](std::size_t index) -> std::uint32_t {
            const std::uint32_t high = index < source.size() ? source[index] : 0;
            const std::uint32_t low = index + 1 < source.size() ? source[index + 1] : 0;
            return (high << 8) | low;
        };
        for (std::size_t word = 0; word < words; ++word) put_bits(16, read16(2 * word));
        if (bits != 0) put_bits(bits, read16(2 * words) >> (16 - bits));
    }
};

} // namespace skate3::viewer::audio::rwac::xma
