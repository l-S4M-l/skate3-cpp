// SPDX-License-Identifier: GPL-3.0-only
// ==== skate.Park ==== piece / object models straight from the game data (park_models.hpp). The field rules mirror what
// tools/park/convert_park_objects.py extracted through the old recomp pipeline (mdl_parser / rx2_parser / map_writer /
// prepare_hawaiian_dream, MIT, (c) 2026 duckyinnit and the Skate 3 Custom Engine Layer contributors; read as references only),
// reading the RX2 through rx2_world.hpp; deviations are listed in park_models.hpp.
#include "skate3/assets/park_models.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/xenos_texture.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>

namespace skate3::assets {
namespace {

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error("park model: " + message); }

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t p) {
    if (p > b.size() || b.size() - p < 4) fail("read past the arena");
    return (std::uint32_t(b[p]) << 24) | (std::uint32_t(b[p + 1]) << 16) | (std::uint32_t(b[p + 2]) << 8) | b[p + 3];
}
std::uint16_t be16(std::span<const std::uint8_t> b, std::size_t p) {
    if (p > b.size() || b.size() - p < 2) fail("read past the arena");
    return static_cast<std::uint16_t>((b[p] << 8) | b[p + 1]);
}
float bef(std::span<const std::uint8_t> b, std::size_t p) { return std::bit_cast<float>(be32(b, p)); }

// NUL-terminated string at `at` (at most 64 KiB, as the old parser reads them); "" past the arena.
std::string cstring(std::span<const std::uint8_t> b, std::size_t at) {
    if (at >= b.size()) return {};
    const std::size_t end = std::min(b.size(), at + 65536);
    std::size_t e = at;
    while (e < end && b[e]) ++e;
    return std::string(reinterpret_cast<const char*>(b.data() + at), e - at);
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    return out;
}

std::string hex_id(std::uint64_t id) {
    char text[24];
    std::snprintf(text, sizeof text, "0x%016llx", static_cast<unsigned long long>(id));
    return text;
}

// "0x" + 16 hex digits -> the id; nullopt otherwise.
std::optional<std::uint64_t> parse_hex_id(std::string_view s) {
    if (s.size() != 18 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return std::nullopt;
    std::uint64_t v = 0;
    const auto r = std::from_chars(s.data() + 2, s.data() + s.size(), v, 16);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// prepare_hawaiian_dream._material_texture_id: a channel counts when its string ends in "0x" + 16 hex digits (or names a
// layer / chromaticity page).
bool names_texture(const std::string& value) {
    if (value.empty()) return false;
    if (value.size() >= 18) {
        const std::string_view tail(value.data() + value.size() - 18, 18);
        if (tail[0] == '0' && (tail[1] == 'x' || tail[1] == 'X') && std::all_of(tail.begin() + 2, tail.end(), is_hex)) return true;
    }
    const auto l = lower(value);
    return l.starts_with("layerpage_") || l.starts_with("chromo_");
}

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4): the writer's asset id
std::string sha256_hex(std::span<const std::uint8_t> data) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto block = [&](const std::uint8_t* p) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (std::uint32_t(p[4 * i]) << 24) | (std::uint32_t(p[4 * i + 1]) << 16) | (std::uint32_t(p[4 * i + 2]) << 8) | p[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t t1 = hh + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const std::uint32_t t2 = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    };
    std::size_t full = data.size() / 64;
    for (std::size_t i = 0; i < full; ++i) block(data.data() + 64 * i);
    std::uint8_t tail[128]{};
    const std::size_t rest = data.size() - 64 * full;
    if (rest) std::memcpy(tail, data.data() + 64 * full, rest);
    tail[rest] = 0x80;
    const std::size_t tail_blocks = rest + 9 > 64 ? 2 : 1;
    const std::uint64_t bits = std::uint64_t(data.size()) * 8;
    for (int i = 0; i < 8; ++i) tail[tail_blocks * 64 - 1 - std::size_t(i)] = static_cast<std::uint8_t>(bits >> (8 * i));
    for (std::size_t i = 0; i < tail_blocks; ++i) block(tail + 64 * i);
    std::string out;
    char hex[9];
    for (const auto v : h) { std::snprintf(hex, sizeof hex, "%08x", v); out += hex; }
    return out;
}

// ---------------------------------------------------------------- Python repr(float) of a double (the old parser's float text)
std::string python_repr(double v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
    if (v == 0) return std::signbit(v) ? "-0.0" : "0.0";
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::scientific); // shortest round trip
    std::string s(buf, r.ptr);
    std::string sign;
    if (s[0] == '-') { sign = "-"; s.erase(0, 1); }
    const auto e = s.find('e');
    std::string digits = s.substr(0, e);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    const int exponent = std::stoi(s.substr(e + 1));
    const int decpt = exponent + 1; // value = 0.d1d2... x 10^decpt
    const int n = static_cast<int>(digits.size());
    std::string out;
    if (decpt <= -4 || decpt > 16) {
        out = digits.substr(0, 1);
        if (n > 1) out += "." + digits.substr(1);
        char ex[16];
        std::snprintf(ex, sizeof ex, "e%c%02d", exponent < 0 ? '-' : '+', exponent < 0 ? -exponent : exponent);
        out += ex;
    } else if (decpt <= 0) out = "0." + std::string(static_cast<std::size_t>(-decpt), '0') + digits;
    else if (decpt >= n) out = digits + std::string(static_cast<std::size_t>(decpt - n), '0') + ".0";
    else out = digits.substr(0, static_cast<std::size_t>(decpt)) + "." + digits.substr(static_cast<std::size_t>(decpt));
    return sign + out;
}

float half_to_float(std::uint16_t h) {
    const unsigned e = (h >> 10) & 31u, m = h & 1023u;
    float v;
    if (e == 0) v = std::ldexp(float(m), -24);
    else if (e == 31) v = m ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    else v = std::ldexp(float(1024u + m), int(e) - 25);
    return (h & 0x8000u) ? -v : v;
}

// np.nan_to_num: NaN -> 0, +-inf -> +-FLT_MAX (the old parser applies it to positions and UVs).
float finite(float v) {
    if (std::isnan(v)) return 0.f;
    if (std::isinf(v)) return v > 0 ? std::numeric_limits<float>::max() : -std::numeric_limits<float>::max();
    return v;
}

// One vertex element (big-endian components; Xbox 360 D3DDECLTYPE split as rx2_world.hpp). Returns the component count, 0 when
// the format is not read here. 16-bit integer formats: normalised signed /32767 clamped to -1 (D3DDECLTYPE_SHORT2N/4N),
// unsigned /65535, integer formats raw. Format 16 (HEND3N): x, y 11 bits, z 10 bits, signed /1023, /511 (as the old decoder).
unsigned read_element(std::span<const std::uint8_t> b, std::size_t at, const XenosVertexElement& e, float out[4]) {
    switch (e.gpu_format()) {
    case 36: case 37: case 57: case 38: {
        const unsigned n = e.gpu_format() == 36 ? 1u : e.gpu_format() == 37 ? 2u : e.gpu_format() == 57 ? 3u : 4u;
        for (unsigned c = 0; c < n; ++c) out[c] = bef(b, at + 4 * c);
        return n;
    }
    case 31: case 32: {
        const unsigned n = e.gpu_format() == 31 ? 2u : 4u;
        for (unsigned c = 0; c < n; ++c) out[c] = half_to_float(be16(b, at + 2 * c));
        return n;
    }
    case 25: case 26: {
        const unsigned n = e.gpu_format() == 25 ? 2u : 4u;
        for (unsigned c = 0; c < n; ++c) {
            const std::uint16_t raw = be16(b, at + 2 * c);
            if (e.is_signed()) {
                const float s = float(static_cast<std::int16_t>(raw));
                out[c] = e.is_integer() ? s : std::max(-1.f, s / 32767.f);
            } else out[c] = e.is_integer() ? float(raw) : float(raw) / 65535.f;
        }
        return n;
    }
    case 16: {
        const std::uint32_t w = be32(b, at);
        const auto part = [&](unsigned shift, unsigned bits) {
            int v = static_cast<int>((w >> shift) & ((1u << bits) - 1u));
            if (v >= (1 << (bits - 1))) v -= 1 << bits;
            return float(v);
        };
        out[0] = part(0, 11) / 1023.f; out[1] = part(11, 11) / 1023.f; out[2] = part(22, 10) / 511.f;
        return 3;
    }
    default: return 0;
    }
}

using Vec3 = std::array<float, 3>;
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float norm(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
Vec3 normalise(const Vec3& a) { const float l = std::max(norm(a), 1e-20f); return {a[0] / l, a[1] / l, a[2] / l}; } // map_writer.normalise

// ---------------------------------------------------------------- textures

struct Shape { unsigned bw, bh, bytes; };
std::optional<Shape> shape_of(std::uint32_t format) {
    switch (format) {
    case 2: return Shape{1, 1, 1};   // k_8
    case 4: return Shape{1, 1, 2};   // k_5_6_5
    case 6: return Shape{1, 1, 4};   // k_8_8_8_8
    case 18: return Shape{4, 4, 8};  // k_DXT1
    case 19: return Shape{4, 4, 16}; // k_DXT2_3
    case 20: return Shape{4, 4, 16}; // k_DXT4_5
    case 49: return Shape{4, 4, 16}; // k_DXN
    default: return std::nullopt;
    }
}

// XGAddress2DTiledOffset in bytes (retail_texture_decode._tiled_offset_2d); pitch in units, aligned to 32.
std::size_t tiled_offset(std::uint32_t x, std::uint32_t y, std::uint32_t pitch, std::uint32_t bytes_log2) {
    pitch = (pitch + 31u) & ~31u;
    const std::uint32_t macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (bytes_log2 + 7);
    const std::uint32_t micro = ((x & 7u) + ((y & 0xEu) << 2)) << bytes_log2;
    const std::uint32_t offset = macro + ((micro & ~0xFu) << 1) + (micro & 0xFu) + ((y & 1u) << 4);
    return ((offset & ~0x1FFu) << 3) + ((y & 16u) << 7) + ((offset & 0x1C0u) << 2) + (((((y & 8u) >> 2) + (x >> 3)) & 3u) << 6) +
           (offset & 0x3Fu);
}

using Px = std::array<std::uint8_t, 4>;

// rx2_parser._dxt1_block on the swapped (little-endian) block: truncating 565 expansion, rounded thirds in 4-colour mode,
// truncated half + transparent black in 3-colour mode (DXT1 only; DXT2..5 colour blocks always use 4 colours).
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

// rx2_parser._alpha_table / _dxt5_block: 8 interpolated values (truncating /7, /5), 3-bit indices.
void alpha_block(const std::uint8_t* s, std::uint8_t* out) {
    const unsigned a0 = s[0], a1 = s[1];
    unsigned t[8] = {a0, a1};
    if (a0 > a1) for (unsigned i = 0; i < 6; ++i) t[2 + i] = ((6 - i) * a0 + (i + 1) * a1) / 7;
    else { t[2] = (4 * a0 + a1) / 5; t[3] = (3 * a0 + 2 * a1) / 5; t[4] = (2 * a0 + 3 * a1) / 5; t[5] = (a0 + 4 * a1) / 5; t[6] = 0; t[7] = 255; }
    std::uint64_t bits = 0;
    for (unsigned i = 0; i < 6; ++i) bits |= std::uint64_t(s[2 + i]) << (8 * i);
    for (unsigned p = 0; p < 16; ++p) out[p] = static_cast<std::uint8_t>(t[(bits >> (3 * p)) & 7u]);
}

// One unit (texel or 4x4 block) of `format` from little-endian (endian-swapped) bytes.
void decode_unit(std::uint32_t format, const std::uint8_t* s, Px* out) {
    switch (format) {
    case 2: out[0] = {s[0], s[0], s[0], s[0]}; break;
    case 4: {
        const unsigned v = s[0] | (unsigned(s[1]) << 8);
        out[0] = {std::uint8_t(((v >> 11) & 31u) * 255u / 31u), std::uint8_t(((v >> 5) & 63u) * 255u / 63u), std::uint8_t((v & 31u) * 255u / 31u), 255};
        break;
    }
    case 6: out[0] = {s[2], s[1], s[0], s[3]}; break; // A in the high byte of the 32-bit word (rx2_parser A8R8G8B8, INFERRED)
    case 18: colour_block(s, true, out); break;
    case 19: {
        colour_block(s + 8, false, out);
        for (unsigned p = 0; p < 16; ++p) out[p][3] = static_cast<std::uint8_t>(((s[p / 2] >> (4 * (p & 1u))) & 15u) * 17u);
        break;
    }
    case 20: {
        colour_block(s + 8, false, out);
        std::uint8_t a[16];
        alpha_block(s, a);
        for (unsigned p = 0; p < 16; ++p) out[p][3] = a[p];
        break;
    }
    case 49: {
        std::uint8_t r[16], g[16];
        alpha_block(s, r);
        alpha_block(s + 8, g);
        for (unsigned p = 0; p < 16; ++p) out[p] = {r[p], g[p], 0, 255};
        break;
    }
    default: break;
    }
}

std::optional<SkateTexture> decode_texture(std::span<const std::uint8_t> rx2, ParkTextureInfo* info, std::string* error, bool decode,
                                           std::string_view name = {}) {
    const auto set_error = [&](std::string e) { if (error) *error = std::move(e); return std::nullopt; };
    Rx2Arena arena;
    try { arena = parse_rx2(rx2); } catch (const std::exception& e) { return set_error(e.what()); }
    if (arena.textures.empty()) return set_error("no texture object");
    const Rx2Texture* chosen = &arena.textures.front(); // rx2_parser's tex.textures[0]
    if (!name.empty()) { // decode_named_rx2_texture: the texture whose reference name is `name`
        chosen = nullptr;
        for (const auto& candidate : arena.textures) if (candidate.name == name) { chosen = &candidate; break; }
        if (!chosen) return set_error("no texture named " + std::string(name));
    }
    const Rx2Texture& t = *chosen;
    ParkTextureInfo local;
    local.format = t.format;
    local.endian = t.endian;
    local.dimension = t.dimension;
    local.tiled = t.tiled;
    const auto sh = shape_of(t.format);
    const bool cube = t.dimension == 3;
    if (!sh) { if (info) *info = local; return set_error("texture format " + std::to_string(t.format) + " is not decoded"); }
    if (t.dimension != 1 && !cube) { if (info) *info = local; return set_error("texture dimension " + std::to_string(t.dimension) + " is not decoded"); }
    if (!t.width || !t.height || t.width > 8192 || t.height > 8192) return set_error("bad texture size");
    if (t.data_offset > rx2.size() || t.data_size > rx2.size() - t.data_offset) return set_error("texture data past the arena");
    const unsigned uw = (t.width + sh->bw - 1) / sh->bw, uh = (t.height + sh->bh - 1) / sh->bh;
    const std::uint32_t fetch_pitch = ((t.fetch[0] >> 22) & 0x1FFu) * 32u / sh->bw;
    const std::uint32_t pitch = std::max<std::uint32_t>(uw, fetch_pitch);
    // Packed mip tail (Xenia GetPackedMipOffset, mip 0): the base sits at 16 texels in x (square / tall) or y (wide) of the tail
    // tile when packed_mips is set and the shorter side is at most 16 texels.
    const auto log2_ceil = [](std::uint32_t v) { return v <= 1 ? 0u : 32u - static_cast<unsigned>(std::countl_zero(v - 1)); };
    const unsigned lw = log2_ceil(t.width), lh = log2_ceil(t.height);
    std::uint32_t ox = 0, oy = 0;
    if (((t.fetch[5] >> 11) & 1u) && std::min(lw, lh) <= 4) {
        local.packed_tail = true;
        if (lw > lh) oy = 16 / sh->bh; else ox = 16 / sh->bw;
    }
    SkateTexture out;
    out.width = t.width;
    out.height = cube ? t.height * 6 : t.height;
    out.colour_space = 1;
    if (info) *info = local;
    if (!decode) return out;
    // the fetch constant's endian swap over the whole payload, then units read little-endian
    std::vector<std::uint8_t> data(rx2.begin() + std::ptrdiff_t(t.data_offset), rx2.begin() + std::ptrdiff_t(t.data_offset + t.data_size));
    if (t.endian == 1) for (std::size_t i = 0; i + 1 < data.size(); i += 2) std::swap(data[i], data[i + 1]);
    else if (t.endian == 2) for (std::size_t i = 0; i + 3 < data.size(); i += 4) { std::swap(data[i], data[i + 3]); std::swap(data[i + 1], data[i + 2]); }
    else if (t.endian == 3) for (std::size_t i = 0; i + 3 < data.size(); i += 4) { std::swap(data[i], data[i + 2]); std::swap(data[i + 1], data[i + 3]); }
    const unsigned bytes_log2 = static_cast<unsigned>(std::countr_zero(sh->bytes));
    const std::size_t aligned_pitch = (pitch + 31u) & ~31u, aligned_rows = (uh + 31u) & ~31u;
    const std::size_t face_stride = (aligned_pitch * aligned_rows * sh->bytes + 4095u) & ~std::size_t(4095);
    out.rgba.assign(std::size_t(out.width) * out.height * 4, 0);
    Px px[16];
    for (unsigned face = 0; face < (cube ? 6u : 1u); ++face) {
        const std::size_t base = face * face_stride;
        for (std::uint32_t y = 0; y < uh; ++y)
            for (std::uint32_t x = 0; x < uw; ++x) {
                const std::size_t at = base + (t.tiled ? tiled_offset(x + ox, y + oy, pitch, bytes_log2)
                                                       : (std::size_t(y + oy) * pitch + x + ox) * sh->bytes);
                if (at + sh->bytes > data.size()) continue; // unreadable: left zero, as the old decoder leaves it
                decode_unit(t.format, data.data() + at, px);
                for (unsigned py = 0; py < sh->bh; ++py)
                    for (unsigned qx = 0; qx < sh->bw; ++qx) {
                        const std::uint32_t tx = x * sh->bw + qx, ty = y * sh->bh + py;
                        if (tx >= t.width || ty >= t.height) continue;
                        std::memcpy(out.rgba.data() + ((std::size_t(face) * t.height + ty) * t.width + tx) * 4, px[py * sh->bw + qx].data(), 4);
                    }
            }
    }
    return out;
}

// map_writer.packed_texture: 2D textures are stored with their rows flipped, cube strips as decoded.
void writer_rows(SkateTexture& t, bool cube) {
    if (cube || t.rgba.empty()) return;
    const std::size_t pitch = std::size_t(t.width) * 4;
    for (std::uint32_t y = 0; y < t.height / 2; ++y)
        std::swap_ranges(t.rgba.begin() + std::ptrdiff_t(y * pitch), t.rgba.begin() + std::ptrdiff_t((y + 1) * pitch),
                         t.rgba.begin() + std::ptrdiff_t((t.height - 1 - y) * pitch));
}

// ---------------------------------------------------------------- materials

// prepare_hawaiian_dream.RETAIL_TEXTURE_CHANNELS
constexpr const char* kChannels[] = {"diffuse", "transparent", "normal", "normal2", "specular", "lightmap", "chromaticity",
                                     "detail", "macrooverlay", "decal", "environment", "noise"};

// One material group: the parameters from a Name record up to the next (prepare_hawaiian_dream._group_material_parameters),
// names in first-occurrence order with every value; plus the last binary id of each channel (backdrop.texture_groups).
struct Group {
    std::vector<RetailParameter> parameters;
    std::map<std::string, std::uint64_t, std::less<>> ids;
    std::uint64_t name_guid = 0;
    const std::vector<std::string>* values(std::string_view name) const {
        for (const auto& p : parameters) if (p.name == name) return &p.values;
        return nullptr;
    }
    std::string first(std::string_view name) const { // _first_parameter ("" = None)
        const auto* v = values(name);
        return v && !v->empty() ? v->front() : std::string();
    }
};

// map_writer / retail_material.py rules (INFERRED there; kept as the converted maps carry them).
std::uint32_t shader_family(const std::string& name) {
    const auto s = lower(name);
    if (s.starts_with("environment.reflective_simple")) return 6;
    if (s.starts_with("environment.reflective_trans")) return 13;
    if (s.starts_with("environment.reflective")) return 5;
    if (s.starts_with("environment.decal_tileable")) return 4;
    if (s.starts_with("environment.decal")) return 3;
    if (s.starts_with("environment.default")) return 1;
    if (s == "environment.transparent") return 16;
    if (s.starts_with("environmentsimple.alphatest")) return 7;
    if (s.starts_with("environmentsimple.diffuse")) return 8;
    if (s.starts_with("environmentsimple.default")) return 2;
    if (s.starts_with("tree.default")) return 9;
    if (s.starts_with("animated.tree")) return 10;
    if (s.starts_with("proxyworld.")) return 11;
    if (s.starts_with("incandescent.backlituvscroll")) return 14;
    if (s.starts_with("incandescent.default")) return 12;
    if (s.starts_with("water.flowing")) return 30;
    if (s == "water.default" || s == "water.alpha" || s == "water.skatepark") return 33;
    if (s.starts_with("ocean.default")) return 31;
    if (s.starts_with("ocean.reflection")) return 32;
    if (s.starts_with("sky.")) return 40;
    return 0;
}
std::uint32_t render_flags(const std::string& name, std::uint32_t alpha_mode) {
    const auto s = lower(name);
    std::uint32_t f = alpha_mode == 1 ? 1u : alpha_mode == 2 ? 2u : 0u;
    if (s.starts_with("tree.") || s.starts_with("animated.tree") || s.find("alphatest") != std::string::npos) f |= 1 | 4;
    if (s.starts_with("sky.")) f |= 8;
    if (s.starts_with("environment.decal")) f |= 16;
    if (s.starts_with("environment.decal_tileable")) f |= 32;
    if (s.starts_with("water.") || s.starts_with("ocean.")) f |= 64;
    return f;
}
// prepare_hawaiian_dream._material_metadata alpha mode
std::uint32_t alpha_mode_of(const Group& g) {
    const auto s = lower(g.first("AttribulatorMaterialName"));
    if (s == "environment.reflective_trans" || s == "environment.transparent") return 2;
    if (!g.first("transparent").empty() || s.find("alphatest") != std::string::npos || s == "animated.tree" || s == "tree.default") return 1;
    return 0;
}

void le32(std::vector<std::uint8_t>& out, std::uint32_t v) { for (int s = 0; s < 32; s += 8) out.push_back(static_cast<std::uint8_t>(v >> s)); }
void le_string(std::vector<std::uint8_t>& out, const std::string& s) { le32(out, static_cast<std::uint32_t>(s.size())); out.insert(out.end(), s.begin(), s.end()); }

// The bytes map_writer writes for a retail block (what parse_skate_map keeps as retail_definition).
std::vector<std::uint8_t> retail_bytes(const RetailMaterial& r) {
    std::vector<std::uint8_t> out;
    le32(out, static_cast<std::uint32_t>(r.guid)); le32(out, static_cast<std::uint32_t>(r.guid >> 32));
    le32(out, r.handle); le32(out, static_cast<std::uint32_t>(r.group));
    le_string(out, r.shader);
    le32(out, r.family); le32(out, r.render_flags);
    le32(out, static_cast<std::uint32_t>(r.bindings.size()));
    for (const auto& b : r.bindings) { le_string(out, b.role); le32(out, b.texture); le32(out, b.uv_set); le32(out, b.clamp_u); le32(out, b.clamp_v); }
    le32(out, static_cast<std::uint32_t>(r.parameters.size()));
    for (const auto& p : r.parameters) {
        le_string(out, p.name);
        le32(out, static_cast<std::uint32_t>(p.values.size()));
        for (const auto& v : p.values) le_string(out, v);
    }
    le_string(out, r.provenance_json);
    return out;
}

// map_writer's fixed environment block (not authored).
constexpr float kEnvironment[45] = {.10f, .36f, .75f, .64f, .82f, 1.f, .18f, .24f, .30f, 0.f, 11.f, 0.f, 18.f, 0.f,
                                    .045f, .10f, .26f, 1.f, .32f, .10f, .05f, .035f, .06f, .007f, .015f, .045f, .045f, .085f, .17f, .008f, .014f, .032f,
                                    1.f, .96f, .86f, .42f, .56f, .92f, 1.f, .18f, .34f, .10f, 1.f, 1.f, 1.f};

struct MeshData {
    std::size_t index = 0;                          // mesh (descriptor) index
    std::vector<SkateVertex> vertices;
    std::vector<std::uint32_t> faces;               // local indices
    std::optional<std::size_t> group;
    std::map<std::string, std::uint64_t> roles;     // channel -> texture id
    std::string provenance;
};

// The material groups of every material table in arena order (ParkModelLibrary::load; decode_arena_meshes).
struct MaterialGroups { std::vector<Group> groups; std::vector<std::optional<std::size_t>> of_material; };
MaterialGroups material_groups(std::span<const std::uint8_t> bytes, const Rx2Arena& arena) {
    // material groups over every material table in arena order, split at each Name record
    MaterialGroups mg;
    auto& groups = mg.groups;
    auto& group_of_material = mg.of_material;
    group_of_material.resize(arena.materials.size());
    static const std::set<std::string, std::less<>> scalar_names{"detailNormalUVScale", "macroOverlayUVScale", "macroOverlayOpacity", "uAnimationSpeed", "vAnimationSpeed"};
    for (std::size_t mi = 0; mi < arena.materials.size(); ++mi) {
        const auto& m = arena.materials[mi];
        const std::size_t table = arena.dictionary.at(m.table_dict_index).ptr;
        for (const auto& p : m.params) {
            if (p.name == "Name") {
                groups.emplace_back();
                groups.back().name_guid = (std::uint64_t(p.words[4]) << 32) | p.words[5];
                if (!group_of_material[mi]) group_of_material[mi] = groups.size() - 1;
            }
            if (groups.empty()) continue; // records before the first Name belong to no group (the old grouping drops them)
            Group& g = groups.back();
            std::string value;
            if (scalar_names.contains(p.name) || p.type_word == kRx2ParamFloat) value = python_repr(double(std::bit_cast<float>(p.words[4])));
            else value = cstring(bytes, table + p.words[6]);
            auto it = std::find_if(g.parameters.begin(), g.parameters.end(), [&](const RetailParameter& q) { return q.name == p.name; });
            if (it == g.parameters.end()) { g.parameters.push_back({p.name, {}}); it = g.parameters.end() - 1; }
            it->values.push_back(std::move(value));
            g.ids[p.name] = (std::uint64_t(p.words[4]) << 32) | p.words[5];
        }
    }

    return mg;
}

// One mesh of the arena (descriptor `mi`), decoded as a park model mesh; nullopt for a mesh that is skipped (no stride / vertices /
// position), with the reason in `notes`. `lo` / `hi` grow by its positions.
std::optional<MeshData> decode_mesh(std::span<const std::uint8_t> bytes, const Rx2Arena& arena, std::size_t mi, const MaterialGroups& mg,
                                    const std::string& asset, const std::string& asset_tag, std::vector<std::string>& notes,
                                    std::array<float, 3>& lo, std::array<float, 3>& hi) {
    const auto& groups = mg.groups;
    const auto& group_of_material = mg.of_material;
    const auto& mesh = arena.meshes[mi];
    const auto& decl = arena.declarations.at(mesh.declaration_index);
    const std::size_t stride = decl.stride(), count = mesh.vertices.count;
    if (!stride || !count) { notes.push_back("mesh " + std::to_string(mi) + ": stride " + std::to_string(stride) + ", " + std::to_string(count) + " vertices (buffer " + std::to_string(mesh.vertices.data_size) + " bytes)"); return std::nullopt; }
    const XenosVertexElement* pos = nullptr;
    const XenosVertexElement* uv = nullptr;
    std::vector<std::pair<std::size_t, const XenosVertexElement*>> texcoords; // retail_lightmap_uv._texture_coordinates order
    for (std::size_t k = 0; k < decl.elements.size(); ++k) {
        const auto& e = decl.elements[k];
        if (e.stream != 0) continue;
        if (e.usage == 0 && !pos) pos = &e;
        if (e.usage == 5) {
            if (e.usage_index == 0 && !uv) uv = &e;
            texcoords.emplace_back(k, &e);
        }
    }
    std::stable_sort(texcoords.begin(), texcoords.end(), [](const auto& a, const auto& b) { return a.second->usage_index < b.second->usage_index; });
    if (!pos) { notes.push_back("mesh " + std::to_string(mi) + ": no position element"); return std::nullopt; }
    const auto element = [&](std::size_t v, const XenosVertexElement& e, float* out) {
        return read_element(bytes, std::size_t(mesh.vertices.data_offset) + v * stride + e.offset, e, out);
    };
    MeshData md;
    md.index = mi;
    md.vertices.resize(count);
    float tmp[4];
    for (std::size_t v = 0; v < count; ++v) {
        if (element(v, *pos, tmp) < 3) fail(asset + " mesh " + std::to_string(mi) + ": position format " + std::to_string(pos->gpu_format()) + " not read");
        for (int k = 0; k < 3; ++k) md.vertices[v].position[k] = finite(tmp[k]);
    }
    // uv (TEXCOORD0.xy) and decal uv (TEXCOORD0.zw of a 4-component first texcoord), v flipped as map_writer stores them
    const XenosVertexElement* decal = nullptr;
    if (!texcoords.empty() && (texcoords.front().second->gpu_format() == 32 || texcoords.front().second->gpu_format() == 38)) decal = texcoords.front().second;
    if (uv && !element(0, *uv, tmp)) { notes.push_back("mesh " + std::to_string(mi) + ": uv format " + std::to_string(uv->gpu_format()) + " not read"); uv = nullptr; }
    if (!uv) notes.push_back("mesh " + std::to_string(mi) + ": no TEXCOORD0 (uv 0)");
    for (std::size_t v = 0; v < count; ++v) {
        auto& out = md.vertices[v];
        float u0 = 0.f, v0 = 0.f;
        if (uv) { element(v, *uv, tmp); u0 = finite(tmp[0]); v0 = finite(tmp[1]); }
        out.uv[0] = u0; out.uv[1] = 1.f - v0;
        out.lightmap_uv[0] = out.uv[0]; out.lightmap_uv[1] = out.uv[1];
        if (decal) {
            element(v, *decal, tmp);
            out.decal_uv[0] = finite(tmp[2]); out.decal_uv[1] = 1.f - finite(tmp[3]);
        } else { out.decal_uv[0] = out.uv[0]; out.decal_uv[1] = out.uv[1]; }
        for (int k = 0; k < 3; ++k) { lo[std::size_t(k)] = std::min(lo[std::size_t(k)], out.position[k]); hi[std::size_t(k)] = std::max(hi[std::size_t(k)], out.position[k]); }
    }
    // triangles from the descriptor's ranges; a triangle with an index past the buffer is dropped (as the old parser does)
    const auto index = [&](std::uint32_t n) -> std::uint32_t {
        const std::size_t at = std::size_t(mesh.indices.data_offset) + std::size_t(n) * (mesh.indices.is32 ? 4 : 2);
        return mesh.indices.is32 ? be32(bytes, at) : be16(bytes, at);
    };
    const auto emit = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        if (a >= count || b >= count || c >= count) return;
        md.faces.insert(md.faces.end(), {a, b, c});
    };
    for (const auto& r : mesh.ranges) {
        if (r.primitive_type == 4)
            for (std::uint32_t j = 0; j + 2 < r.index_count; j += 3) emit(index(r.start_index + j), index(r.start_index + j + 1), index(r.start_index + j + 2));
        else if (r.primitive_type == 5)
            for (std::uint32_t j = 0; j + 2 < r.index_count; ++j) {
                auto a = index(r.start_index + j), b = index(r.start_index + j + 1);
                const auto c = index(r.start_index + j + 2);
                if (a == b || b == c || a == c) continue;
                if (j & 1u) std::swap(a, b);
                emit(a, b, c);
            }
        else notes.push_back("mesh " + std::to_string(mi) + ": primitive type " + std::to_string(r.primitive_type) + " not read");
    }
    // vertex frame (convert_park_objects.park_frame, then map_writer's normalise / tangent quantisation)
    std::array<std::vector<Vec3>, 8> streams;
    for (const auto& e : decl.elements) {
        if (e.stream != 0 || (e.usage != 3 && e.usage != 6 && e.usage != 7) || e.gpu_format() != 16) continue;
        auto& s = streams[e.usage];
        s.assign(count, Vec3{});
        for (std::size_t v = 0; v < count; ++v) { element(v, e, tmp); s[v] = {tmp[0], tmp[1], tmp[2]}; }
    }
    bool framed = false;
    if (!streams[6].empty() && (!streams[3].empty() || !streams[7].empty())) {
        std::vector<Vec3> normal(count);
        bool ok = true;
        for (std::size_t v = 0; v < count && ok; ++v) {
            normal[v] = !streams[3].empty() ? streams[3][v] : cross(streams[6][v], streams[7][v]);
            const float length = norm(normal[v]);
            if (!(length > 1e-6f)) ok = false;
            else for (auto& c : normal[v]) c /= length;
        }
        if (ok) {
            framed = true;
            for (std::size_t v = 0; v < count; ++v) {
                const Vec3 n = normalise(normal[v]);
                const Vec3& t0 = streams[6][v];
                const float d = t0[0] * n[0] + t0[1] * n[1] + t0[2] * n[2];
                const Vec3 t{t0[0] - n[0] * d, t0[1] - n[1] * d, t0[2] - n[2] * d};
                const float sign = norm(t) < 1e-12f ? 0.f : 1.f;
                const Vec3 b = cross(n, normalise(t));
                auto& out = md.vertices[v];
                for (int k = 0; k < 3; ++k) {
                    out.normal[k] = n[std::size_t(k)];
                    out.tangent_frame[k] = static_cast<std::int8_t>(std::nearbyint(std::clamp(b[std::size_t(k)] * sign, -1.f, 1.f) * 127.f));
                }
                out.tangent_frame[3] = static_cast<std::int8_t>(std::nearbyint(sign * 127.f));
            }
        }
    }
    if (!framed) { // mdl_parser._compute_vertex_normals, then map_writer.normalise; zero frame
        std::vector<Vec3> sum(count, Vec3{});
        std::vector<Vec3> face_normal(md.faces.size() / 3);
        for (std::size_t f = 0; f < face_normal.size(); ++f) {
            const auto* p0 = md.vertices[md.faces[3 * f]].position;
            const auto* p1 = md.vertices[md.faces[3 * f + 1]].position;
            const auto* p2 = md.vertices[md.faces[3 * f + 2]].position;
            Vec3 n = cross({p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]});
            const float l = norm(n);
            if (l > 1e-12f) for (auto& c : n) c /= l;
            face_normal[f] = n;
        }
        for (std::size_t corner = 0; corner < 3; ++corner)
            for (std::size_t f = 0; f < face_normal.size(); ++f)
                for (std::size_t k = 0; k < 3; ++k) sum[md.faces[3 * f + corner]][k] += face_normal[f][k];
        for (std::size_t v = 0; v < count; ++v) {
            Vec3 n = sum[v];
            const float l = norm(n);
            if (l > 1e-12f) for (auto& c : n) c /= l;
            n = normalise(n);
            for (int k = 0; k < 3; ++k) md.vertices[v].normal[k] = n[std::size_t(k)];
        }
    }
    // material group: the descriptor's handle -> subreference -> material entry (RECOVERED), else the import GUID
    if (mesh.material_index && group_of_material[*mesh.material_index]) md.group = group_of_material[*mesh.material_index];
    else if (mesh.material_import_guid) {
        for (std::size_t g = 0; g < groups.size(); ++g) if (groups[g].name_guid == *mesh.material_import_guid) { md.group = g; break; }
    }
    if (!md.group) notes.push_back("mesh " + std::to_string(mi) + ": material handle unresolved (no retail block)");
    else {
        const Group& g = groups[*md.group];
        for (const char* channel : kChannels)
            if (names_texture(g.first(channel)))
                if (const auto id = g.ids.find(channel); id != g.ids.end()) md.roles[channel] = id->second;
    }
    char provenance[256];
    std::snprintf(provenance, sizeof provenance,
                  "{\"asset_id\": \"%s\", \"mesh_index\": %zu, \"source_offsets\": {\"mesh_info\": %llu, \"vertex_buffer\": %llu, \"face_buffer\": %llu}}",
                  asset_tag.c_str(), mi, static_cast<unsigned long long>(decl.offset), static_cast<unsigned long long>(mesh.vertices.data_offset),
                  static_cast<unsigned long long>(mesh.indices.data_offset));
    md.provenance = provenance;
    return md;
}

} // namespace

// ================================================================ library

ParkModelLibrary::ParkModelLibrary(std::span<const BigArchive* const> archives) : archives_(archives.begin(), archives.end()) {
    for (std::size_t ai = 0; ai < archives_.size(); ++ai) {
        if (!archives_[ai]) continue;
        std::set<std::uint64_t> textures_here;
        for (const auto& e : archives_[ai]->entries()) {
            const auto p = lower(e.path);
            if (!p.ends_with(".rx2")) continue;
            const auto slash = p.rfind('/');
            const auto id = parse_hex_id(std::string_view(p).substr(slash == std::string::npos ? 0 : slash + 1, p.size() - 4 - (slash == std::string::npos ? 0 : slash + 1)));
            if (!id) continue;
            const bool content = p.starts_with("data/content/static/") || p.starts_with("data/content/dynamic/");
            if (p.starts_with("data/content/static/model/") || p.starts_with("data/content/dynamic/model/")) {
                const auto parent_end = e.path.rfind('/');
                const auto parent_start = parent_end == std::string::npos ? std::string::npos : e.path.rfind('/', parent_end - 1);
                std::string category = parent_start == std::string::npos ? std::string() : e.path.substr(parent_start + 1, parent_end - parent_start - 1);
                models_.try_emplace(*id, Located{ai, &e, std::move(category)});
            } else if (p.find("/texture/") != std::string::npos && (content || ai == 0) && textures_here.insert(*id).second)
                textures_[*id].push_back(Located{ai, &e, {}});
        }
    }
}

bool ParkModelLibrary::has_model(std::uint64_t arena_id) const { return models_.contains(arena_id); }

std::vector<std::uint64_t> ParkModelLibrary::model_ids() const {
    std::vector<std::uint64_t> ids;
    for (const auto& entry : models_) ids.push_back(entry.first);
    std::sort(ids.begin(), ids.end());
    return ids;
}

void ParkModelLibrary::clear_texture_cache() const { std::lock_guard lock(mutex_); cache_.clear(); }
std::size_t ParkModelLibrary::cached_textures() const {
    std::lock_guard lock(mutex_);
    std::size_t n = 0;
    for (const auto& entry : cache_) n += entry.second.size();
    return n;
}

std::shared_ptr<const ParkModelLibrary::Cached> ParkModelLibrary::texture(std::uint64_t id, std::size_t model_archive, bool decode, bool cache,
                                                                         bool original) const {
    original = original && decode;
    cache = cache && decode; // only decoded textures are kept (RGBA or original: separate cache slots)
    const auto it = textures_.find(id);
    if (it == textures_.end()) return nullptr;
    // the model's own archive, then parkassets.big (archive 0), then the other packs
    const Located* copy = nullptr;
    for (const auto& c : it->second) if (c.archive == model_archive) copy = &c;
    if (!copy) for (const auto& c : it->second) if (c.archive == 0) copy = &c;
    if (!copy) copy = &it->second.front();
    const std::size_t slot = copy->archive * 2 + (original ? 1 : 0);
    if (cache) {
        std::lock_guard lock(mutex_);
        if (const auto f = cache_.find(id); f != cache_.end())
            if (const auto g = f->second.find(slot); g != f->second.end()) return g->second;
    }
    auto made = std::make_shared<Cached>();
    made->info.name = hex_id(id);
    made->info.archive = archives_[copy->archive]->path().filename().string();
    try {
        const auto bytes = archives_[copy->archive]->read(*copy->entry);
        std::string error;
        auto info = made->info;
        std::shared_ptr<GpuTexture> stored; // ==== world streaming ==== the stored data in place of the RGBA decode
        if (original) try {
            const Rx2Arena arena = parse_rx2(bytes);
            if (!arena.textures.empty()) { // decode_texture's choice: the arena's first texture
                stored = std::make_shared<GpuTexture>(extract_xenos_texture(bytes, arena.textures.front()));
                flip_texture_rows(*stored); // 2D only, as writer_rows
            }
        } catch (const std::exception&) { stored.reset(); }
        auto t = decode_texture(bytes, &info, &error, decode && !stored);
        info.name = made->info.name;
        info.archive = made->info.archive;
        made->info = info;
        if (t) {
            t->name = made->info.name;
            writer_rows(*t, info.dimension == 3);
            if (stored) t->original = std::move(stored);
            made->texture = std::make_shared<const SkateTexture>(std::move(*t));
        } else made->error = error;
    } catch (const std::exception& e) { made->error = e.what(); }
    if (!cache) return made;
    std::lock_guard lock(mutex_);
    return cache_[id].try_emplace(slot, std::move(made)).first->second;
}

ParkModel ParkModelLibrary::load(std::uint64_t arena_id, const ParkModelOptions& options) const {
    const auto found = models_.find(arena_id);
    if (found == models_.end()) fail(hex_id(arena_id) + ".rx2 is in no park archive");
    const Located& where = found->second;
    const BigArchive& archive = *archives_[where.archive];
    const auto bytes = archive.read(*where.entry);
    const std::string asset = hex_id(arena_id);
    const auto arena = parse_rx2(bytes, asset);
    if (arena.header.arena_type != 4 && arena.header.arena_type != 0x800) fail(asset + " is not a model arena (type " + std::to_string(arena.header.arena_type) + ")");
    ParkModel model;
    model.category = where.category;
    model.archive = archive.path().filename().string();
    const std::string asset_tag = "0x" + sha256_hex(bytes).substr(0, 16); // the writer's model asset_id

    const MaterialGroups mg = material_groups(bytes, arena);
    const auto& groups = mg.groups;

    // meshes
    std::vector<MeshData> meshes;
    std::array<float, 3> lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
    for (std::size_t mi = 0; mi < arena.meshes.size(); ++mi)
        if (auto md = decode_mesh(bytes, arena, mi, mg, asset, asset_tag, model.notes, lo, hi)) meshes.push_back(std::move(*md));

    // textures: one per distinct bound id, sorted by name (map_writer's one-based ids)
    std::map<std::string, std::shared_ptr<const Cached>> used;
    for (const auto& md : meshes) {
        if (md.faces.empty()) continue;
        for (const auto& [role, id] : md.roles) {
            const auto name = hex_id(id);
            if (used.contains(name)) continue;
            auto t = texture(id, where.archive, options.decode_textures, options.cache_textures, options.original_textures);
            if (!t) { model.notes.push_back("texture " + name + " (" + role + ") is in no park archive"); continue; }
            if (!t->texture) { model.notes.push_back("texture " + name + " (" + role + "): " + t->error); continue; }
            used.emplace(name, std::move(t));
        }
    }
    std::map<std::string, std::uint32_t> texture_ids;
    SkateMap& map = model.map;
    for (const auto& [name, t] : used) {
        texture_ids[name] = static_cast<std::uint32_t>(map.textures.size() + 1);
        map.textures.push_back(*t->texture);
        model.textures.push_back(t->info);
    }
    const auto tex = [&](const std::map<std::string, std::uint64_t>& roles, std::string_view role) -> std::uint32_t {
        const auto r = roles.find(std::string(role));
        if (r == roles.end()) return 0;
        const auto i = texture_ids.find(hex_id(r->second));
        return i == texture_ids.end() ? 0u : i->second;
    };

    map.version = 14;
    map.name = asset;
    map.environment.assign(std::begin(kEnvironment), std::end(kEnvironment));
    const auto brands = team_brands(bytes, arena);
    for (auto& md : meshes) {
        if (md.faces.empty()) continue;
        const auto material_id = static_cast<std::uint32_t>(map.materials.size() + 1);
        SkateMaterial m;
        m.name = asset_tag + "_" + std::to_string(md.index);
        m.flags = 1;
        m.friction = .82f;
        m.restitution = 0.f;
        const std::uint32_t albedo = md.roles.contains("diffuse") ? tex(md.roles, "diffuse") : tex(md.roles, "transparent");
        const auto albedo_role = md.roles.contains("diffuse") ? md.roles.find("diffuse") : md.roles.find("transparent");
        const bool black = albedo_role != md.roles.end() && albedo_role->second == 0x0000119903e3870aull; // map_writer's special case
        m.colour = black ? std::array<float, 3>{0.f, 0.f, 0.f} : std::array<float, 3>{.8f, .8f, .8f};
        m.roughness = .68f;
        m.emissive = 0.f;
        m.textures = {albedo, 0, tex(md.roles, "normal"), 0, 0};
        m.indirect_strength = 0.f;
        const Group* g = md.group ? &groups[*md.group] : nullptr;
        m.alpha_mode = g ? alpha_mode_of(*g) : 0;
        m.alpha_cutoff = .5f;
        m.audio = 3; m.physics = 1; m.pattern = 0;
        m.depth_layer = m.alpha_mode == 2 ? 3u : m.alpha_mode == 1 ? 1u : 0u;
        const std::string shader = g ? g->first("AttribulatorMaterialName") : std::string();
        if (!shader.empty()) {
            RetailMaterial r;
            const auto& mesh = arena.meshes[md.index];
            r.guid = g->name_guid;
            r.handle = mesh.material_handle;
            r.group = static_cast<std::int32_t>(*md.group);
            r.shader = shader;
            r.family = shader_family(shader);
            r.render_flags = render_flags(shader, m.alpha_mode);
            for (const auto& entry : md.roles) { // sorted by role
                const std::string& role = entry.first;
                RetailTextureBinding b;
                b.role = role;
                b.texture = tex(md.roles, role);
                b.uv_set = (role == "lightmap" || role == "chromaticity" || role == "alpha") ? 1u : role == "decal" ? 2u : 0u;
                b.clamp_u = b.clamp_v = role == "lightmap" || role == "chromaticity" || (role == "decal" && !shader.starts_with("environment.decal_tileable"));
                r.bindings.push_back(std::move(b));
            }
            r.parameters = g->parameters;
            r.provenance_json = md.provenance;
            m.retail_definition = retail_bytes(r);
            m.retail = std::move(r);
        }
        if (const auto b = g ? brands.find(g->name_guid) : brands.end(); b != brands.end())
            if (const auto start = texture_ids.find(hex_id(b->second[1])); start != texture_ids.end()) {
                use_team_surface(map, m, b->second[0], start->second);
                if (model.textures.size() < map.textures.size()) model.textures.push_back(ParkTextureInfo(model.textures[start->second - 1]));
            }
        map.materials.push_back(std::move(m));
        const auto base = static_cast<std::uint32_t>(map.geometry.vertices.size());
        for (auto& v : md.vertices) { v.material = material_id; map.geometry.vertices.push_back(v); }
        for (const auto i : md.faces) map.geometry.indices.push_back(base + i);
    }
    if (map.materials.empty()) fail(asset + " has no mesh with triangles");
    if (lo[0] <= hi[0]) { model.bounds_min = lo; model.bounds_max = hi; }

    // tSplineData rails (retail_grind_splines.decode_grind_splines; TU3 GrindData::Add 82C1EEF0)
    for (std::size_t di = 0; di < arena.dictionary.size(); ++di) {
        const auto& d = arena.dictionary[di];
        if (d.type_id != 0x00EB0004u) continue;
        if (d.ptr > bytes.size() || d.size > bytes.size() - d.ptr || d.size < 16) { model.notes.push_back("tSplineData " + std::to_string(di) + " past the arena"); continue; }
        const std::span<const std::uint8_t> sec(bytes.data() + d.ptr, d.size);
        const std::uint32_t rails = be16(sec, 2), rail_table = be32(sec, 8), segment_table = be32(sec, 12);
        if (rail_table != 16 || segment_table != 16 + rails * 32) { model.notes.push_back("tSplineData " + std::to_string(di) + ": table layout"); continue; }
        for (std::uint32_t r = 0; r < rails; ++r) {
            const std::size_t at = rail_table + std::size_t(r) * 32;
            const std::uint32_t first = be32(sec, at + 20), last = be32(sec, at + 24);
            if (first < segment_table || last < first || (first - segment_table) % 144 || (last - first) % 144 || std::size_t(last) + 144 > sec.size()) {
                model.notes.push_back("tSplineData " + std::to_string(di) + " rail " + std::to_string(r) + ": segment links");
                continue;
            }
            const std::uint32_t segments = (last - first) / 144 + 1;
            SkateRail rail;
            rail.name = asset + "_" + std::to_string(di) + "_" + std::to_string(r);
            const auto le = [&](std::uint32_t w) { le32(rail.native, w); };
            le(be32(sec, at + 4)); le(be32(sec, at));       // spline id: low, high
            le(be32(sec, at + 12)); le(be32(sec, at + 8));  // type signature: low, high
            le(be32(sec, at + 16)); le(be32(sec, at + 28)); // flags, trailing word
            le(segments);
            for (std::uint32_t k = 0; k < segments; ++k)
                for (std::uint32_t w = 0; w < 30; ++w) le(be32(sec, first + k * 144 + w * 4));
            // closed: the last segment's end (D + C + B + A, in double as the decoder sums) within 1e-3 of the first D
            double start[3], end[3];
            for (std::size_t k = 0; k < 3; ++k) {
                start[k] = bef(sec, first + 48 + 4 * k);
                const std::size_t s = last;
                end[k] = 0.0 + double(bef(sec, s + 48 + 4 * k)) + double(bef(sec, s + 32 + 4 * k)) + double(bef(sec, s + 16 + 4 * k)) + double(bef(sec, s + 4 * k));
            }
            const double dx = start[0] - end[0], dy = start[1] - end[1], dz = start[2] - end[2];
            rail.closed = std::sqrt(dx * dx + dy * dy + dz * dz) <= 1.0e-3;
            map.rails.push_back(std::move(rail));
        }
    }

    if (options.render_only_collision) { // load_skate_map's render_only_collision stand-in: the visible triangles
        const auto& g = map.geometry;
        for (std::size_t i = 0; i + 2 < g.indices.size(); i += 3) {
            SkateCollision c;
            for (std::size_t k = 0; k < 3; ++k) {
                const auto& v = g.vertices[g.indices[i + k]];
                c.points[k] = {v.position[0], v.position[1], v.position[2]};
            }
            map.geometry.collision.push_back(c);
        }
    }
    return model;
}

SkateMap load_park_model(std::span<const BigArchive* const> archives, std::uint64_t arena_id, const ParkModelOptions& options) {
    const ParkModelLibrary library(archives);
    return library.load(arena_id, options).map;
}

SkateMap load_park_model(std::span<const BigArchive* const> archives, const DropperCatalogItem& recipe_item, const ParkModelOptions& options) {
    return load_park_model(archives, recipe_item.arena_id, options);
}

std::vector<ArenaMesh> decode_arena_meshes(std::span<const std::uint8_t> bytes, std::span<const std::uint32_t> descriptors, std::vector<std::string>* why) {
    const auto arena = parse_rx2(bytes, "dmo pack");
    const MaterialGroups mg = material_groups(bytes, arena);
    std::vector<std::string> notes;
    std::array<float, 3> lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
    std::vector<ArenaMesh> out;
    for (std::size_t mi = 0; mi < arena.meshes.size(); ++mi) {
        if (std::find(descriptors.begin(), descriptors.end(), arena.meshes[mi].descriptor_dict_index) == descriptors.end()) continue;
        auto md = decode_mesh(bytes, arena, mi, mg, "dmo pack", "dmo pack", notes, lo, hi);
        if (!md || md->faces.empty()) { if (why) why->push_back("mesh " + std::to_string(mi) + (md ? ": no triangles" : ": skipped")); continue; }
        ArenaMesh m;
        m.vertices = std::move(md->vertices);
        m.indices = std::move(md->faces);
        if (const auto d = md->roles.find("diffuse"); d != md->roles.end()) m.diffuse = d->second;
        else if (const auto tr = md->roles.find("transparent"); tr != md->roles.end()) m.diffuse = tr->second;
        out.push_back(std::move(m));
    }
    if (why) why->insert(why->end(), notes.begin(), notes.end());
    return out;
}

std::optional<SkateTexture> decode_park_texture(std::span<const std::uint8_t> rx2, ParkTextureInfo* info, std::string* error) {
    return decode_texture(rx2, info, error, true);
}

std::optional<SkateTexture> decode_named_rx2_texture(std::span<const std::uint8_t> rx2, std::string_view name, ParkTextureInfo* info,
                                                     std::string* error) {
    return decode_texture(rx2, info, error, true, name);
}

} // namespace skate3::assets
