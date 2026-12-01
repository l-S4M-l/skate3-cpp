// SPDX-License-Identifier: GPL-3.0-only
// ==== xex reader ==== The LZX decoder the XEX2 loader needs (skate3/xex/xex_image.hpp, research/XEX_READER.md).
//
// Microsoft LZX as the Xbox 360 executables use it, written for this project from the format:
//   bit stream   16-bit little-endian words read most significant bit first (a 32-bit buffer topped up a word at a time);
//                two zero bytes may be read past the end, as the reference decoder allows
//   stream       1 bit: E8 translation header (with 32 bits of file size when set); then blocks of
//                {type 3 bits, size 24 bits} that run on across 32 KiB output frames; the input re-aligns to a 16-bit word
//                at every frame end
//   block 1/2    verbatim / aligned offset: (aligned: 8 x 3-bit aligned-offset code lengths), main code lengths 0-255 and
//                256-(256 + 8 x position slots) and 249 length code lengths, each part through its own 20-symbol pretree
//                (17 = 4+4b zeros, 18 = 20+5b zeros, 19 = 4+1b copies of the next symbol, 0-16 = (old - n) mod 17); the
//                lengths carry over from block to block
//   block 3      uncompressed: align (1-16 bits), R0 R1 R2 as 12 bytes LE, the raw bytes, a pad byte after an odd size
//   matches      symbol - 256 = slot << 3 | length header; header 7 adds a length-code symbol; length + 2; slots 0-2 are the
//                repeated offsets R0 R1 R2 (1 and 2 swap with R0), others position_base - 2 + extra bits (aligned blocks:
//                the low 3 bits from the aligned code when there are 3 or more extra bits)
// A match may not cross a block or frame end, run past the window end, or reach before the stream start beyond the reference.
#include "skate3/xex/xex_image.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>

namespace skate3::xex {
namespace {
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("XEX: LZX " + what); }

constexpr std::uint32_t kFrameSize = 32768;
constexpr unsigned kChars = 256;
constexpr unsigned kLengthSymbols = 249;
constexpr unsigned kMaxMainSymbols = kChars + 50 * 8;
// A pretree run may write up to 51 entries past its part. Those writes are kept (the next part reads them as its old lengths).
constexpr unsigned kRunSlack = 64;
constexpr std::array<unsigned, 7> kPositionSlots{30, 32, 34, 36, 38, 42, 50}; // window bits 15..21

struct SlotTables {
    std::array<std::uint8_t, 51> extra{};
    std::array<std::uint32_t, 51> base{};
    SlotTables() {
        // extra bits 0,0,0,0,1,1,2,2,...,16,16,17,17,17...; position_base the running sum of 1 << extra
        for (unsigned i = 0, j = 0; i < 51; i += 2) {
            extra[i] = static_cast<std::uint8_t>(j);
            if (i + 1 < 51) extra[i + 1] = static_cast<std::uint8_t>(j);
            if (i != 0 && j < 17) ++j;
        }
        for (unsigned i = 0, j = 0; i < 51; ++i) {
            base[i] = j;
            j += 1u << extra[i];
        }
    }
};
const SlotTables& slot_tables() {
    static const SlotTables tables;
    return tables;
}

class BitReader {
public:
    explicit BitReader(std::span<const std::uint8_t> input) : input_(input) {}
    std::uint8_t byte() {
        if (pos_ < input_.size()) return input_[pos_++];
        if (padding_ < 2) {
            ++padding_;
            return 0;
        }
        fail("stream ran out of input");
    }
    void ensure(unsigned n) {
        while (left_ < n) {
            const std::uint32_t b0 = byte(), b1 = byte();
            buffer_ |= ((b1 << 8) | b0) << (16 - left_);
            left_ += 16;
        }
    }
    std::uint32_t peek(unsigned n) const { return buffer_ >> (32 - n); }
    void remove(unsigned n) {
        buffer_ = n >= 32 ? 0 : buffer_ << n;
        left_ -= n;
    }
    std::uint32_t read(unsigned n) {
        if (n == 0) return 0;
        ensure(n);
        const auto value = peek(n);
        remove(n);
        return value;
    }
    // Before an uncompressed block's header bytes: drop 1-16 bits (a whole word when already aligned).
    void align_for_raw() {
        if (left_ == 0) ensure(16);
        left_ = 0;
        buffer_ = 0;
    }
    // At a frame end: continue at the next 16-bit word of the stream.
    void align_frame() {
        if (left_ > 0) ensure(16);
        if (left_ & 15) remove(left_ & 15);
    }
private:
    std::span<const std::uint8_t> input_;
    std::size_t pos_ = 0;
    unsigned padding_ = 0;
    std::uint32_t buffer_ = 0;
    unsigned left_ = 0;
};

// Canonical Huffman code, codes assigned shortest first and by symbol within a length, read most significant bit first.
class Huffman {
public:
    // False when the lengths over-subscribe the code or leave it incomplete. All-zero lengths give an empty code: allowed,
    // but decoding from it fails.
    bool build(const std::uint8_t* lengths, unsigned symbols) {
        count_.fill(0);
        fast_.fill(0);
        sorted_.clear();
        for (unsigned i = 0; i < symbols; ++i) {
            if (lengths[i] > 16) return false;
            ++count_[lengths[i]];
        }
        count_[0] = 0;
        empty_ = true;
        for (unsigned len = 1; len <= 16; ++len) empty_ = empty_ && count_[len] == 0;
        if (empty_) return true;
        int left = 1;
        for (unsigned len = 1; len <= 16; ++len) {
            left = left * 2 - count_[len];
            if (left < 0) return false;
        }
        if (left != 0) return false;
        std::array<unsigned, 18> next{};
        for (unsigned len = 1; len <= 16; ++len) next[len + 1] = next[len] + count_[len];
        sorted_.resize(next[17]);
        for (unsigned i = 0; i < symbols; ++i)
            if (lengths[i]) sorted_[next[lengths[i]]++] = static_cast<std::uint16_t>(i);
        unsigned code = 0, index = 0;
        for (unsigned len = 1; len <= kFastBits; ++len) {
            for (unsigned k = 0; k < count_[len]; ++k, ++code, ++index) {
                const unsigned first = code << (kFastBits - len), span = 1u << (kFastBits - len);
                for (unsigned e = 0; e < span; ++e)
                    fast_[first + e] = static_cast<std::uint16_t>((sorted_[index] << 5) | len);
            }
            code <<= 1;
        }
        return true;
    }
    bool empty() const { return empty_; }
    unsigned decode(BitReader& bits) const {
        if (empty_) fail("symbol needed from an empty code");
        bits.ensure(16);
        const std::uint32_t top = bits.peek(16);
        if (const auto entry = fast_[top >> (16 - kFastBits)]) {
            bits.remove(entry & 31);
            return entry >> 5;
        }
        int code = 0, first = 0, index = 0;
        for (unsigned len = 1; len <= 16; ++len) {
            code |= static_cast<int>((top >> (16 - len)) & 1);
            const int count = count_[len];
            if (code - first < count) {
                bits.remove(len);
                return sorted_[static_cast<std::size_t>(index + code - first)];
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        fail("bad Huffman code");
    }
private:
    static constexpr unsigned kFastBits = 10;
    bool empty_ = true;
    std::array<std::uint16_t, 17> count_{};
    std::vector<std::uint16_t> sorted_;
    std::array<std::uint16_t, 1u << kFastBits> fast_{}; // (symbol << 5) | length; 0 = a longer code
};

// One tree part's code lengths through its own pretree, as deltas from the lengths already there.
void read_lengths(BitReader& bits, std::uint8_t* lengths, unsigned capacity, unsigned first, unsigned last) {
    std::array<std::uint8_t, 20> pre_lengths{};
    for (auto& length : pre_lengths) length = static_cast<std::uint8_t>(bits.read(4));
    Huffman pretree;
    if (!pretree.build(pre_lengths.data(), 20)) fail("bad pretree");
    const auto delta = [&](unsigned x, unsigned symbol) {
        int value = static_cast<int>(lengths[x]) - static_cast<int>(symbol);
        if (value < 0) value += 17;
        return static_cast<std::uint8_t>(value);
    };
    for (unsigned x = first; x < last;) {
        unsigned symbol = pretree.decode(bits), run = 1;
        std::uint8_t value = 0;
        if (symbol == 17) run = bits.read(4) + 4;
        else if (symbol == 18) run = bits.read(5) + 20;
        else if (symbol == 19) {
            run = bits.read(1) + 4;
            symbol = pretree.decode(bits);
            if (symbol > 16) fail("bad pretree run");
            value = delta(x, symbol);
        } else value = delta(x, symbol);
        if (x + run > capacity) fail("code-length run past its table");
        while (run--) lengths[x++] = value;
    }
}
} // namespace

std::vector<std::uint8_t> lzx_decompress(std::span<const std::uint8_t> input, std::size_t output_size, std::uint32_t window_size,
                                         std::span<const std::uint8_t> reference) {
    unsigned window_bits = 0;
    while (window_bits < 32 && (1ull << window_bits) < window_size) ++window_bits;
    if (window_size == 0 || (1ull << window_bits) != window_size || window_bits < 15 || window_bits > 21)
        fail("window size " + std::to_string(window_size) + " unsupported");
    if (reference.size() > window_size) fail("reference larger than the window");
    const auto& tables = slot_tables();
    const unsigned main_symbols = kChars + kPositionSlots[window_bits - 15] * 8;

    std::vector<std::uint8_t> window(window_size, 0);
    std::uint32_t reference_size = 0;
    if (!reference.empty()) {
        std::memcpy(window.data() + (window_size - reference.size()), reference.data(), reference.size());
        reference_size = window_size;
    }
    std::vector<std::uint8_t> output(output_size);
    BitReader bits(input);
    std::array<std::uint8_t, kMaxMainSymbols + kRunSlack> main_lengths{};
    std::array<std::uint8_t, kLengthSymbols + kRunSlack> length_lengths{};
    std::array<std::uint8_t, 8> aligned_lengths{};
    Huffman main_code, length_code, aligned_code;
    std::uint32_t r0 = 1, r1 = 1, r2 = 1;
    unsigned block_type = 0;
    std::uint32_t block_length = 0, block_remaining = 0;
    bool header_read = false;

    std::size_t offset = 0;        // output bytes before this frame
    std::uint32_t window_pos = 0;  // the frame starts here
    while (offset < output_size) {
        if (!header_read) {
            if (bits.read(1)) {
                const std::uint32_t high = bits.read(16), low = bits.read(16);
                if ((high << 16 | low) != 0) fail("E8 translation is not used by Xbox 360 executables");
            }
            header_read = true;
        }
        const std::uint32_t frame_size = static_cast<std::uint32_t>(std::min<std::size_t>(kFrameSize, output_size - offset));
        const std::uint32_t frame_start = window_pos, frame_end = window_pos + frame_size;
        if (frame_end > window_size) fail("frame past the window end");
        while (window_pos < frame_end) {
            if (block_remaining == 0) {
                if (block_type == 3 && (block_length & 1)) bits.byte();
                block_type = bits.read(3);
                const std::uint32_t high = bits.read(16), low = bits.read(8);
                block_length = block_remaining = high << 8 | low;
                switch (block_type) {
                case 2:
                    for (auto& length : aligned_lengths) length = static_cast<std::uint8_t>(bits.read(3));
                    if (!aligned_code.build(aligned_lengths.data(), 8)) fail("bad aligned-offset code");
                    [[fallthrough]];
                case 1:
                    read_lengths(bits, main_lengths.data(), static_cast<unsigned>(main_lengths.size()), 0, kChars);
                    read_lengths(bits, main_lengths.data(), static_cast<unsigned>(main_lengths.size()), kChars, main_symbols);
                    if (!main_code.build(main_lengths.data(), main_symbols)) fail("bad main code");
                    read_lengths(bits, length_lengths.data(), static_cast<unsigned>(length_lengths.size()), 0, kLengthSymbols);
                    if (!length_code.build(length_lengths.data(), kLengthSymbols)) fail("bad length code");
                    break;
                case 3: {
                    bits.align_for_raw();
                    std::array<std::uint32_t, 3> repeats{};
                    for (auto& repeat : repeats) {
                        repeat = 0;
                        for (unsigned i = 0; i < 4; ++i) repeat |= static_cast<std::uint32_t>(bits.byte()) << (8 * i);
                    }
                    r0 = repeats[0];
                    r1 = repeats[1];
                    r2 = repeats[2];
                    break;
                }
                default: fail("bad block type " + std::to_string(block_type));
                }
            }
            const std::uint32_t run = std::min(block_remaining, frame_end - window_pos), run_start = window_pos;
            if (block_type == 3) {
                for (std::uint32_t i = 0; i < run; ++i) window[window_pos++] = bits.byte();
            } else {
                const std::uint32_t run_end = window_pos + run;
                while (window_pos < run_end) {
                    unsigned symbol = main_code.decode(bits);
                    if (symbol < kChars) {
                        window[window_pos++] = static_cast<std::uint8_t>(symbol);
                        continue;
                    }
                    symbol -= kChars;
                    std::uint32_t length = symbol & 7;
                    if (length == 7) length += length_code.decode(bits);
                    length += 2;
                    std::uint32_t distance = 0;
                    const unsigned slot = symbol >> 3;
                    if (slot == 0) distance = r0;
                    else if (slot == 1) {
                        distance = r1;
                        r1 = r0;
                        r0 = distance;
                    } else if (slot == 2) {
                        distance = r2;
                        r2 = r0;
                        r0 = distance;
                    } else {
                        unsigned extra = slot >= 36 ? 17 : tables.extra[slot];
                        distance = tables.base[slot] - 2;
                        if (block_type == 2) {
                            if (extra > 3) {
                                distance += bits.read(extra - 3) << 3;
                                distance += aligned_code.decode(bits);
                            } else if (extra == 3) distance += aligned_code.decode(bits);
                            else if (extra > 0) distance += bits.read(extra);
                            else distance = 1;
                        } else distance += bits.read(extra);
                        r2 = r1;
                        r1 = r0;
                        r0 = distance;
                    }
                    if (std::uint64_t{window_pos} + length > window_size) fail("match runs past the window end");
                    std::uint32_t source = 0;
                    if (distance > window_pos) {
                        // Wraps to the window end: older output, or the reference bytes before the stream start.
                        if (distance > offset && distance - window_pos > reference_size) fail("match before the stream start");
                        const std::uint32_t back = distance - window_pos;
                        if (back > window_size) fail("match distance past the window");
                        source = window_size - back;
                    } else source = window_pos - distance;
                    for (std::uint32_t i = 0; i < length; ++i) {
                        window[window_pos++] = window[source++];
                        if (source == window_size) source = 0;
                    }
                }
            }
            const std::uint32_t produced = window_pos - run_start;
            if (produced > block_remaining) fail("match runs past the block end");
            block_remaining -= produced;
        }
        if (window_pos != frame_end) fail("match runs past the frame end");
        bits.align_frame();
        std::memcpy(output.data() + offset, window.data() + frame_start, frame_size);
        offset += frame_size;
        if (window_pos == window_size) window_pos = 0;
    }
    return output;
}

} // namespace skate3::xex
