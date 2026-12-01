// `rw::math::Random` 0x82bc34d0 / `SeedRandom` 0x82bc34e0: a six-word add-with-carry generator.
// `Sk8AppMan::InitApp` seeds it from the time base (`mftb`), so its sequence differs every run;
// the audio port seeds its own instance the same way.
// C++ port of skate2-audio `random.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace skate3::viewer::audio::rwac {

struct RwRandomTestAccess;

// `rw::math::sSeedArray`.
class RwRandom {
    std::array<std::uint32_t, 6> seed;

    friend struct RwRandomTestAccess;

public:
    // `SeedRandom(s)`.
    [[nodiscard]] explicit RwRandom(std::uint32_t s)
        : seed{
              s + 0xF22D0E56u,
              s + 0x883126E9u,
              s + 0xC624DD2Fu,
              s + 0x0702C49Cu,
              s + 0x9E353F7Du,
              s + 0x6FDF3B64u,
          } {}

    // `RandomImpl` 0x82bc33a8.
    std::uint32_t next_u32() {
        auto& s = seed;
        const std::uint32_t sum = s[4] + s[5];
        const bool overflow = sum < s[4];
        s[4] = sum;
        std::uint32_t carry = overflow ? 1u : 0u;
        // Each step adds the previous word and the carry, carrying out when the result does
        // not exceed the added word (with a carry in) or is below it.
        const auto step = [](std::uint32_t& word, std::uint32_t previous, std::uint32_t& carry_) {
            const std::uint32_t value = previous + carry_ + word;
            carry_ = (value < previous || (value == previous && carry_ != 0)) ? 1u : 0u;
            word = value;
        };
        std::uint32_t previous = s[4];
        step(s[3], previous, carry);
        previous = s[3];
        step(s[2], previous, carry);
        previous = s[2];
        step(s[1], previous, carry);
        const std::uint32_t result = s[0] + s[1] + carry;
        s[0] = result;
        s[5] = s[5] + 1u;
        if (s[5] != 0) {
            return result;
        }
        for (std::size_t index = 4; index >= 1; --index) {
            s[index] = s[index] + 1u;
            if (s[index] != 0) {
                return result;
            }
        }
        s[0] = result + 1u;
        return s[0];
    }

    // `Random() % count + start` as the native `divwu`/`mullw`/`subf` sequence; a zero count
    // (the native `twllei` trap) yields `start`.
    std::int32_t range(std::int32_t start, std::uint32_t count) {
        const std::uint32_t value = next_u32();
        if (count == 0) {
            return start;
        }
        return static_cast<std::int32_t>((value % count) + static_cast<std::uint32_t>(start));
    }
};

} // namespace skate3::viewer::audio::rwac
