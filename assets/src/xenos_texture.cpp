// SPDX-License-Identifier: GPL-3.0-only
// See xenos_texture.hpp. The tiled address is XGAddress2DTiledOffset (as park_models.cpp / retail_texture_decode.py), the
// packed-tail positions follow Xenia's GetPackedMipOffset, and the block decoders mirror park_models.cpp's reference decoders.
#include "skate3/assets/xenos_texture.hpp"

#include "skate3/assets/jpeg.hpp"
#include "skate3/assets/rx2_world.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <optional>
#include <stdexcept>

namespace skate3::assets {
namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("Xenos texture: " + what); }

unsigned log2_ceil(std::uint32_t v) { return v <= 1 ? 0u : 32u - static_cast<unsigned>(std::countl_zero(v - 1)); }
std::uint32_t next_pow2(std::uint32_t v) { return v <= 1 ? 1u : 1u << log2_ceil(v); }
std::uint64_t align_up(std::uint64_t v, std::uint64_t a) { return (v + a - 1) & ~(a - 1); }

struct Shape { GpuTextureFormat format; std::uint32_t dim, bytes; };
std::optional<Shape> shape_of(std::uint32_t xenos_format) {
    switch (xenos_format) {
    case 2: return Shape{GpuTextureFormat::r8, 1, 1};        // k_8
    case 4: return Shape{GpuTextureFormat::b5g6r5, 1, 2};    // k_5_6_5
    case 6: return Shape{GpuTextureFormat::b8g8r8a8, 1, 4};  // k_8_8_8_8
    case 18: return Shape{GpuTextureFormat::bc1, 4, 8};      // k_DXT1
    case 19: return Shape{GpuTextureFormat::bc2, 4, 16};     // k_DXT2_3
    case 20: return Shape{GpuTextureFormat::bc3, 4, 16};     // k_DXT4_5
    case 49: return Shape{GpuTextureFormat::bc5, 4, 16};     // k_DXN
    default: return std::nullopt;
    }
}

// XGAddress2DTiledOffset in bytes; x / y / pitch in blocks, pitch aligned to 32 (park_models.cpp tiled_offset).
std::size_t tiled_offset(std::uint32_t x, std::uint32_t y, std::uint32_t pitch, std::uint32_t bytes_log2) {
    pitch = (pitch + 31u) & ~31u;
    const std::uint32_t macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (bytes_log2 + 7);
    const std::uint32_t micro = ((x & 7u) + ((y & 0xEu) << 2)) << bytes_log2;
    const std::uint32_t offset = macro + ((micro & ~0xFu) << 1) + (micro & 0xFu) + ((y & 1u) << 4);
    return ((offset & ~0x1FFu) << 3) + ((y & 16u) << 7) + ((offset & 0x1C0u) << 2) + (((((y & 8u) >> 2) + (x >> 3)) & 3u) << 6) +
           (offset & 0x3Fu);
}

// Xenia GetPackedMipOffset (2D): the texel offset of `level` inside the shared tail tile of a base `width` x `height`.
std::array<std::uint32_t, 2> packed_mip_offset(std::uint32_t width, std::uint32_t height, std::uint32_t level) {
    const unsigned lw = log2_ceil(width), lh = log2_ceil(height), size = std::min(lw, lh);
    const unsigned base = size > 4 ? size - 4 : 0; // first level inside the tail
    const unsigned packed = level - base;
    if (packed < 3) {
        if (lw > lh) return {0u, 16u >> packed}; // wider than tall: down the left side
        return {16u >> packed, 0u};              // tall or square: along the top
    }
    if (lw > lh) return {(1u << (lw - base)) >> (packed - 2), 0u};
    return {0u, (1u << (lh - base)) >> (packed - 2)};
}

// ---- reference block decoders (park_models.cpp: rx2_parser semantics), for decode_texture_level only
using Px = std::array<std::uint8_t, 4>;
void colour_block(const std::uint8_t* s, bool transparent, Px* out) {
    const unsigned c0 = s[0] | (unsigned(s[1]) << 8), c1 = s[2] | (unsigned(s[3]) << 8);
    const auto e5 = [](unsigned v) { return v * 255u / 31u; };
    const auto e6 = [](unsigned v) { return v * 255u / 63u; };
    const unsigned r0 = e5((c0 >> 11) & 31u), g0 = e6((c0 >> 5) & 63u), b0 = e5(c0 & 31u);
    const unsigned r1 = e5((c1 >> 11) & 31u), g1 = e6((c1 >> 5) & 63u), b1 = e5(c1 & 31u);
    Px p[4];
    p[0] = {std::uint8_t(r0), std::uint8_t(g0), std::uint8_t(b0), 255};
    p[1] = {std::uint8_t(r1), std::uint8_t(g1), std::uint8_t(b1), 255};
    std::uint8_t alpha3 = 255;
    if (c0 > c1 || !transparent) {
        p[2] = {std::uint8_t((2 * r0 + r1 + 1) / 3), std::uint8_t((2 * g0 + g1 + 1) / 3), std::uint8_t((2 * b0 + b1 + 1) / 3), 255};
        p[3] = {std::uint8_t((r0 + 2 * r1 + 1) / 3), std::uint8_t((g0 + 2 * g1 + 1) / 3), std::uint8_t((b0 + 2 * b1 + 1) / 3), 255};
    } else {
        p[2] = {std::uint8_t((r0 + r1) / 2), std::uint8_t((g0 + g1) / 2), std::uint8_t((b0 + b1) / 2), 255};
        p[3] = {0, 0, 0, 255};
        alpha3 = 0;
    }
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x) {
            const unsigned i = (s[4 + y] >> (2 * x)) & 3u;
            out[y * 4 + x] = p[i];
            out[y * 4 + x][3] = i == 3 ? alpha3 : std::uint8_t(255);
        }
}
void alpha_block(const std::uint8_t* s, std::uint8_t* out) {
    const unsigned a0 = s[0], a1 = s[1];
    unsigned t[8] = {a0, a1};
    if (a0 > a1) for (unsigned i = 0; i < 6; ++i) t[2 + i] = ((6 - i) * a0 + (i + 1) * a1) / 7;
    else { t[2] = (4 * a0 + a1) / 5; t[3] = (3 * a0 + 2 * a1) / 5; t[4] = (2 * a0 + 3 * a1) / 5; t[5] = (a0 + 4 * a1) / 5; t[6] = 0; t[7] = 255; }
    std::uint64_t bits = 0;
    for (unsigned i = 0; i < 6; ++i) bits |= std::uint64_t(s[2 + i]) << (8 * i);
    for (unsigned p = 0; p < 16; ++p) out[p] = static_cast<std::uint8_t>(t[(bits >> (3 * p)) & 7u]);
}
void decode_unit(GpuTextureFormat f, const std::uint8_t* s, Px* out) {
    switch (f) {
    case GpuTextureFormat::r8: out[0] = {s[0], s[0], s[0], s[0]}; break;
    case GpuTextureFormat::b5g6r5: {
        const unsigned v = s[0] | (unsigned(s[1]) << 8);
        out[0] = {std::uint8_t(((v >> 11) & 31u) * 255u / 31u), std::uint8_t(((v >> 5) & 63u) * 255u / 63u), std::uint8_t((v & 31u) * 255u / 31u), 255};
        break;
    }
    case GpuTextureFormat::b8g8r8a8: out[0] = {s[2], s[1], s[0], s[3]}; break;
    case GpuTextureFormat::bc1: colour_block(s, true, out); break;
    case GpuTextureFormat::bc2:
        colour_block(s + 8, false, out);
        for (unsigned p = 0; p < 16; ++p) out[p][3] = static_cast<std::uint8_t>(((s[p / 2] >> (4 * (p & 1u))) & 15u) * 17u);
        break;
    case GpuTextureFormat::bc3: {
        colour_block(s + 8, false, out);
        std::uint8_t a[16];
        alpha_block(s, a);
        for (unsigned p = 0; p < 16; ++p) out[p][3] = a[p];
        break;
    }
    case GpuTextureFormat::bc5: {
        std::uint8_t r[16], g[16];
        alpha_block(s, r);
        alpha_block(s + 8, g);
        for (unsigned p = 0; p < 16; ++p) out[p] = {r[p], g[p], 0, 255};
        break;
    }
    }
}

// The ends are the block's colours at the longer diagonal of their box; each texel takes the nearest of the four steps between them.
void encode_colour_block(const Px* px, std::uint8_t* out) {
    std::array<int, 3> lo{255, 255, 255}, hi{};
    for (unsigned i = 0; i < 16; ++i)
        for (std::size_t c = 0; c < 3; ++c) { lo[c] = std::min<int>(lo[c], px[i][c]); hi[c] = std::max<int>(hi[c], px[i][c]); }
    std::size_t widest = 0;
    for (std::size_t c = 1; c < 3; ++c) if (hi[c] - lo[c] > hi[widest] - lo[widest]) widest = c;
    for (std::size_t c = 0; c < 3; ++c) { // a channel that falls where the widest one rises
        int together = 0;
        for (unsigned i = 0; i < 16; ++i) together += (2 * px[i][c] - lo[c] - hi[c]) * (2 * px[i][widest] - lo[widest] - hi[widest]);
        if (together < 0) std::swap(lo[c], hi[c]);
    }
    const auto packed = [](const std::array<int, 3>& v) { return static_cast<unsigned>((((v[0] * 31 + 127) / 255) << 11) | (((v[1] * 63 + 127) / 255) << 5) | ((v[2] * 31 + 127) / 255)); };
    unsigned c0 = packed(hi), c1 = packed(lo);
    if (c0 < c1) std::swap(c0, c1);
    std::array<std::uint8_t, 8> block{std::uint8_t(c0), std::uint8_t(c0 >> 8), std::uint8_t(c1), std::uint8_t(c1 >> 8), 0xE4}; // 0xE4: steps 0, 1, 2, 3
    Px steps[16];
    colour_block(block.data(), false, steps);
    for (unsigned y = 0; y < 4; ++y) {
        block[4 + y] = 0;
        for (unsigned x = 0; x < 4; ++x) {
            unsigned best = 0;
            int least = 1 << 30;
            for (unsigned s = 0; s < 4; ++s) {
                int distance = 0;
                for (std::size_t c = 0; c < 3; ++c) { const int d = int(px[y * 4 + x][c]) - steps[s][c]; distance += d * d; }
                if (distance < least) { least = distance; best = s; }
            }
            block[4 + y] = static_cast<std::uint8_t>(block[4 + y] | (best << (2 * x)));
        }
    }
    std::copy(block.begin(), block.end(), out);
}

// The header a picture in a save does not keep: one format, only the size and the levels differ.
Rx2Texture saved_dxt1(std::uint32_t width, std::uint32_t height, std::uint32_t levels, std::size_t size) {
    Rx2Texture t;
    t.name = "saved picture";
    t.format = 18; t.endian = 1; t.tiled = true; t.dimension = 1;
    t.width = width; t.height = height;
    t.fetch[4] = (levels - 1) << 6;
    t.fetch[5] = 1u << 11; // packed small levels
    t.data_size = static_cast<std::uint32_t>(size);
    return t;
}

// Flips the valid rows (`rows` of 4) inside one block.
void flip_block(GpuTextureFormat f, std::uint8_t* b, unsigned rows) {
    if (rows <= 1) return;
    const auto colour = [&](std::uint8_t* c) { std::reverse(c + 4, c + 4 + rows); };
    const auto alpha3 = [&](std::uint8_t* a) { // 16 x 3-bit indices, 12 bits per row, in bytes 2..7 (little-endian)
        std::uint64_t bits = 0;
        for (unsigned i = 0; i < 6; ++i) bits |= std::uint64_t(a[2 + i]) << (8 * i);
        std::uint64_t out = bits;
        for (unsigned y = 0; y < rows; ++y) {
            const std::uint64_t row = (bits >> (12 * (rows - 1 - y))) & 0xFFFu;
            out = (out & ~(0xFFFull << (12 * y))) | (row << (12 * y));
        }
        for (unsigned i = 0; i < 6; ++i) a[2 + i] = static_cast<std::uint8_t>(out >> (8 * i));
    };
    switch (f) {
    case GpuTextureFormat::bc1: colour(b); break;
    case GpuTextureFormat::bc2:
        for (unsigned y = 0; y < rows / 2; ++y) { std::swap(b[2 * y], b[2 * (rows - 1 - y)]); std::swap(b[2 * y + 1], b[2 * (rows - 1 - y) + 1]); }
        colour(b + 8);
        break;
    case GpuTextureFormat::bc3: alpha3(b); colour(b + 8); break;
    case GpuTextureFormat::bc5: alpha3(b); alpha3(b + 8); break;
    default: break;
    }
}

} // namespace

std::uint32_t gpu_format_block_dim(GpuTextureFormat f) {
    return f == GpuTextureFormat::bc1 || f == GpuTextureFormat::bc2 || f == GpuTextureFormat::bc3 || f == GpuTextureFormat::bc5 ? 4u : 1u;
}
std::uint32_t gpu_format_block_bytes(GpuTextureFormat f) {
    switch (f) {
    case GpuTextureFormat::bc1: return 8;
    case GpuTextureFormat::bc2: case GpuTextureFormat::bc3: case GpuTextureFormat::bc5: return 16;
    case GpuTextureFormat::b5g6r5: return 2;
    case GpuTextureFormat::b8g8r8a8: return 4;
    case GpuTextureFormat::r8: return 1;
    }
    return 0;
}
const char* gpu_format_name(GpuTextureFormat f) {
    switch (f) {
    case GpuTextureFormat::bc1: return "BC1";
    case GpuTextureFormat::bc2: return "BC2";
    case GpuTextureFormat::bc3: return "BC3";
    case GpuTextureFormat::bc5: return "BC5";
    case GpuTextureFormat::b5g6r5: return "565";
    case GpuTextureFormat::b8g8r8a8: return "8888";
    case GpuTextureFormat::r8: return "8";
    }
    return "?";
}

std::vector<XenosLevelLayout> xenos_texture_layout(const Rx2Texture& t, std::uint64_t* end) {
    const auto sh = shape_of(t.format);
    if (!sh) fail("format " + std::to_string(t.format) + " is not supported");
    if (t.dimension != 1 && t.dimension != 3) fail("dimension " + std::to_string(t.dimension) + " is not supported");
    if (!t.tiled) fail("linear textures are not supported"); // none in the world streams (2,735 / 2,735 University tiled)
    if (!t.width || !t.height || t.width > 8192 || t.height > 8192) fail("bad size");
    const std::uint32_t faces = t.dimension == 3 ? 6u : 1u;
    const std::uint32_t mip_min = (t.fetch[4] >> 2) & 15u, mip_max = (t.fetch[4] >> 6) & 15u;
    if (mip_min != 0) fail("mip_min_level " + std::to_string(mip_min) + " is not supported");
    if (mip_max > log2_ceil(std::max(t.width, t.height))) fail("more mip levels than the size allows");
    const bool packed = (t.fetch[5] >> 11) & 1u;
    const unsigned lw = log2_ceil(t.width), lh = log2_ceil(t.height), lsize = std::min(lw, lh);
    const std::uint32_t tail_level = packed ? (lsize > 4 ? lsize - 4 : 0u) : 0xFFFFFFFFu;
    const std::uint32_t d = sh->dim, bpb = sh->bytes;
    // The tail region: the tail level's pow2-padded size, at least one 32 x 32-block tile (RECOVERED from the resource sizes of
    // the non-square textures, e.g. 16x64 k_8_8_8_8 = 32 x 64 texels = 8 KiB; a fixed 32 x 32 tile undercounts them).
    const auto tail_pitch = [&](std::uint32_t level) {
        return static_cast<std::uint32_t>(align_up((std::max(next_pow2(t.width) >> level, 1u) + sh->dim - 1) / sh->dim, 32));
    };
    const auto tail_rows = [&](std::uint32_t level) {
        return align_up((std::max(next_pow2(t.height) >> level, 1u) + sh->dim - 1) / sh->dim, 32);
    };
    const auto tail_slice = [&](std::uint32_t level) { return align_up(std::uint64_t(tail_pitch(level)) * tail_rows(level) * sh->bytes, 4096); };

    std::vector<XenosLevelLayout> out(mip_max + 1);
    // Level 0 at the BaseResource start.
    XenosLevelLayout& base = out[0];
    base.width = t.width;
    base.height = t.height;
    base.offset = 0;
    if (tail_level == 0) {
        base.packed = true;
        base.pitch_blocks = tail_pitch(0);
        const auto o = packed_mip_offset(t.width, t.height, 0);
        base.tail_x = o[0] / d, base.tail_y = o[1] / d;
        base.face_stride = tail_slice(0);
    } else {
        const std::uint32_t wb = (t.width + d - 1) / d, hb = (t.height + d - 1) / d;
        const std::uint32_t fetch_pitch = ((t.fetch[0] >> 22) & 0x1FFu) * 32u / d;
        base.pitch_blocks = static_cast<std::uint32_t>(align_up(std::max(wb, fetch_pitch), 32));
        base.face_stride = align_up(std::uint64_t(base.pitch_blocks) * align_up(hb, 32) * bpb, 4096);
    }
    std::uint64_t cursor = base.face_stride * faces;
    // Mips at fetch w5 >> 12 pages (RECOVERED: equals the base slices' size in every stored texture); levels inside a packed base
    // tile stay in that tile.
    const std::uint64_t mip_field = std::uint64_t(t.fetch[5] >> 12) * 4096u;
    if (mip_max > 0 && tail_level != 0) {
        if (mip_field && mip_field != cursor) fail("mip address " + std::to_string(mip_field) + " is not after the base (" + std::to_string(cursor) + ")");
    }
    std::uint64_t tail_offset = tail_level == 0 ? 0 : ~0ull;
    for (std::uint32_t l = 1; l <= mip_max; ++l) {
        XenosLevelLayout& L = out[l];
        L.width = std::max(t.width >> l, 1u);
        L.height = std::max(t.height >> l, 1u);
        if (l >= tail_level) {
            if (tail_offset == ~0ull) { tail_offset = cursor; cursor += tail_slice(tail_level) * faces; }
            L.packed = true;
            L.offset = tail_offset;
            L.pitch_blocks = tail_pitch(tail_level);
            L.face_stride = tail_slice(tail_level);
            const auto o = packed_mip_offset(t.width, t.height, l);
            L.tail_x = o[0] / d, L.tail_y = o[1] / d;
            continue;
        }
        const std::uint32_t pw = std::max(next_pow2(t.width) >> l, 1u), ph = std::max(next_pow2(t.height) >> l, 1u);
        const std::uint32_t wb = (pw + d - 1) / d, hb = (ph + d - 1) / d;
        L.pitch_blocks = static_cast<std::uint32_t>(align_up(wb, 32));
        L.face_stride = align_up(std::uint64_t(L.pitch_blocks) * align_up(hb, 32) * bpb, 4096);
        L.offset = cursor;
        cursor += L.face_stride * faces;
    }
    if (end) *end = cursor;
    return out;
}

GpuTexture extract_xenos_texture(std::span<const std::uint8_t> rx2, const Rx2Texture& t) {
    const auto sh = shape_of(t.format);
    if (!sh) fail("format " + std::to_string(t.format) + " is not supported");
    std::uint64_t end = 0;
    const auto layout = xenos_texture_layout(t, &end);
    if (t.data_offset > rx2.size() || t.data_size > rx2.size() - t.data_offset) fail("payload past the arena");
    if (end > t.data_size) fail(t.name + ": layout needs " + std::to_string(end) + " bytes, the resource has " + std::to_string(t.data_size));
    // The fetch constant's endian swap over the payload; the units are then little-endian (park_models.cpp).
    std::vector<std::uint8_t> src(rx2.begin() + std::ptrdiff_t(t.data_offset), rx2.begin() + std::ptrdiff_t(t.data_offset + end));
    if (t.endian == 1) for (std::size_t i = 0; i + 1 < src.size(); i += 2) std::swap(src[i], src[i + 1]);
    else if (t.endian == 2) for (std::size_t i = 0; i + 3 < src.size(); i += 4) { std::swap(src[i], src[i + 3]); std::swap(src[i + 1], src[i + 2]); }
    else if (t.endian == 3) for (std::size_t i = 0; i + 3 < src.size(); i += 4) { std::swap(src[i], src[i + 2]); std::swap(src[i + 1], src[i + 3]); }

    GpuTexture out;
    out.format = sh->format;
    out.width = t.width;
    out.height = t.height;
    out.faces = t.dimension == 3 ? 6u : 1u;
    const std::uint32_t d = sh->dim, bpb = sh->bytes;
    const unsigned bytes_log2 = static_cast<unsigned>(std::countr_zero(bpb));
    std::size_t total = 0;
    out.levels.resize(layout.size());
    for (std::size_t l = 0; l < layout.size(); ++l) {
        auto& L = out.levels[l];
        L.width = layout[l].width;
        L.height = layout[l].height;
        L.offset = total;
        L.face_size = std::size_t((L.width + d - 1) / d) * ((L.height + d - 1) / d) * bpb;
        total = static_cast<std::size_t>(align_up(total + L.face_size * out.faces, 16));
    }
    out.data.assign(total, 0);
    for (std::size_t l = 0; l < layout.size(); ++l) {
        const auto& X = layout[l];
        const auto& L = out.levels[l];
        const std::uint32_t wb = (L.width + d - 1) / d, hb = (L.height + d - 1) / d;
        for (std::uint32_t f = 0; f < out.faces; ++f) {
            const std::uint64_t slice = X.offset + X.face_stride * f;
            std::uint8_t* dst = out.data.data() + L.offset + L.face_size * f;
            for (std::uint32_t y = 0; y < hb; ++y)
                for (std::uint32_t x = 0; x < wb; ++x) {
                    const std::uint64_t at = slice + tiled_offset(x + X.tail_x, y + X.tail_y, X.pitch_blocks, bytes_log2);
                    if (at + bpb > src.size()) fail("block past the payload");
                    std::memcpy(dst + (std::size_t(y) * wb + x) * bpb, src.data() + at, bpb);
                }
        }
    }
    return out;
}

std::vector<std::uint8_t> pack_saved_dxt1(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::uint32_t levels) {
    if (rgba.size() != std::size_t(width) * height * 4) fail("a picture of another size");
    std::uint64_t end = 0;
    const auto layout = xenos_texture_layout(saved_dxt1(width, height, levels, 0), &end);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(end));
    JpegImage level{width, height, {rgba.begin(), rgba.end()}};
    for (const auto& L : layout) {
        if (L.width != level.width || L.height != level.height) level = resize_bilinear(level, L.width, L.height);
        for (std::uint32_t by = 0; by * 4 < L.height; ++by)
            for (std::uint32_t bx = 0; bx * 4 < L.width; ++bx) {
                Px px[16];
                for (std::uint32_t i = 0; i < 16; ++i)
                    std::memcpy(px[i].data(), &level.rgba[(std::size_t(std::min(by * 4 + i / 4, L.height - 1)) * L.width + std::min(bx * 4 + i % 4, L.width - 1)) * 4], 4);
                std::uint8_t* block = out.data() + L.offset + tiled_offset(bx + L.tail_x, by + L.tail_y, L.pitch_blocks, 3);
                encode_colour_block(px, block);
                for (unsigned i = 0; i < 8; i += 2) std::swap(block[i], block[i + 1]);
            }
    }
    return out;
}
GpuTexture unpack_saved_dxt1(std::span<const std::uint8_t> stored, std::uint32_t width, std::uint32_t height, std::uint32_t levels) {
    return extract_xenos_texture(stored, saved_dxt1(width, height, levels, stored.size()));
}

std::vector<std::uint8_t> decode_xenos_block(std::span<const std::uint8_t> rx2, const Rx2Texture& t, std::uint32_t bx, std::uint32_t by) {
    const auto sh = shape_of(t.format);
    if (!sh) fail("format " + std::to_string(t.format) + " is not supported");
    const auto layout = xenos_texture_layout(t);
    if (layout.empty()) fail("no levels");
    const auto& X = layout.front();
    const std::uint32_t d = sh->dim, bpb = sh->bytes;
    const unsigned bytes_log2 = static_cast<unsigned>(std::countr_zero(bpb));
    const std::uint64_t at = X.offset + tiled_offset(bx + X.tail_x, by + X.tail_y, X.pitch_blocks, bytes_log2);
    if (t.data_offset > rx2.size() || at + bpb > t.data_size || t.data_offset + at + bpb > rx2.size()) fail("block past the payload");
    std::array<std::uint8_t, 16> b{};
    std::memcpy(b.data(), rx2.data() + t.data_offset + at, bpb); // `at` is a multiple of the block size: the swap units line up
    if (t.endian == 1) for (std::size_t i = 0; i + 1 < bpb; i += 2) std::swap(b[i], b[i + 1]);
    else if (t.endian == 2) for (std::size_t i = 0; i + 3 < bpb; i += 4) { std::swap(b[i], b[i + 3]); std::swap(b[i + 1], b[i + 2]); }
    else if (t.endian == 3) for (std::size_t i = 0; i + 3 < bpb; i += 4) { std::swap(b[i], b[i + 2]); std::swap(b[i + 1], b[i + 3]); }
    Px px[16];
    decode_unit(sh->format, b.data(), px);
    std::vector<std::uint8_t> out(std::size_t(d) * d * 4);
    for (std::uint32_t i = 0; i < d * d; ++i) std::memcpy(out.data() + i * 4, px[i].data(), 4);
    return out;
}

void flip_texture_rows(GpuTexture& t) {
    if (t.faces != 1) return;
    const std::uint32_t d = gpu_format_block_dim(t.format), bpb = gpu_format_block_bytes(t.format);
    std::vector<std::uint8_t> row;
    for (const auto& L : t.levels) {
        const std::uint32_t wb = (L.width + d - 1) / d, hb = (L.height + d - 1) / d;
        const std::size_t pitch = std::size_t(wb) * bpb;
        std::uint8_t* p = t.data.data() + L.offset;
        for (std::uint32_t y = 0; y < hb / 2; ++y)
            std::swap_ranges(p + y * pitch, p + (y + 1) * pitch, p + (hb - 1 - y) * pitch);
        if (d > 1) {
            const unsigned rows = std::min<std::uint32_t>(L.height, 4u);
            for (std::size_t b = 0; b < std::size_t(wb) * hb; ++b) flip_block(t.format, p + b * bpb, rows);
        }
    }
    t.rows_flipped = !t.rows_flipped;
}

std::vector<std::uint8_t> decode_texture_level(const GpuTexture& t, std::uint32_t level, std::uint32_t face) {
    if (level >= t.levels.size() || face >= t.faces) throw std::out_of_range("decode_texture_level");
    const auto& L = t.levels[level];
    const std::uint32_t d = gpu_format_block_dim(t.format), bpb = gpu_format_block_bytes(t.format);
    const std::uint32_t wb = (L.width + d - 1) / d, hb = (L.height + d - 1) / d;
    std::vector<std::uint8_t> out(std::size_t(L.width) * L.height * 4);
    const std::uint8_t* p = t.data.data() + L.offset + L.face_size * face;
    Px px[16];
    for (std::uint32_t by = 0; by < hb; ++by)
        for (std::uint32_t bx = 0; bx < wb; ++bx) {
            decode_unit(t.format, p + (std::size_t(by) * wb + bx) * bpb, px);
            for (std::uint32_t y = 0; y < d; ++y)
                for (std::uint32_t x = 0; x < d; ++x) {
                    const std::uint32_t tx = bx * d + x, ty = by * d + y;
                    if (tx >= L.width || ty >= L.height) continue;
                    std::memcpy(out.data() + (std::size_t(ty) * L.width + tx) * 4, px[y * d + x].data(), 4);
                }
        }
    return out;
}

} // namespace skate3::assets
