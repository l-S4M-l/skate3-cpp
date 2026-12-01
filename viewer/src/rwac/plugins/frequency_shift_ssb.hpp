// `rw::audio::core::FrequencyShiftSsb` (`CreateInstance` 0x82bf5da0, `Process` 0x82bf5e98):
// single-sideband frequency shift of channel 0 by the shift attribute (Hz), from two all-pass
// paths 90 degrees apart.
//
// The constructor parameter 1.0 adds a `Fir64` band-pass ahead of the shift; that path is not
// ported (the skateboard voices construct with 0.0), so `FrequencyShiftSsb::create` refuses it.
// C++ port of skate2-audio `rwac/plugins/frequency_shift_ssb.rs` (Wispp's Skate 2 Rust port,
// GPL-3.0; license retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"
#include "iir2.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace skate3::viewer::audio::rwac {

// The module-private items of frequency_shift_ssb.rs.
namespace frequency_shift_ssb {

inline constexpr float TWO_PI = std::bit_cast<float>(0x40C90FDBu);
// `__real_3e22f983` (1 / 2 pi).
inline constexpr float INV_TWO_PI = std::bit_cast<float>(0x3E22F983u);

constexpr Coefficients coefficients(const std::array<std::uint32_t, 5>& bits) {
    return Coefficients{
        std::bit_cast<float>(bits[0]), std::bit_cast<float>(bits[1]), std::bit_cast<float>(bits[2]),
        std::bit_cast<float>(bits[3]), std::bit_cast<float>(bits[4]),
    };
}

// `sPath1PhaseShiftCoefficients0/1` 0x8300ce28 and `sPath2PhaseShiftCoefficients0/1` 0x8300ce50.
inline constexpr std::array<Coefficients, 2> PATH1{
    coefficients({0xBFF620C5, 0x3F6C7469, 0x3F6C7469, 0xBFF620C5, 0x3F800000}),
    coefficients({0xBECDB811, 0xBE5A43B1, 0xBE5A43B1, 0xBECDB811, 0x3F800000}),
};
inline constexpr std::array<Coefficients, 2> PATH2{
    coefficients({0xBFFBDFCD, 0x3F77C5D9, 0x3F77C5D9, 0xBFFBDFCD, 0x3F800000}),
    coefficients({0xBFA1A207, 0x3EB1E001, 0x3EB1E001, 0xBFA1A207, 0x3F800000}),
};

// `fnmsubs`: -(a * c - b) with one rounding.
inline float fnmsubs(float a, float c, float b) { return -std::fmaf(a, c, -b); }

} // namespace frequency_shift_ssb

class FrequencyShiftSsb : public PlugIn {
    // +0x30, +0x40: path 1's sections; +0x50, +0x60: path 2's.
    std::array<Iir2, 2> path1{};
    std::array<Iir2, 2> path2{};
    // +0xF4: the oscillator phase.
    float phase{0.f};
    // +0xFC: the shift of the band-pass coefficients (written every frame).
    float last_shift{-100000.f};

    FrequencyShiftSsb(VoiceCore& core, std::uint8_t input_channels, std::uint8_t output_channels)
        : PlugIn(descs::FREQUENCY_SHIFT_SSB, input_channels, output_channels) {
        base.latency_samples = 0.f;
        core.decay_samples += 690.f - base.decay_samples;
        base.decay_samples = 690.f;
    }

public:
    // `CreateInstance` with a constructor other than 1.0: 690 decay samples, no latency. nullptr
    // for 1.0 (the band-pass path).
    static std::unique_ptr<FrequencyShiftSsb> create(VoiceCore& core, float constructor, std::uint8_t input_channels,
                                                     std::uint8_t output_channels) {
        if (constructor == 1.f) return nullptr;
        return std::unique_ptr<FrequencyShiftSsb>(new FrequencyShiftSsb(core, input_channels, output_channels));
    }

    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        using frequency_shift_ssb::PATH1;
        using frequency_shift_ssb::PATH2;
        using frequency_shift_ssb::TWO_PI;
        std::array<float, FRAME_SAMPLES> input{};
        const std::span<const float> current = services.mixer.current(0);
        std::copy(current.begin(), current.end(), input.begin());
        std::array<float, FRAME_SAMPLES> stage{}, real{}, imaginary{};
        path1[0].filter(stage, input, PATH1[0]);
        path1[1].filter(real, stage, PATH1[1]);
        path2[0].filter(stage, input, PATH2[0]);
        path2[1].filter(imaginary, stage, PATH2[1]);
        const float shift = base.attr(0);
        const float step = (shift / services.mixer.params_sample_rate) * TWO_PI;
        const std::span<float> out = services.mixer.scratch(0);
        const std::size_t n = std::min(out.size(), real.size());
        for (std::size_t i = 0; i < n; ++i) {
            const float re = real[i];
            const float im = imaginary[i];
            const float sin = static_cast<float>(std::sin(static_cast<double>(phase)));
            const float cos = static_cast<float>(std::cos(static_cast<double>(phase)));
            const float quadrature = im * sin;
            phase += step;
            out[i] = std::fmaf(re, cos, -quadrature);
        }
        const float turns = static_cast<float>(fctiwz(phase * frequency_shift_ssb::INV_TWO_PI));
        phase = frequency_shift_ssb::fnmsubs(turns, TWO_PI, phase);
        services.mixer.swap();
        last_shift = shift;
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
