// SPDX-License-Identifier: GPL-3.0-only
// Xenos texture layout and row-flip tests (assets/xenos_texture.hpp), no game data needed. The layout sizes are the BaseResource sizes
// of real University textures (skate3_xenos_textures: all 2,735 world textures match their layout); the flips are checked against the
// reference decoder (a flipped texture must decode to the vertically mirrored image, for every level).
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace skate3::assets;

namespace {
unsigned checks = 0;
void require(bool condition, const std::string& label) { ++checks; if (!condition) throw std::runtime_error(label); }

// A texture header as parse_rx2 fills it: format, size, levels, packed tail, dimension, the mip address (pages after the base).
Rx2Texture texture(std::uint32_t format, std::uint32_t w, std::uint32_t h, std::uint32_t levels, bool packed, bool cube, std::uint32_t mip_pages) {
    Rx2Texture t;
    t.format = format;
    t.width = w;
    t.height = h;
    t.tiled = true;
    t.dimension = cube ? 3u : 1u;
    const std::uint32_t pitch32 = (w + 31) / 32;
    t.fetch[0] = (1u << 31) | (pitch32 << 22);
    t.fetch[1] = format;
    t.fetch[2] = (w - 1) | ((h - 1) << 13);
    t.fetch[4] = (levels - 1) << 6;
    t.fetch[5] = (t.dimension << 9) | (packed ? 1u << 11 : 0u) | (mip_pages << 12);
    return t;
}

void layout_sizes() {
    struct Case { const char* name; std::uint32_t format, w, h, levels; bool cube; std::uint32_t mip_pages; std::uint64_t size; };
    const Case cases[] = {
        {"128x128 565, 8 levels", 4, 128, 128, 8, false, 8, 49152},
        {"128x128 DXT1, 8 levels", 18, 128, 128, 8, false, 2, 32768},
        {"256x256 DXT1, 9 levels", 18, 256, 256, 9, false, 8, 65536},
        {"256x256 DXT5, 9 levels", 20, 256, 256, 9, false, 16, 131072},
        {"16x16 565 packed base, 5 levels", 4, 16, 16, 5, false, 0, 4096},
        {"16x64 8888 packed base, 7 levels", 6, 16, 64, 7, false, 0, 8192},
        {"256x32 8888, 9 levels", 6, 256, 32, 9, false, 8, 49152},
        {"cube 256 DXT1, 9 levels", 18, 256, 256, 9, true, 48, 393216},
        {"cube 32 565, 6 levels", 4, 32, 32, 6, true, 6, 49152},
        {"cube 512 DXT1, 10 levels", 18, 512, 512, 10, true, 192, 1179648},
    };
    for (const auto& c : cases) {
        std::uint64_t end = 0;
        const auto levels = xenos_texture_layout(texture(c.format, c.w, c.h, c.levels, true, c.cube, c.mip_pages), &end);
        require(end == c.size, std::string("layout size: ") + c.name + " = " + std::to_string(end));
        require(levels.size() == c.levels, std::string("level count: ") + c.name);
    }
    // a mip address that disagrees with the base slices is refused
    bool refused = false;
    try { (void)xenos_texture_layout(texture(18, 256, 256, 9, true, false, 9)); } catch (const std::exception&) { refused = true; }
    require(refused, "mip address mismatch refused");
}

// A picture packed as the saves keep it comes back, every level of it: a ramp (one channel falls where another rises) and one colour.
void saved_picture() {
    const std::uint32_t w = 128, h = 256;
    std::vector<std::uint8_t> ramp, plain;
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            ramp.insert(ramp.end(), {std::uint8_t(x * 2), std::uint8_t(y), std::uint8_t(255 - x * 2), 255});
            plain.insert(plain.end(), {200, 40, 90, 255});
        }
    const auto stored = pack_saved_dxt1(ramp, w, h, 8);
    require(stored.size() == 40960, "a team photo card's size in the save");
    require(pack_saved_dxt1(std::vector<std::uint8_t>(512 * 256 * 4), 512, 256, 6).size() == 106496, "a career photo's size in the save");
    const auto back = unpack_saved_dxt1(stored, w, h, 8), one = unpack_saved_dxt1(pack_saved_dxt1(plain, w, h, 8), w, h, 8);
    require(back.format == GpuTextureFormat::bc1 && back.levels.size() == 8, "saved picture: format and levels");
    for (std::uint32_t l = 0; l < 8; ++l) {
        const std::uint32_t lw = back.levels[l].width, lh = back.levels[l].height;
        const auto texels = decode_texture_level(back, l), colour = decode_texture_level(one, l);
        int worst = 0, off = 0;
        for (std::uint32_t y = 0; y < lh; ++y)
            for (std::uint32_t x = 0; x < lw; ++x) {
                const auto *p = &texels[(std::size_t(y) * lw + x) * 4], *q = &colour[(std::size_t(y) * lw + x) * 4];
                const int r = int(((x * 2 + 1) << l) - 1), g = int(((y * 2 + 1) << l) / 2);
                worst = std::max({worst, std::abs(p[0] - r), std::abs(p[1] - g), std::abs(p[2] - (255 - r)), 255 - p[3]});
                off = std::max({off, std::abs(q[0] - 200), std::abs(q[1] - 40), std::abs(q[2] - 90), 255 - q[3]});
            }
        // a block's colours lie on one line: the green of a block's corner may be off by its whole ramp (3 texels), and 5 bits a channel
        require(worst <= 8 + (3 << l), "saved picture: level " + std::to_string(l) + " is off by " + std::to_string(worst));
        require(off <= 5, "saved picture: one colour, level " + std::to_string(l) + " is off by " + std::to_string(off));
    }
    bool refused = false;
    try { (void)unpack_saved_dxt1(std::span(stored).first(4096), w, h, 8); } catch (const std::exception&) { refused = true; }
    require(refused, "saved picture: a cut one is refused");
}

// Fills every level with pseudo-random blocks, flips, and checks each decoded level is the mirror of the unflipped decode.
void flip_matches_decode(GpuTextureFormat format, std::uint32_t w, std::uint32_t h) {
    GpuTexture g;
    g.format = format;
    g.width = w;
    g.height = h;
    const std::uint32_t d = gpu_format_block_dim(format), bpb = gpu_format_block_bytes(format);
    std::size_t total = 0;
    for (std::uint32_t l = 0;; ++l) {
        GpuTextureLevel L;
        L.width = std::max(w >> l, 1u);
        L.height = std::max(h >> l, 1u);
        L.offset = total;
        L.face_size = std::size_t((L.width + d - 1) / d) * ((L.height + d - 1) / d) * bpb;
        total = (total + L.face_size + 15) & ~std::size_t{15};
        g.levels.push_back(L);
        if (L.width == 1 && L.height == 1) break;
    }
    g.data.resize(total);
    std::uint32_t seed = 0x12345678u;
    for (auto& b : g.data) { seed = seed * 1664525u + 1013904223u; b = static_cast<std::uint8_t>(seed >> 24); }
    GpuTexture f = g;
    flip_texture_rows(f);
    for (std::uint32_t l = 0; l < g.levels.size(); ++l) {
        const auto a = decode_texture_level(g, l), b = decode_texture_level(f, l);
        const auto& L = g.levels[l];
        bool mirrored = true;
        for (std::uint32_t y = 0; y < L.height && mirrored; ++y)
            for (std::uint32_t x = 0; x < L.width * 4; ++x)
                if (a[std::size_t(y) * L.width * 4 + x] != b[std::size_t(L.height - 1 - y) * L.width * 4 + x]) { mirrored = false; break; }
        require(mirrored, std::string("flip mirrors ") + gpu_format_name(format) + " level " + std::to_string(l));
    }
    flip_texture_rows(f);
    require(f.data == g.data, std::string("double flip restores ") + gpu_format_name(format));
}
} // namespace

int main() try {
    layout_sizes();
    saved_picture();
    for (const auto f : {GpuTextureFormat::bc1, GpuTextureFormat::bc2, GpuTextureFormat::bc3, GpuTextureFormat::bc5, GpuTextureFormat::b5g6r5,
                         GpuTextureFormat::b8g8r8a8, GpuTextureFormat::r8}) {
        flip_matches_decode(f, 64, 16);
        flip_matches_decode(f, 8, 32);
    }
    std::printf("xenos texture tests: %u checks passed\n", checks);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAILED: %s (after %u checks)\n", e.what(), checks);
    return 1;
}
