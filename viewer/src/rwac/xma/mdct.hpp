// The half-length inverse MDCT of FFmpeg's `ff_imdct_half_c` (libavcodec/mdct_template.c):
// pre-rotation, an n/4-point inverse complex FFT, post-rotation. For a full transform of
// size n with coefficients X[0..n/2) the output is the middle half of
//     y[i] = -scale * sum_k X[k] * cos(pi * (2i + 1 + n/2) * (2k + 1) / (2n)),  i in 0..n,
// that is y[n/4..3n/4).
// C++ port of skate2-xma `src/mdct.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The skate2-xma crate itself is LGPL-2.1-or-later, like
// the FFmpeg code it derives from:
// Copyright (c) 2002 Fabrice Bellard
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Float policy: plain f32 products and sums as the Rust writes them (no fused multiply-add); the project
// compiles with /fp:strict (MSVC) or -ffp-contract=off, which keeps them unfused.
#pragma once

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace skate3::viewer::audio::rwac::xma {

struct Complex {
    float re{};
    float im{};
};

class InverseFft {
    std::vector<std::size_t> reverse_;
    std::vector<Complex> twiddle_;

public:
    explicit InverseFft(std::size_t n) {
        const auto bits = static_cast<unsigned>(std::countr_zero(n));
        reverse_.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            // `i.reverse_bits() >> (usize::BITS - bits)`: the low `bits` bits of i reversed.
            std::size_t reversed = 0;
            for (unsigned b = 0; b < bits; ++b) reversed |= ((i >> b) & 1u) << (bits - 1 - b);
            reverse_.push_back(bits == 0 ? 0 : reversed);
        }
        twiddle_.reserve(n / 2);
        for (std::size_t k = 0; k < n / 2; ++k) {
            const double angle = 2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n);
            twiddle_.push_back(Complex{static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))});
        }
    }

    // `z[m] = sum_k x[k] * exp(+2 pi i k m / n)`, unnormalised.
    void run(std::span<const Complex> input, std::span<Complex> output) const {
        const std::size_t n = input.size();
        for (std::size_t index = 0; index < n; ++index) output[reverse_[index]] = input[index];
        std::size_t len = 2;
        while (len <= n) {
            const std::size_t half = len / 2;
            const std::size_t step = n / len;
            for (std::size_t base = 0; base < n; base += len) {
                for (std::size_t j = 0; j < half; ++j) {
                    const Complex w = twiddle_[j * step];
                    const Complex u = output[base + j];
                    const Complex x = output[base + j + half];
                    const Complex v{x.re * w.re - x.im * w.im, x.re * w.im + x.im * w.re};
                    output[base + j] = Complex{u.re + v.re, u.im + v.im};
                    output[base + j + half] = Complex{u.re - v.re, u.im - v.im};
                }
            }
            len *= 2;
        }
    }
};

class Imdct {
    std::size_t n_;
    std::vector<float> tcos_;
    std::vector<float> tsin_;
    InverseFft fft_;

public:
    // `ff_mdct_init(s, nbits, 1, scale)`.
    Imdct(std::uint32_t nbits, double scale) : n_(std::size_t{1} << nbits), fft_(n_ >> 2) {
        const std::size_t n = n_;
        const std::size_t n4 = n >> 2;
        const double theta = 1.0 / 8.0 + (scale < 0.0 ? static_cast<double>(n4) : 0.0);
        scale = std::sqrt(std::abs(scale));
        tcos_.reserve(n4);
        tsin_.reserve(n4);
        for (std::size_t i = 0; i < n4; ++i) {
            const double alpha = 2.0 * std::numbers::pi * (static_cast<double>(i) + theta) / static_cast<double>(n);
            tcos_.push_back(static_cast<float>(-std::cos(alpha) * scale));
            tsin_.push_back(static_cast<float>(-std::sin(alpha) * scale));
        }
    }

    // `imdct_half`: `n/2` coefficients in, `n/2` samples out.
    void half(std::span<float> output, std::span<const float> input) const {
        const std::size_t n2 = n_ >> 1;
        const std::size_t n4 = n_ >> 2;
        const std::size_t n8 = n_ >> 3;
        std::vector<Complex> rotated(n4);
        for (std::size_t k = 0; k < n4; ++k) {
            const float in1 = input[2 * k];
            const float in2 = input[n2 - 1 - 2 * k];
            rotated[k] = Complex{in2 * tcos_[k] - in1 * tsin_[k], in2 * tsin_[k] + in1 * tcos_[k]};
        }
        std::vector<Complex> z(n4);
        fft_.run(rotated, z);
        for (std::size_t k = 0; k < n8; ++k) {
            const Complex a = z[n8 - k - 1];
            const Complex b = z[n8 + k];
            const float sa = tsin_[n8 - k - 1], ca = tcos_[n8 - k - 1];
            const float sb = tsin_[n8 + k], cb = tcos_[n8 + k];
            const float r0 = a.im * sa - a.re * ca;
            const float i1 = a.im * ca + a.re * sa;
            const float r1 = b.im * sb - b.re * cb;
            const float i0 = b.im * cb + b.re * sb;
            z[n8 - k - 1] = Complex{r0, i0};
            z[n8 + k] = Complex{r1, i1};
        }
        for (std::size_t index = 0; index < z.size(); ++index) {
            output[2 * index] = z[index].re;
            output[2 * index + 1] = z[index].im;
        }
    }
};

} // namespace skate3::viewer::audio::rwac::xma
