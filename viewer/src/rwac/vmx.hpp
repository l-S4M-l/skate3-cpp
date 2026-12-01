// The VMX128 operation sequences the audio game code compiles its vector math to.
//
// `vrsqrtefp` and `vrefp` seeds are the exact reciprocal (square root), the same convention as
// the physics port (`refine_drive_reciprocal_sqrt`); the Newton steps after them, which decide
// the result, are the native fused sequences. `vmsum3fp` is `(x + y) + z` of rounded products.
// C++ port of skate2-audio `vmx.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace skate3::viewer::audio::rwac::vmx {

// `rw::math::vpu::Vector3` (the `w` lane is carried, never read).
using Vec3 = std::array<float, 4>;

inline constexpr Vec3 ZERO{0.f, 0.f, 0.f, 0.f};

[[nodiscard]] inline Vec3 sub(Vec3 a, Vec3 b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]};
}

[[nodiscard]] inline Vec3 scale(Vec3 a, float s) {
    return {a[0] * s, a[1] * s, a[2] * s, a[3] * s};
}

// `vmsum3fp128`.
[[nodiscard]] inline float dot3(Vec3 a, Vec3 b) {
    const float x = a[0] * b[0];
    const float y = a[1] * b[1];
    const float z = a[2] * b[2];
    return (x + y) + z;
}

// Two `vrsqrtefp` Newton steps: `y += (y / 2) * (1 - x * y * y)`, each fused.
[[nodiscard]] inline float rsqrt(float squared) {
    float y = 1.f / std::sqrt(squared);
    for (int step = 0; step < 2; ++step) {
        const float residual = std::fmaf(-squared, y * y, 1.f);
        y = std::fmaf(y * 0.5f, residual, y);
    }
    return y;
}

// Two `vrefp` Newton steps: `y += y * (1 - y * d)`, each fused.
[[nodiscard]] inline float recip(float d) {
    float y = 1.f / d;
    for (int step = 0; step < 2; ++step) {
        const float residual = std::fmaf(-y, d, 1.f);
        y = std::fmaf(y, residual, y);
    }
    return y;
}

// `x * rsqrt(x)` with the `vcmpeqfp`/`vsel` zero guard: the length for a squared length.
[[nodiscard]] inline float length_from_squared(float squared) {
    const float length = squared * rsqrt(squared);
    return squared == 0.f ? 0.f : length;
}

// `Vector3::Magnitude` (guarded).
[[nodiscard]] inline float length(Vec3 a) {
    return length_from_squared(dot3(a, a));
}

// Unguarded normalisation (`v * rsqrt(|v|^2)`): a zero vector becomes NaN, as natively.
[[nodiscard]] inline Vec3 normalize_unguarded(Vec3 a) {
    return scale(a, rsqrt(dot3(a, a)));
}

// `vmaxfp`: NaN when either input is NaN.
[[nodiscard]] inline float vmax(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    return a > b || (a == b && !std::signbit(a)) ? a : b;
}

// `vminfp`: NaN when either input is NaN.
[[nodiscard]] inline float vmin(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    return a < b || (a == b && std::signbit(a)) ? a : b;
}

// `XMVectorACos` 0x824b0278 (XNA Math, Cody and Waite) on one lane.
[[nodiscard]] inline float xm_acos(float v) {
    constexpr float ONE_PLUS_EPSILON = std::bit_cast<float>(0x3f800001u);
    constexpr std::array<std::uint32_t, 4> C0{0xbd6dd42du, 0xbed65553u, 0x3e663246u, 0x400b1889u};
    constexpr std::array<std::uint32_t, 4> C1{0x3f1dd7b6u, 0x408980bdu, 0xbf983f2fu, 0xc0d1360eu};
    constexpr std::array<std::uint32_t, 4> C2{0xbfaf4418u, 0xc08f6ad9u, 0x3fb58485u, 0x40af6ad8u};
    constexpr float PI = std::bit_cast<float>(0x40490fdbu);
    std::array<float, 4> c0{}, c1{}, c2{};
    for (std::size_t i = 0; i < 4; ++i) {
        c0[i] = std::bit_cast<float>(C0[i]);
        c1[i] = std::bit_cast<float>(C1[i]);
        c2[i] = std::bit_cast<float>(C2[i]);
    }
    const float abs = std::bit_cast<float>(std::bit_cast<std::uint32_t>(v) & 0x7FFFFFFFu);
    const float v2 = v * v;
    const float one_minus = ONE_PLUS_EPSILON - abs;
    const float abs3 = v2 * abs;
    const float rest = std::fmaf(-abs, v, v);
    std::array<float, 4> p{};
    for (std::size_t i = 0; i < 4; ++i) p[i] = std::fmaf(std::fmaf(c0[i], abs, c1[i]), abs, c2[i]);
    const float y0 = 1.f / std::sqrt(one_minus);
    const float half_x = one_minus * 0.5f;
    const float half_pi = PI * 0.5f;
    const float residual = std::fmaf(-half_x, y0 * y0, 0.5f);
    const float upper = std::fmaf(p[2], abs3, p[3]);
    const float lower = std::fmaf(p[0], abs3, p[1]);
    const float y1 = std::fmaf(y0, residual, y0);
    const float a = v * upper;
    const float b = rest * lower;
    return half_pi - std::fmaf(b, y1, a);
}

} // namespace skate3::viewer::audio::rwac::vmx
