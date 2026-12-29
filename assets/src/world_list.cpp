// SPDX-License-Identifier: GPL-3.0-only
// See world_list.hpp (tools/mission_data/prepare_district.py's worlds.tsv rules).
#include "skate3/assets/world_list.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/apt_localization.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/park_world_data.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace skate3::assets {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string utf8(const std::u16string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        std::uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size()) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}

std::uint64_t key8(const AttribValue& v) {
    std::uint64_t k = 0;
    for (std::size_t i = 0; i < 8 && i < v.raw.size(); ++i) k = k << 8 | v.raw[i];
    return k;
}

// One English string table (category + histogram) from the archive entries under */languages/english/.
std::shared_ptr<AptLocalization> strings_in(const BigArchive& big, bool global_only) {
    const BigEntry *category = nullptr, *histogram = nullptr;
    for (const auto& e : big.entries()) {
        std::string p = lower(e.path);
        std::replace(p.begin(), p.end(), '\\', '/');
        if (p.find("/languages/english/") == std::string::npos || !p.ends_with(".bin")) continue;
        if (p.find("_histogram_") != std::string::npos) histogram = &e;
        else if (!global_only || p.find("_global_") != std::string::npos) category = &e;
    }
    if (!category || !histogram) return nullptr;
    return std::make_shared<AptLocalization>(AptLocalization::parse(big.read(*category), big.read(*histogram)));
}

} // namespace

std::vector<WorldRow> load_world_rows(const std::filesystem::path& data_dir, const std::vector<std::filesystem::path>& dlc_bigs) {
    constexpr std::uint64_t world_stream = 0x2A655E8A29C1F642ull, render_location = 0x7E23D10785C43717ull, start_locator = 0x3735C5C12E8E7AE1ull,
                            is_skate_park = 0x0C54AD24155E3220ull, parks_tab = 0x887AB7600B7FA9A0ull, world_title = 0x095E1D9778F0C6F4ull,
                            park_file = 0x79B248E8469DC5DAull, fe_world = 0x7565CD2A80E93A5Eull, fe_location = 0x61422BD0D7AC4BF6ull,
                            map_info = 0x20BBC594CD2FAEF8ull, map_info_offset = 0xB88A4034D63E905Eull;
    // the database: db.big, then each pack's vaults; a world key's package = the first pack that added it
    auto db = load_attrib_database(data_dir / "big" / "db.big");
    const std::uint64_t world_class = attrib_hash64("world"), fe_class = attrib_hash64("fe_locations");
    std::unordered_map<std::uint64_t, std::string> package_of;
    std::unordered_set<std::uint64_t> keys;
    for (const auto& c : db.collections()) if (c.class_key == world_class) keys.insert(c.key);
    for (const auto& pack : dlc_bigs) {
        try {
            const BigArchive big(pack);
            const std::size_t before = db.collections().size();
            for (const auto& e : big.entries()) { // the pack's own collection names (render_locations it adds: sanitarium, backlotpark ...)
                const std::string p = lower(e.path);
                if (!p.starts_with("data/db/") || !p.ends_with("summaryreport.txt")) continue;
                const auto text = big.read(e);
                db.names().add_summary_report({reinterpret_cast<const char*>(text.data()), text.size()});
            }
            for (const auto& e : big.entries()) {
                const std::string p = lower(e.path);
                if (!p.starts_with("data/db/") || !p.ends_with(".vlt") || p.find("skaterschema") != std::string::npos) continue;
                const auto* bin = big.find(e.path.substr(0, e.path.size() - 4) + ".bin");
                if (bin) db.add_collections(big.read(e), big.read(*bin));
            }
            for (std::size_t i = before; i < db.collections().size(); ++i) {
                const auto& c = db.collections()[i];
                if (c.class_key == world_class && keys.insert(c.key).second) package_of[c.key] = pack.parent_path().filename().string();
            }
        } catch (const std::exception&) {}
    }
    // the English strings: the base tables, then the packs' (the base wins, as the export's setdefault)
    std::vector<std::shared_ptr<AptLocalization>> tables;
    for (const char* name : {"fedata.big", "fedynamic.big", "miscboot.big"})
        try { if (auto t = strings_in(BigArchive(data_dir / "big" / name), true)) tables.push_back(std::move(t)); } catch (const std::exception&) {}
    for (const auto& pack : dlc_bigs)
        try { if (auto t = strings_in(BigArchive(pack), false)) tables.push_back(std::move(t)); } catch (const std::exception&) {}
    const auto localized = [&](const std::string& id) {
        for (const auto& t : tables)
            if (const auto s = t->find(id)) return utf8(*s);
        return id;
    };
    // the locators: (stream directory, name) -> the first record, archives in path order
    std::map<std::pair<std::string, std::string>, ParkRows> locators;
    const auto add_locators = [&](const std::string& path, std::span<const std::uint8_t> bytes) {
        std::string p = lower(path);
        std::replace(p.begin(), p.end(), '\\', '/');
        const auto slash = p.rfind('/');
        if (slash == std::string::npos || slash == 0) return;
        const auto dir = p.rfind('/', slash - 1);
        const std::string stream = p.substr(dir + 1, slash - dir - 1);
        try {
            const auto records = p.ends_with(".loc") ? parse_location_table_xml({reinterpret_cast<const char*>(bytes.data()), bytes.size()})
                                                     : parse_arena_locations(bytes);
            for (const auto& l : records) locators.try_emplace({stream, lower(l.name)}, l.rows);
        } catch (const std::exception&) {}
    };
    {
        std::vector<std::filesystem::path> files;
        std::error_code ec;
        for (auto it = skate3::io::recursive_directory_iterator(data_dir / "content" / "global_locators", ec);
             !ec && it != skate3::io::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file() && lower(it->path().extension().string()) == ".rx2") files.push_back(it->path());
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            skate3::io::ifstream in(f, std::ios::binary);
            const std::vector<std::uint8_t> bytes = skate3::io::read_rest(in);
            add_locators(f.generic_string(), bytes);
        }
        for (const char* kind : {".rx2", ".loc"}) // the packs' 0x00EB0009 records, then their .loc XML tables (the location manager's)
            for (const auto& pack : dlc_bigs)
                try {
                    const BigArchive big(pack);
                    for (const auto& e : big.entries()) {
                        const std::string p = lower(e.path);
                        if (!p.ends_with(kind)) continue;
                        if (p.find("global_locators") != std::string::npos || (std::string_view(kind) == ".loc" && p.find("/world/stream/") != std::string::npos))
                            add_locators(e.path, big.read(e));
                    }
                } catch (const std::exception&) {}
    }
    const auto matrix = [&](const std::string& stream, const std::string& name) -> std::optional<std::array<float, 16>> {
        const auto it = locators.find({lower(stream), lower(name)});
        if (it == locators.end()) return std::nullopt;
        std::array<float, 16> m{};
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 3; ++c) m[r * 4 + c] = it->second[r][c];
            m[r * 4 + 3] = r == 3 ? 1.f : 0.f;
        }
        return m;
    };
    const auto text_of = [&](const AttribCollection& c, std::uint64_t field) -> std::string {
        const auto f = db.resolve_field(c, field);
        return f && f->value && f->value->is_text() ? f->value->text() : std::string();
    };
    const auto flag = [&](const AttribCollection& c, std::uint64_t field) {
        const auto f = db.resolve_field(c, field);
        return f && f->value && std::any_of(f->value->raw.begin(), f->value->raw.end(), [](std::uint8_t b) { return b != 0; });
    };
    std::vector<WorldRow> rows;
    std::unordered_set<std::uint64_t> done;
    for (const auto& c : db.collections()) {
        if (c.class_key != world_class || !done.insert(c.key).second) continue;
        WorldRow w;
        w.world = db.name(c.key);
        if (const auto p = package_of.find(c.key); p != package_of.end()) w.package = p->second;
        w.stream = text_of(c, world_stream);
        if (const auto r = db.resolve_field(c, render_location); r && r->value && r->value->raw.size() >= 8) w.render_location = db.name(key8(*r->value));
        w.start_locator = text_of(c, start_locator);
        w.skate_park = flag(c, is_skate_park);
        w.parks_tab = flag(c, parks_tab);
        const std::string title = text_of(c, world_title);
        w.title = title.empty() ? std::string() : localized(title);
        w.park = text_of(c, park_file);
        if (const auto mi = db.resolve_field(c, map_info); mi && mi->value && mi->value->raw.size() >= 28) {
            const auto word = [](std::span<const std::uint8_t> b, std::size_t at) {
                return static_cast<std::uint32_t>(b[at]) << 24 | static_cast<std::uint32_t>(b[at + 1]) << 16 | static_cast<std::uint32_t>(b[at + 2]) << 8 | b[at + 3];
            };
            std::array<float, 8> v{};
            for (std::size_t k = 0; k < 6; ++k) v[k] = static_cast<float>(static_cast<std::int32_t>(word(mi->value->raw, 4 + 4 * k)));
            if (const auto off = db.resolve_field(c, map_info_offset); off && off->value && off->value->raw.size() >= 8)
                for (std::size_t k = 0; k < 2; ++k) v[6 + k] = std::bit_cast<float>(word(off->value->raw, 4 * k));
            w.map_info = v;
            w.map_texture = mi->value->heap_string(word(mi->value->raw, 0));
        }
        if (!w.stream.empty() && !w.start_locator.empty()) w.start = matrix(w.stream, w.start_locator);
        if (!w.skate_park && !w.package.empty()) { // a DLC world that is not a park: its own fe_locations row
            w.start_locator.clear();
            w.start.reset();
            for (const auto& fe : db.collections()) {
                if (fe.class_key != fe_class) continue;
                const auto target = db.resolve_field(fe, fe_world);
                if (!target || !target->value || target->value->raw.size() < 8 || key8(*target->value) != c.key) continue;
                const auto loc = db.resolve_field(fe, fe_location);
                if (!loc || !loc->value || loc->value->raw.size() < 4) continue;
                const std::string name = loc->value->heap_string(loc->value->as_u32());
                if (name.empty()) continue;
                if (auto m = matrix(w.stream, name)) { w.start_locator = name; w.start = m; break; }
            }
        }
        rows.push_back(std::move(w));
    }
    std::sort(rows.begin(), rows.end(), [](const WorldRow& a, const WorldRow& b) { return a.package != b.package ? a.package < b.package : a.world < b.world; });
    return rows;
}

} // namespace skate3::assets
