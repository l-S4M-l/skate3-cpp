#pragma once

#include "skate3/assets/big_archive.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace skate3::viewer {

using IndicatorCubic = std::array<std::array<float, 4>, 4>;

// Sk8::VisualIndicator::Spline as Spline::InitFromSplineHeader 0x827B0490 builds it from the EB0021 header (RECOVERED, TU3 ASM
// 0x827B0684..0x827B0B88, research/park_editor/remaining.md 6.3.2): numSegs = min(header +0x34, 64); mBB = header +0x10 / +0x20,
// mBC = (min + max) * 0.5; mCPCount = n + 7, mSegmentCount = n + 4, mVtxCount = 20 (n + 4); the control points
// [P0, P0, P0, P0, E_0 .. E_n-1, E_n-1, E_n-1, E_n-1] - mBC with P0 = segment 0's +0x30 vec4 (the t^0 term) and E_k = the sum of segment
// k's four vec4 (the segment's t = 1 point), also copied 71 entries up (mControlPoints[71 + i]); the vertex stream (12-byte
// VertexType, a triangle strip) holds mVtxCount / 2 pairs (s, s, 0), (s + 71.0, s, 1.0) with s from 0.0 in float steps of 0.1f
// (0x820641A8; 71.0 = 0x822F94FC). spline_defaultVS reads a0 = floor(x), t = frac(x), u = y, the side = z.
struct IndicatorSplineTu3 {
    std::array<float, 4> bbox_min{}, bbox_max{}, centre{};       // mBB, mBC
    std::uint32_t flags = 0;                                     // header +0x30 (bit 0 = mBillboard)
    std::uint32_t segments = 0;                                  // n (clamped to 64)
    std::vector<std::array<float, 4>> control_points;            // n + 7 (the first half; the second half is the same)
    std::vector<std::array<float, 3>> vertices;                  // 20 (n + 4)
};
inline IndicatorSplineTu3 indicator_spline_of(std::span<const IndicatorCubic> cubics, const std::array<float, 4>& bbox_min,
                                              const std::array<float, 4>& bbox_max, std::uint32_t flags) {
    IndicatorSplineTu3 s;
    s.flags = flags;
    s.segments = static_cast<std::uint32_t>((std::min)(cubics.size(), std::size_t{64}));
    s.bbox_min = bbox_min;
    s.bbox_max = bbox_max;
    for (std::size_t a = 0; a < 4; ++a) s.centre[a] = (s.bbox_max[a] + s.bbox_min[a]) * 0.5f; // vaddfp, vmulfp by 0.5
    if (s.segments == 0) return s;
    const auto sub = [&](std::array<float, 4> v) { for (std::size_t a = 0; a < 4; ++a) v[a] -= s.centre[a]; return v; };
    auto last = sub(cubics[0][3]);
    s.control_points.assign(4, last);
    for (const auto& c : cubics.first(s.segments)) {
        std::array<float, 4> e{};
        for (std::size_t a = 0; a < 4; ++a) e[a] = (c[0][a] + c[1][a]) + (c[2][a] + c[3][a]); // (s0 + s1) + (s2 + s3), as 827B09F0..09FC
        last = sub(e);
        s.control_points.push_back(last);
    }
    for (int k = 0; k < 3; ++k) s.control_points.push_back(last);
    const std::uint32_t vertex_count = 20u * (s.segments + 4u);
    s.vertices.reserve(vertex_count);
    float x = 0.f; // f0 (0.0, 0x82165A10), += 0.1f (0x820641A8) per pair
    for (std::uint32_t v = 0; v < vertex_count; v += 2) {
        s.vertices.push_back({x, x, 0.f});
        s.vertices.push_back({x + 71.f, x, 1.f});
        x = x + 0.1f;
    }
    return s;
}
// A line of a challenge's arena from the catalogue's cubics (world space), about its first point: `centre` is where it stands.
inline IndicatorSplineTu3 indicator_line_of(std::span<const IndicatorCubic> cubics) {
    if (cubics.empty()) return {};
    const auto& p = cubics[0][3];
    return indicator_spline_of(cubics, {p[0], p[1], p[2], 0.f}, {p[0], p[1], p[2], 0.f}, 0);
}
// The EB0021 spline with `guid` in one RW4 buffer: a marker's shape (visual_indicators_sk82.rx2) or a line of a challenge arena (.xsf).
inline std::optional<IndicatorSplineTu3> find_indicator_spline_tu3(const std::vector<std::uint8_t>& bytes, std::uint64_t guid) {
    const auto word = [&](std::size_t offset) {
        if (offset > bytes.size() || bytes.size() - offset < 4)
            throw std::runtime_error("indicator spline: truncated RX2");
        return (std::uint32_t{bytes[offset]} << 24) | (std::uint32_t{bytes[offset+1]} << 16) |
               (std::uint32_t{bytes[offset+2]} << 8) | bytes[offset+3];
    };
    const auto vec = [&](std::size_t offset) {
        std::array<float, 4> v{};
        for (std::size_t a = 0; a < 4; ++a) v[a] = std::bit_cast<float>(word(offset + a * 4));
        return v;
    };
    const std::size_t directory = word(0x30);
    const std::size_t records = word(0x20);
    if (directory > bytes.size() || records > (bytes.size() - directory) / 24)
        throw std::runtime_error("indicator spline: invalid RW4 directory");
    for (std::size_t i = 0; i < records; ++i) {
        const auto record = directory + i * 24;
        if (word(record + 20) != 0x00EB0021) continue;
        const std::size_t base = word(record);
        const std::size_t size = word(record + 8);
        if (base > bytes.size() || size > bytes.size() - base || size < 16)
            throw std::runtime_error("indicator spline: invalid RW4 record");
        const std::size_t headers = word(base + 8);
        const std::size_t count = word(base);
        if (headers > size || count > (size - headers) / 64)
            throw std::runtime_error("indicator spline: invalid header table");
        for (std::size_t j = 0; j < count; ++j) {
            const auto header = base + headers + j * 64;
            const auto id = (std::uint64_t{word(header + 8)} << 32) | word(header + 12);
            if (id != guid) continue;
            std::vector<IndicatorCubic> cubics((std::min)(word(header + 52), 64u));
            const std::size_t payload = word(header + 56);
            if (payload > size || cubics.size() > (size - payload) / 64)
                throw std::runtime_error("indicator spline: invalid coefficient table");
            for (std::size_t k = 0; k < cubics.size(); ++k)
                for (std::size_t c = 0; c < 4; ++c) cubics[k][c] = vec(base + payload + k * 64 + c * 16);
            return indicator_spline_of(cubics, vec(header + 16), vec(header + 32), word(header + 48));
        }
    }
    return std::nullopt;
}

// Spline::Update 0x827B0BA8 (called by SplineIndicator::Update every frame): k = min(visualindicators +96, 10); when 2 * mSegmentCount * k
// differs from mVtxCount the stream is rewritten with the same pairs in steps of 1.0f / k (RECOVERED). nullopt: the stream is kept.
inline std::optional<std::vector<std::array<float, 3>>> indicator_spline_tu3_stream(const IndicatorSplineTu3& s, int samples) {
    const int k = (std::min)(samples, 10);
    const auto count = static_cast<std::uint16_t>(2 * static_cast<int>(static_cast<std::uint16_t>(s.segments + 4u)) * k);
    if (count == s.vertices.size()) return std::nullopt;
    std::vector<std::array<float, 3>> out;
    out.reserve(count);
    const float step = 1.0f / static_cast<float>(k);
    float x = 0.f;
    for (unsigned v = 0; v < count; v += 2) {
        out.push_back({x, x, 0.f});
        out.push_back({x + 71.f, x, 1.f});
        x = x + step;
    }
    return out;
}

inline std::optional<IndicatorSplineTu3> load_indicator_spline(
    const std::filesystem::path& big_dir, std::uint64_t guid) {
    const assets::BigArchive archive(big_dir / "miscload.big");
    const auto* entry = archive.find("data/content/world/models/visual_indicators_sk82.rx2");
    if (!entry) return std::nullopt;
    return find_indicator_spline_tu3(archive.read(*entry), guid);
}

// SplineIndicator::Cull 0x827B1A00 (RECOVERED, career-story billboard-report.md + the y store below): a billboard spline (header
// +0x30 bit 0, Spline +0x96A) gets new X / Z rows from the camera's view direction before SetLocalToWorldMatrix:
// v = -camera forward (CameraPresentation::GetMatrix row 2) with its y replaced by 0.0 (0x827B1A84 lfs 0x82165A10 = 0.0, 0x827B1A9C
// stfs into v.y), N = normalize(v), X = (N.z, N.y = 0, -N.x), Z = N; the Y row (up, with its scale) and the translation stay. A yaw
// about world up by the view direction: the shape stays upright whatever the camera pitch (user's retail shot 2026-11-21: the
// arrows never lean or shear at the top / bottom of the screen). Every billboard turns in parallel; the X / Z scale is dropped.
// `axes`: rows = local axes in world.
inline void billboard_axes(float (&axes)[3][3], float forward_x, float /*forward_y: zeroed by TU3*/, float forward_z) {
    float n[3]{-forward_x, 0.f, -forward_z};
    const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-6f) return;
    for (float& c : n) c /= l;
    axes[0][0] = n[2]; axes[0][1] = n[1]; axes[0][2] = -n[0];
    axes[2][0] = n[0]; axes[2][1] = n[1]; axes[2][2] = n[2];
}

} // namespace skate3::viewer
