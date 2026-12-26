// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== retail direct ==== The world's audio region packs, built by the game itself from the player's retail world stream (AGENTS.md:
// a cache the game builds from the retail files is fine), in the S3ARGN01 format viewer/src/audio_regions.hpp reads. They replace the
// converted private/game-audio/regions, regions-emitters and regions-reverb packs (tools/livingworld/extract_regions.py ->
// tools/prepare_audio_regions.py), so a playtest without them still has the ambience zones, the emitters' region one-shots and the
// reverb presets (research/AUDIO_CORE_PORT.md "Retail files only": they were silent / reverb01 everywhere there).
//
//   <cache>/ambience/<World>.s3argn   the WorldPainter layer `audio_ambience` (aud_wp_ambiences keys)
//   <cache>/emitters/<World>.s3argn   the layer `audio_emitters`
//   <cache>/reverb/<World>.s3argn     the layer `audio_reverb`
//   <cache>/places/<World>.s3argn     the layer `district_locations`: no sound, the named places (place_text)
//
// RECOVERED source format (as living_world_data.cpp reads the census layers): the Sim stream's RW4 arenas, each directory entry of type
// tWorldPainterLayerData 0x00EB000F = {u32 quadtree index, u32 key table index, u64 layer name hash}; QuadTree 0x00EB0010 = box (centre
// x at +0, z at +4, half x at +16, z at +20), node count at +32, node offset at +36, 10-byte nodes (4 children + a key index, u16 each);
// KeyTable 0x00EB0011 = key count at +4, offsets at +12, each key stored low word first. Tiles in the order the Sim stream gives its
// region assets, each asset once (as extract_regions.py walks the cells; the lookup takes the first tile holding the point, which
// decides the points on a shared tile edge). S3ARGN01 (little-endian): "S3ARGN01", u32 tiles, then per tile 4 floats, u32 nodes, u32 keys, the
// nodes (5 x u16) and the keys (u64).
// Built once per world and again when the world's archive changes (a key file beside the packs).
#include "skate3/assets/challenge_db.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::audio_region_data {

struct Files { std::filesystem::path ambience, emitters, reverb, places; }; // the packs' folders (<World>.s3argn in each); empty: none built

namespace detail {
namespace fs = std::filesystem;
struct Tile { std::array<float, 4> box{}; std::vector<std::array<std::uint16_t, 5>> nodes; std::vector<std::uint64_t> keys; };
struct Be {
    std::span<const std::uint8_t> d;
    void need(std::size_t at, std::size_t n) const { if (at > d.size() || n > d.size() - at) throw std::runtime_error("audio regions: read outside a record"); }
    std::uint16_t u16(std::size_t at) const { need(at, 2); return static_cast<std::uint16_t>(d[at] << 8 | d[at + 1]); }
    std::uint32_t u32(std::size_t at) const { need(at, 4); return std::uint32_t(d[at]) << 24 | std::uint32_t(d[at + 1]) << 16 | std::uint32_t(d[at + 2]) << 8 | d[at + 3]; }
    std::uint64_t u64(std::size_t at) const { return std::uint64_t(u32(at)) << 32 | u32(at + 4); }
    float f32(std::size_t at) const { return std::bit_cast<float>(u32(at)); }
};
inline std::string stamp(const fs::path& p) {
    std::error_code ec;
    std::ostringstream o;
    o << fs::absolute(p, ec).string() << ' ' << skate3::io::file_size(p, ec) << ' ' << skate3::io::last_write_time(p, ec).time_since_epoch().count();
    return o.str();
}
inline std::string read_text(const fs::path& p) { skate3::io::ifstream in(p, std::ios::binary); std::ostringstream o; o << in.rdbuf(); return o.str(); }
inline void write_file(const fs::path& path, const std::string& bytes) {
    std::error_code ec;
    skate3::io::create_directories(path.parent_path(), ec);
    const auto tmp = fs::path(path.string() + ".tmp");
    { skate3::io::ofstream out(tmp, std::ios::binary); out.write(bytes.data(), static_cast<std::streamsize>(bytes.size())); if (!out) throw std::runtime_error("cannot write " + tmp.string()); }
    skate3::io::remove(path, ec);
    skate3::io::rename(tmp, path, ec);
    if (ec) throw std::runtime_error("cannot write " + path.string() + ": " + ec.message());
}
template <class T> void put(std::string& s, T v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); } // little-endian (x64)
inline std::string pack(const std::vector<Tile>& tiles) {
    std::string s = "S3ARGN01";
    put(s, static_cast<std::uint32_t>(tiles.size()));
    for (const auto& t : tiles) {
        for (const float v : t.box) put(s, v);
        put(s, static_cast<std::uint32_t>(t.nodes.size()));
        put(s, static_cast<std::uint32_t>(t.keys.size()));
        for (const auto& n : t.nodes) for (const auto v : n) put(s, v);
        for (const auto k : t.keys) put(s, k);
    }
    return s;
}
} // namespace detail

// `world`: University, DownTown or Industrial (content/worldDIST_<world>.big under `data_dir`). Never throws: a failure is logged and
// leaves the paths empty. A layer the world does not have gets no pack (its folder is still returned when another layer was built).
inline Files ensure(const std::filesystem::path& data_dir, const std::string& world, const std::filesystem::path& cache_dir, std::ostream& log) {
    namespace fs = std::filesystem;
    using namespace detail;
    Files files;
    try {
        std::error_code ec;
        const auto big = data_dir / "content" / ("worldDIST_" + world + ".big");
        if (!skate3::io::exists(big, ec)) { log << "AUDIO_REGIONS " << world << ": no content/worldDIST_" << world << ".big\n"; return files; }
        const std::string key = "audio-regions 3\n" + stamp(big) + '\n'; // 2: the stream's order (1 sorted by asset id); 3: the places
        const auto key_path = cache_dir / (world + ".arkey");
        const std::array<std::pair<const char*, fs::path Files::*>, 4> layers{{{"ambience", &Files::ambience}, {"emitters", &Files::emitters}, {"reverb", &Files::reverb}, {"places", &Files::places}}};
        if (read_text(key_path) == key) {
            for (const auto& [dir, member] : layers) if (skate3::io::exists(cache_dir / dir / (world + ".s3argn"), ec)) files.*member = cache_dir / dir;
            return files;
        }
        const auto began = std::chrono::steady_clock::now();
        assets::WorldArchive archive(data_dir, world);
        const std::array<std::uint64_t, 4> names{assets::attrib_hash64("audio_ambience"), assets::attrib_hash64("audio_emitters"), assets::attrib_hash64("audio_reverb"), assets::attrib_hash64("district_locations")};
        std::array<std::vector<std::pair<std::uint64_t, Tile>>, 4> found;
        std::set<std::uint64_t> seen; // each region asset once, in the order the stream gives them (extract_regions.py's `seen`)
        archive.for_each_asset("Sim", 0, [&](const assets::StreamAsset& asset) {
            const auto& a = asset.data;
            if (a.size() < 0x40 || a[0] != 0x89 || a[1] != 'R' || a[2] != 'W' || a[3] != '4') return;
            if (!seen.insert(asset.asset_id).second) return;
            try {
                const Be b{a};
                const auto count = b.u32(0x20), directory = b.u32(0x30);
                std::vector<std::array<std::uint32_t, 3>> dir(count); // offset, size, type
                for (std::uint32_t i = 0; i < count; ++i) dir[i] = {b.u32(directory + 24 * i), b.u32(directory + 24 * i + 8), b.u32(directory + 24 * i + 20)};
                for (const auto& [offset, size, type] : dir) {
                    if (type != 0x00EB000Fu) continue; // tWorldPainterLayerData
                    const auto layer = b.u64(offset + 8);
                    const auto which = std::find(names.begin(), names.end(), layer);
                    if (which == names.end()) continue;
                    const auto tree_index = b.u32(offset), table_index = b.u32(offset + 4);
                    if (tree_index >= count || table_index >= count) continue;
                    const std::size_t tree = dir[tree_index][0], table = dir[table_index][0];
                    Tile t;
                    t.box = {b.f32(tree), b.f32(tree + 4), b.f32(tree + 16), b.f32(tree + 20)};
                    const auto nodes = b.u32(tree + 32), nodes_at = b.u32(tree + 36);
                    for (std::uint32_t i = 0; i < nodes; ++i) {
                        std::array<std::uint16_t, 5> n{};
                        for (unsigned k = 0; k < 5; ++k) n[k] = b.u16(tree + nodes_at + 10 * i + 2 * k);
                        t.nodes.push_back(n);
                    }
                    const auto keys = b.u32(table + 4), keys_at = b.u32(table + 12);
                    for (std::uint32_t i = 0; i < keys; ++i) {
                        const auto at = b.u32(table + keys_at + 8 * i);
                        t.keys.push_back(std::uint64_t(b.u32(table + at + 4)) << 32 | b.u32(table + at)); // stored low word first
                    }
                    found[static_cast<std::size_t>(which - names.begin())].push_back({asset.asset_id, std::move(t)});
                }
            } catch (const std::exception& e) {
                log << "AUDIO_REGIONS " << world << " arena: " << e.what() << '\n';
            }
        }, false);
        std::string built;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            auto& list = found[i];
            if (list.empty()) continue;
            std::vector<Tile> tiles;
            for (auto& [id, t] : list) tiles.push_back(std::move(t));
            write_file(cache_dir / layers[i].first / (world + ".s3argn"), pack(tiles));
            files.*layers[i].second = cache_dir / layers[i].first;
            built += " " + std::string(layers[i].first) + " " + std::to_string(tiles.size()) + " tiles";
        }
        write_file(key_path, key);
        log << "AUDIO_REGIONS " << world << " built from " << big.filename().string() << ":" << (built.empty() ? std::string(" no audio layers") : built) << " ("
            << std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() << " s) -> " << cache_dir.string() << '\n';
    } catch (const std::exception& e) {
        log << "AUDIO_REGIONS " << world << " not built: " << e.what() << '\n';
        files = {};
    }
    return files;
}

// The text id of a painted place, "" without one (UpdateDistrictZoneName 825DE7F0).
inline std::string place_text(const assets::ChallengeDb& db, std::uint64_t place) {
    const auto* text = db.field(db.find("data/db/skatercollections", assets::attrib_hash64("worldpainter_fe_location_triggers"), place), 0x29302E3C6B9C3A87ull);
    return text ? text->text() : std::string();
}

} // namespace skate3::viewer::audio_region_data
