// challenge_ai_lines.hpp route builder on the user's retail data (never committed): the follow-the-leader chain of every FTL challenge.
// Expected chain sizes (research/follow_mission_animation/21 L-16): ftl_univ_01 5, ftl_univ_02 7, ftl_univ_03 9 (one path is a twin take),
// ftl_indu_01 7 (the 2 m join radius gave 1), ftl_indu_02 2 (the other four paths belong to another skater profile), ftl_dwtn_01 21 (2 m gave 4).
// And a race's lines: their names and branches (race_dwtn_02: AA_0 leaves for AA_1, AA_2, AA_3 and line 1); the career's race_dwtn_03_ol
// has those of race_dwtn_03. And what a recorded pop is (recorded_pop).
// Usage: skate3_challenge_route_tests GAME_BIG_DIR   (exit 0 + SKIP when miscload.big is absent)
#include "challenge_ai_lines.hpp"

#include <cstdio>
#include <filesystem>

namespace {
// Kickflip, double, triple in one jump, then a late flip: the first event is a kickflip's flick held on to the triple, the next two are no
// pops of their own, the last is an ollie's flick; an upgrade two seconds later belongs to no flick.
bool pops_as_recorded() {
    namespace lw = skate3::viewer::living_world;
    const std::unordered_map<int, lw::Scorable> table{{96, {0, 2, "kickflip"}}, {97, {0, 2, "kickflip2", 96, 96}}, {98, {0, 2, "kickflip3", 97, 96}}, {105, {0, 2, "latekickflip", -1, lw::kOllie}}, {lw::kOllie, {0, 1, "ollie"}}};
    lw::AiPath path;
    for (const auto& [seconds, trick] : {std::pair{0.f, 96}, {.2f, 97}, {.4f, 98}, {3.f, 105}, {6.f, 96}, {8.f, 97}, {9.f, 7}}) {
        lw::AiPathNode n{};
        n.event = 1;
        n.trick = static_cast<std::int16_t>(trick);
        path.nodes.push_back(n);
        path.time.push_back(seconds);
    }
    const auto is = [&](std::size_t k, int flick, int trick) { const auto pop = lw::recorded_pop(path, k, table); return pop && pop->flick == flick && pop->trick == trick; };
    const auto none = [&](std::size_t k) { return !lw::recorded_pop(path, k, table); };
    return is(0, 96, 98) && none(1) && none(2) && is(3, lw::kOllie, 105) && is(4, 96, 96) && none(5) && none(6);
}
// A hand plant from the lip at 1 s to 2 s with a change of pose at its top.
bool plant_as_recorded() {
    namespace lw = skate3::viewer::living_world;
    const std::unordered_map<int, lw::Scorable> table{{139, {5, 6, "fs_handplant"}}, {140, {5, 6, "fs_handplant_up"}}};
    lw::AiPath path;
    for (const auto& [seconds, height, rise, event, trick] : {std::tuple{0.f, 0.f, .05f, 0, 0}, {1.f, 3.f, .05f, 1, 139}, {1.5f, 3.75f, 0.f, 1, 140}, {2.f, 3.f, -.05f, 2, 0}, {3.f, 0.f, -.05f, 1, 139}}) {
        lw::AiPathNode n{};
        n.position = {0.f, height, 0.f};
        n.velocity = {0.f, rise, 0.f};
        n.board = n.skater = {0.f, 0.f, 0.f, 1.f};
        n.frames = static_cast<decltype(n.frames)>(std::lround(60.f * (seconds - (path.time.empty() ? 0.f : path.time.back()))));
        n.event = static_cast<decltype(n.event)>(event);
        n.trick = static_cast<std::int16_t>(trick);
        n.trick_class = event == 1 ? 6 : 0;
        path.nodes.push_back(n);
        path.time.push_back(seconds);
    }
    const auto is = [&](std::size_t k, float seconds, const char* pose) {
        const auto p = lw::recorded_plant(path, k, seconds, table);
        return p.start == 1.f && p.end == 2.f && std::fabs(p.top - 1.5f) < 0.02f && p.front && p.pose == pose;
    };
    return is(1, .5f, "fs_handplant") && is(1, 1.35f, "fs_handplant") && is(1, 1.45f, "fs_handplant_up") && is(2, 1.8f, "fs_handplant_up");
}
// A body that goes over the top: its forward axis passes the upright, it does not turn round, whichever way round the recording has it.
bool goes_over_the_top() {
    using skate3::viewer::living_world::going_on;
    const auto pitched = [](float degrees) { const float half = degrees * 0.00872665f; return std::array<float, 4>{std::sin(half), 0.f, 0.f, std::cos(half)}; };
    const auto before = pitched(-85.f), after = pitched(-95.f);
    const auto over = [&](const std::array<float, 4>& recorded) { const auto q = going_on(recorded, before); return std::fabs(q[0] * after[0] + q[3] * after[3]) > 0.999f; };
    return over(after) && over({-after[2], after[3], after[0], -after[1]});
}
}

int main(int argc, char** argv) {
    if (!pops_as_recorded()) { std::printf("FAIL recorded pops\n"); return 1; }
    if (!plant_as_recorded()) { std::printf("FAIL a recorded hand plant\n"); return 1; }
    if (!goes_over_the_top()) { std::printf("FAIL a body going over the top\n"); return 1; }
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
