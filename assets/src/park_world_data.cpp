// SPDX-License-Identifier: GPL-3.0-only
// ==== skate.Park editor ==== park volumes and screenshot viewports read from the game data at run time (park_world_data.hpp).
#include "skate3/assets/park_world_data.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/rx2_world.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace skate3::assets {
namespace {

// ---------------------------------------------------------------- byte helpers (big-endian, bounds checked)

std::uint32_t be32(std::span<const std::uint8_t> b, std::uint64_t at, const char* what) {
    if (at + 4 > b.size()) throw std::runtime_error(std::string(what) + ": read past the arena");
    const auto i = static_cast<std::size_t>(at);
    return std::uint32_t(b[i]) << 24 | std::uint32_t(b[i + 1]) << 16 | std::uint32_t(b[i + 2]) << 8 | std::uint32_t(b[i + 3]);
}
std::uint64_t be64(std::span<const std::uint8_t> b, std::uint64_t at, const char* what) {
    return std::uint64_t(be32(b, at, what)) << 32 | be32(b, at + 4, what);
}
float bef(std::span<const std::uint8_t> b, std::uint64_t at, const char* what) {
    const float v = std::bit_cast<float>(be32(b, at, what));
    if (!std::isfinite(v)) throw std::runtime_error(std::string(what) + ": non-finite value");
    return v;
}
std::array<float, 3> vec3(std::span<const std::uint8_t> b, std::uint64_t at, const char* what) {
    return {bef(b, at, what), bef(b, at + 4, what), bef(b, at + 8, what)};
}
std::string cstring(std::span<const std::uint8_t> b, std::uint64_t at, std::uint64_t limit, const char* what) {
    if (at >= limit || limit > b.size()) throw std::runtime_error(std::string(what) + ": name outside its record");
    std::string out;
    for (auto i = static_cast<std::size_t>(at); i < limit; ++i) {
        if (b[i] == 0) return out;
        out.push_back(static_cast<char>(b[i]));
    }
    throw std::runtime_error(std::string(what) + ": unterminated name");
}
std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::string hex64(std::uint64_t v) {
    char t[20];
    std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(v));
    return t;
}

// ---------------------------------------------------------------- RX2 arena dictionary

inline constexpr std::uint32_t kVolumeSet = 0x00EB0019;   // trigger volume set
inline constexpr std::uint32_t kVolumeLink = 0x00EB000A;  // item -> {box volume index, ..., mesh volume index}
inline constexpr std::uint32_t kRwVolume = 0x00080001;    // RW collision volume
inline constexpr std::uint32_t kLocationTable = 0x00EB0009;
inline constexpr std::uint32_t kVolumeSetMagic = 0x46DB86E5;
inline constexpr std::uint32_t kVolumeItemSize = 240;
inline constexpr std::uint32_t kRwVolumeBox = 4;
inline constexpr std::uint32_t kLocationRecordSize = 128;

bool is_rx2(std::span<const std::uint8_t> a) {
    static constexpr std::uint8_t magic[7] = {0x89, 'R', 'W', '4', 'x', 'b', '2'};
    return a.size() >= 0x60 && std::equal(std::begin(magic), std::end(magic), a.begin());
}

struct DictEntry {
    std::uint32_t ptr = 0, size = 0, type = 0;
};
std::vector<DictEntry> dictionary(std::span<const std::uint8_t> a, const char* what) {
    if (!is_rx2(a)) throw std::runtime_error(std::string(what) + ": not an Xbox RW4 arena");
    const std::uint32_t count = be32(a, 0x20, what), table = be32(a, 0x30, what);
    if (std::uint64_t(table) + 24ull * count > a.size()) throw std::runtime_error(std::string(what) + ": truncated dictionary");
    std::vector<DictEntry> out(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint64_t at = table + 24ull * i;
        out[i] = {be32(a, at, what), be32(a, at + 8, what), be32(a, at + 20, what)};
        if (std::uint64_t(out[i].ptr) + out[i].size > a.size()) throw std::runtime_error(std::string(what) + ": object past the arena");
    }
    return out;
}

ParkRows rows_from(const std::array<float, 16>& m) {
    return {{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}, {m[12], m[13], m[14]}}};
}

// ---------------------------------------------------------------- search plan over the archives

// One opened archive's index and its directories (lower case, '/' separated), shared by the readers of one load.
struct OpenedArchive {
    std::filesystem::path path;
    std::unique_ptr<BigArchive> big;
    std::unordered_set<std::string> dirs;
};
class ArchiveSet {
public:
    OpenedArchive* get(const std::filesystem::path& path, ParkWorldReport* report) {
        const auto key = path.lexically_normal().generic_string();
        if (auto it = cache_.find(key); it != cache_.end()) return it->second.get();
        auto opened = std::make_unique<OpenedArchive>();
        opened->path = path;
        std::error_code ec;
        if (skate3::io::is_regular_file(path, ec)) {
            try {
                opened->big = std::make_unique<BigArchive>(path);
                for (const auto& e : opened->big->entries()) {
                    const auto slash = e.path.find_last_of('/');
                    if (slash != std::string::npos) opened->dirs.insert(lower(std::string_view(e.path).substr(0, slash)));
                }
            } catch (const std::exception& e) {
                if (report) report->warnings.push_back(path.filename().string() + ": " + e.what());
                opened->big.reset();
            }
        }
        return cache_.emplace(key, std::move(opened)).first->second.get();
    }

private:
    std::map<std::string, std::unique_ptr<OpenedArchive>> cache_;
};

struct SearchDir {
    std::filesystem::path archive;
    std::string directory; // full archive directory, e.g. data/content/missions/Strt_skpk_Park_Volumes
};

// The group folder first (missions.big, then the DLC packs), then the world stream (the base world<Stream>.big, then the packs).
std::vector<SearchDir> search_plan(const ParkWorldFields& f, const ParkWorldArchives& archives) {
    std::vector<SearchDir> out;
    if (!f.volume_group.empty()) {
        const std::string dir = "data/content/missions/" + f.volume_group;
        out.push_back({archives.content_dir / "missions.big", dir});
        for (const auto& p : archives.dlc_bigs) out.push_back({p, dir});
    }
    if (!f.world_stream.empty()) {
        const std::string dir = "data/content/world/stream/" + f.world_stream;
        out.push_back({archives.content_dir / ("world" + f.world_stream + ".big"), dir});
        for (const auto& p : archives.dlc_bigs) out.push_back({p, dir});
    }
    return out;
}

std::string source_name(const SearchDir& d) { return d.archive.filename().string() + ":" + d.directory; }

// Visits every decoded RX2 arena of the directory's Sim stream. Returns false when the archive has no such directory.
bool visit_sim_arenas(ArchiveSet& set, const SearchDir& d, ParkWorldReport* report,
                      const std::function<void(std::span<const std::uint8_t>)>& visit) {
    OpenedArchive* a = set.get(d.archive, report);
    if (!a->big || !a->dirs.contains(lower(d.directory))) return false;
    if (report) report->searched.push_back(source_name(d));
    try {
        WorldArchive world(WorldStreamLocation{d.archive, d.directory});
        world.for_each_asset("Sim", 0, [&](const StreamAsset& asset) {
            if (!is_rx2(asset.data)) return;
            try {
                visit(asset.data);
            } catch (const std::exception& e) {
                if (report) report->warnings.push_back(source_name(d) + " arena " + hex64(asset.asset_id) + ": " + e.what());
            }
        }, false); // the load stats are not used: no conflict hashing (performance)
    } catch (const std::exception& e) {
        if (report) report->warnings.push_back(source_name(d) + ": " + e.what());
    }
    return true;
}

// The directory's <name>_Sim.loc location table (DLC packages ship it beside the streams), "" when absent.
std::string read_location_xml(ArchiveSet& set, const SearchDir& d, ParkWorldReport* report) {
    OpenedArchive* a = set.get(d.archive, report);
    if (!a->big || !a->dirs.contains(lower(d.directory))) return {};
    const auto name = d.directory.substr(d.directory.find_last_of('/') + 1);
    const BigEntry* e = a->big->find(d.directory + "/" + name + "_Sim.loc");
    if (!e) return {};
    try {
        const auto bytes = a->big->read(*e);
        return std::string(bytes.begin(), bytes.end());
    } catch (const std::exception& ex) {
        if (report) report->warnings.push_back(source_name(d) + " .loc: " + ex.what());
        return {};
    }
}

// A scalar EA::Reflection::Text field through the inheritance chain ("" when absent or of another type).
std::string field_text(const AttribDatabase& db, const AttribCollection& c, std::uint64_t key) {
    const auto f = db.resolve_field(c, key);
    if (!f || !f->value || f->value->array || !f->value->is_text()) return {};
    return f->value->text();
}

} // namespace

// ---------------------------------------------------------------- hashing

std::uint32_t get_hash_value32(std::string_view text) {
    std::uint32_t h = 0;
    for (const char ch : text) {
        h = (h << 4) + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<signed char>(ch))); // extsb
        const std::uint32_t g = h & 0xF0000000u;
        if (g) h ^= g ^ (g >> 23);
    }
    return h;
}

// ---------------------------------------------------------------- world fields

std::optional<ParkWorldFields> read_park_world_fields(const AttribDatabase& db, std::string_view world) {
    const AttribCollection* c = db.find_collection("world", world);
    if (!c) c = db.find_collection("world", lower(world));
    if (!c) return std::nullopt;
    ParkWorldFields out;
    out.world = std::string(world);
    if (const auto f = db.resolve_field(*c, kWorldParkVolumes); f && f->value && f->value->array) {
        for (const auto& item : f->value->array->items) {
            if (item.size() < 16) throw std::runtime_error("park volumes: world attribute entry shorter than 16 bytes");
            out.volume_handles.push_back(be64(item, 0, "park volumes"));
            out.volume_ids.push_back(be64(item, 8, "park volumes"));
        }
    }
    if (const auto f = db.resolve_field(*c, kWorldParkViewports); f && f->value && f->value->array)
        out.viewport_names = f->value->text_array();
    out.volume_group = field_text(db, *c, kWorldParkVolumeGroup);
    out.world_stream = field_text(db, *c, attrib_hash64("WorldStream"));
    if (const auto f = db.resolve_field(*c, kWorldCameraCeiling); f && f->value && f->value->raw.size() >= 4) {
        out.camera_ceiling = f->value->as_float();
        out.camera_ceiling_set = true;
    }
    return out;
}

// ---------------------------------------------------------------- arena decoders

std::vector<ArenaTriggerVolume> parse_arena_trigger_volumes(std::span<const std::uint8_t> a) {
    static constexpr const char* what = "park volumes";
    const auto dict = dictionary(a, what);
    std::vector<ArenaTriggerVolume> out;
    for (const auto& set : dict) {
        if (set.type != kVolumeSet) continue;
        if (set.size < 20) throw std::runtime_error("park volumes: truncated volume set");
        const std::uint64_t base = set.ptr;
        const std::uint32_t magic = be32(a, base, what), count = be32(a, base + 4, what), count2 = be32(a, base + 8, what);
        const std::uint32_t items = be32(a, base + 12, what);
        if (magic != kVolumeSetMagic || count != count2 || std::uint64_t(items) + std::uint64_t(count) * kVolumeItemSize > set.size)
            throw std::runtime_error("park volumes: invalid volume set header");
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint64_t at = base + items + std::uint64_t(i) * kVolumeItemSize;
            ArenaTriggerVolume v;
            std::array<float, 16> m{};
            for (std::size_t k = 0; k < 16; ++k) m[k] = bef(a, at + 4 * k, what);
            v.item_rows = rows_from(m);
            v.aabb_min = vec3(a, at + 64, what);
            v.aabb_max = vec3(a, at + 80, what);
            v.link_guid = be64(a, at + 176, what);
            v.instance_id = be64(a, at + 184, what);
            v.group_word = be32(a, at + 216, what);
            const std::uint32_t link = be32(a, at + 220, what), name_offset = be32(a, at + 224, what);
            v.name = cstring(a, base + name_offset, base + set.size, what);
            // item -> 0x00EB000A link record -> its first word names the box volume (0x00080001, type 4).
            if (link >= dict.size() || dict[link].type != kVolumeLink) throw std::runtime_error("park volumes: " + v.name + ": link is not a volume link record");
            const std::uint32_t box = be32(a, dict[link].ptr, what);
            if (box >= dict.size() || dict[box].type != kRwVolume || dict[box].size < 96)
                throw std::runtime_error("park volumes: " + v.name + ": link does not name a collision volume");
            const std::uint64_t b = dict[box].ptr;
            if (be32(a, b + 64, what) != kRwVolumeBox) throw std::runtime_error("park volumes: " + v.name + ": shape is not a box");
            const std::array<std::array<float, 3>, 3> box_rows{vec3(a, b, what), vec3(a, b + 16, what), vec3(a, b + 32, what)};
            const auto centre = vec3(a, b + 48, what);
            v.half_extent = vec3(a, b + 68, what);
            v.fatness = bef(a, b + 80, what);
            if (std::min({v.half_extent[0], v.half_extent[1], v.half_extent[2], v.fatness}) < 0.f)
                throw std::runtime_error("park volumes: " + v.name + ": negative box extents");
            // Row vectors: world = local * M_box * M_item (map_volumes.py; the parks' items are identity).
            for (std::size_t r = 0; r < 3; ++r)
                for (std::size_t col = 0; col < 3; ++col)
                    v.rows[r][col] = box_rows[r][0] * v.item_rows[0][col] + box_rows[r][1] * v.item_rows[1][col] + box_rows[r][2] * v.item_rows[2][col];
            for (std::size_t col = 0; col < 3; ++col)
                v.rows[3][col] = centre[0] * v.item_rows[0][col] + centre[1] * v.item_rows[1][col] + centre[2] * v.item_rows[2][col] + v.item_rows[3][col];
            out.push_back(std::move(v));
        }
    }
    return out;
}

std::vector<ParkLocation> parse_arena_locations(std::span<const std::uint8_t> a) {
    static constexpr const char* what = "park locations";
    const auto dict = dictionary(a, what);
    std::vector<ParkLocation> out;
    for (const auto& t : dict) {
        if (t.type != kLocationTable) continue;
        const std::uint64_t base = t.ptr;
        const std::uint32_t n = be32(a, base, what), start = be32(a, base + 12, what), end = be32(a, base + 16, what);
        if (start != 32 || std::uint64_t(end) != std::uint64_t(start) + std::uint64_t(n) * kLocationRecordSize || end > t.size)
            throw std::runtime_error("park locations: invalid 0x00EB0009 table");
        for (std::uint32_t j = 0; j < n; ++j) {
            const std::uint64_t at = base + start + std::uint64_t(j) * kLocationRecordSize;
            std::array<float, 16> m{};
            for (std::size_t k = 0; k < 16; ++k) m[k] = bef(a, at + 4 * k, what);
            const std::uint32_t name = be32(a, at + 0x68, what);
            if (name < end || name >= t.size) throw std::runtime_error("park locations: name pointer outside the string pool");
            ParkLocation l;
            l.name = cstring(a, base + name, base + t.size, what);
            l.key = get_hash_value32(l.name);
            l.rows = rows_from(m);
            // the spawn slots: +0x60 count, +0x64 offset from the table (as the name's), 112-byte entries whose first 64 bytes are the
            // slot's matrix (GetSpawnLocation 0x82910EB0 reads slot i at pointer + 112 i)
            const std::uint32_t slots = be32(a, at + 0x60, what), slot_offset = be32(a, at + 0x64, what);
            if (slots > 0 && slots < 64 && slot_offset >= end && std::uint64_t(slot_offset) + std::uint64_t(slots) * 112u <= t.size)
                for (std::uint32_t k = 0; k < slots; ++k) {
                    std::array<float, 16> sm{};
                    for (std::size_t q = 0; q < 16; ++q) sm[q] = bef(a, base + slot_offset + 112u * k + 4 * q, what);
                    l.spawn_slots.push_back(rows_from(sm));
                }
            out.push_back(std::move(l));
        }
    }
    return out;
}

ParkRows spawn_location(const ParkLocation& location, int index) {
    if (!location.spawn_slots.empty() && index >= 0 && static_cast<std::size_t>(index) < location.spawn_slots.size())
        return location.spawn_slots[static_cast<std::size_t>(index)];
    ParkRows out = location.spawn_slots.empty() ? location.rows : location.spawn_slots.front();
    out[3][2] += -5.f * static_cast<float>(index);
    return out;
}

std::vector<ParkLocation> parse_location_table_xml(std::string_view xml) {
    std::vector<ParkLocation> out;
    const auto inner = [](std::string_view s, std::string_view tag) -> std::optional<std::string_view> {
        const std::string open = "<" + std::string(tag) + ">", close = "</" + std::string(tag) + ">";
        const auto b = s.find(open);
        if (b == std::string_view::npos) return std::nullopt;
        const auto e = s.find(close, b + open.size());
        if (e == std::string_view::npos) return std::nullopt;
        return s.substr(b + open.size(), e - b - open.size());
    };
    const auto trim = [](std::string_view s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
        return s;
    };
    std::size_t at = 0;
    for (;;) {
        const auto b = xml.find("<Location>", at);
        if (b == std::string_view::npos) break;
        const auto e = xml.find("</Location>", b);
        if (e == std::string_view::npos) break;
        const std::string_view body = xml.substr(b, e - b);
        at = e + 11;
        const auto name = inner(body, "Name");
        const auto transform = inner(body, "Transform");
        if (!name || !transform || trim(*name).empty()) continue;
        std::array<float, 16> m{};
        std::size_t count = 0;
        const char* p = transform->data();
        const char* const stop = p + transform->size();
        while (p < stop && count < 16) {
            while (p < stop && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',')) ++p;
            if (p >= stop) break;
            float v = 0.f;
            const auto r = std::from_chars(p, stop, v);
            if (r.ec != std::errc{}) break;
            m[count++] = v;
            p = r.ptr;
        }
        if (count < 16) continue;
        ParkLocation l;
        l.name = std::string(trim(*name));
        l.key = get_hash_value32(l.name);
        l.rows = rows_from(m);
        out.push_back(std::move(l));
    }
    return out;
}

// ---------------------------------------------------------------- loaders

std::vector<ParkVolume> load_park_volumes(const AttribDatabase& db, std::string_view world, const ParkWorldArchives& archives,
                                          ParkWorldReport* report) {
    const auto fields = read_park_world_fields(db, world);
    if (!fields) {
        if (report) report->missing.push_back("world " + std::string(world));
        return {};
    }
    return load_park_volumes(*fields, archives, report);
}

std::vector<ParkVolume> load_park_volumes(const ParkWorldFields& f, const ParkWorldArchives& archives, ParkWorldReport* report) {
    const auto* fields = &f;
    std::unordered_map<std::uint64_t, ParkVolume> found;
    std::unordered_set<std::uint64_t> wanted(fields->volume_ids.begin(), fields->volume_ids.end());
    ArchiveSet set;
    for (const auto& dir : search_plan(*fields, archives)) {
        if (found.size() >= wanted.size()) break;
        visit_sim_arenas(set, dir, report, [&](std::span<const std::uint8_t> arena) {
            for (auto& v : parse_arena_trigger_volumes(arena)) {
                if (!wanted.contains(v.instance_id) || found.contains(v.instance_id)) continue;
                ParkVolume p;
                p.rows = v.rows;
                p.half_extent = v.half_extent;
                p.id = v.instance_id;
                p.name = std::move(v.name);
                p.source = source_name(dir);
                found.emplace(p.id, std::move(p));
            }
        });
    }
    std::vector<ParkVolume> out;
    for (std::size_t i = 0; i < fields->volume_ids.size(); ++i) {
        const auto it = found.find(fields->volume_ids[i]);
        if (it == found.end()) {
            if (report) report->missing.push_back(hex64(fields->volume_ids[i]));
            continue;
        }
        ParkVolume v = it->second;
        v.handle = fields->volume_handles[i];
        out.push_back(std::move(v));
    }
    return out;
}

std::vector<WorldDmo> parse_arena_dmos(std::span<const std::uint8_t> a) {
    std::vector<WorldDmo> out;
    for (const auto& d : dictionary(a, "DMO data")) {
        if (d.type != kDmoData) continue;
        const auto rec = a.subspan(d.ptr, d.size);
        if (rec.size() < 0x20) throw std::runtime_error("DMO data: record shorter than its header");
        const std::uint32_t count = be32(rec, 4, "DMO data"), entries = be32(rec, 12, "DMO data");
        if (std::uint64_t(entries) + 128ull * count > rec.size()) throw std::runtime_error("DMO data: entries past the record");
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint64_t at = entries + 128ull * i;
            WorldDmo m;
            for (std::size_t r = 0; r < 4; ++r) m.rows[r] = vec3(rec, at + 16 * r, "DMO data");
            m.aabb_min = vec3(rec, at + 0x40, "DMO data");
            m.aabb_max = vec3(rec, at + 0x50, "DMO data");
            m.id_a = be64(rec, at + 0x60, "DMO data");
            m.guid = be64(rec, at + 0x68, "DMO data");
            m.model = be64(rec, at + 0x70, "DMO data");
            const std::uint32_t name = be32(rec, at + 0x7C, "DMO data");
            if (name < rec.size()) m.name = cstring(rec, name, rec.size(), "DMO data");
            out.push_back(std::move(m));
        }
    }
    return out;
}

std::vector<WorldDmo> load_world_dmos(const ParkWorldFields& f, const ParkWorldArchives& archives, ParkWorldReport* report) {
    std::vector<WorldDmo> out;
    if (f.world_stream.empty()) return out;
    ParkWorldFields stream_only; // the world stream's directories only (search_plan without the mission volume group)
    stream_only.world_stream = f.world_stream;
    ArchiveSet set;
    for (const auto& dir : search_plan(stream_only, archives)) {
        const bool found = visit_sim_arenas(set, dir, report, [&](std::span<const std::uint8_t> arena) {
            for (auto& m : parse_arena_dmos(arena)) out.push_back(std::move(m));
        });
        if (found) break; // the first archive that holds the stream (TU3 mounts one copy)
    }
    return out;
}

std::vector<ParkLocation> load_park_viewports(const AttribDatabase& db, std::string_view world, const ParkWorldArchives& archives,
                                              ParkWorldReport* report) {
    const auto fields = read_park_world_fields(db, world);
    if (!fields) {
        if (report) report->missing.push_back("world " + std::string(world));
        return {};
    }
    return load_park_viewports(*fields, archives, report);
}

std::vector<ParkLocation> load_park_viewports(const ParkWorldFields& f, const ParkWorldArchives& archives, ParkWorldReport* report) {
    const auto* fields = &f;
    std::unordered_set<std::uint32_t> wanted;
    for (const auto& n : fields->viewport_names) wanted.insert(get_hash_value32(n));
    std::unordered_map<std::uint32_t, ParkLocation> found;
    const auto take = [&](std::vector<ParkLocation> list, const std::string& source) {
        for (auto& l : list) {
            if (!wanted.contains(l.key) || found.contains(l.key)) continue;
            l.source = source;
            found.emplace(l.key, std::move(l));
        }
    };
    ArchiveSet set;
    for (const auto& dir : search_plan(*fields, archives)) {
        if (found.size() >= wanted.size()) break;
        visit_sim_arenas(set, dir, report, [&](std::span<const std::uint8_t> arena) { take(parse_arena_locations(arena), source_name(dir)); });
        if (found.size() >= wanted.size()) break;
        if (const auto xml = read_location_xml(set, dir, report); !xml.empty()) take(parse_location_table_xml(xml), source_name(dir) + " .loc");
    }
    std::vector<ParkLocation> out;
    for (const auto& n : fields->viewport_names) {
        const auto it = found.find(get_hash_value32(n));
        if (it == found.end()) {
            if (report) report->missing.push_back(n);
            continue;
        }
        out.push_back(it->second);
    }
    return out;
}

// ---------------------------------------------------------------- screenshot camera (0x82516598)

std::optional<ParkRows> choose_screenshot_camera(std::span<const ParkLocation> locations, const ScreenshotSphereCast& cast) {
    if (locations.empty() || !cast) return std::nullopt;
    // Submit: one cast per location from the position (row 3) to position + 20 * z row (row 2), radius 1.5 (0x825166D8..0x8251679C).
    std::vector<std::optional<float>> results;
    results.reserve(locations.size());
    for (const auto& l : locations) {
        const auto& p = l.rows[3];
        const auto& z = l.rows[2];
        const std::array<float, 3> to{p[0] + z[0] * kScreenshotCastLength, p[1] + z[1] * kScreenshotCastLength,
                                      p[2] + z[2] * kScreenshotCastLength};
        results.push_back(cast(p, to, kScreenshotCastRadius));
    }
    // Walk (0x825167D4..0x8251687C): no hit -> chosen at once; else keep the strictly largest fraction (best starts at -1.0).
    float best = -1.0f;
    std::optional<ParkRows> chosen;
    for (std::size_t k = 0; k < locations.size(); ++k) {
        if (!results[k]) return locations[k].rows;
        if (*results[k] > best) {
            best = *results[k];
            chosen = locations[k].rows;
        }
    }
    return chosen;
}


MissionSpatialIndex load_mission_spatial_index(const std::filesystem::path& content_dir, const std::vector<std::filesystem::path>& dlc_bigs) {
    MissionSpatialIndex out;
    std::vector<std::filesystem::path> archives{content_dir / "missions.big"};
    archives.insert(archives.end(), dlc_bigs.begin(), dlc_bigs.end());
    std::vector<WorldStreamLocation> dlc_worlds;
    for (const auto& archive : archives) {
        std::vector<std::string> groups;
        try {
            const BigArchive big(archive);
            std::unordered_set<std::string> seen;
            for (const auto& e : big.entries()) {
                const auto l = lower(e.path);
                constexpr std::string_view prefix = "data/content/missions/", world = "data/content/world/stream/";
                if (l.starts_with(world)) { // a DLC world: read after every group below
                    if (const auto slash = l.find('/', world.size()); slash != std::string::npos && seen.insert(l.substr(0, slash)).second)
                        dlc_worlds.push_back({archive, e.path.substr(0, slash)});
                    continue;
                }
                if (!l.starts_with(prefix)) continue;
                const auto slash = l.find('/', prefix.size());
                if (slash == std::string::npos) continue;
                const auto dir = e.path.substr(0, slash);
                if (seen.insert(lower(dir)).second) groups.push_back(dir);
            }
        } catch (const std::exception& x) {
            out.warnings.push_back(archive.string() + ": " + x.what());
            continue;
        }
        for (const auto& dir : groups) {
            const auto group = dir.substr(dir.find_last_of('/') + 1);
            try {
                WorldArchive world(WorldStreamLocation{archive, dir});
                ++out.groups;
                world.for_each_asset("Sim", 0, [&](const StreamAsset& asset) {
                    if (!is_rx2(asset.data)) return;
                    try {
                        for (auto& l : parse_arena_locations(asset.data)) out.locations.try_emplace(l.name, std::move(l));
                    } catch (const std::exception&) {}
                    try {
                        for (auto& v : parse_arena_trigger_volumes(asset.data)) {
                            out.volume_group.try_emplace(v.instance_id, group);
                            out.volumes.try_emplace(v.instance_id, std::move(v));
                        }
                    } catch (const std::exception&) {}
                }, false); // the load stats are not used: no conflict hashing (performance)
            } catch (const std::exception& x) {
                out.warnings.push_back(archive.filename().string() + ":" + dir + ": " + x.what());
            }
        }
    }
    // A DLC world's own Sim stream holds locators no mission group has (Hawaii Five-Up, 1up_dwmc_01: its
    // _1up_dwmc_01_startlocator_round_N / waitlocator_round_N are only in DLC_DW_MegaCompund's cSim cells; TU3 has them once
    // the world streams in). After the groups, so a group's copy of a name wins.
    for (const auto& w : dlc_worlds) {
        try {
            WorldArchive world(w);
            world.for_each_asset("Sim", 0, [&](const StreamAsset& asset) {
                if (!is_rx2(asset.data)) return;
                try {
                    for (auto& l : parse_arena_locations(asset.data)) out.locations.try_emplace(l.name, std::move(l));
                } catch (const std::exception&) {}
            }, false);
        } catch (const std::exception& x) {
            out.warnings.push_back(w.archive.filename().string() + ":" + w.directory + ": " + x.what());
        }
    }
    return out;
}

std::vector<ParkLocation> load_group_locations(const std::filesystem::path& content_dir, std::string_view group) {
    std::vector<ParkLocation> out;
    try {
        WorldArchive world(WorldStreamLocation{content_dir / "missions.big", "data/content/missions/" + std::string(group)});
        world.for_each_asset("Sim", 0, [&](const StreamAsset& asset) {
            if (!is_rx2(asset.data)) return;
            try { for (auto& l : parse_arena_locations(asset.data)) out.push_back(std::move(l)); } catch (const std::exception&) {}
        }, false); // the load stats are not used: no conflict hashing (performance)
    } catch (const std::exception&) {}
    return out;
}
} // namespace skate3::assets
