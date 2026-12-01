// `NFSMixShape` (0x829ca4d0-0x829cae08) and the millibel/Q15 conversions the mixer inlines at every
// use: `Q15todB` is a `cntlzw` switch over 15 bands of `g_Q15todBXForm` (anything outside
// 1..=0x7FFF gives -10000), `dBToQ15` a `divw` switch over 16 octaves of `g_dBToQ15XForm`.
// C++ port of skate2-audio `nicotine/shape.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../rwac_math.hpp"
#include "tables.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace skate3::viewer::audio::rwac::nicotine {

// Rust's i32 `wrapping_*` operations (two's complement, no undefined overflow).
inline std::int32_t wrapping_add(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}
inline std::int32_t wrapping_sub(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) - static_cast<std::uint32_t>(b));
}
inline std::int32_t wrapping_mul(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b));
}
inline std::int32_t wrapping_neg(std::int32_t a) { return static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(a)); }
inline std::int32_t wrapping_shl(std::int32_t a, std::uint32_t shift) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) << (shift & 31u));
}

// `fctiwz`: truncate toward zero, saturating; NaN converts to 0x80000000.
inline std::int32_t fctiwz(float value) { return rwac::fctiwz(value); }

// The inlined Q15 to millibel conversion (default -10000).
inline std::int32_t q15_to_db(std::int32_t q15) {
    const auto value = static_cast<std::uint32_t>(q15);
    const auto zeros = static_cast<std::uint32_t>(std::countl_zero(value));
    std::uint32_t index{};
    if (zeros >= 17 && zeros <= 22) {
        index = (value - (1u << (31 - zeros))) >> (22 - zeros);
    } else if (zeros >= 23 && zeros <= 31) {
        const auto shift = zeros - 22;
        index = (value << shift) + (1u << shift) - 1 - 512;
    } else {
        return -10000;
    }
    return Q15_TO_DB[index] - 602 * (static_cast<std::int32_t>(zeros) - 16);
}

// The inlined millibel to Q15 conversion (`g_dBToQ15XForm[601 + dB % 602] >> (dB / -602)`, 0 past
// 15 octaves). Callers only pass values at or below 0.
inline std::int32_t db_to_q15(std::int32_t db) {
    const std::int32_t octaves = db / -602;
    if (!(octaves >= 0 && octaves <= 15)) {
        return 0;
    }
    const auto index = static_cast<std::size_t>(601 + db % 602);
    return index < DB_TO_Q15.size() ? DB_TO_Q15[index] >> octaves : 0;
}

inline std::int32_t cos_at(std::int32_t index) {
    return index >= 0 && static_cast<std::size_t>(index) < COS_TABLE.size() ? COS_TABLE[static_cast<std::size_t>(index)] : 0;
}

inline std::int32_t fraction(std::int32_t q15) { return (wrapping_shl(q15, 9) & 0x3C00) | 0x3FF; }

// `GetCurveOutput` 0x829cab60. Odd tables mirror the even one below them.
inline std::int32_t curve_output(std::int32_t table_in, std::int32_t q15_in) {
    std::int32_t table = table_in, q15 = q15_in;
    for (;;) {
        switch (table) {
        case 0: {
            const std::int32_t index = q15 >> 6;
            if (!(index >= 0 && index < 511)) {
                return 0;
            }
            const std::int32_t low = cos_at(index);
            if (low == 0) {
                return 0;
            }
            return low + (wrapping_mul(cos_at(index + 1) - low, fraction(q15)) >> 15);
        }
        case 2: {
            const std::int32_t value = curve_output(0, q15);
            return wrapping_mul(value, value) >> 15;
        }
        case 4: {
            const std::int32_t index = 511 - (q15 >> 6);
            const std::int32_t low = 0x7FFF - cos_at(index);
            const std::int32_t high = 0x7FFF - cos_at(index + 1);
            return (wrapping_mul(high - low, fraction(q15)) >> 15) + low;
        }
        case 6: {
            const std::int32_t value = curve_output(4, q15);
            return wrapping_mul(value, value) >> 15;
        }
        case 8:
            return wrapping_sub(0x7FFF, q15);
        case 1:
        case 3:
        case 5:
        case 7:
        case 9:
            table -= 1;
            q15 = wrapping_sub(0x7FFF, q15);
            break;
        default:
            return 0;
        }
    }
}

// `GetAzimShapeOutput` 0x829cad00: both distances go through `etable1`; the second table id is
// passed but never read. (`near` / `far` are `near_value` / `far_value` here: <windows.h> defines
// `near` and `far` as empty macros.)
inline std::int32_t azim_shape_output(std::int32_t table, const std::array<std::int32_t, 2>& distances, std::int32_t mix_ratio) {
    const std::int32_t near_value = curve_output(table, distances[0]);
    const std::int32_t far_value = mix_ratio == 0 ? 0x7FFF : curve_output(table, distances[1]);
    const std::int32_t twice = wrapping_shl(mix_ratio, 1);
    return (wrapping_mul(wrapping_sub(0x7FFF, twice), near_value) >> 15) + (wrapping_mul(twice, far_value) >> 15);
}

// `GetFloatCurveOutput` 0x829cadb0.
inline float float_curve_output(std::int32_t table, float t) {
    return static_cast<float>(curve_output(table, fctiwz(t * 32767.0f))) * std::bit_cast<float>(0x3800'0100u);
}

// `GetPitchMultFromCents` 0x829caa30.
inline float pitch_mult_from_cents(std::int32_t cents_in) {
    const bool negative = cents_in < 0;
    std::int32_t cents = cents_in;
    float octaves = 1.0f;
    if (cents >= 1200) {
        const std::uint32_t count = static_cast<std::uint32_t>(cents) / 1200;
        cents = wrapping_sub(cents, static_cast<std::int32_t>(count * 1200u));
        for (std::uint32_t k = 0; k < count; ++k) {
            octaves *= 2.0f;
        }
    }
    if (cents <= -1200) {
        const std::uint32_t count = static_cast<std::uint32_t>(wrapping_sub(-1200, cents)) / 1200 + 1;
        cents = wrapping_add(cents, static_cast<std::int32_t>(count * 1200u));
        for (std::uint32_t k = 0; k < count; ++k) {
            octaves *= 2.0f;
        }
    }
    if (negative) {
        const std::int32_t positive = wrapping_neg(cents);
        const float semitone = 1.0f / PITCH_SEMITONE[static_cast<std::size_t>(positive / 100)];
        return semitone / octaves * (1.0f / PITCH_CENT[static_cast<std::size_t>(positive % 100)]);
    }
    return PITCH_CENT[static_cast<std::size_t>(cents % 100)] * PITCH_SEMITONE[static_cast<std::size_t>(cents / 100)] * octaves;
}

// `GetIntPitchMultFromCents` 0x829cad68: 4.12 fixed point of a 16-bit cents value.
inline std::int32_t int_pitch_mult_from_cents(std::uint16_t cents) {
    return fctiwz(pitch_mult_from_cents(static_cast<std::int32_t>(static_cast<std::int16_t>(cents))) * 4096.0f);
}

// `GetCentsFromPitchMult` 0x829ca4d0.
inline std::int32_t cents_from_pitch_mult(float ratio) {
    if (ratio > 1.0f) {
        const std::int32_t db = q15_to_db(fctiwz(32767.0f / ratio));
        return fctiwz(static_cast<float>(db) * std::bit_cast<float>(0xbfff'1fc4u));
    }
    const std::int32_t db = q15_to_db(fctiwz(ratio * 32767.0f));
    return fctiwz(static_cast<float>(db) * std::bit_cast<float>(0x3fff'1fc4u));
}

} // namespace skate3::viewer::audio::rwac::nicotine
