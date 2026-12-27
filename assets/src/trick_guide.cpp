// SPDX-License-Identifier: GPL-3.0-only
// ==== trick guide ==== the stage, the ViewScene camera tracks and the clip names, read from the game data at run time
// (trick_guide.hpp, research/TRICK_GUIDE.md).
#include "skate3/assets/trick_guide.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>

namespace skate3::assets::trick_guide {
namespace {
// map_writer's fixed environment block (not authored; the same 45 floats the character-creator set carries, cas_set.cpp)
constexpr float kEnvironment[45] = {.10f, .36f, .75f, .64f, .82f, 1.f, .18f, .24f, .30f, 0.f, 11.f, 0.f, 18.f, 0.f,
                                    .045f, .10f, .26f, 1.f, .32f, .10f, .05f, .035f, .06f, .007f, .015f, .045f, .045f, .085f, .17f, .008f, .014f, .032f,
                                    1.f, .96f, .86f, .42f, .56f, .92f, 1.f, .18f, .34f, .10f, 1.f, 1.f, 1.f};

std::vector<std::uint8_t> read(const BigArchive& a, const std::string& path) {
    const auto* e = a.find(path);
    if (!e) throw std::runtime_error("trick guide: " + path + " is not in " + a.path().string());
    return a.read(*e);
}

// ICE::RegisterElements 0x82903840: per element {channel, element type (0 key, 1 interval), data type, bits} in element order
// (ICETake::SetDataPointers 0x828EECC8 lays the element blocks out in this order; data type 4 is always 32 bits, ICEElementDesc::Init).
struct Element { std::uint8_t channel, interval, type, bits; };
constexpr Element kElements[148] = {
    {0,0,4,32},{0,0,4,32},{0,0,4,32},{0,0,4,32},{0,0,4,32},{0,0,4,32},{0,0,3,10},{0,0,3,6},{0,0,3,6},{0,0,3,9},{1,0,3,9},{1,0,3,12},
    {1,0,3,6},{1,0,3,12},{1,0,3,12},{2,0,3,16},{2,0,1,6},{2,0,3,6},{3,0,3,16},{3,0,3,16},{3,0,3,7},{3,0,3,7},{3,0,3,6},{4,0,3,7},
    {4,0,3,7},{5,0,1,7},{8,0,1,7},{9,0,1,7},{10,0,3,8},{10,0,3,8},{10,0,3,8},{10,0,3,8},{10,0,3,8},{10,0,3,8},{11,0,3,16},{12,0,3,8},
    {13,0,3,8},{13,0,3,8},{13,0,3,6},{13,0,3,6},{14,0,3,8},{14,0,3,8},{14,0,3,8},{14,0,3,8},{14,0,3,8},{14,0,3,8},{15,0,3,8},{15,0,3,8},
    {15,0,3,8},{16,0,4,32},{16,0,4,32},{17,0,3,8},{17,0,3,8},{18,0,3,16},{18,0,3,8},{18,0,3,16},{18,0,3,8},{19,0,3,8},{19,0,3,8},{20,0,3,8},
    {20,0,3,8},{20,0,3,8},{20,0,3,8},{20,0,3,8},{20,0,3,8},{21,0,3,8},{22,0,3,8},{23,0,3,8},{24,0,3,16},{24,0,3,16},{24,0,3,16},{24,0,3,16},
    {25,0,4,32},{26,0,4,32},{27,0,3,16},{27,0,3,6},{28,0,3,8},{28,0,3,6},{29,0,3,16},{29,0,3,16},{29,0,3,16},{36,0,3,16},{36,0,3,16},{36,0,3,16},
    {36,0,3,16},{36,0,3,16},{36,0,3,16},{0,1,1,1},{0,1,1,1},{0,1,1,3},{0,1,1,3},{0,1,1,5},{0,1,1,5},{0,1,1,5},{0,1,1,1},{0,1,1,1},
    {0,1,1,1},{0,1,1,1},{0,1,1,1},{0,1,1,1},{1,1,1,1},{1,1,1,1},{1,1,1,1},{2,1,1,1},{3,1,1,1},{3,1,1,1},{3,1,1,1},{4,1,1,5},
    {6,1,2,32},{7,1,1,16},{9,1,1,3},{11,1,1,1},{12,1,1,1},{12,1,1,1},{13,1,1,1},{13,1,1,1},{13,1,1,1},{15,1,1,1},{16,1,1,1},{17,1,1,1},
    {18,1,1,1},{19,1,1,1},{20,1,1,1},{20,1,1,1},{20,1,1,1},{21,1,1,1},{22,1,1,4},{24,1,1,1},{26,1,1,1},{27,1,1,1},{27,1,1,1},{28,1,1,1},
    {28,1,1,1},{29,1,1,1},{30,1,1,2},{30,1,1,32},{31,1,1,2},{31,1,1,32},{32,1,1,2},{32,1,1,32},{32,1,1,8},{33,1,1,2},{33,1,1,32},{34,1,1,4},
    {34,1,1,16},{35,1,3,16},{35,1,1,6},{35,1,1,1}};
// The elements read here (RegisterElements: tag, default, min, max).
enum : int { EYE_X = 0, LOOK_X = 3, DUTCH = 6, TANGENT_EYE = 7, TANGENT_LOOK = 8, LENS_LENGTH = 9, LENS_LENGTH_AUX = 10, TANGENT_LENS = 12,
             CLIPPING_NEAR = 14, SHAKE_AMPLITUDE = 23, SHAKE_FREQUENCY = 24, TIME_SCALE = 25, CUBIC_EYE = 87, CUBIC_LOOK = 88, SPACE_EYE = 89,
             SPACE_LOOK = 90, AVATAR_EYE = 91, AVATAR_LOOK = 92, AVATAR_ORBIT = 93, AVOID_STATIC = 95, LENS_OVERRIDE = 101, SHAKE_TYPE = 107,
             OVERLAY_ID = 109, SPEECH_CMD = 138, SPEECH_ID = 139, SPEECH_CHARACTER = 140, POST_CMD = 141, POST_ID = 142, FREEZE_CMD = 143, FREEZE_FRAMES = 144,
             TAKE_START = 145, TAKE_NUMBER = 146, CONTAINS_SUBTAKE = 147 };
constexpr int kChannels = 37, kHeader = 20 + 4 * kChannels; // ICETakeData: Next, Prev, Group, f32 Length, Allocated, 37 x {u16, u16}
constexpr int kLensChannel = 1, kFocusChannel = 3, kShakeChannel = 4, kTimeChannel = 5, kOverlayChannel = 7, kSpeechChannel = 32, kPostChannel = 33, kFreezeChannel = 34, kEditChannel = 35;
constexpr unsigned kTrickGuideLoop = 9; // FREEZE_CMD token 9 (0x83025C20 + 36 -> "TrickGuideLoop")

// ICEElementDesc::Init 0x82C8E860 (float32 maths) / GetValue 0x82C8EA70 for a data type 3 element.
struct Quantised {
    float def, rlo, rhi, slo, shi;
    Quantised(float d, float lo, float hi, int bits) : def(d), rlo(d - lo), rhi(hi - d) {
        const float codes = static_cast<float>((1u << bits) - 1u);
        const float v10 = (hi - d) * codes / (hi - lo);
        float v11 = static_cast<float>(static_cast<int>(v10));
        if (v11 > v10) v11 -= 1.f;
        if (v10 - v11 >= .5f) v11 += 1.f;
        shi = v11;
        slo = codes - v11;
    }
    float operator()(std::uint32_t raw) const {
        const float x = static_cast<float>(raw) - slo;
        if (x < 0.f && slo > 0.f) return rlo * x / slo + def;
        if (x > 0.f && shi > 0.f) return rhi * x / shi + def;
        return def;
    }
};

struct TakeReader {
    std::span<const std::uint8_t> d;
    std::size_t off = 0;
    std::array<unsigned, kChannels> ni{}, nk{};
    std::array<std::vector<unsigned>, kChannels> key_index, params;
    std::array<std::size_t, 148> block{}, count{};
    std::size_t size = 0;

    std::uint32_t u32(std::size_t o) const {
        if (o + 4 > d.size()) throw std::runtime_error("ICE take: truncated");
        return d[o] | d[o + 1] << 8 | d[o + 2] << 16 | static_cast<std::uint32_t>(d[o + 3]) << 24;
    }
    unsigned u16(std::size_t o) const {
        if (o + 2 > d.size()) throw std::runtime_error("ICE take: truncated");
        return d[o] | d[o + 1] << 8;
    }
    TakeReader(std::span<const std::uint8_t> data, std::size_t at) : d(data), off(at) {
        for (int c = 0; c < kChannels; ++c) {
            ni[static_cast<std::size_t>(c)] = u16(off + 20 + 4 * static_cast<std::size_t>(c));
            nk[static_cast<std::size_t>(c)] = u16(off + 22 + 4 * static_cast<std::size_t>(c));
        }
        // ICETake::SetDataPointers 0x828EECC8: u16 key indices (max(nI - 2, 0) per channel), u16 parameters (max(nI - 1, 0)) 2-aligned,
        // then each element's block 4-aligned, in element order, ((bits * count + 31) >> 3) & ~3 bytes
        std::size_t p = off + kHeader;
        for (std::size_t c = 0; c < kChannels; ++c)
            for (unsigned k = 0; k + 2 < ni[c]; ++k) { key_index[c].push_back(u16(p)); p += 2; }
        p = (p + 1) & ~std::size_t{1};
        for (std::size_t c = 0; c < kChannels; ++c)
            for (unsigned k = 0; k + 1 < ni[c]; ++k) { params[c].push_back(u16(p)); p += 2; }
        p = (p + 3) & ~std::size_t{3};
        for (std::size_t e = 0; e < 148; ++e) {
            const auto& el = kElements[e];
            count[e] = el.interval ? ni[el.channel] : nk[el.channel];
            block[e] = p;
            p += ((static_cast<std::size_t>(el.bits) * count[e] + 31) >> 3) & ~std::size_t{3};
        }
        if (p > d.size()) throw std::runtime_error("ICE take: element data past the end");
        size = p - off;
    }
    double length() const { const auto w = u32(off + 12); float f; std::memcpy(&f, &w, 4); return f; }
    std::uint32_t raw(int e, std::size_t i) const { // ICELITEElementDesc::GetRawInt 0x82C8E950: MSB first
        const auto bits = kElements[e].bits;
        std::uint32_t v = 0;
        for (std::size_t b = bits * i; b < bits * (i + 1); ++b) v = v << 1 | ((d[block[static_cast<std::size_t>(e)] + (b >> 3)] >> (7 - (b & 7))) & 1u);
        return v;
    }
    float f32(int e, std::size_t i) const { const auto w = u32(block[static_cast<std::size_t>(e)] + 4 * i); float f; std::memcpy(&f, &w, 4); return f; }
    // ICEChannel::GetKeyIndex: interval 0 -> key 0, the last -> nKeys - 2, else the stored index
    unsigned key_of(int c, unsigned i) const {
        const auto C = static_cast<std::size_t>(c);
        if (i == 0) return 0;
        if (i + 1 >= ni[C]) return nk[C] >= 2 ? nk[C] - 2 : 0;
        return key_index[C].at(i - 1);
    }
    template <class Ch> void intervals(int c, Ch& channel) const {
        const auto C = static_cast<std::size_t>(c);
        channel.intervals.clear();
        for (unsigned i = 0; i < ni[C]; ++i) {
            typename Ch::Interval in;
            in.end = i + 1 < ni[C] ? static_cast<std::uint16_t>(params[C][i]) : 65535;
            in.key0 = static_cast<int>(key_of(c, i));
            in.key1 = in.key0 + 1;
            channel.intervals.push_back(in);
        }
    }
};

std::array<float, 3> skate_of(replay::V3 ice) { return {ice.y, ice.z, ice.x}; } // ICE (x, y, z) = skate (z, x, y)
replay::V3 ice_of(const std::array<float, 3>& s) { return {s[2], s[0], s[1]}; }
} // namespace

bool set_available(const std::filesystem::path& big_dir) {
    std::error_code ec;
    if (!skate3::io::is_regular_file(big_dir / "miscload.big", ec)) return false;
    try {
        const BigArchive misc(big_dir / "miscload.big");
        return misc.find(std::string("data/content/") + kSetModel + ".rx2") && misc.find(std::string("data/content/") + kSetTextures + ".rx2");
    } catch (const std::exception&) {
        return false;
    }
}

SkateMap load_set(const std::filesystem::path& big_dir, bool rgba, std::size_t* unresolved, std::vector<std::string>* notes) {
    const BigArchive misc(big_dir / "miscload.big");
    const auto model = read(misc, std::string("data/content/") + kSetModel + ".rx2");
    const auto textures = read(misc, std::string("data/content/") + kSetTextures + ".rx2");
    // cLooseWorldAssetLoader (0x82618A40) draws the model where it was authored: no placement (INFERRED identity)
    // the RX2 frames are not decoded (as the character-creator set: CasSetOptions::retail_frames false)
    auto map = load_world_model_map(model, textures, kSetName, false, unresolved, notes);
    map.name = kSetName;
    map.spawn = {0.f, 0.f, 0.f}; // the ViewScene plays at the origin (UpdateSceneCharacterViewMode 0x82820E98)
    map.heading = 0.f;
    map.environment.assign(std::begin(kEnvironment), std::end(kEnvironment)); // HOST (map_writer's fixed block, as the CAS set)
    map.frames_applied = false;
    // the stage's sky.default dome (skybox1: sky_gradient_university + sun_gradient) as the world's own sky is read
    // (load_world_sky: position and uv only, the rest zero), so the sky program sees the same inputs
    // and family 40 (the world sky's: a SkyPresEntity, drawn at the far plane around the camera, never culled, no fog; visual_map.cpp)
    std::vector<bool> sky(map.materials.size() + 1, false);
    for (std::size_t m = 0; m < map.materials.size(); ++m) {
        auto& mat = map.materials[m];
        sky[m + 1] = mat.retail && mat.retail->shader.starts_with("sky.");
        if (sky[m + 1]) {
            mat.retail->family = 40;
            mat.retail_definition = retail_material_bytes(*mat.retail);
        }
    }
    for (auto& v : map.geometry.vertices)
        if (v.material < sky.size() && sky[v.material]) {
            SkateVertex o{};
            for (int k = 0; k < 3; ++k) o.position[k] = v.position[k];
            o.uv[0] = v.uv[0];
            o.uv[1] = v.uv[1];
            o.material = v.material;
            v = o;
        }
    // HOST (render_only_collision, as the CAS set): the visible triangles stand in for collision so the physical skater stands
    const auto& g = map.geometry;
    for (std::size_t i = 0; i + 2 < g.indices.size(); i += 3) {
        if (const auto mat = g.vertices.at(g.indices[i]).material; mat < sky.size() && sky[mat]) continue; // the dome is no collision
        SkateCollision c;
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& v = g.vertices.at(g.indices[i + k]);
            c.points[k] = {v.position[0], v.position[1], v.position[2]};
        }
        // the stage's degenerate render triangles are no collision (the board world rejects zero-area triangles)
        const auto& p0 = c.points[0]; const auto& p1 = c.points[1]; const auto& p2 = c.points[2];
        const float ax = p1[0] - p0[0], ay = p1[1] - p0[1], az = p1[2] - p0[2], bx = p2[0] - p0[0], by = p2[1] - p0[1], bz = p2[2] - p0[2];
        const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
        if (!(nx * nx + ny * ny + nz * nz > 1e-10f)) continue;
        map.geometry.collision.push_back(c);
    }
    if (rgba)
        for (auto& t : map.textures) {
            if (!t.original) continue;
            const auto& o = *t.original;
            t.rgba.clear();
            for (std::uint32_t f = 0; f < o.faces; ++f) {
                const auto face = decode_texture_level(o, 0, f);
                t.rgba.insert(t.rgba.end(), face.begin(), face.end());
            }
            t.original.reset();
        }
    return map;
}

std::string anim_entry(std::string_view anim) { return "data/scene/trickguide/" + std::string(anim) + "1.abin"; }

bool CameraTrack::cut(std::size_t& piece, double& moment) const {
    if (piece + 1 >= edit.size() || moment < edit[piece].to) return false;
    moment += edit[piece + 1].from - edit[piece].to;
    ++piece;
    return true;
}
double CameraTrack::run(std::size_t piece, double moment) const {
    if (edit.empty()) return moment;
    moment -= edit[piece].from;
    while (piece > 0) { --piece; moment += edit[piece].to - edit[piece].from; }
    return moment;
}

std::pair<std::vector<std::uint32_t>, std::vector<float>> CameraTrack::PostChannel::at(double param) const {
    if (ends.empty() || keys.empty()) return {};
    std::size_t i = 0;
    while (i + 1 < ends.size() && param >= ends[i]) ++i;
    const double start = i == 0 ? 0.0 : ends[i - 1], span = ends[i] - start;
    const float u = span > 0.0 ? static_cast<float>(std::clamp((param - start) / span, 0.0, 1.0)) : 0.f;
    const auto k0 = static_cast<std::size_t>(std::clamp(key0[i], 0, static_cast<int>(keys.size()) - 1));
    const auto k1 = std::min(k0 + 1, keys.size() - 1);
    std::vector<float> v(keys[k0].size());
    for (std::size_t e = 0; e < v.size(); ++e) v[e] = keys[k0][e] + (keys[k1][e] - keys[k0][e]) * u;
    return {flags[i], v};
}
std::array<float, 3> ice_tint_rgb(float x, float y, float z) {
    constexpr double kTurn = 6.283185307179586;
    double turn = std::atan2(static_cast<double>(y), static_cast<double>(x)) / kTurn; // ICE::ATan: a 16-bit angle (wraps)
    if (turn < 0.0) turn += 1.0;
    const float h = static_cast<float>(static_cast<std::uint16_t>(turn * 65536.0)) * 0.000015258789f;
    const float s = std::min(std::sqrt(x * x + y * y), 1.f), v = z;
    const float h6 = h * 6.f;
    const int sector = static_cast<int>(h6);
    const float f = h6 - static_cast<float>(sector);
    const float p = (1.f - s) * v, q = (1.f - f * s) * v, t = (1.f - (1.f - f) * s) * v;
    switch (sector) {
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    case 5: return {v, p, q};
    default: return {v, t, p};
    }
}
const std::vector<std::uint8_t>& scene_file(const std::filesystem::path& base, const std::string& kind) {
    static std::mutex mutex;
    static std::map<std::pair<std::filesystem::path, std::string>, std::vector<std::uint8_t>> files;
    const std::lock_guard lock(mutex);
    auto& file = files[{base, kind}];
    if (!file.empty()) return file;
    const auto prefix = "data/scene/" + kind + '_';
    int newest = -1;
    const auto look = [&](const std::filesystem::path& path) {
        const BigArchive big(path);
        for (const auto& e : big.entries()) {
            if (!e.path.starts_with(prefix)) continue;
            const int number = std::atoi(e.path.c_str() + prefix.size());
            if (number > newest) { file = big.read(e); newest = number; }
        }
    };
    look(base);
    for (const auto& pack : find_dlc_bigs()) try { look(pack); } catch (const std::exception&) {} // (a pack that cannot be read)
    if (file.empty()) throw std::runtime_error("no " + prefix + "NNN.bin");
    return file;
}
std::vector<CameraTrack> load_camera_tracks(const std::filesystem::path& scene_big, std::uint32_t scene, std::vector<std::string>* notes) {
    std::vector<CameraTrack> tracks;
    const std::vector<std::uint8_t>* file = nullptr;
    try {
        file = &scene_file(scene_big, "ice");
    } catch (const std::exception& ex) {
        if (notes) notes->push_back(ex.what());
        return tracks;
    }
    const auto& d = *file;
    const auto u32 = [&](std::size_t o) -> std::uint32_t {
        if (o + 4 > d.size()) throw std::runtime_error("truncated");
        return d[o] | d[o + 1] << 8 | d[o + 2] << 16 | static_cast<std::uint32_t>(d[o + 3]) << 24;
    };
    const Quantised dutch(0.f, -.25f, .25f, 10), tangent(1.f, 0.f, 8.f, 6), lens(24.f, 10.f, 500.f, 9), near_clip(.05f, .05f, 100.f, 12), unit(0.f, 0.f, 1.f, 7),
        part(0.f, 0.f, 1.f, 16);
    try {
        // ICEManager::LoadCameraSet 0x828F51E8 (little endian on disc: PlatEndianSwap 0x828EDD80): u32 0x80000000, u32 size, then
        // context sets {u32 context, u32 size, groups {u32, u32 size, u32 scene hash, u32 takes, ICETakeData...}}
        std::size_t pos = 8;
        while (pos + 8 <= d.size()) {
            const std::uint32_t size = u32(pos + 4);
            if (size == 0) break;
            const std::size_t end = std::min(d.size(), pos + 8 + size);
            for (std::size_t p = pos + 8; p + 16 <= end;) {
                const std::uint32_t esz = u32(p + 4), hash = u32(p + 8), takes = u32(p + 12);
                if (hash == scene) {
                    std::size_t t = p + 16;
                    std::optional<TakeReader> edit; // LoadCameraSet keeps these takes on the group's AssemblyList, which SetPlaybackCamera 0x828F49D0 asks first
                    for (std::uint32_t k = 0; k < takes; ++k) {
                        const TakeReader r(d, t);
                        t += r.size;
                        if (r.ni[kEditChannel] != 0) {
                            if (!edit) edit.emplace(r);
                            continue;
                        }
                        CameraTrack track;
                        track.length = r.length();
                        auto& cam = track.camera;
                        cam.keys.assign(r.nk[0], replay::CameraKey{});
                        for (std::size_t i = 0; i < r.nk[0]; ++i) {
                            auto& key = cam.keys[i];
                            key.eye = {r.f32(EYE_X, i), r.f32(EYE_X + 1, i), r.f32(EYE_X + 2, i)};
                            key.look = {r.f32(LOOK_X, i), r.f32(LOOK_X + 1, i), r.f32(LOOK_X + 2, i)};
                            key.dutch = dutch(r.raw(DUTCH, i));
                            key.lens = lens(r.raw(LENS_LENGTH, i));
                            key.tangent_eye = tangent(r.raw(TANGENT_EYE, i));
                            key.tangent_look = tangent(r.raw(TANGENT_LOOK, i));
                        }
                        r.intervals(0, cam);
                        for (std::size_t i = 0; i < cam.intervals.size(); ++i) {
                            auto& s = cam.intervals[i].selectors;
                            s.eye_space = static_cast<int>(r.raw(SPACE_EYE, i));
                            s.look_space = static_cast<int>(r.raw(SPACE_LOOK, i));
                            s.eye_avatar = static_cast<int>(r.raw(AVATAR_EYE, i));
                            s.look_avatar = static_cast<int>(r.raw(AVATAR_LOOK, i));
                            s.orbit_avatar = static_cast<int>(r.raw(AVATAR_ORBIT, i));
                            s.avoid_static = static_cast<int>(r.raw(AVOID_STATIC, i));
                            if (r.raw(CUBIC_EYE, i) != 1 || r.raw(CUBIC_LOOK, i) != 1) track.cubic = false;
                        }
                        if (r.nk[kTimeChannel] > 0) {
                            replay::Channel<replay::TimeKey> time;
                            time.keys.assign(r.nk[kTimeChannel], replay::TimeKey{});
                            for (std::size_t i = 0; i < r.nk[kTimeChannel]; ++i) time.keys[i].scale = static_cast<float>(r.raw(TIME_SCALE, i));
                            r.intervals(kTimeChannel, time);
                            track.time = std::move(time);
                        }
                        if (r.nk[kLensChannel] > 1) {
                            auto& c = track.lens.emplace();
                            c.keys.resize(r.nk[kLensChannel]);
                            for (std::size_t i = 0; i < c.keys.size(); ++i)
                                c.keys[i] = {lens(r.raw(LENS_LENGTH_AUX, i)), near_clip(r.raw(CLIPPING_NEAR, i)), tangent(r.raw(TANGENT_LENS, i))};
                            r.intervals(kLensChannel, c);
                            for (std::size_t i = 0; i < c.intervals.size(); ++i) c.intervals[i].selectors.on = static_cast<int>(r.raw(LENS_OVERRIDE, i));
                        }
                        if (r.nk[kShakeChannel] > 1) {
                            auto& c = track.shake.emplace();
                            c.keys.resize(r.nk[kShakeChannel]);
                            for (std::size_t i = 0; i < c.keys.size(); ++i) c.keys[i] = {0.f, unit(r.raw(SHAKE_AMPLITUDE, i)), unit(r.raw(SHAKE_FREQUENCY, i))};
                            r.intervals(kShakeChannel, c);
                            for (std::size_t i = 0; i < c.intervals.size(); ++i) // the type is the interval's (it never changes within a take)
                                for (const int at : {c.intervals[i].key0, c.intervals[i].key1}) c.keys.at(static_cast<std::size_t>(at)).type = static_cast<float>(r.raw(SHAKE_TYPE, i));
                        }
                        if (r.nk[kFocusChannel] > 1) {
                            const Quantised metres(0.f, 0.f, 10000.f, 16);
                            auto& c = track.focus.emplace();
                            c.keys.resize(r.nk[kFocusChannel]);
                            for (std::size_t i = 0; i < c.keys.size(); ++i)
                                c.keys[i] = {metres(r.raw(18, i)), metres(r.raw(19, i)), unit(r.raw(20, i)), unit(r.raw(21, i)), tangent(r.raw(22, i))};
                            r.intervals(kFocusChannel, c);
                            for (std::size_t i = 0; i < c.intervals.size(); ++i) c.intervals[i].selectors = {static_cast<int>(r.raw(105, i)), static_cast<int>(r.raw(106, i))};
                        }
                        { // the grade channels (ICE::RegisterElements quantisation: default, min, max, bits)
                            const Quantised contrast(1.f, 0.f, 50.f, 16), midpoint(.5f, 0.f, 1.f, 8), saturate(0.f, -1.f, 10.f, 8),
                                tint_xy(0.f, -1.f, 1.f, 8), tint_z(1.f, 0.f, 1.f, 8);
                            const auto post = [&](int c, std::initializer_list<std::pair<int, const Quantised*>> elements,
                                                  std::initializer_list<int> flag_elements) -> std::optional<CameraTrack::PostChannel> {
                                const auto C = static_cast<std::size_t>(c);
                                if (r.ni[C] == 0 || r.nk[C] == 0) return std::nullopt;
                                CameraTrack::PostChannel p;
                                for (unsigned i = 0; i < r.ni[C]; ++i) {
                                    p.ends.push_back(i + 1 < r.ni[C] ? r.params[C][i] / 65535.0 : 1.0);
                                    p.key0.push_back(static_cast<int>(r.key_of(c, i)));
                                    std::vector<std::uint32_t> f;
                                    for (const int e : flag_elements) f.push_back(r.raw(e, i));
                                    p.flags.push_back(std::move(f));
                                }
                                for (unsigned k = 0; k < r.nk[C]; ++k) {
                                    std::vector<float> v;
                                    for (const auto& [e, q] : elements) v.push_back((*q)(r.raw(e, k)));
                                    p.keys.push_back(std::move(v));
                                }
                                return p;
                            };
                            track.contrast = post(18, {{53, &contrast}, {54, &midpoint}, {55, &contrast}, {56, &midpoint}}, {120});
                            track.saturate = post(19, {{57, &saturate}, {58, &saturate}}, {121});
                            track.tint = post(20, {{59, &tint_xy}, {60, &tint_xy}, {61, &tint_z}, {62, &tint_xy}, {63, &tint_xy}, {64, &tint_z}}, {122, 123, 124});
                            const Quantised brightness(0.f, -1.f, 1.f, 8), bloom_intensity(1.f, 0.f, 1.f, 8), bloom_threshold(1.4f, -2.f, 2.f, 8), fisheye(1.f, 0.f, 1.f, 8);
                            track.brightness = post(17, {{51, &brightness}, {52, &brightness}}, {119});
                            track.fisheye = post(15, {{46, &fisheye}, {47, &fisheye}, {48, &fisheye}}, {117});
                            if (r.nk[13] > 1) { // (its tangents, 38 and 39, are 1 in every take)
                                auto& c = track.bloom.emplace();
                                c.keys.resize(r.nk[13]);
                                for (std::size_t i = 0; i < c.keys.size(); ++i) c.keys[i] = {bloom_intensity(r.raw(36, i)), bloom_threshold(r.raw(37, i))};
                                r.intervals(13, c);
                                for (std::size_t i = 0; i < c.intervals.size(); ++i) c.intervals[i].selectors.on = static_cast<int>(r.raw(114, i));
                            }
                        }
                        for (unsigned i = 0; i < r.ni[kOverlayChannel]; ++i) // ICEUserChannelOverlays: the id of interval i from its start
                            track.overlays.push_back({i == 0 ? 0.0 : r.params[kOverlayChannel][i - 1] / 65535.0, static_cast<int>(r.raw(OVERLAY_ID, i))});
                        for (unsigned i = 0; i < r.ni[kFreezeChannel]; ++i) // ICEUserChannelFreeze: the command fires entering interval i
                            if (r.raw(FREEZE_CMD, i) == kTrickGuideLoop) { track.loop_param = i == 0 ? 0.0 : r.params[kFreezeChannel][i - 1] / 65535.0; break; }
                        for (unsigned i = 0; i < r.ni[kFreezeChannel]; ++i) { // ==== cutscenes ==== ICEUserChannelFreeze::FireEvent 8267F168
                            const double at = i == 0 ? 0.0 : r.params[kFreezeChannel][i - 1] / 65535.0 * track.length, seconds = r.raw(FREEZE_FRAMES, i) / 30.0;
                            switch (r.raw(FREEZE_CMD, i)) {
                            case 1: case 3: if (seconds > 0.0) track.stands.push_back({at, seconds}); break;
                            case 4: track.photo_marks.push_back(at); break;
                            case 5: track.copy_marks.push_back(at); break;
                            case 7: track.jump = {at, seconds}; break;
                            }
                        }
                        for (const int channel : {kSpeechChannel, kPostChannel}) // ==== cutscenes ==== the scene's speech events
                            for (unsigned i = 0; i < r.ni[channel]; ++i) {
                                const bool post = channel == kPostChannel;
                                CameraTrack::AudioEvent event;
                                event.start = i == 0 ? 0.0 : r.params[channel][i - 1] / 65535.0 * track.length;
                                event.command = static_cast<int>(r.raw(post ? POST_CMD : SPEECH_CMD, i));
                                event.id = static_cast<int>(r.raw(post ? POST_ID : SPEECH_ID, i));
                                event.character = post ? 0 : static_cast<int>(r.raw(SPEECH_CHARACTER, i));
                                event.post = post;
                                if (event.command != 0 && event.id != 0) track.audio.push_back(event);
                            }
                        if (!track.cubic && notes) notes->push_back("camera track " + std::to_string(tracks.size()) + ": a linear interval (evaluated as cubic)");
                        tracks.push_back(std::move(track));
                    }
                    if (edit && !tracks.empty()) { // ICETake::SetSubTake 0x828F11C0: from TAKE_START for as long as the interval lasts; one without a take ends the scene
                        double begin = 0.0;
                        for (unsigned i = 0; i < edit->ni[kEditChannel] && edit->raw(CONTAINS_SUBTAKE, i) != 0; ++i) {
                            const double until = i + 1 < edit->ni[kEditChannel] ? edit->params[kEditChannel][i] / 65535.0 : 1.0;
                            const std::size_t number = edit->raw(TAKE_NUMBER, i);
                            if (number >= tracks.size()) break;
                            const double from = part(edit->raw(TAKE_START, i)) * tracks[number].length;
                            tracks.front().edit.push_back({number, from, from + (until - begin) * edit->length()});
                            begin = until;
                        }
                    }
                    return tracks;
                }
                p += esz + 8;
            }
            pos += 8 + size;
        }
        if (notes) notes->push_back("scene " + std::to_string(scene) + " not among the camera takes");
    } catch (const std::exception& ex) {
        if (notes) notes->push_back(std::string("camera takes: ") + ex.what());
        tracks.clear();
    }
    return tracks;
}

float CameraPose::fov_y_radians() const { return 2.f * std::atan(15.960001f / std::clamp(lens, 10.f, 500.f)); }

namespace {
// AVATAR value v (ICE axes): 0 the camera anchor (User_ICECameraAnchor::GetPosition 0x82674CE0), else User_ICESceneManager::GetAvatarPosition
// 0x82673560 of v - 1. The anchor and 1 CenterOfBoard are the root of the skater's presentation, at his feet (HOST: the hips less the bind
// pose's hip height); 4 PlayerHips; 5 TrickbookPlayerAtZeroY (entity 0, skate y := 0); 6 PhotoChallengeOffset (the hips, turned about the
// camera by the photo picker: the caller's); from 7 Entity(v - 7) (the skater is the scene's only one). 2 ReplayCamera and 3 ReplayLookat
// are in no take the port plays.
replay::V3 avatar(int v, const Avatars& a) {
    auto p = a.player;
    if (v < 2) p[1] -= 0.921f;
    if (v == 5) p[1] = 0.f;
    return ice_of(p);
}
// ICECameraMover::TransformToWorld 0x828F36B0, the eye and the look each by their own SPACE: 1 world, 2 the avatar's position plus the
// offset, 3 the scene's frame, 0 the avatar's frame (HOST: without its turn, which only highlight_generic's second and third take need).
replay::V3 to_world(int space, int av, replay::V3 v, const Avatars& a) {
    if (space == 3 && a.scene) {
        const auto& m = *a.scene;
        const auto p = skate_of(v);
        std::array<float, 3> out{};
        for (std::size_t k = 0; k < 3; ++k) out[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
        return ice_of(out);
    }
    if (space == 1 || space == 3) return v;
    return avatar(av, a) + v;
}
} // namespace

CameraPose evaluate(const CameraTrack& track, double param, const Avatars& a) {
    const auto& cam = track.camera;
    CameraPose pose;
    if (cam.intervals.empty() || cam.keys.size() < 2) return pose;
    const int i = cam.at(param);
    const auto& s = cam.intervals[static_cast<std::size_t>(i)].selectors;
    const auto k = cam.value_in(i, param);
    pose.eye = skate_of(to_world(s.eye_space, s.eye_avatar, k.eye, a));
    pose.look = skate_of(to_world(s.look_space, s.look_avatar, k.look, a));
    pose.dutch = k.dutch;
    pose.lens = k.lens;
    if (track.lens) {
        const int own = track.lens->at(param);
        const auto l = track.lens->value_in(own, param);
        if (track.lens->intervals[static_cast<std::size_t>(own)].selectors.on) pose.lens = l.lens;
        pose.near_plane = l.near_plane;
    }
    if (track.shake) pose.shake = track.shake->value(param);
    if (track.focus) {
        const int own = track.focus->at(param);
        if (const auto& selectors = track.focus->intervals[static_cast<std::size_t>(own)].selectors; selectors.on) {
            // ICEUserChannelRawFocus::UpdateFrameEnd 0x826765C0: the middle of what is sharp (relative: the distance to what the camera looks at) and its
            // depth; PostFX::SetParameters 0x827F4220 blurs from half that middle plus the depth on
            const auto f = track.focus->value_in(own, param);
            const float middle = selectors.relative ? std::hypot(pose.look[0] - pose.eye[0], pose.look[1] - pose.eye[1], pose.look[2] - pose.eye[2])
                                                    : std::max(0.f, (f.nearest + f.farthest) * .5f);
            const float from = middle * .5f + std::max(0.f, f.farthest - f.nearest);
            pose.blur = middle < .01f ? CameraPose::Blur{100.f, 200.f, f.intensity} : CameraPose::Blur{from, from + f.falloff * 2.f, f.intensity};
        }
    }
    return pose;
}

double time_scale(const CameraTrack& track, double param) {
    if (!track.time) return 1.0;
    const double v = track.time->value(param).scale * 0.01;
    return v <= 0.01 ? 0.01 : std::min(v, 1.0);
}

} // namespace skate3::assets::trick_guide
