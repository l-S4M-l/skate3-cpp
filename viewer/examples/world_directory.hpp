#pragma once
// ==== worlds ==== The game's worlds and their converted maps.
// private/missions/worlds.tsv (tools/mission_data/prepare_district.py) is the resolved `world` collections of db.big and of each DLC
// package's own db (tools/mission_data/export_dlc.py): collection name, package, WorldStream (the folder under
// data/content/world/stream, which the map converter names the map after: DIST_MegaPark -> MegaPark.skate), render_locations,
// start locator and its transform, IsSkatePark, AllowInSkateParksTab and title. Park variants (dist_megapark_full, _empty, ...)
// inherit the park's stream, so they all load the same map. See research/WORLDS.md.
#include "skate3/viewer/debug_viewer.hpp" // find_district_stream (==== world streaming ====)
#include "skate3/io/long_path.hpp"
#include "skate3/io/plain_name.hpp"
#include "skate3/assets/cas_sources.hpp"  // find_dlc_bigs
#include "skate3/assets/world_list.hpp"   // load_world_rows
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace skate3::viewer::host {

struct WorldEntry {
    std::string world, package, stream, render_location, start_locator, title;
    std::string park; // the variant's .park file (world field 79B248E8469DC5DA, e.g. skatepark\MegaPark_Fullpark.park), or empty
    bool skate_park{}, parks_tab{};
    std::optional<std::array<float, 16>> start; // row major; translation at 12..14
    std::optional<std::array<float, 8>> map_info; // ==== retail direct ==== the Challenge Map's world -> map transform (assets::WorldRow)
    std::string map_texture;                         // and its picture
};

class WorldDirectory {
    std::vector<WorldEntry> worlds_;
    std::vector<std::filesystem::path> dirs_;
    static std::string lower(std::string_view v) {
        std::string out(v);
        for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }
public:
    static bool same(std::string_view a, std::string_view b) { return lower(a) == lower(b); }
    // The converter's map name for a stream: DIST_ dropped (any case: Dist_Zen -> Zen), other prefixes kept (DLC_DW_MegaCompund).
    static std::string map_stem(std::string_view stream) {
        return lower(stream.substr(0, 5)) == "dist_" ? std::string(stream.substr(5)) : std::string(stream);
    }
    // ==== world streaming ==== the same rows read from the game data at run time (assets/world_list.hpp: db.big + the DLC packs'
    // vaults, their string tables and locators); kept for the process (one data folder). Empty when db.big is not there.
    static WorldDirectory from_game_data(const std::filesystem::path& data_dir, std::vector<std::filesystem::path> map_dirs) {
        static std::filesystem::path loaded_from;
        static std::vector<WorldEntry> rows;
        WorldDirectory d;
        d.dirs_ = std::move(map_dirs);
        std::error_code ec;
        if (!skate3::io::is_regular_file(data_dir / "big" / "db.big", ec)) return d;
        if (rows.empty() || loaded_from != data_dir) {
            rows.clear();
            for (auto& r : assets::load_world_rows(data_dir, assets::find_dlc_bigs()))
                rows.push_back(WorldEntry{r.world, r.package, r.stream, r.render_location, r.start_locator, r.title, r.park, r.skate_park, r.parks_tab, r.start, r.map_info, r.map_texture});
            loaded_from = data_dir;
        }
        d.worlds_ = rows;
        return d;
    }
    // Missing table: an empty directory (every lookup fails and callers keep their old behaviour).
    static WorldDirectory load(const std::filesystem::path& table, std::vector<std::filesystem::path> map_dirs) {
        WorldDirectory d;
        d.dirs_ = std::move(map_dirs);
        skate3::io::ifstream in(table);
        for (std::string line; std::getline(in, line);) {
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> f;
            std::size_t at = 0;
            for (std::size_t tab; (tab = line.find('\t', at)) != std::string::npos; at = tab + 1) f.push_back(line.substr(at, tab - at));
            f.push_back(line.substr(at));
            if (f.size() != 9 && f.size() != 10) continue;
            const auto value = [](const std::string& s) { return s == "-" ? std::string{} : s; };
            WorldEntry w{value(f[0]), value(f[1]), value(f[2]), value(f[3]), value(f[4]), value(f[7]), f.size() > 9 ? value(f[9]) : std::string{}, f[5] == "1", f[6] == "1", std::nullopt};
            if (f[8] != "-") {
                std::istringstream m(f[8]);
                std::array<float, 16> t{};
                bool ok = true;
                for (auto& v : t) ok = ok && static_cast<bool>(m >> v);
                if (ok) w.start = t;
            }
            d.worlds_.push_back(std::move(w));
        }
        return d;
    }
    bool empty() const { return worlds_.empty(); }
    const std::vector<WorldEntry>& worlds() const { return worlds_; }
    // A world collection name (dist_megapark_full), a WorldStream (DIST_MegaPark) or a map stem (MegaPark), any case. A stream or
    // stem names the park and all its variants; the table is sorted by name, so the park itself (dist_megapark) comes first.
    const WorldEntry* find(std::string_view name) const {
        const auto key = lower(name);
        for (const auto& w : worlds_) if (lower(w.world) == key) return &w;
        for (const auto& w : worlds_) if (!w.stream.empty() && lower(w.stream) == key) return &w;
        for (const auto& w : worlds_) if (!w.stream.empty() && lower(map_stem(w.stream)) == key) return &w;
        return nullptr;
    }
    // The map of a world, a stream or a stem: <stem>.skate in the first map folder that has it (matched without case, the file's own
    // spelling returned); else, when the district's retail world stream exists (skate3::viewer::find_district_stream), the path
    // <first map folder>/<stem>.skate, which the viewer reads from the stream without the file; else empty.
    std::filesystem::path map(std::string_view name) const {
        const auto* w = find(name);
        const auto proper = w ? map_stem(w->stream) : map_stem(name);
        const auto stem = lower(proper) + ".skate";
        for (const auto& dir : dirs_) {
            std::error_code ec;
            for (skate3::io::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(ec) && lower(skate3::io::name_text(it->path().filename())) == stem) return dir / it->path().filename();
        }
        if (!proper.empty()) { // ==== world streaming ====
            const auto virtual_map = (dirs_.empty() ? std::filesystem::path("private/maps") : dirs_.front()) / (proper + ".skate");
            if (skate3::viewer::find_district_stream(virtual_map)) return virtual_map;
        }
        return {};
    }
    // The mission district (the WorldStream missions name, e.g. DIST_University) of a converted map; "DIST_<stem>" when unknown.
    std::string district_of(const std::filesystem::path& map) const {
        const auto* w = find(map.stem().string());
        return w && !w->stream.empty() ? w->stream : "DIST_" + map.stem().string();
    }
};

} // namespace skate3::viewer::host
