#pragma once

#include "skate3/assets/big_archive.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <vector>

namespace skate3::viewer {

using IndicatorCubic = std::array<std::array<float, 4>, 4>;

// The EB0021 spline with `guid` in one RW4 buffer (an .rx2 model or a challenge arena .xsf).
// `world_space`: a challenge-arena grind highlight (flag bit 1, coefficients in world space), else the authored
// indicator shape (flag bit 0, local to its locator).
inline std::optional<std::vector<IndicatorCubic>> find_indicator_spline(
    const std::vector<std::uint8_t>& bytes, std::uint64_t guid, bool world_space = false) {
    const auto word = [&](std::size_t offset) {
        if (offset > bytes.size() || bytes.size() - offset < 4)
            throw std::runtime_error("indicator spline: truncated RX2");
        return (std::uint32_t{bytes[offset]} << 24) | (std::uint32_t{bytes[offset+1]} << 16) |
               (std::uint32_t{bytes[offset+2]} << 8) | bytes[offset+3];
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
            // TU3 827B0684 / 827B0958: authored cubic data requires flag bit 0.
            // film_univ_05's grind spline 2C701707002600AB carries flag 2 (Claude 2026-11-03, INFERRED: world-space highlight).
            if ((word(header + 48) & (world_space ? 3u : 1u)) == 0) return std::nullopt;
            const std::size_t segments = (std::min)(word(header + 52), 64u);
            const std::size_t payload = word(header + 56);
            if (payload > size || segments > (size - payload) / 64)
                throw std::runtime_error("indicator spline: invalid coefficient table");
            std::vector<IndicatorCubic> result(segments);
            for (std::size_t k = 0; k < segments; ++k)
                for (std::size_t c = 0; c < 4; ++c)
                    for (std::size_t axis = 0; axis < 4; ++axis)
                        result[k][c][axis] = std::bit_cast<float>(
                            word(base + payload + k * 64 + c * 16 + axis * 4));
            return result;
        }
    }
    return std::nullopt;
}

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
inline std::optional<IndicatorSplineTu3> find_indicator_spline_tu3(
    const std::vector<std::uint8_t>& bytes, std::uint64_t guid, bool world_space = false) {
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
            // as find_indicator_spline for the shapes; a world-space arena spline asked for by its id is taken whatever its flags (S.K.A.T.E.'s
            // arena outlines carry flag 8, film_univ_05's grind highlight flag 2: Party Play section 14)
            if (!world_space && (word(header + 48) & 1u) == 0) return std::nullopt;
            IndicatorSplineTu3 s;
            s.flags = word(header + 48);
            s.segments = (std::min)(word(header + 52), 64u);
            const std::size_t payload = word(header + 56);
            if (payload > size || s.segments > (size - payload) / 64)
                throw std::runtime_error("indicator spline: invalid coefficient table");
            s.bbox_min = vec(header + 16);
            s.bbox_max = vec(header + 32);
            for (std::size_t a = 0; a < 4; ++a) s.centre[a] = (s.bbox_max[a] + s.bbox_min[a]) * 0.5f; // vaddfp, vmulfp by 0.5
            const auto sub = [&](std::array<float, 4> v) { for (std::size_t a = 0; a < 4; ++a) v[a] -= s.centre[a]; return v; };
            const std::uint32_t n = s.segments;
            const std::uint32_t vertex_count = 20u * (n + 4u);
            if (vertex_count != 0) { // 0x827B0958 (the 0x827B0738 branch for a zero count is unreachable: n + 4 >= 4)
                const auto p0 = sub(vec(base + payload + 0x30));
                s.control_points.assign(4, p0);
                std::array<float, 4> last = p0;
                for (std::uint32_t k = 0; k < n; ++k) {
                    const auto at = base + payload + std::size_t(k) * 64;
                    const auto c0 = vec(at), c1 = vec(at + 0x10), c2 = vec(at + 0x20), c3 = vec(at + 0x30);
                    std::array<float, 4> e{};
                    for (std::size_t a = 0; a < 4; ++a) e[a] = (c0[a] + c1[a]) + (c2[a] + c3[a]); // (s0 + s1) + (s2 + s3), as 827B09F0..09FC
                    last = sub(e);
                    s.control_points.push_back(last);
                }
                for (int k = 0; k < 3; ++k) s.control_points.push_back(last);
            }
            s.vertices.reserve(vertex_count);
            float x = 0.f; // f0 (0.0, 0x82165A10), += 0.1f (0x820641A8) per pair
            for (std::uint32_t v = 0; v < vertex_count; v += 2) {
                s.vertices.push_back({x, x, 0.f});
                s.vertices.push_back({x + 71.f, x, 1.f});
                x = x + 0.1f;
            }
            return s;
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

inline std::optional<std::vector<IndicatorCubic>> load_indicator_spline(
    const std::filesystem::path& big_dir, std::uint64_t guid) {
    const assets::BigArchive archive(big_dir / "miscload.big");
    const auto* entry = archive.find("data/content/world/models/visual_indicators_sk82.rx2");
    if (!entry) return std::nullopt;
    return find_indicator_spline(archive.read(*entry), guid);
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

// The header flags of a miscload.big visual_indicators_sk82.rx2 spline (0 when it is not there), read once per guid.
inline std::uint32_t indicator_spline_flags(const std::filesystem::path& big_dir, std::uint64_t guid) {
    static std::vector<std::uint8_t> rx2;
    static bool read = false;
    static std::map<std::uint64_t, std::uint32_t> flags;
    if (const auto it = flags.find(guid); it != flags.end()) return it->second;
    if (!read) {
        read = true;
        try {
            const assets::BigArchive archive(big_dir / "miscload.big");
            if (const auto* entry = archive.find("data/content/world/models/visual_indicators_sk82.rx2")) rx2 = archive.read(*entry);
        } catch (const std::exception&) {}
    }
    std::uint32_t f = 0;
    try { if (!rx2.empty()) if (const auto s = find_indicator_spline_tu3(rx2, guid)) f = s->flags; } catch (const std::exception&) {}
    return flags.emplace(guid, f).first->second;
}

} // namespace skate3::viewer
