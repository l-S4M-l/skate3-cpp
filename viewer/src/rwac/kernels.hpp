// RWAC sample kernels (rwaudiocore common code). The aligned VMX paths are the ones the mixer reaches
// (128-byte aligned buffers, 256 samples); fused vmaddfp operations use fmadd.
// C++ port of skate2-audio `rwac/kernels.rs` (GPL-3.0, see rwac_base.hpp).
#pragma once

#include "rwac_base.hpp"

#include <algorithm>
#include <bit>
#include <optional>
#include <span>
#include <utility>

namespace skate3::viewer::audio::rwac::kernels {

// `CopyWithGain` 0x82bdc2c8: dst = src * gain.
inline void copy_with_gain(std::span<float> dst, std::span<const float> src, float gain) {
    const auto n = std::min(dst.size(), src.size());
    for (std::size_t i = 0; i < n; ++i) dst[i] = src[i] * gain;
}

// `MixWithGain` 0x82be13f8: dst += src * gain (vmaddfp).
inline void mix_with_gain(std::span<float> dst, std::span<const float> src, float gain) {
    const auto n = std::min(dst.size(), src.size());
    for (std::size_t i = 0; i < n; ++i) dst[i] = fmadd(src[i], gain, dst[i]);
}

// The per-sample gains of CopyWithGainRamp 0x82bdc458 / MixWithGainRamp 0x82be15d8: lanes start at
// gain + lane * inc; each 32-sample step holds eight 4-sample vectors at base + j * (4 * inc) and moves
// the base by 8 * (4 * inc); after 64 samples the gain holds at gain + 64 * inc.
inline std::array<float, 65> ramp_gains(float gain, float inc) {
    const float four = inc * 4.f;
    std::array<float, 4> base{gain, gain + inc, fmadd(inc, 2.f, gain), fmadd(inc, 3.f, gain)};
    std::array<float, 65> ramp{};
    for (int step = 0; step < 2; ++step) {
        for (int j = 0; j < 8; ++j)
            for (int lane = 0; lane < 4; ++lane)
                ramp[step * 32 + j * 4 + lane] = j == 0 ? base[lane] : fmadd(static_cast<float>(j), four, base[lane]);
        for (auto& lane : base) lane = fmadd(8.f, four, lane);
    }
    ramp[64] = fmadd(inc, 64.f, gain); // the hold value
    return ramp;
}

// `CopyWithGainRamp` 0x82bdc458.
inline void copy_with_gain_ramp(std::span<float> dst, std::span<const float> src, float gain, float inc) {
    const auto g = ramp_gains(gain, inc);
    const auto n = std::min(dst.size(), src.size());
    for (std::size_t k = 0; k < n; ++k) dst[k] = src[k] * g[std::min<std::size_t>(k, 64)];
}

// `MixWithGainRamp` 0x82be15d8.
inline void mix_with_gain_ramp(std::span<float> dst, std::span<const float> src, float gain, float inc) {
    const auto g = ramp_gains(gain, inc);
    const auto n = std::min(dst.size(), src.size());
    for (std::size_t k = 0; k < n; ++k) dst[k] = fmadd(src[k], g[std::min<std::size_t>(k, 64)], dst[k]);
}

namespace detail {
// FoldDownMapper::sFoldDownGroups[src - 1][dst - 1]: inclusive ranges in kFoldDownMaps; none where the
// pair has no mapping (3 or 5 channels).
using Group = std::optional<std::pair<std::uint8_t, std::uint8_t>>;
constexpr Group g(unsigned a, unsigned b) { return std::pair{static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)}; }
inline const std::array<std::array<Group, 6>, 6> kFoldDownGroups{{
    {{g(40, 40), g(0, 1), std::nullopt, g(2, 3), std::nullopt, g(4, 4)}},
    {{g(5, 6), g(40, 41), std::nullopt, g(7, 8), std::nullopt, g(9, 10)}},
    {{std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt}},
    {{g(11, 14), g(15, 18), std::nullopt, g(40, 43), std::nullopt, g(19, 22)}},
    {{std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt}},
    {{g(23, 27), g(28, 33), std::nullopt, g(34, 39), std::nullopt, g(40, 45)}},
}};
// FoldDownMapper::sFoldDownMaps: gain index << 6 | src << 3 | dst.
inline constexpr std::array<std::uint8_t, 46> kFoldDownMaps{
    0x40, 0x41, 0x40, 0x41, 0x01, 0x00, 0x08, 0x00, 0x09, 0x00, 0x0a, 0x00, 0x08, 0x10, 0x18, 0x00,
    0x09, 0x10, 0x19, 0x00, 0x0a, 0x13, 0x1c, 0x08, 0x10, 0x20, 0x18, 0x00, 0x48, 0x00, 0x18, 0x49,
    0x11, 0x21, 0x48, 0x00, 0x1a, 0x49, 0x11, 0x23, 0x00, 0x09, 0x12, 0x1b, 0x24, 0x2d,
};
// FoldDownMapper::sFoldDownGains.
inline constexpr std::array<float, 3> kFoldDownGains{1.0f, 0.707f, 0.5f};
inline std::span<const std::uint8_t> fold_down_maps(std::size_t src_channels, std::size_t dst_channels) {
    if (src_channels == 0 || dst_channels == 0 || src_channels > 6 || dst_channels > 6) return {};
    const auto& g = kFoldDownGroups[src_channels - 1][dst_channels - 1];
    if (!g) return {};
    return {kFoldDownMaps.data() + g->first, static_cast<std::size_t>(g->second - g->first + 1)};
}
struct MapParts { std::size_t dst, src; float gain; };
inline MapParts map_parts(std::uint8_t map) {
    return {static_cast<std::size_t>(map & 7), static_cast<std::size_t>((map >> 3) & 7), kFoldDownGains[std::min<std::size_t>(map >> 6, 2)]};
}
} // namespace detail

// `ReChannelGainMix` 0x82be26f8: mixes src channels into dst channels through the fold-down map.
inline void rechannel_gain_mix(std::span<const std::span<float>> dst, std::span<const std::span<const float>> src, float gain) {
    for (const auto map : detail::fold_down_maps(src.size(), dst.size())) {
        const auto p = detail::map_parts(map);
        mix_with_gain(dst[p.dst], src[p.src], p.gain * gain);
    }
}

// `ReChannelGainMixRamp` 0x82be27a0: ramping from from_gain toward to_gain, increment (to - from) / 65.
inline void rechannel_gain_mix_ramp(std::span<const std::span<float>> dst, std::span<const std::span<const float>> src, float to_gain, float from_gain) {
    const float inc = (to_gain - from_gain) * 0.015384615f;
    for (const auto map : detail::fold_down_maps(src.size(), dst.size())) {
        const auto p = detail::map_parts(map);
        mix_with_gain_ramp(dst[p.dst], src[p.src], p.gain * from_gain, p.gain * inc);
    }
}

// `ReChannelGainWrite` 0x82be74c8 / FoldDownMapper::Fold 0x82be6b00: writes (not mixes) src into dst;
// destination channels no map writes are zeroed.
inline void rechannel_gain_write(std::span<const std::span<float>> dst, std::span<const std::span<const float>> src, float gain) {
    const auto supported = [](std::size_t n) { return n == 1 || n == 2 || n == 4 || n == 6; };
    if (supported(src.size()) && supported(dst.size())) {
        std::array<bool, 6> written{};
        for (const auto map : detail::fold_down_maps(src.size(), dst.size())) {
            const auto p = detail::map_parts(map);
            if (written[p.dst]) mix_with_gain(dst[p.dst], src[p.src], p.gain * gain);
            else { copy_with_gain(dst[p.dst], src[p.src], p.gain * gain); written[p.dst] = true; }
        }
        for (std::size_t c = 0; c < dst.size(); ++c) if (!written[c]) std::fill(dst[c].begin(), dst[c].end(), 0.f);
    } else {
        const auto common = std::min(src.size(), dst.size());
        for (std::size_t c = 0; c < common; ++c) copy_with_gain(dst[c], src[c], gain);
        for (std::size_t c = common; c < dst.size(); ++c) std::fill(dst[c].begin(), dst[c].end(), 0.f);
    }
}

// `DeClick` 0x82bdc978: adds each channel's DC offset decaying over 16 samples (16/17 down to 1/17)
// and clears the offset.
inline void declick(std::span<const std::span<float>> channels, std::span<float> offsets) {
    static constexpr std::array<float, 16> kSteps{
        0.9411765f, 0.88235295f, 0.8235294f, 0.7647059f, 0.7058824f, 0.64705884f, 0.5882353f, 0.5294118f,
        0.47058824f, 0.4117647f, 0.3529412f, 0.29411766f, 0.23529412f, 0.1764706f, 0.11764706f, 0.05882353f};
    const auto n = std::min(channels.size(), offsets.size());
    for (std::size_t c = 0; c < n; ++c) {
        const auto m = std::min<std::size_t>(channels[c].size(), 16);
        for (std::size_t i = 0; i < m; ++i) channels[c][i] = fmadd(offsets[c], kSteps[i], channels[c][i]);
        offsets[c] = 0.f;
    }
}

// `ReOrderRwAudioCoreToWave` 0x82be2a40 for six channels: RWAC order FL, C, FR, SL, SR, LFE to
// interleaved WAVE order FL, FR, C, LFE, SL, SR.
inline void reorder_to_wave(std::span<float> dst, const std::array<std::span<const float>, 6>& src) {
    const auto frames = dst.size() / 6;
    for (std::size_t i = 0; i < frames; ++i) {
        float* f = dst.data() + i * 6;
        f[0] = src[0][i]; f[1] = src[2][i]; f[2] = src[1][i]; f[3] = src[5][i]; f[4] = src[3][i]; f[5] = src[4][i];
    }
}

// `ClipFloats` 0x82bd99b8.
inline void clip_floats(std::span<float> buffer, float min, float max) {
    for (auto& v : buffer) {
        if (v >= min) { if (v > max) v = max; }
        else v = min;
    }
}

// `LinearInterpolate` 0x82be0b00: dst.size() outputs from src starting at index acc_whole and 16-bit
// fraction acc_frac, stepping by the 16.16 increment inc: out = (s[i+1] - s[i]) * (frac * 0.000015258)
// + s[i] (fmadds). Returns the new position {whole, frac}.
inline std::pair<std::uint32_t, std::uint32_t> linear_interpolate(std::span<float> dst, std::span<const float> src,
                                                                 std::uint32_t acc_whole, std::uint32_t acc_frac, std::uint32_t inc) {
    const float scale = std::bit_cast<float>(0x377FFC9Cu);
    std::uint32_t whole = acc_whole, frac = acc_frac & 0xFFFFu;
    for (auto& out : dst) {
        const float s0 = src[whole], s1 = src[whole + 1];
        const float f = static_cast<float>(frac) * scale;
        out = fmadd(s1 - s0, f, s0);
        frac += inc;
        whole += frac >> 16;
        frac &= 0xFFFFu;
    }
    return {whole, frac};
}

} // namespace skate3::viewer::audio::rwac::kernels
