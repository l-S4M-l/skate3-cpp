// EAAC sample headers ("SNR", `SndPlayer1::UnpackHeader` 0x82bf2390) read with
// `rw::audio::core::BitGetter` (most significant bit first).
// C++ port of skate2-audio `formats/snr.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace skate3::viewer::audio::rwac {

class BitGetter {
    std::span<const std::uint8_t> data;
    std::size_t position_{0};

public:
    explicit BitGetter(std::span<const std::uint8_t> bytes) : data(bytes) {}

    // `BitGetter::GetBits`, up to 32 bits.
    std::uint32_t get(std::uint32_t count) {
        std::uint32_t value = 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t at = position_ >> 3;
            const std::uint8_t byte = at < data.size() ? data[at] : std::uint8_t{0};
            value = (value << 1) | static_cast<std::uint32_t>((byte >> (7 - (position_ & 7))) & 1);
            position_ += 1;
        }
        return value;
    }

    std::size_t position() const { return position_; }
};

// `SndPlayer1::GetFileInfo` 0x82bf20a0.
struct FileInfo {
    std::uint8_t codec{};
    std::uint8_t channels{};
    std::uint32_t sample_rate{};
    std::uint32_t num_samples{};
    friend bool operator==(const FileInfo&, const FileInfo&) = default;
};

inline FileInfo file_info(std::span<const std::uint8_t> data) {
    if (!data.empty() && data[0] == static_cast<std::uint8_t>('H'))
        data = data.size() >= 4 ? data.subspan(4) : std::span<const std::uint8_t>{};
    BitGetter bits(data);
    bits.get(4);
    const auto codec = static_cast<std::uint8_t>(bits.get(4));
    const auto channels = static_cast<std::uint8_t>(static_cast<std::uint8_t>(bits.get(6)) + 1);
    const auto sample_rate = bits.get(18);
    bits.get(3);
    const auto num_samples = bits.get(29);
    return FileInfo{codec, channels, sample_rate, num_samples};
}

} // namespace skate3::viewer::audio::rwac
