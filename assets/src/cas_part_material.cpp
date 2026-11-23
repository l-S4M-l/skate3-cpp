// SPDX-License-Identifier: GPL-3.0-only
// ==== Create-A-Skater ==== materials (assets/include/skate3/assets/cas_parts.hpp): a part's textures decoded from their
// createacharacter texture arenas and its native shader bank, built in place exactly as the old pipeline built them
// (tools/cas/cas_build.py part_profiles -> tools/generate_character_shader.py make_bank), from the raw game data only:
//   db.big            VLT material_character.<variant> effect / m_params, material_charattributes.default g_charattributes,
//                     render_locations SH / sun / fog (what tools/export_character_inputs.py exported to
//                     private/character-native-inputs.json);
//   shaders_final.big <effect>_defaultPS: its D3DX constant table and texture fetches = the bank layout (what
//                     renderer/tools/xenos_translate.cpp wrote to the bindings JSON, private/character-native-programs.json).
// The one repo artifact read: private/character-native-programs.json, only for WHICH programs the private GLSL translated
// (part_profiles fails a part whose effect is not in it, so it keeps the approximate shading); without the file every
// program shaders_final.big holds is accepted.
// The texture decoder reproduces extract_default_skater.decode_texture: the vendor utt rx2_parser (MIT, duckyinnit) with its
// rx2_fast batch decoders: truncating 565 expansion, rounded 2/3 palette entries, its XGAddress2DTiled X / Y walk.
#include "skate3/assets/cas_parts.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/xenos_shader.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <unordered_set>

namespace skate3::assets {
namespace {

// ------------------------------------------------------------------ textures (rx2_parser.py / rx2_fast.py)
// rx2_parser _x360_tiled_x / _x360_tiled_y (XGAddress2DTiledX / Y): where the unit at `offset` of a tiled surface lands;
// units are DXT blocks or texels of `pitch` bytes, `width` units wide.
void tiled_xy(std::uint64_t offset, std::uint64_t width, std::uint64_t pitch, std::uint64_t& x, std::uint64_t& y) {
    const std::uint64_t aligned = (width + 31) & ~31ull, log = (pitch >> 2) + ((pitch >> 1) >> (pitch >> 2));
    const std::uint64_t b = offset << log, t = ((b & ~4095ull) >> 3) + ((b & 1792) >> 2) + (b & 63), m = t >> (7 + log);
    x = ((((m % (aligned >> 5)) << 2) + ((((t >> (5 + log)) & 2) + (b >> 6)) & 3)) << 3) +
        (((((t >> 1) & ~15ull) + (t & 15)) & ((pitch << 3) - 1)) >> log);
    y = ((((m / (aligned >> 5)) << 2) + ((t >> (6 + log)) & 1) + ((b & 2048) >> 10)) << 3) +
        ((((t & (((pitch << 6) - 1) & ~31ull)) + ((t & 15) << 1)) >> (3 + log)) & ~1ull) + ((t & 16) >> 4);
}
// rx2_fast _untile360: every whole row of source units is scattered to its (x, y) in a `width`-unit pitch, columns past the
// width dropped, later units winning (np.maximum.at); the rest stays zero. The output keeps the source's length.
std::vector<std::uint8_t> untile(std::span<const std::uint8_t> src, std::uint64_t width, std::uint64_t pitch) {
    std::vector<std::uint8_t> out(src.size());
    const std::uint64_t units = src.size() / pitch;
    for (std::uint64_t o = 0, x = 0, y = 0; o < units / width * width; ++o) {
        tiled_xy(o, width, pitch, x, y);
        if (x < width && y * width + x < units) std::memcpy(out.data() + (y * width + x) * pitch, src.data() + o * pitch, pitch);
    }
    return out;
}
// rx2_fast _colour: big-endian 565 endpoints expanded v * 255 // 31 (63), the 2/3 entries rounded (2a + b + 1) // 3; only
// DXT1 picks the three-colour + transparent-black palette when c0 <= c1. Index rows read the 8in16-swapped bytes 5, 4, 7, 6.
void colour_block(const std::uint8_t* b, bool transparent, std::uint8_t (&px)[16][4]) {
    const unsigned c0 = unsigned(b[0]) << 8 | b[1], c1 = unsigned(b[2]) << 8 | b[3];
    const unsigned e[2][3] = {{(c0 >> 11 & 31) * 255 / 31, (c0 >> 5 & 63) * 255 / 63, (c0 & 31) * 255 / 31},
                              {(c1 >> 11 & 31) * 255 / 31, (c1 >> 5 & 63) * 255 / 63, (c1 & 31) * 255 / 31}};
    const bool four = c0 > c1 || !transparent;
    std::uint8_t pal[4][4]{};
    for (int k = 0; k < 3; ++k) {
        pal[0][k] = std::uint8_t(e[0][k]); pal[1][k] = std::uint8_t(e[1][k]);
        pal[2][k] = std::uint8_t(four ? (2 * e[0][k] + e[1][k] + 1) / 3 : (e[0][k] + e[1][k]) / 2);
        pal[3][k] = std::uint8_t(four ? (e[0][k] + 2 * e[1][k] + 1) / 3 : 0);
    }
    pal[0][3] = pal[1][3] = pal[2][3] = 255; pal[3][3] = transparent && !four ? 0 : 255;
    for (int p = 0; p < 16; ++p) std::memcpy(px[p], pal[(b[4 + ((p >> 2) ^ 1)] >> (2 * (p & 3))) & 3], 4);
}
// rx2_fast _alpha: the endpoint bytes and the 48 index bits are 16-bit word swapped; seven-step ramp when a0 > a1.
void alpha_block(const std::uint8_t* b, std::uint8_t (&px)[16][4], int channel) {
    const unsigned a = b[1], z = b[0];
    std::uint8_t t[8] = {std::uint8_t(a), std::uint8_t(z)};
    for (unsigned i = 0; i < 6; ++i)
        t[i + 2] = std::uint8_t(a > z ? ((6 - i) * a + (i + 1) * z) / 7 : i < 4 ? ((4 - i) * a + (i + 1) * z) / 5 : i == 4 ? 0 : 255);
    std::uint64_t bits = 0;
    for (int k = 0; k < 6; ++k) bits |= std::uint64_t(b[2 + (k ^ 1)]) << (8 * k);
    for (int p = 0; p < 16; ++p) px[p][channel] = t[(bits >> (3 * p)) & 7];
}
// rx2_fast _decode for DXT1 (8-byte blocks) / DXT5 (16): blocks the untiled buffer cannot hold decode as zero.
void decode_dxt(std::span<const std::uint8_t> raw, std::uint32_t w, std::uint32_t h, bool dxt5, bool tiled, std::uint8_t* out) {
    const std::size_t size = dxt5 ? 16 : 8, bw = (w + 3) / 4, bh = (h + 3) / 4;
    const auto blocks = tiled ? untile(raw, bw, size) : std::vector<std::uint8_t>(raw.begin(), raw.end());
    const std::size_t available = std::min(bw * bh, blocks.size() / size);
    std::uint8_t px[16][4];
    for (std::size_t k = 0; k < bw * bh; ++k) {
        std::memset(px, 0, sizeof px);
        if (k < available) {
            const std::uint8_t* b = blocks.data() + k * size;
            colour_block(dxt5 ? b + 8 : b, !dxt5, px);
            if (dxt5) alpha_block(b, px, 3);
        }
        const std::size_t x0 = k % bw * 4, y0 = k / bw * 4;
        for (std::size_t p = 0; p < 16; ++p)
            if (x0 + (p & 3) < w && y0 + (p >> 2) < h) std::memcpy(out + ((y0 + (p >> 2)) * w + x0 + (p & 3)) * 4, px[p], 4);
    }
}
// rx2_fast _decode_raw_a8r8g8b8 after _untile360_raw: 8in32 ARGB texels in a `w` pitch, reordered to RGBA.
void decode_argb(std::span<const std::uint8_t> raw, std::uint32_t w, std::uint32_t h, std::uint8_t* out) {
    const auto texels = untile(raw, w, 4);
    const std::size_t n = std::min<std::size_t>(texels.size() / 4, std::size_t(w) * h);
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* d = texels.data() + i * 4;
        out[i * 4] = d[1]; out[i * 4 + 1] = d[2]; out[i * 4 + 2] = d[3]; out[i * 4 + 3] = d[0];
    }
}
// rx2_parser format bytes: fetch word 1's low byte, (endian << 6) | GPUTEXTUREFORMAT (the parser keys its decoders on both).
constexpr unsigned kDxt1 = 0x52, kDxt5 = 0x54, kArgb = 0x86;
void decode_surface(std::span<const std::uint8_t> raw, std::uint32_t w, std::uint32_t h, unsigned format, bool tiled, std::uint8_t* out) {
    if (format == kDxt1 || format == kDxt5) decode_dxt(raw, w, h, format == kDxt5, tiled, out);
    else if (format == kArgb) decode_argb(raw, w, h, out);
    else { char hex[8]; std::snprintf(hex, sizeof hex, "0x%02X", format); throw std::runtime_error(std::string("CAS texture: unhandled format ") + hex); }
}

// PIL Image.resize(size, LANCZOS) of an RGBA image (Pillow 11.3 Image.resize -> RGBa, Resample.c two 8 bpc passes with
// 22-bit fixed-point Lanczos-3 taps, -> RGBA): build_composite_images' resize of a hair alpha map to its diffuse size.
struct Taps { int size = 0; std::vector<int> bounds; std::vector<std::int32_t> k; };
Taps lanczos_taps(int in, int out) {
    const double scale = double(in) / out, filterscale = std::max(scale, 1.0), support = 3.0 * filterscale, ss = 1.0 / filterscale;
    Taps t; t.size = int(std::ceil(support)) * 2 + 1; t.bounds.resize(std::size_t(out) * 2); t.k.resize(std::size_t(out) * t.size);
    const auto filter = [](double x) {
        const auto sinc = [](double v) { if (v == 0.0) return 1.0; v *= 3.14159265358979323846; return std::sin(v) / v; };
        return -3.0 <= x && x < 3.0 ? sinc(x) * sinc(x / 3) : 0.0;
    };
    std::vector<double> k(std::size_t(t.size));
    for (int xx = 0; xx < out; ++xx) {
        const double center = (xx + 0.5) * scale;
        int xmin = int(center - support + 0.5), xmax = int(center + support + 0.5);
        xmin = std::max(xmin, 0); xmax = std::min(xmax, in) - xmin;
        double ww = 0.0;
        for (int x = 0; x < xmax; ++x) ww += k[std::size_t(x)] = filter((x + xmin - center + 0.5) * ss);
        for (int x = 0; x < t.size; ++x) {
            const double v = x < xmax ? (ww != 0.0 ? k[std::size_t(x)] / ww : k[std::size_t(x)]) : 0.0;
            t.k[std::size_t(xx) * t.size + x] = std::int32_t(v < 0 ? -0.5 + v * (1 << 22) : 0.5 + v * (1 << 22));
        }
        t.bounds[std::size_t(xx) * 2] = xmin; t.bounds[std::size_t(xx) * 2 + 1] = xmax;
    }
    return t;
}
SkateTexture pil_lanczos_rgba(const SkateTexture& in, std::uint32_t w, std::uint32_t h) {
    const auto clip8 = [](std::int64_t v) { return std::uint8_t(v <= 0 ? 0 : v >= (std::int64_t(256) << 22) ? 255 : v >> 22); };
    std::vector<std::uint8_t> pre(in.rgba); // RGBA -> RGBa (Convert.c rgbA2rgba: MULDIV255)
    for (std::size_t i = 0; i < pre.size(); i += 4)
        for (int c = 0; c < 3; ++c) { const unsigned t = unsigned(pre[i + c]) * pre[i + 3] + 128; pre[i + c] = std::uint8_t(((t >> 8) + t) >> 8); }
    const auto th = lanczos_taps(int(in.width), int(w)), tv = lanczos_taps(int(in.height), int(h));
    const int first = tv.bounds[0], last = tv.bounds[std::size_t(h) * 2 - 2] + tv.bounds[std::size_t(h) * 2 - 1];
    std::vector<std::uint8_t> mid(std::size_t(w) * (last - first) * 4); // horizontal pass over the rows the vertical one reads
    for (int y = 0; y < last - first; ++y)
        for (std::uint32_t xx = 0; xx < w; ++xx)
            for (int c = 0; c < 4; ++c) {
                std::int64_t s = 1 << 21;
                for (int x = 0; x < th.bounds[xx * 2 + 1]; ++x)
                    s += std::int64_t(pre[(std::size_t(y + first) * in.width + th.bounds[xx * 2] + x) * 4 + c]) * th.k[std::size_t(xx) * th.size + x];
                mid[(std::size_t(y) * w + xx) * 4 + c] = clip8(s);
            }
    SkateTexture out; out.name = in.name; out.width = w; out.height = h; out.rgba.resize(std::size_t(w) * h * 4);
    for (std::uint32_t yy = 0; yy < h; ++yy)
        for (std::uint32_t xx = 0; xx < w; ++xx)
            for (int c = 0; c < 4; ++c) {
                std::int64_t s = 1 << 21;
                for (int y = 0; y < tv.bounds[yy * 2 + 1]; ++y)
                    s += std::int64_t(mid[(std::size_t(tv.bounds[yy * 2] - first + y) * w + xx) * 4 + c]) * tv.k[std::size_t(yy) * tv.size + y];
                out.rgba[(std::size_t(yy) * w + xx) * 4 + c] = clip8(s);
            }
    for (std::size_t i = 0; i < out.rgba.size(); i += 4) // RGBa -> RGBA (Convert.c rgba2rgbA)
        if (const unsigned a = out.rgba[i + 3]; a != 0 && a != 255)
            for (int c = 0; c < 3; ++c) out.rgba[i + c] = std::uint8_t(std::min(255u, 255u * out.rgba[i + c] / a));
    return out;
}

// ------------------------------------------------------------------ banks (generate_character_shader.py)
// generate_character_shader.program_id: the first four bytes of SHA-256(name), little-endian (FIPS 180-4).
std::uint32_t program_id(std::string_view name) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::uint32_t hs[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::vector<std::uint8_t> m(name.begin(), name.end());
    const std::uint64_t bits = std::uint64_t(m.size()) * 8;
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; --i) m.push_back(std::uint8_t(bits >> (8 * i)));
    for (std::size_t at = 0; at < m.size(); at += 64) {
        std::uint32_t w[64], v[8];
        for (int i = 0; i < 16; ++i) w[i] = std::uint32_t(m[at + 4 * i]) << 24 | std::uint32_t(m[at + 4 * i + 1]) << 16 | std::uint32_t(m[at + 4 * i + 2]) << 8 | m[at + 4 * i + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] + (std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10));
        std::memcpy(v, hs, sizeof v);
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t t1 = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const std::uint32_t t2 = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            std::memmove(v + 1, v, 7 * sizeof *v); v[4] += t1; v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i) hs[i] += v[i];
    }
    const std::uint32_t id = (hs[0] >> 24) | (hs[0] >> 8 & 0xff00u) | (hs[0] << 8 & 0xff0000u) | (hs[0] << 24);
    if (!id) throw std::runtime_error("CAS bank: reserved program id for " + std::string(name));
    return id;
}
constexpr std::uint32_t kHeader = 32, kFog = kHeader + 1024, kWords = kFog + 8, kUnbound = 0x7fc00000u; // make_bank HEADER / FOG
// make_bank ROLES: the texture slots a bank addresses (header words 0..5, bit i of word 10).
int role_of(std::string_view sampler) {
    static constexpr std::string_view roles[6] = {"i_diffuse", "i_normal", "i_specular", "i_alpha", "i_decal", "i_decal2"};
    for (int i = 0; i < 6; ++i) if (roles[i] == sampler) return i;
    return -1;
}
// A record number as the old pipeline computed with it: CasSession::profile_text writes it with 6 significant digits and
// cas_build.load_profile reads that text as a double; the float's shortest decimal is that text (FLT_DIG = 6), so the double
// of it is the Python value. Only where the double itself matters (stamp map, albedo factor); the bank rows are f32 anyway.
double text_double(float f) {
    char text[32];
    const auto end = std::to_chars(text, text + sizeof text, f).ptr;
    double d = f;
    std::from_chars(text, end, d);
    return d;
}
float be_float(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) throw std::runtime_error("CAS bank: short VLT value");
    return std::bit_cast<float>(std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3]);
}
bool finite(std::span<const float> v) { return std::all_of(v.begin(), v.end(), [](float f) { return std::isfinite(f); }); }

} // namespace

// ------------------------------------------------------------------ the bank context
struct CasBankProgram {
    std::uint32_t id{};                 // program_id(<effect>_defaultPS): the GLSL dispatch key (bank word 7)
    std::vector<int> roles;             // the ROLES the program's texture fetches name, in fetch order (meta['textures'])
    std::vector<XenosConstant> floats;  // the CTAB's float4 constants in CTAB order (meta['constants'] with set 2)
    bool hair{};                        // make_bank word 11: cac_hair / defaulthair (+ _ropa)
};
struct CasCharacterVariant { std::string effect; std::vector<std::array<float, 4>> m_params; };
struct CasBankContext {
    std::unordered_map<std::string, CasBankProgram> programs;       // by <effect>_defaultPS
    std::optional<std::unordered_set<std::string>> translated;      // character-native-programs.json program names
    std::unordered_map<std::uint64_t, CasCharacterVariant> variants; // material_character collections by key
    std::vector<std::array<float, 4>> charattributes;                // g_charattributes_default rows
    std::vector<std::array<float, 3>> sh;                            // default_sh rows
    std::array<double, 3> sun{};                                     // authored_sun normalized_direction
    std::array<double, 8> fog{};                                     // fog_frame ramp + colour
};
void CasBankContextDeleter::operator()(CasBankContext* c) const { delete c; }

CasBankContextPtr load_cas_bank_context(const std::filesystem::path& game_data, const std::filesystem::path& repo_private) {
    CasBankContextPtr ctx(new CasBankContext);
    // The programs: every <effect>_defaultPS pixel object of shaders_final.big. xenos_translate write_metadata's bindings are
    // the CTAB constants as parsed and one texture binding per fetch the translated program samples, named by the CTAB
    // sampler covering its fetch constant (sampler_name).
    const BigArchive shaders(game_data / "big" / "shaders_final.big");
    for (const auto& e : shaders.entries()) {
        const auto s = parse_xenos_shader(shaders.read(e));
        if (s.stage != XenosShaderStage::pixel || !s.name.ends_with("_defaultPS")) continue;
        CasBankProgram p;
        p.id = program_id(s.name);
        p.hair = s.name == "cac_hair_defaultPS" || s.name == "cac_hair_ropa_defaultPS" || s.name == "defaulthair_defaultPS" || s.name == "defaulthair_ropa_defaultPS";
        for (const auto& c : s.constants) if (c.set == XenosRegisterSet::float4) p.floats.push_back(c);
        for (const auto& f : s.fetches) {
            if (f.kind != XenosFetchKind::texture) continue;
            for (const auto& c : s.constants)
                if (c.set == XenosRegisterSet::sampler && f.fetch_constant >= c.index && f.fetch_constant < c.index + std::max<std::uint32_t>(1, c.count)) {
                    p.roles.push_back(role_of(c.name));
                    break;
                }
        }
        ctx->programs.insert_or_assign(s.name, std::move(p));
    }
    // The translated set: each bindings record's "program" (json.dumps of xenos_translate's metadata, one per program).
    if (skate3::io::ifstream in{repo_private / "character-native-programs.json", std::ios::binary}) {
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        auto& names = ctx->translated.emplace();
        for (auto at = text.find("\"program\": \""); at != std::string::npos; at = text.find("\"program\": \"", at + 1)) {
            const auto from = at + 12, to = text.find('"', from);
            if (to == std::string::npos) break;
            names.insert(text.substr(from, to - from));
        }
    } else {
        // ==== retail direct ==== no converted file: the programs the build translates into character_native.glsl from
        // shaders_final.big (tools/generate_character_shader.py CHARACTER_EFFECTS, DEFAULT_PROGRAMS; the same sixteen names
        // the old character-native-programs.json listed)
        auto& names = ctx->translated.emplace();
        for (const char* effect : {"cac_alpha", "cac_cloth", "cac_cloth_ropa", "cac_face", "cac_hair", "cac_hair_ropa", "cacstamp_cloth",
                                   "cacstamp_cloth_ropa", "cacstamp_shift", "cacstamp_skin", "character_skin", "defaultcharacter",
                                   "defaultcharacter_light", "defaultcharacter_ropa", "defaulthair", "defaulthair_ropa"})
            names.insert(std::string(effect) + "_defaultPS");
    }

    const auto db = load_attrib_database(game_data / "big" / "db.big");
    const auto field = [&](const AttribCollection& c, auto key, const char* what) {
        const auto f = db.resolve_field(c, key);
        if (!f || !f->value) throw std::runtime_error(std::string("CAS bank: VLT field missing: ") + what);
        return f->value;
    };
    // part_profiles: Collections.resolve('material_character', variant) -> effect, m_params (child first through parents).
    const auto character = attrib_hash64("material_character");
    for (const auto& c : db.collections()) {
        if (c.class_key != character) continue;
        CasCharacterVariant v;
        try {
            if (const auto f = db.resolve_field(c, "effect"); f && f->value->is_text() && !f->value->array) v.effect = f->value->text();
            if (const auto f = db.resolve_field(c, "m_params"); f && f->value->array) v.m_params = f->value->vector4_array();
        } catch (const std::exception&) { continue; } // a broken chain: the part fails as part_profiles' resolve would
        ctx->variants.emplace(c.key, std::move(v));
    }
    // export_character_inputs.py: g_charattributes of material_charattributes.default (Vector4 rows)
    const auto* ca = db.find_collection("material_charattributes", "default");
    if (!ca) throw std::runtime_error("CAS bank: no material_charattributes.default");
    ctx->charattributes = field(*ca, "g_charattributes", "g_charattributes")->vector4_array();
    // render_locations.freeskate Hash_F45DFCAB6EC195CD: the authored-default SH (Vector3[9])
    const auto* fs = db.find_collection("render_locations", "freeskate");
    if (!fs) throw std::runtime_error("CAS bank: no render_locations.freeskate");
    const auto* sh = field(*fs, std::uint64_t(0xF45DFCAB6EC195CDull), "default SH");
    if (!sh->array) throw std::runtime_error("CAS bank: default SH is not an array");
    for (const auto& item : sh->array->items) ctx->sh.push_back({be_float(item, 0), be_float(item, 4), be_float(item, 8)});
    // The University environment (export_character_inputs reads private/native-skies/University.json, written by the old
    // project's asset_pipeline/sky.py): the world whose own WorldStream is DIST_University, its location
    // (Hash_7E23D10785C43717, first 8 bytes), the location's sun_position (normalized in double) and material_fog row.
    const AttribCollection* location = nullptr;
    const auto world = attrib_hash64("world"), stream = attrib_hash64("WorldStream");
    for (const auto& c : db.collections()) {
        if (c.class_key != world) continue;
        const auto* own = c.own(stream);
        if (!own || !own->is_text() || own->text() != "DIST_University") continue;
        const auto* ref = field(c, std::uint64_t(0x7E23D10785C43717ull), "world location");
        if (ref->raw.size() < 8) throw std::runtime_error("CAS bank: short world location");
        std::uint64_t key = 0;
        for (int i = 0; i < 8; ++i) key = key << 8 | ref->raw[std::size_t(i)];
        location = db.find_collection(attrib_hash64("render_locations"), key);
        break;
    }
    if (!location) throw std::runtime_error("CAS bank: no University render location");
    const auto* sun = field(*location, "sun_position", "sun_position");
    const float sun_raw[3] = {be_float(sun->raw, 0), be_float(sun->raw, 4), be_float(sun->raw, 8)};
    double length = 0;
    for (const float v : sun_raw) length += double(v) * v;
    length = std::sqrt(length);
    if (!finite(sun_raw) || length < 1e-6) throw std::runtime_error("CAS bank: invalid authored sun_position");
    for (int i = 0; i < 3; ++i) ctx->sun[std::size_t(i)] = sun_raw[i] / length;
    // sky.py fog_parameters (TU3 0x828012D0): ramp {1 / (far - near), -near / (far - near), power, 0}, colour rgb * max, -max.
    const auto fog_ref = field(*location, "material_fog", "material_fog")->refspec();
    const auto* fog = db.find_collection(fog_ref.class_key, fog_ref.key);
    if (!fog) throw std::runtime_error("CAS bank: missing material_fog row");
    const double fog_near = field(*fog, "fog_near", "fog_near")->as_float(), fog_far = field(*fog, "fog_far", "fog_far")->as_float();
    const double power = field(*fog, "fog_power", "fog_power")->as_float(), maximum = field(*fog, "fog_max", "fog_max")->as_float();
    const auto* colour = field(*fog, "fog_colour", "fog_colour");
    const float rgb[4] = {be_float(colour->raw, 0), be_float(colour->raw, 4), be_float(colour->raw, 8), be_float(colour->raw, 12)};
    if (!std::isfinite(fog_near) || !std::isfinite(fog_far) || !std::isfinite(power) || !std::isfinite(maximum) || !finite(rgb) ||
        fog_far <= fog_near || fog_near < 0 || power <= 0 || !(maximum >= 0 && maximum <= 1))
        throw std::runtime_error("CAS bank: invalid authored fog range / colour");
    ctx->fog = {1 / (fog_far - fog_near), -fog_near / (fog_far - fog_near), power, 0, rgb[0] * maximum, rgb[1] * maximum, rgb[2] * maximum, -maximum};
    for (const auto& r : ctx->charattributes) if (!finite(r)) throw std::runtime_error("CAS bank: non-finite g_charattributes");
    for (const auto& r : ctx->sh) if (!finite(r)) throw std::runtime_error("CAS bank: non-finite SH");
    return ctx;
}

// ------------------------------------------------------------------ one part
SkateTexture decode_cas_texture(std::span<const std::uint8_t> rx2, std::string name) {
    // extract_default_skater.decode_texture: exactly one texture; rx2_parser _decode_texture reads the fetch constant at the
    // texture object +28 (format byte, packed size), its payload is the base resource the object names.
    const auto arena = parse_rx2(rx2, name);
    if (arena.textures.size() != 1) throw std::runtime_error("CAS texture: expected one texture, found " + std::to_string(arena.textures.size()));
    const auto& src = arena.textures.front();
    const unsigned format = src.fetch[1] & 0xffu, variant = src.fetch[0] >> 24;
    if (src.width <= 1 && src.height <= 8) throw std::runtime_error("CAS texture: genrx2 header variant not supported");
    if (!src.data_offset && !src.data_size) throw std::runtime_error("CAS texture: no base resource");
    const auto raw = rx2.subspan(std::size_t(src.data_offset), src.data_size);
    // rx2_parser _decode_texture_data: DXT5 stays linear for the genrx2 / plain variants 1, 2, 84; everything else is tiled.
    const bool tiled = format != kDxt5 || (variant != 1 && variant != 2 && variant != 84);
    SkateTexture t;
    t.name = name.empty() ? src.name : std::move(name);
    t.width = src.width;
    t.height = src.height;
    if (src.dimension == 3) { // kCube: the six tiled base faces as a vertical strip, native face order
        if (src.width != src.height || (format != kDxt1 && format != kArgb)) throw std::runtime_error("CAS texture: unsupported cube texture");
        const std::size_t block = format == kDxt1 ? 4 : 1, pitch = format == kDxt1 ? 8 : 4;
        const std::size_t cols = ((src.width + block - 1) / block + 31) & ~std::size_t(31), rows = ((src.height + block - 1) / block + 31) & ~std::size_t(31);
        const std::size_t stride = (cols * rows * pitch + 4095) & ~std::size_t(4095), face = std::size_t(src.width) * src.height * 4;
        if (raw.size() < stride * 6) throw std::runtime_error("CAS texture: truncated cube base faces");
        t.height *= 6;
        t.rgba.assign(face * 6, 0);
        for (std::size_t f = 0; f < 6; ++f) decode_surface(raw.subspan(f * stride, stride), src.width, src.height, format, true, t.rgba.data() + f * face);
        return t;
    }
    t.rgba.assign(std::size_t(t.width) * t.height * 4, 0);
    decode_surface(raw, t.width, t.height, format, tiled, t.rgba.data());
    return t;
}

CasPartMaterial build_cas_part_material(const CasPartMaterialInput& in, const CasBankContext& ctx) {
    // part_profiles: the RX2's character.<variant> -> VLT effect, m_params; the effect's translated program.
    const auto variant = ctx.variants.find(attrib_hash64(in.shader_variant));
    if (variant == ctx.variants.end() || variant->second.effect.empty())
        throw std::runtime_error("no VLT material_character." + in.shader_variant + " effect");
    const auto name = variant->second.effect + "_defaultPS";
    const auto program = ctx.programs.find(name);
    if (program == ctx.programs.end() || (ctx.translated && !ctx.translated->contains(name)))
        throw std::runtime_error("no translated program " + name);
    const auto& p = program->second;
    std::map<std::string_view, const SkateTexture*> textures; // the catalog's {channel: texture}: a repeated channel keeps the last
    for (const auto& [channel, texture] : in.textures) textures[channel] = &texture;

    // make_bank: NaN marks an unbound register; only the declared inputs below are written, an unknown one fails the part.
    std::vector<std::uint32_t> w(kWords, 0);
    std::fill(w.begin() + kHeader, w.begin() + kFog, kUnbound);
    w[7] = p.id; w[8] = 0x53334e31u; w[9] = 15; w[11] = p.hair;
    static constexpr const char* channels[6] = {"diffuse", "normal", "specular", "alpha", "decal", "decal2"};
    for (const int role : p.roles) {
        if (role < 0) continue;
        w[10] |= 1u << role;
        if (role != 0 && role != 4 && role != 5 && !textures.contains(channels[role]))
            throw std::runtime_error(std::string("Missing native texture i_") + channels[role] + " for " + in.slot);
    }
    const auto put = [&](std::uint32_t index, std::span<const double> row) {
        for (std::size_t k = 0; k < row.size(); ++k) {
            const auto at = std::size_t(index) * 4 + kHeader + k;
            if (at >= w.size()) throw std::runtime_error("CAS bank: register outside the bank");
            w[at] = std::bit_cast<std::uint32_t>(static_cast<float>(row[k]));
        }
    };
    const std::array<std::array<double, 4>, 2> modulate = in.tint
        ? std::array<std::array<double, 4>, 2>{{{(*in.tint)[0][0], (*in.tint)[0][1], (*in.tint)[0][2], 1.0}, {(*in.tint)[1][0], (*in.tint)[1][1], (*in.tint)[1][2], 1.0}}}
        : std::array<std::array<double, 4>, 2>{{{1.0, 1.0, 1.0, 1.0}, {1.0, 1.0, 1.0, 1.0}}};
    for (const auto& c : p.floats) {
        const std::string& n = c.name;
        const std::uint32_t index = c.index, count = c.count;
        if (n == "g_vLightDir") w[16] = index + 1; // scene binding metadata, register + 1 (0 = absent)
        if (n == "i_shmult") { w[17] = index + 1; w[18] = count; }
        std::vector<std::array<double, 4>> rows;
        if (n == "m_params") for (std::size_t i = 0; i < std::min<std::size_t>(count, variant->second.m_params.size()); ++i) { const auto& r = variant->second.m_params[i]; rows.push_back({r[0], r[1], r[2], r[3]}); }
        else if (n == "g_charattributes") for (std::size_t i = 0; i < std::min<std::size_t>(count, ctx.charattributes.size()); ++i) { const auto& r = ctx.charattributes[i]; rows.push_back({r[0], r[1], r[2], r[3]}); }
        else if (n == "g_vLightDir") rows.push_back({ctx.sun[0], ctx.sun[1], ctx.sun[2], 0});
        else if (n == "g_vViewPos") rows.push_back({0, 0, 0, 0}); // replaced from the live camera in GLSL
        else if (n == "i_shmult") for (std::size_t i = 0; i < std::min<std::size_t>(count, ctx.sh.size()); ++i) rows.push_back({ctx.sh[i][0], ctx.sh[i][1], ctx.sh[i][2], 0});
        else if (n == "i_params") rows.push_back({1, 0, 0, 0}); // full opacity, no live CAC decal overlay
        else if (n.starts_with("i_modulateColor")) {
            const auto slot = n.substr(15);
            if (slot != "1" && slot != "2") throw std::runtime_error("Unbound native float input " + n);
            rows.push_back(modulate[slot == "1" ? 0 : 1]);
        } else if (n.starts_with("CSM_") || n.starts_with("WorldShadow_") || n.starts_with("g_CSM")) rows.assign(count, {0, 0, 0, 0}); // s3_frame per frame
        else throw std::runtime_error("Unbound native float input " + n);
        if (rows.size() != count) throw std::runtime_error("Incomplete input " + n);
        for (std::uint32_t k = 0; k < count; ++k) put(index + k, rows[k]);
    }
    for (std::size_t k = 0; k < 8; ++k) w[kFog + k] = std::bit_cast<std::uint32_t>(static_cast<float>(ctx.fog[k]));
    // part_profiles stamps: only a program that samples i_decal takes the stamp sheet; word 12 = zone + 1 and words 20..25 the
    // zone's i_customGraphic (cas_build.custom_graphic, from 0x82C2E3A8: U = s (c u - n v) + .5, V = 2 s (n u + c v) + .5).
    const bool stamped = in.stamp && in.stamp->decal.width && (w[10] & (1u << 4));
    if (stamped) {
        const auto& q = in.stamp->placement;
        const double rot = text_double(q[0]), scale = text_double(q[1]), u0 = text_double(q[2]) - .5, v0 = text_double(q[3]) - .5;
        const double c = std::cos(rot), s = std::sin(rot);
        const double map[6] = {scale * c, -scale * s, scale * (c * u0 - s * v0) + .5, 2 * scale * s, 2 * scale * c, 2 * scale * (s * u0 + c * v0) + .5};
        w[12] = std::uint32_t(in.stamp->zone + 1);
        for (int k = 0; k < 6; ++k) w[20 + std::size_t(k)] = std::bit_cast<std::uint32_t>(static_cast<float>(map[k]));
    }

    CasPartMaterial out;
    const std::string material = "Retail_" + in.slot;
    const auto add = [&](std::uint32_t kind, SkateTexture t) { t.name = material + "_params"; out.maps.push_back({material, kind, std::move(t)}); }; // load_material_maps' names
    SkateTexture bank; bank.width = kWords; bank.height = 1; bank.rgba.resize(std::size_t(kWords) * 4);
    for (std::size_t i = 0; i < w.size(); ++i) for (int b = 0; b < 4; ++b) bank.rgba[i * 4 + b] = std::uint8_t(w[i] >> (8 * b));
    add(4, std::move(bank));
    for (std::uint32_t kind = 5; kind <= 8; ++kind) if (const auto t = textures.find(channels[kind - 5]); t != textures.end()) add(kind, *t->second);
    SkateTexture blank; blank.width = blank.height = 1; blank.rgba.assign(4, 0); // a 1x1 transparent black
    add(9, stamped ? in.stamp->decal : blank); // i_decal: the stamp sheet, else none
    add(10, blank);                            // i_decal2: no producer recovered (as the default banks)

    // The approximate path's base colour (the native path reads the bank): extract_default_skater.build_composite_images
    // (the diffuse; Hair takes its alpha map's A, or its luminance when A is all 255, multiplied into the diffuse alpha)
    // times glb_to_skater's baseColorFactor bake (ImageChops.multiply by round(f * 255)), the factor being the tint base
    // colour (cas_build.tinted_glb; white without one).
    if (const auto diffuse = textures.find("diffuse"); diffuse != textures.end()) {
        out.albedo = *diffuse->second;
        out.albedo.name = material + "_base";
        auto& px = out.albedo.rgba;
        if (const auto alpha = textures.find("alpha"); in.slot == "Hair" && alpha != textures.end()) {
            const SkateTexture& a = alpha->second->width == out.albedo.width && alpha->second->height == out.albedo.height
                ? *alpha->second : pil_lanczos_rgba(*alpha->second, out.albedo.width, out.albedo.height);
            bool opaque = true;
            for (std::size_t i = 3; i < a.rgba.size() && opaque; i += 4) opaque = a.rgba[i] == 255;
            for (std::size_t i = 0; i + 3 < px.size() && i + 3 < a.rgba.size(); i += 4) {
                const unsigned mask = opaque ? (a.rgba[i] * 19595u + a.rgba[i + 1] * 38470u + a.rgba[i + 2] * 7471u + 0x8000u) >> 16 : a.rgba[i + 3];
                px[i + 3] = std::uint8_t(px[i + 3] * mask / 255);
            }
        }
        if (in.tint) {
            unsigned f[3];
            for (int k = 0; k < 3; ++k) f[k] = unsigned(std::nearbyint(std::clamp(text_double((*in.tint)[0][std::size_t(k)]), 0.0, 1.0) * 255)); // Python round: half even
            for (std::size_t i = 0; i + 3 < px.size(); i += 4) for (int k = 0; k < 3; ++k) px[i + k] = std::uint8_t(px[i + k] * f[k] / 255);
        }
    }
    return out;
}

void save_material_maps(std::span<const MaterialMap> maps, const std::filesystem::path& path) {
    // S3MATX01 (load_material_maps): u32 count, then per entry u16 name length, name, u32 kind, width, height, byte count, RGBA8.
    if (maps.size() > 4096) throw std::runtime_error("material maps: too many entries");
    std::string out = "S3MATX01";
    const auto u32 = [&](std::uint32_t v) { for (int b = 0; b < 4; ++b) out.push_back(char(v >> (8 * b))); };
    u32(std::uint32_t(maps.size()));
    for (const auto& m : maps) {
        const auto& t = m.texture;
        if (m.material.size() > 65535 || m.kind < 1 || m.kind > 10 || !t.width || !t.height || std::uint64_t(t.width) * t.height * 4 != t.rgba.size())
            throw std::runtime_error("material maps: invalid entry " + m.material);
        out.push_back(char(m.material.size() & 0xff)); out.push_back(char(m.material.size() >> 8));
        out += m.material;
        u32(m.kind); u32(t.width); u32(t.height); u32(std::uint32_t(t.rgba.size()));
        out.append(reinterpret_cast<const char*>(t.rgba.data()), t.rgba.size());
    }
    skate3::io::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.write(out.data(), std::streamsize(out.size()))) throw std::runtime_error("material maps: cannot write " + path.string());
}

} // namespace skate3::assets
