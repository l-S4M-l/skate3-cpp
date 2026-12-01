// Console check of the retail mission props (research/MISSION_DMOS.md) and world props (research/WORLD_DMOS.md: the same 15 leading
// columns in private/livingworld/world-dmos.tsv, GROUP = the district); never starts the game.
// For every row of private/missions/mission-dmos.tsv (or only the groups named), resolves the model id to the dynamic catalogue of the
// user's parkassets.big (the same lookup as the viewer: catalogue item whose LOD arena id == model id), loads the object and reports its
// bounds, collision triangle count and the viewer's footprint-centre placement.
// Usage: skate3_mission_dmo_check PARKASSETS_BIG MISSION_DMOS_TSV [GROUP ...]     (exit 0 + SKIP when an input is absent)
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/object_dropper.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace sa = skate3::assets;

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: %s PARKASSETS_BIG MISSION_DMOS_TSV [GROUP ...]\n", argv[0]); return 2; }
    if (!skate3::io::exists(argv[1]) || !skate3::io::exists(argv[2])) { std::printf("mission DMO check skipped: input absent\n"); return 0; }
    std::set<std::string> groups;
    for (int a = 3; a < argc; ++a) groups.insert(argv[a]);
    const sa::BigArchive archive(argv[1]);
    const auto catalog = sa::load_dropper_catalog(archive);
    std::map<std::uint64_t, const sa::DropperCatalogItem*> by_arena;
    for (const auto& item : catalog) if (item.arena_id && !by_arena.count(item.arena_id)) by_arena[item.arena_id] = &item;
    skate3::io::ifstream in(argv[2]);
    int rows = 0, resolved = 0, failures = 0;
    std::map<std::string, int> unresolved;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f;
        std::istringstream ls(line);
        for (std::string c; std::getline(ls, c, '\t');) f.push_back(c);
        if (f.size() < 15 || (!groups.empty() && !groups.count(f[0]))) continue;
        ++rows;
        const auto model = std::stoull(f[2], nullptr, 16);
        const auto it = by_arena.find(model);
        if (it == by_arena.end()) { ++unresolved[f[1].substr(0, f[1].rfind('_'))]; continue; }
        try {
            const auto o = sa::load_dropper_object(archive, *it->second);
            ++resolved;
            if (!groups.empty()) {
                const float cx = .5f * (o.bounds_min[0] + o.bounds_max[0]), cz = .5f * (o.bounds_min[2] + o.bounds_max[2]);
                float r[3][3];
                for (int i = 0; i < 9; ++i) r[i / 3][i % 3] = std::stof(f[6 + i]);
                const float ox = std::stof(f[3]), oy = std::stof(f[4]), oz = std::stof(f[5]);
                std::printf("%s %s -> %s: bounds (%.2f %.2f %.2f)..(%.2f %.2f %.2f), collision %zu bytes; origin (%.2f %.2f %.2f) footprint centre (%.2f %.2f %.2f)\n",
                            f[0].c_str(), f[1].c_str(), it->second->name.c_str(), o.bounds_min[0], o.bounds_min[1], o.bounds_min[2], o.bounds_max[0], o.bounds_max[1],
                            o.bounds_max[2], o.clustered_mesh.size(), ox, oy, oz, ox + cx * r[0][0] + cz * r[2][0], oy + cx * r[0][1] + cz * r[2][1], oz + cx * r[0][2] + cz * r[2][2]);
            }
        } catch (const std::exception& e) { ++failures; std::printf("FAIL %s %s: %s\n", f[0].c_str(), f[1].c_str(), e.what()); }
    }
    std::printf("DMO rows: %d rows, %d resolved to the dynamic catalogue, %d failed to load\n", rows, resolved, failures);
    for (const auto& [name, n] : unresolved) std::printf("  not in the dynamic catalogue: %s x%d\n", name.c_str(), n);
    return failures ? 1 : 0;
}
