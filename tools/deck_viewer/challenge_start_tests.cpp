// Where a challenge starts the player, on the user's retail data (never committed): skater n of a StartLocation stands on its slot n
// (TU3 GetSpawnLocation 82910EB0), so a challenge with AI skaters never starts the player on one of them.
// Usage: skate3_challenge_start_tests GAME_DATA_DIR   (exit 0 + SKIP when the data is absent)
#define NOMINMAX
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>

int main(int argc, char** argv) try {
    using namespace skate3;
    const std::filesystem::path data = argc > 1 ? argv[1] : "";
    if (!std::filesystem::exists(data / "big" / "db.big")) { std::printf("challenge start test skipped: no game data\n"); return 0; }
    const auto packs = assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    challenge::RetailCatalogOptions options;
    options.game_data = data;
    options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, options);
    const auto distance = [](const std::array<float, 16>& a, const std::array<float, 16>& b) {
        return std::hypot(a[12] - b[12], a[13] - b[13], a[14] - b[14]);
    };
    int failures = 0;
    // `skaters`: the AI skaters the challenge's own script spawns (AI.SpawnAIAtLocation(1..n, StartLocation))
    struct Case { const char* id; std::size_t skaters; };
    for (const auto& c : {Case{"film_dwtn_05", 1}, {"film_dwtn_06", 1}, {"film_indu_02", 1}, {"film_indu_03", 1}, {"film_indu_05", 1}, {"film_univ_03", 1},
                          {"race_dwtn_02", 5}, {"race_dwtn_03", 3}, {"race_indu_01", 3}, {"race_indu_02", 3}, {"race_indu_03", 3}, {"race_univ_01", 3},
                          {"race_univ_02", 5}, {"race_univ_03", 3}, {"race_univ_04", 5}, {"ftl_univ_02", 1}, {"ftl_univ_03", 1}, {"ftl_indu_02", 2}}) {
        const auto* m = catalog.find(c.id);
        if (!m || !m->challenge_start || m->start_slots.size() <= c.skaters) { std::printf("FAIL %s: no start slots\n", c.id); ++failures; continue; }
        if (*m->challenge_start != m->start_slots[0]) { std::printf("FAIL %s: the player is not on slot 0\n", c.id); ++failures; }
        for (std::size_t n = 1; n <= c.skaters; ++n)
            if (const float d = distance(*m->challenge_start, m->start_slots[n]); d < 1.f) {
                std::printf("FAIL %s: the player starts %.2f m from AI skater %zu\n", c.id, d, n); ++failures; }
    }
    // no AI skater: the start stays on the locator (one slot 3 m away, the playtested rule)
    for (const char* id : {"photo_univ_08", "film_univ_05"}) {
        const auto* m = catalog.find(id);
        if (!m || !m->challenge_start || m->start_slots.size() != 1 || std::fabs(distance(*m->challenge_start, m->start_slots[0]) - 3.f) > .1f) {
            std::printf("FAIL %s: the start moved off the locator\n", id); ++failures; }
    }
    std::printf("challenge starts: %d failure(s)\n", failures);
    return failures ? 1 : 0;
} catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
