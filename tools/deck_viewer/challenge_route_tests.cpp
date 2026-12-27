// challenge_ai_lines.hpp route builder on the user's retail data (never committed): the follow-the-leader chain of every FTL challenge.
// Expected chain sizes (research/follow_mission_animation/21 L-16): ftl_univ_01 5, ftl_univ_02 7, ftl_univ_03 9 (one path is a twin take),
// ftl_indu_01 7 (the 2 m join radius gave 1), ftl_indu_02 2 (the other four paths belong to another skater profile), ftl_dwtn_01 21 (2 m gave 4).
// And a race's lines: their names and branches (race_dwtn_02: AA_0 leaves for AA_1, AA_2, AA_3 and line 1); the career's race_dwtn_03_ol
// has those of race_dwtn_03.
// Usage: skate3_challenge_route_tests GAME_BIG_DIR   (exit 0 + SKIP when miscload.big is absent)
#include "challenge_ai_lines.hpp"

#include <cstdio>
#include <filesystem>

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
    }
    const auto race = skate3::viewer::living_world::load_challenge_lines(argv[1], "race_dwtn_02");
    std::size_t branches = 0, outside = 0, named = 0;
    if (race) {
        const auto& paths = race->lines.paths;
        for (const auto& p : paths)
            for (const auto& b : p.branches) { ++branches; outside += b.node >= p.nodes.size() || b.path >= paths.size() || b.to >= paths[b.path].nodes.size(); }
        for (const bool one : race->allowed({"CH_race_dwtn_02_AA_1", "ch_race_dwtn_02_AA_01", "ch_race_dwtn_02_15"})) named += one;
    }
    std::printf("race_dwtn_02: %zu branches, %zu of them outside their lines, %zu lines named\n", branches, outside, named);
    if (!branches || outside || named != 2) { std::printf("FAIL race_dwtn_02: expected branches inside the lines and 2 named lines\n"); ++failures; }
    const auto career = skate3::viewer::living_world::load_challenge_lines(argv[1], "race_dwtn_03_ol"), twin = skate3::viewer::living_world::load_challenge_lines(argv[1], "race_dwtn_03");
    if (!career || !twin || career->names.empty() || career->names != twin->names) { std::printf("FAIL race_dwtn_03_ol: expected the lines of race_dwtn_03\n"); ++failures; }
    return failures ? 1 : 0;
}
