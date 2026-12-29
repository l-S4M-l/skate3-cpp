#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

// The game's live exposure (RECOVERED: PostFX 827F0D00, after every frame's bloom chain; docs/rendering/SKY_POSTFX.md "Exposure").
namespace skate3::render {

// 827F0B78 over the RGBA bytes of the coarsest bloom image, whose alpha is the luminance of the squared scene (bloom.frag): the
// picture's middle cross counts in full, its corners not at all.
inline float metered_luminance(const std::uint8_t* rgba, std::uint32_t width, std::uint32_t height) {
    double sum = 0.0;
    for (std::uint32_t j = 0; j < height; ++j) {
        const double y = -1.0 + 2.0 * j / height;
        for (std::uint32_t k = 0; k < width; ++k) {
            const double weight = 1.0 - std::abs((-1.0 + 2.0 * k / width) * y);
            sum += rgba[(std::size_t{j} * width + k) * 4 + 3] / 255.0 * weight * weight;
        }
    }
    return static_cast<float>(sum * 2.515 / (static_cast<double>(width) * height));
}

struct LiveExposure { // the location's `rendering` record (auto_exposure)
    float min = .75f, max = 2.5f, target = .25f, damping = .5f;
    // The console takes one whole step per drawn frame, 30 a second; HOST: `seconds` since the last one.
    float next(float exposure, float luminance, float seconds) const {
        return std::clamp(exposure * std::pow(1.f + (target - luminance) * damping, seconds * 30.f), min, max);
    }
};

} // namespace skate3::render
