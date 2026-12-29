// SPDX-License-Identifier: GPL-3.0-only
// The cameras of the scenes that show a recorded run (trick_guide::evaluate with a scene frame), from the user's own scene.big and
// miscboot.big: a film's reel stands at the place its definition gives and looks at the skater.
//   skate3_replay_scene_tests <game data folder>
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/trick_guide.hpp"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

using namespace skate3::assets;
using Point = std::array<float, 3>;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAILED: " << what << '\n'; }
}
bool near(const Point& a, const Point& b) { return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) < 2e-3f; }
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) { std::cerr << "usage: skate3_replay_scene_tests <game data folder>\n"; return 2; }
    const auto big = std::filesystem::path(argv[1]) / "big";
    // a scene turned a quarter about y, far from the origin: x' = z + 300, y' = y + 60, z' = -x - 50
    const std::array<float, 16> frame{0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 300, 60, -50, 1};
    const trick_guide::Avatars skater{{310.f, 58.f, -45.f}};
    const auto shot = [&](const char* scene, double at, const std::array<float, 16>* carried) {
        const auto tracks = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash(scene));
        check(!tracks.empty(), std::string(scene) + " has a camera take");
        return tracks.empty() ? trick_guide::CameraPose{} : trick_guide::evaluate(tracks.front(), at, skater, carried);
    };
    const auto carried = [](const Point& p) { return Point{p[2] + 300.f, p[1] + 60.f, -p[0] - 50.f}; };
    for (const char* scene : {"Replay_Film_Generic_High", "Replay_Film_Generic_Med", "Replay_Film_Generic_Low"})
        for (const double at : {0., .5, 1.}) {
            const auto authored = shot(scene, at, nullptr), placed = shot(scene, at, &frame);
            check(near(placed.eye, carried(authored.eye)) && near(authored.eye, {0.f, authored.eye[1], 0.f}), std::string(scene) + ": the camera stands at the scene's place");
            check(near(placed.look, authored.look) && near(placed.look, {310.f, placed.look[1], -45.f}) && placed.look[1] > 58.5f && placed.look[1] < 59.f,
                  std::string(scene) + ": it looks at the skater");
        }
    { // a take keyed in the scene frame altogether (the race starts, the celebrations) is carried as one
        const auto authored = shot("Sk3_RaceStarts_2_Slap", .5, nullptr), placed = shot("Sk3_RaceStarts_2_Slap", .5, &frame);
        check(near(placed.eye, carried(authored.eye)) && near(placed.look, carried(authored.look)), "Sk3_RaceStarts_2_Slap: eye and look go with the scene");
    }
    { // a story take is in the world already
        const auto authored = shot("billboard_1", .5, nullptr), placed = shot("billboard_1", .5, &frame);
        check(near(placed.eye, authored.eye) && near(placed.look, authored.look), "billboard_1: a world take is not moved");
    }
    // the directory's replay flag (+6): what the game shows from the recording
    const BigArchive misc(big / "miscboot.big");
    const auto* entry = misc.find("data/scene/scene_000.bin");
    check(entry != nullptr, "miscboot.big has the scene directory");
    if (entry) {
        const auto bytes = misc.read(*entry);
        const auto flag = [&](const std::string& scene) {
            const auto hash = trick_guide::scene_hash(scene);
            for (std::size_t row = 16; row + 104 <= 16 + 503 * 104 && row + 104 <= bytes.size(); row += 104)
                if ((std::uint32_t(bytes[row]) << 24 | std::uint32_t(bytes[row + 1]) << 16 | std::uint32_t(bytes[row + 2]) << 8 | bytes[row + 3]) == hash) return int(bytes[row + 6]);
            return -1;
        };
        for (const char* scene : {"Replay_Film_Generic_High", "Replay_Film_Generic_Low", "film_generic", "highlight_generic", "photo_generic_mid"}) check(flag(scene) == 1, std::string(scene) + " is a replay");
        for (const char* scene : {"film_dwtn_01_intro", "Sk3_RaceStarts_2_Slap", "billboard_1"}) check(flag(scene) == 0, std::string(scene) + " is not a replay");
    }
    std::cout << (failures ? "replay scenes: FAILED\n" : "replay scenes: ok\n");
    return failures ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
