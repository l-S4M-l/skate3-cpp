// Floating-point helpers with the Xbox 360's rounding, shared by the RenderWare Audio Core port.
// C++ port of skate2-audio `math.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). Addresses are TU3 / Skate 2 debug-xex facts as
// that source records them.
#pragma once

#include <cmath>
#include <cstdint>

namespace skate3::viewer::audio::rwac {

// `fmadds` / `vmaddfp`: a * b + c rounded once to f32 (std::fmaf is the single-rounded fused op).
inline float fmadd(float a, float b, float c) { return std::fmaf(a, b, c); }

// `fnmsubs` / `vnmsubfp`: -(a * b - c) rounded once.
inline float fnmsub(float a, float b, float c) { return std::fmaf(-a, b, c); }

// The compiler's float-to-int round used throughout RWAC: (int)(x + 0.5) for x >= 0, (int)(x - 0.5)
// otherwise, computed in f32 and truncated.
// Rust's `as i32` from a float: truncate, saturate out of range, NaN -> 0.
inline std::int32_t as_i32(float x) {
    if (std::isnan(x)) return 0;
    if (x >= 2147483648.f) return INT32_MAX;
    if (x <= -2147483648.f) return INT32_MIN;
    return static_cast<std::int32_t>(x);
}
inline std::int32_t as_i32(double x) {
    if (std::isnan(x)) return 0;
    if (x >= 2147483648.0) return INT32_MAX;
    if (x <= -2147483648.0) return INT32_MIN;
    return static_cast<std::int32_t>(x);
}

inline std::int32_t round_half_away(float x) {
    return x < 0.f ? as_i32(x - 0.5f) : as_i32(x + 0.5f);
}

// `fctiwz`: truncate toward zero with the PPC saturation (NaN -> INT_MIN, out of range saturates).
inline std::int32_t fctiwz(float x) {
    if (std::isnan(x)) return INT32_MIN;
    return as_i32(x);
}

// The MSVC CRT rand() the Xbox 360 libraries call: seed = seed * 214013 + 2531011, bits 16..30.
// The game shares one generator across every caller.
struct CrtRand {
    std::uint32_t seed{1};
    std::int32_t rand() {
        seed = seed * 214013u + 2531011u;
        return static_cast<std::int32_t>((seed >> 16) & 0x7FFFu);
    }
};

} // namespace skate3::viewer::audio::rwac
