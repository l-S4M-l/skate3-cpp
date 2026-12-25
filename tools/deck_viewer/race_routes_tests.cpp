// race_routes.hpp on the user's retail data (never committed): in every race with recorded lines, every racer's line reaches
// the finish (the heat's last split) within the heat's time limit, whatever the random choices.
// Usage: skate3_race_routes_tests GAME_DATA_DIR [--print]   (exit 0 + SKIP when the data is absent)
#define NOMINMAX
#include "race_routes.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/retail_catalog.hpp"

#include <cstdio>
#include <string_view>

int main(int argc, char** argv) try {
    using namespace skate3;
    namespace lw = skate3::viewer::living_world;
    const std::filesystem::path data = argc > 1 ? argv[1] : "";
    if (!std::filesystem::exists(data / "big" / "miscload.big")) { std::printf("race routes test skipped: no game data\n"); return 0; }
    const bool print = argc > 2 && std::string_view(argv[2]) == "--print";
    const auto packs = assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    challenge::RetailCatalogOptions options;
    options.game_data = data;
    options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, options);
    int failures = 0, races = 0;
    // a walk-in teleport lands on its exit's spawn slot: by the exit's own point these four dropped the skater under the Skate School
    for (const char* id : {"tele_sksc_01", "tele_sksc_02", "tele_sksc_03", "tele_sksc_04"}) {
        const auto* lift = catalog.find(id);
        if (!lift || !lift->teleport || lift->teleport->transform[13] < 0.f || lift->teleport->transform[12] > -20.f) { std::printf("FAIL %s does not lead back to the top\n", id); ++failures; }
    }
    for (const char* id : {"race_dwtn_01", "race_dwtn_02", "race_dwtn_03", "race_indu_01", "race_indu_02", "race_indu_03",
                           "race_univ_01", "race_univ_02", "race_univ_03", "race_univ_04"}) {
        const auto* mission = catalog.find(id);
        const auto lines = lw::load_challenge_lines(data / "big", id);
        const auto refs = challenge::find_challenge(db, id);
        const missions::Volume* finish = nullptr;
        float limit = 0.f;
        if (mission && refs)
            for (const auto& heat : db.follow_all(refs->local_data, *db.field(refs->local_data, "RaceHeats"))) {
                if (const auto* f = db.field(heat, "TimeLimit")) limit = static_cast<float>(f->as_u32());
                for (const auto& leg : db.follow_all(heat, *db.field(heat, "Legs"))) {
                    const auto& last = db.field(leg, "SplitTimeTriggers")->array->items.back();
                    std::uint64_t key = 0;
                    for (int k = 8; k < 16; ++k) key = key << 8 | last[k];
                    for (const auto& v : mission->volumes) if (v.id == key) finish = &v;
                }
            }
        if (!lines || !finish) { std::printf("FAIL %s: %s\n", id, lines ? "no finish volume" : "no lines"); ++failures; continue; }
        ++races;
        float least = 1e9f, most = 0.f;
        int missed = 0, runs = 0;
        for (std::uint32_t seed = 0; seed < 50; ++seed) {
            lw::RaceRoutes routes(*lines, seed);
            for (int racer = 1; racer < static_cast<int>(mission->start_slots.size()); ++racer) {
                const auto& slot = mission->start_slots[static_cast<std::size_t>(racer)];
                const auto route = routes.plan(racer, {slot[12], slot[13], slot[14]}, {slot[8], slot[9], slot[10]});
                float seconds = 0.f, crossed = -1.f;
                std::optional<missions::Point> before;
                for (const auto* p : route) {
                    for (std::size_t n = 0; n < p->nodes.size(); ++n) {
                        const missions::Point at{p->nodes[n].position[0], p->nodes[n].position[1], p->nodes[n].position[2]};
                        if (crossed < 0.f && finish->overlaps(before.value_or(at), at, .3f, .5f, 1.74f)) crossed = seconds + p->time[n];
                        before = at;
                    }
                    seconds += p->seconds();
                }
                ++runs;
                if (crossed < 0.f || crossed > limit) { if (print && !missed) std::printf("  %s seed %u racer %d: %zu pieces, %.1f s, ends %.1f,%.1f,%.1f\n", id, seed, racer, route.size(), seconds, before ? (*before)[0] : 0.f, before ? (*before)[1] : 0.f, before ? (*before)[2] : 0.f); ++missed; continue; }
                least = std::min(least, crossed); most = std::max(most, crossed);
            }
        }
        if (print || missed) std::printf("%s %s: %d lines, %d not finished in %.0f s, the others in %.1f to %.1f s\n", missed ? "FAIL" : "ok", id, runs, missed, limit, least, most);
        failures += missed > 0;
    }
    std::printf("race routes: %d races, %d failed\n", races, failures);
    return failures ? 1 : 0;
} catch (const std::exception& e) { std::fprintf(stderr, "race routes test: %s\n", e.what()); return 1; }
