// SPDX-License-Identifier: GPL-3.0-only
// Where a cutscene stands (scene_placement.hpp).
//   skate3_scene_placement_tests                    the rules, on made-up ground
//   skate3_scene_placement_tests <game data folder>  which scenes of the retail directory are put on the ground
#include "scene_placement.hpp"
#include "skate3/assets/big_archive.hpp"
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>
#include <string>

using namespace skate3;
using viewer::scenes::Point;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAILED: " << what << '\n'; }
}
bool near(float a, float b, float tolerance = 1e-4f) { return std::abs(a - b) <= tolerance; }
Point at(const render::Mat4& m, Point p) {
    Point out{};
    for (std::size_t k = 0; k < 3; ++k) out[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
    return out;
}
struct Hit { Point position{}, normal{}; };
// A plane through `through` with this normal, met from above within the line.
auto plane(Point through, Point n) {
    return [=](const viewer::scenes::Line& line) -> std::optional<Hit> {
        const float y = through[1] - (n[0] * (line.start[0] - through[0]) + n[2] * (line.start[2] - through[2])) / n[1];
        if (y > line.start[1] || y < line.end[1]) return std::nullopt;
        return Hit{{line.start[0], y, line.start[2]}, n};
    };
}

void rules() {
    const Point flat{0.f, 1.f, 0.f};
    // the race starts of the career, authored above the ground by hand: the scene's floor comes down to it and nothing else moves
    const Point start{-425.118f, 223.727f, -893.69f}, direction{-0.704f, 0.049f, 0.709f};
    const auto placed = viewer::scenes::place(viewer::scenes::kOnGround, start, direction, plane({0.f, 222.786f, 0.f}, flat));
    const auto feet = at(placed, {0.f, 0.f, 0.f});
    check(near(feet[0], start[0]) && near(feet[1], 222.786f) && near(feet[2], start[2]), "a scene on flat ground stands on it, at its own x and z");
    check(near(placed[4], 0.f) && near(placed[5], 1.f) && near(placed[6], 0.f), "... upright, whatever the pitch of its direction");
    check(near(placed[8] * direction[2] - placed[10] * direction[0], 0.f) && placed[8] * direction[0] + placed[10] * direction[2] < 0.f, "... and faces along its direction");

    const auto raw = viewer::scenes::place(0, start, direction, plane({0.f, 222.786f, 0.f}, flat));
    check(near(raw[13], 223.727f), "a scene without the flag stays at its authored height");
    check(raw == viewer::scenes::frame(start, direction), "... with its frame untouched");
    check(viewer::scenes::place(viewer::scenes::kOnGround, start, direction, [](const auto&) { return std::optional<Hit>{}; }) == raw, "no ground found: as authored");

    // a slope: up is its normal, the axes stay at right angles and the scene's floor lies in it
    const float s = std::sin(0.3f), c = std::cos(0.3f);
    const auto slope = plane({0.f, 10.f, 0.f}, {s, c, 0.f});
    const auto tilted = viewer::scenes::place(viewer::scenes::kOnGround, {4.f, 12.f, -7.f}, {0.6f, 0.4f, -0.8f}, slope);
    for (const Point corner : {Point{0.f, 0.f, 0.f}, Point{3.f, 0.f, 0.f}, Point{0.f, 0.f, -3.f}}) {
        const auto w = at(tilted, corner);
        check(near(w[0] * s + (w[1] - 10.f) * c, 0.f, 1e-3f), "on a slope the scene's floor lies on the ground");
    }
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            float dot = 0.f;
            for (int k = 0; k < 3; ++k) dot += tilted[static_cast<std::size_t>(4 * a + k)] * tilted[static_cast<std::size_t>(4 * b + k)];
            check(near(dot, a == b ? 1.f : 0.f), "the frame's axes are unit and at right angles");
        }

    // the line starts 1 m above the location: a floor just over it counts, a bridge higher up does not
    check(near(viewer::scenes::place(viewer::scenes::kOnGround, {0.f, 5.f, 0.f}, direction, plane({0.f, 5.9f, 0.f}, flat))[13], 5.9f), "ground 0.9 m above the location is found");
    check(near(viewer::scenes::place(viewer::scenes::kOnGround, {0.f, 5.f, 0.f}, direction, plane({0.f, 6.1f, 0.f}, flat))[13], 5.f), "... 1.1 m above is not");

    const auto identity = viewer::scenes::frame({1.f, 2.f, 3.f}, {0.f, 0.f, -1.f});
    check(identity == render::Mat4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1}, "the directory's default direction is the identity");
    check(near(viewer::scenes::direction_on_ground({0.f, -1.f, 0.f}, flat)[2], -1.f), "a vertical direction becomes (0,0,-1)");
}

void directory(const std::filesystem::path& data) {
    const assets::BigArchive big(data / "big" / "miscboot.big");
    const auto* entry = big.find("data/scene/scene_000.bin");
    if (!entry) { check(false, "miscboot.big has no scene directory"); return; }
    const auto bytes = big.read(*entry);
    const auto be32 = [&](std::size_t o) { return std::uint32_t(bytes[o]) << 24 | std::uint32_t(bytes[o + 1]) << 16 | std::uint32_t(bytes[o + 2]) << 8 | bytes[o + 3]; };
    std::set<std::string> grounded;
    bool only_group_scenes = true;
    for (std::size_t i = 0; i < be32(8); ++i) {
        const std::size_t row = 16 + i * 104;
        if (!(bytes[row + 5] & viewer::scenes::kOnGround)) continue;
        std::string name;
        for (std::size_t k = row + 40; k < row + 104 && bytes[k]; ++k) name.push_back(static_cast<char>(bytes[k]));
        grounded.insert(name);
        only_group_scenes = only_group_scenes && (bytes[row + 4] == 3 || bytes[row + 4] == 27);
    }
    std::cout << grounded.size() << " scenes are put on the ground\n";
    check(only_group_scenes, "only race scenes (type 3) and celebrations (type 27) are put on the ground");
    for (const char* name : {"Sk3_RaceStarts_2_Slap", "Sk3_RaceStarts_P6", "dom_intro_01", "Sk3_Win_Med_2_Surprised"}) check(grounded.contains(name), std::string(name) + " is put on the ground");
    for (const char* name : {"02_Reda_Passes_Baton", "photo_generic_mid", "Replay_Film_Generic_Low", "billboard_1"}) check(!grounded.contains(name), std::string(name) + " stays as authored");
}
} // namespace

int main(int argc, char** argv) try {
    if (argc > 1) directory(argv[1]);
    else rules();
    std::cout << (failures ? "scene placement: FAILED\n" : "scene placement: ok\n");
    return failures ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
