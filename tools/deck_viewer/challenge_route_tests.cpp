// challenge_ai_lines.hpp route builder on the user's retail data (never committed): the follow-the-leader chain of every FTL challenge.
// Expected chain sizes (research/follow_mission_animation/21 L-16): ftl_univ_01 5, ftl_univ_02 7, ftl_univ_03 9 (one path is a twin take),
// ftl_indu_01 7 (the 2 m join radius gave 1), ftl_indu_02 2 (the other four paths belong to another skater profile), ftl_dwtn_01 21 (2 m gave 4).
// Usage: skate3_challenge_route_tests GAME_BIG_DIR   (exit 0 + SKIP when miscload.big is absent)
#include "challenge_ai_lines.hpp"

#include <cstdio>
#include <filesystem>
#include <string_view>

int main(int argc, char** argv) {
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "miscload.big")) {
        std::printf("challenge route test skipped: miscload.big absent\n");
        return 0;
    }
    struct Case { const char* id; std::size_t paths, route; };
    const Case cases[] = {{"ftl_univ_01", 5, 5}, {"ftl_univ_02", 7, 7}, {"ftl_univ_03", 10, 9}, {"ftl_indu_01", 7, 7}, {"ftl_indu_02", 6, 2}, {"ftl_dwtn_01", 21, 21}};
    int failures = 0;
    for (const auto& c : cases) {
        const auto lines = skate3::viewer::living_world::load_challenge_lines(argv[1], c.id);
        if (!lines) { std::printf("FAIL %s: no lines\n", c.id); ++failures; continue; }
        float seconds = 0.f;
        for (const auto i : lines->route) seconds += lines->lines.paths[i].seconds();
        std::printf("%s: %zu paths, route %zu paths, %.1f s\n", c.id, lines->lines.paths.size(), lines->route.size(), seconds);
        if (lines->lines.paths.size() != c.paths || lines->route.size() != c.route) { std::printf("FAIL %s: expected %zu / %zu\n", c.id, c.paths, c.route); ++failures; }
        // The second skater (ftl_indu_02's Deerman): his own loop, up one of three ways and back by path 1, never the leader's paths.
        std::array<float, 16> slot{};
        slot[12] = 182.9f, slot[13] = 3.9f, slot[14] = 40.4f;
        const auto other = skate3::viewer::living_world::other_skater_route(*lines, slot);
        bool loop = std::string_view(c.id) == "ftl_indu_02" ? other.size() > 60 && other[0] != 1 && other[1] == 1 && other[2] != 1 && other[2] != other[0] && other[3] == 1 : other.empty();
        for (const auto i : other) loop = loop && i < 4;
        if (!loop) { std::printf("FAIL %s: other skater's route (%zu paths)\n", c.id, other.size()); ++failures; }
    }
    return failures ? 1 : 0;
}
