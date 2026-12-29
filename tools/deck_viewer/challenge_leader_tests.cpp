// Which challenges get the host's follow leader, on the user's retail data (never committed): the Follow the Leader ones and no other
// challenge that has recorded AI lines (films, photos, races, contests, 1-Ups), whose own state graph spawns its AI skaters.
// Usage: skate3_challenge_leader_tests GAME_DATA_DIR   (exit 0 + SKIP when the data is absent)
#define NOMINMAX
#include "challenge_ai_lines.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"

#include <cstdio>
#include <filesystem>

int main(int argc, char** argv) try {
    using namespace skate3;
    const std::filesystem::path data = argc > 1 ? argv[1] : "";
    if (!std::filesystem::exists(data / "big" / "miscload.big")) { std::printf("challenge leader test skipped: no game data\n"); return 0; }
    const auto packs = assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    challenge::RetailCatalogOptions options;
    options.game_data = data;
    options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, options);
    int failures = 0, leaders = 0, others = 0;
    for (const auto& m : catalog.missions) {
        const auto lines = viewer::living_world::load_challenge_lines(data / "big", m.id);
        if (!lines || lines->route.empty()) continue;
        ++(m.has_follow_leader() ? leaders : others);
        if (m.has_follow_leader() != m.id.starts_with("ftl_")) { std::printf("FAIL %s: follow leader %d\n", m.id.c_str(), int(m.has_follow_leader())); ++failures; }
    }
    if (leaders != 6 || others == 0) { std::printf("FAIL %d follow leaders, expected 6 (and %d other challenges with AI lines)\n", leaders, others); ++failures; }
    std::printf("follow leaders: %d of %d challenges with AI lines\n", leaders, leaders + others);
    return failures ? 1 : 0;
} catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
