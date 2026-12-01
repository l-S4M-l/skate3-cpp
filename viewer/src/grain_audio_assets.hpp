// Retail TU3 rolling-grain tuning read from the user's db.big.
// Field roles and row semantics are RECOVERED from the Skate 3 audio research
// specification; this loader does not guess from material names.
#pragma once

#include "skate3/assets/game_data.hpp"
#include "skate3/io/long_path.hpp"
#include "grain_player.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::audio {

struct GrainSurfaceAsset {
    std::string grain_file;
    float max_kmh{};
    std::array<float, 4> bezier{};
    std::array<GrainParams, 2> params{};
    std::shared_ptr<PcmMono> pcm;
};

struct GrainBinding {
    const GrainSurfaceAsset* asset{};
    std::array<unsigned, 2> slots{0, 1};
    bool use_default_tuning{};
};

struct GrainAudioAssets {
    // Each row is the RECOVERED 18-word AudioSurfaceMap material record.
    std::vector<std::array<std::int32_t, 18>> surface_map;
    // Grain collections are keyed by their retail .grain member stem.
    std::unordered_map<std::string, GrainSurfaceAsset> surfaces;
    // Vault collections may name a retired/non-shipped member. Keep these
    // visible so a missing archive source is never mistaken for a silent bind.
    std::vector<std::string> unresolved_members;

    const std::array<std::int32_t, 18>* material(std::uint32_t tag) const {
        if (surface_map.empty()) return nullptr;
        return &surface_map[std::min<std::size_t>(tag, surface_map.size() - 1)];
    }
    GrainBinding rolling_surface(std::uint32_t audio_surface_tag, bool soft) const {
        if (surfaces.empty()) return {};
        // Wheel audio tags are material + 1 in seven bits; tag 0 maps to the
        // native no-material entry, which in turn resolves through row 94.
        const auto tag = audio_surface_tag & 0x7fu;
        const std::uint32_t material_id = tag == 0 ? 143u : tag - 1u;
        const auto* row = material(material_id);
        if (!row) return {};
        const auto id = (*row)[1]; // AudioSurfaceMap word 1: rolling-sound surface.
        std::string_view name;
        std::array<unsigned, 2> slots{0, 1};
        bool use_default = false;
        switch (id) {
        case 0: name = "asphalt_rough_hard"; use_default = true; break;
        case 1: name = soft ? "asphalt_rough_soft" : "asphalt_rough_hard"; slots = soft ? std::array<unsigned,2>{14,15} : std::array<unsigned,2>{0,1}; break;
        case 2: name = soft ? "concrete_rough_soft" : "concrete_rough_hard"; slots = soft ? std::array<unsigned,2>{16,17} : std::array<unsigned,2>{2,3}; break;
        case 3: name = soft ? "asphalt_smooth_soft" : "asphalt_smooth_hard"; slots = soft ? std::array<unsigned,2>{18,19} : std::array<unsigned,2>{4,5}; break;
        case 4: name = soft ? "concrete_smooth_soft" : "concrete_smooth_hard"; slots = soft ? std::array<unsigned,2>{20,21} : std::array<unsigned,2>{6,7}; break;
        case 5: name = soft ? "wood_ramp_soft" : "wood_ramp_hard"; slots = soft ? std::array<unsigned,2>{22,23} : std::array<unsigned,2>{8,9}; break;
        case 6: name = soft ? "concrete_aggregate_soft" : "concrete_aggregate_hard"; slots = soft ? std::array<unsigned,2>{24,25} : std::array<unsigned,2>{10,11}; break;
        case 9: name = "metal_smooth_hard"; slots = {12,13}; break;
        default: return {}; // Class_rolling surfaces and no-contact surfaces have no grain binding.
        }
        const auto it = surfaces.find(std::string(name));
        return it == surfaces.end() ? GrainBinding{} : GrainBinding{&it->second, slots, use_default};
    }
};

namespace detail {
inline constexpr std::uint64_t kAudioSurfaceMapClass = 0xC1831BDB6CB1B1EAull;
inline constexpr std::uint64_t kAudioSurfaceMapCollection = 0xC489459A0C07D154ull;
inline constexpr std::uint64_t kAudioSurfaceMapField = 0x4CA607558B1CF440ull;
inline constexpr std::uint64_t kGrainClass = 0x7AB23C11B6ADA2DEull;
inline constexpr std::uint64_t kGrainFile = 0x2C073BF8BC45063Bull;
inline constexpr std::uint64_t kMaxKmh = 0x4890392C91829954ull;
inline constexpr std::uint64_t kCurve = 0xA985FBAA9326718Dull;
inline constexpr std::uint64_t kParams = 0xD18D1174735E5CDEull;

inline std::uint32_t be32(std::span<const std::uint8_t> bytes, std::size_t at) {
    if (at + 4 > bytes.size()) throw std::runtime_error("truncated retail grain tuning field");
    return (std::uint32_t(bytes[at]) << 24) | (std::uint32_t(bytes[at + 1]) << 16) |
           (std::uint32_t(bytes[at + 2]) << 8) | std::uint32_t(bytes[at + 3]);
}
inline float float_at(std::span<const std::uint8_t> bytes, std::size_t at) {
    return std::bit_cast<float>(be32(bytes, at));
}
inline std::string stem(std::string path) {
    const auto slash = path.find_last_of("/\\");
    if (slash != std::string::npos) path.erase(0, slash + 1);
    const auto dot = path.find_last_of('.');
    if (dot != std::string::npos) path.resize(dot);
    return path;
}
} // namespace detail

// `decode_pcm` false (the audio-engine rolling, which plays the retail .grain files itself): the tuning and the
// AudioSurfaceMap only, no decoded WAVs read and none reported unresolved.
inline GrainAudioAssets load_grain_audio_assets(const std::filesystem::path& db_big,
                                                const std::filesystem::path& decoded_grains,
                                                bool decode_pcm = true) {
    using namespace detail;
    const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
    GrainAudioAssets out;

    const auto* map = db.find_collection(kAudioSurfaceMapClass, kAudioSurfaceMapCollection);
    const auto map_field = map ? db.resolve_field(*map, kAudioSurfaceMapField) : std::nullopt;
    if (!map_field || !map_field->value || !map_field->value->array)
        throw std::runtime_error("db.big: missing AudioSurfaceMap material rows");
    const auto& rows = map_field->value->array->items;
    if (rows.size() != 95) throw std::runtime_error("db.big: unexpected AudioSurfaceMap row count");
    out.surface_map.reserve(rows.size());
    for (const auto row : rows) {
        if (row.size() != 72) throw std::runtime_error("db.big: malformed AudioSurfaceMap row stride");
        std::array<std::int32_t, 18> words{};
        for (std::size_t i = 0; i < words.size(); ++i) words[i] = static_cast<std::int32_t>(be32(row, i * 4));
        out.surface_map.push_back(words);
    }

    for (const auto& collection : db.collections()) {
        if (collection.class_key != kGrainClass) continue;
        const auto file = db.resolve_field(collection, kGrainFile);
        const bool is_default = collection.key == 0xD7EDBD362D7D2152ull;
        if ((!file || !file->value || !file->value->is_text()) && !is_default) continue;
        GrainSurfaceAsset surface;
        if (file && file->value) surface.grain_file = file->value->text();
        const auto max_kmh = db.resolve_field(collection, kMaxKmh);
        if (max_kmh && max_kmh->value) surface.max_kmh = max_kmh->value->as_float();
        const auto curve = db.resolve_field(collection, kCurve);
        std::array<float, 16> matrix{};
        std::size_t curve_values = 0;
        if (curve && curve->value) {
            const auto consume_curve = [&](std::span<const std::uint8_t> item) {
                if ((item.size() & 3u) != 0 || curve_values + item.size() / 4 > matrix.size())
                    throw std::runtime_error("db.big: malformed grain position-curve payload: " + db.name(collection.key));
                for (std::size_t at = 0; at < item.size(); at += 4) matrix[curve_values++] = float_at(item, at);
            };
            if (curve->value->array) {
                for (const auto item : curve->value->array->items) consume_curve(item);
            } else {
                consume_curve(curve->value->raw);
            }
        }
        if (curve_values == matrix.size()) surface.bezier = {matrix[13], matrix[9], matrix[5], matrix[1]};
        else if (!is_default) throw std::runtime_error("db.big: named grain collection lacks 16 curve floats: " + db.name(collection.key));
        const auto params = db.resolve_field(collection, kParams);
        if (!params || !params->value || !params->value->array || params->value->array->items.size() != 2)
            throw std::runtime_error("db.big: malformed grain player parameter array");
        for (std::size_t p = 0; p < 2; ++p) {
            const auto item = params->value->array->items[p];
            if (item.size() < 20) throw std::runtime_error("db.big: short grain player parameter item");
            surface.params[p] = {float_at(item, 0), float_at(item, 4), float_at(item, 8), float_at(item, 12), float_at(item, 16)};
        }
        const auto key = is_default ? std::string("default") : stem(surface.grain_file);
        if (!is_default && decode_pcm) {
            const auto wav = decoded_grains / (key + ".wav");
            if (!skate3::io::is_regular_file(wav)) {
                out.unresolved_members.push_back(key);
                continue;
            }
            surface.pcm = PcmMono::load_pcm16_wav(wav);
        }
        out.surfaces.emplace(key, std::move(surface));
    }
    if (out.surfaces.empty()) throw std::runtime_error("db.big: no named rolling grain collections");
    return out;
}

} // namespace skate3::viewer::audio
