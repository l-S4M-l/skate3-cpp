// SPDX-License-Identifier: GPL-3.0-only
// skate3_mission_hull_check: read-only check that a challenge asset group ("hull") of content/missions.big reads through the
// district loader: its presentation geometry (cPres_Global), collision payload and rails (cSim_Global). Prints counts and
// bounds only, never game bytes.
//
//   skate3_mission_hull_check <data dir> <group> [<group> ...]
//
// Session notes challenge-props-design.md (2026-11-15): 44 of the 401 groups hold real static geometry (contest ramps and
// props) in world space; the port loaded a group's Sim only.
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/world_district.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>

using namespace skate3::assets;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: skate3_mission_hull_check <data dir> <group> [<group> ...]\n");
        return 2;
    }
    const std::filesystem::path data = argv[1];
    int failed = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string group = argv[i];
        try {
            WorldArchive archive(WorldStreamLocation{data / "content" / "missions.big", "data/content/missions/" + group});
            DistrictLoadOptions options;
            options.workers = 2;
            const District district = load_district(archive, options);
            const auto& g = district.map.geometry;
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (const auto& v : g.vertices)
                for (int c = 0; c < 3; ++c) { lo[c] = (std::min)(lo[c], v.position[c]); hi[c] = (std::max)(hi[c], v.position[c]); }
            std::size_t rwcm = 0;
            for (const auto& e : district.map.extensions)
                if (std::string(e.tag.data(), 4) == "RWCM") rwcm = e.payload.size();
            std::size_t unresolved = 0;
            for (const auto& note : district.notes)
                if (note.find("texture") != std::string::npos) ++unresolved;
            std::printf("HULL %s: models %zu meshes %zu materials %zu textures %zu vertices %zu triangles %zu | collision meshes %zu (RWCM %zu bytes) rails %zu | "
                        "bounds %.1f,%.1f,%.1f .. %.1f,%.1f,%.1f | notes %zu (texture notes %zu) | %.0f ms\n",
                        group.c_str(), district.stats.models, district.stats.meshes, district.map.materials.size(), district.map.textures.size(), g.vertices.size(),
                        g.indices.size() / 3, district.stats.collision_meshes, rwcm, district.map.rails.size(), lo[0], lo[1], lo[2], hi[0], hi[1], hi[2],
                        district.notes.size(), unresolved, district.stats.total_ms);
            for (std::size_t n = 0; n < district.notes.size() && n < 6; ++n) std::printf("  note: %.200s\n", district.notes[n].c_str());
        } catch (const std::exception& error) {
            std::printf("HULL %s: FAILED: %s\n", group.c_str(), error.what());
            ++failed;
        }
    }
    return failed ? 1 : 0;
}
