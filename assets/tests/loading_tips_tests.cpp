// SPDX-License-Identifier: GPL-3.0-only
// ==== loading tips ==== the loading screen's module choice (TU3 sub_82608598, research/BUGFIX_NOV20.md section 8) and, with the
// user's db.big, the Coach Frank / hint texts (tips_loader / default).
// Usage: skate3_loading_tips_tests [GAME_DATA_DIR]
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/loading_screen.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <random>
#include <set>

using namespace skate3::assets;
namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL %s\n", what); } }
int one_hot(const LoadingModulePicker& p) {
    int n = 0, at = -1;
    for (int i = 0; i < LoadingModulePicker::kModules; ++i) if (p.picked[static_cast<std::size_t>(i)]) { ++n; at = i; }
    return n == 1 ? at : -1;
}
}

int main(int argc, char** argv) {
    const std::array<bool, 6> offline{true, true, true, false, false, false}; // Coach Frank, Stats (the profile has stats), Hint
    for (std::uint32_t seed = 1; seed <= 50; ++seed) {
        std::mt19937 rng(seed);
        LoadingModulePicker p;
        std::set<int> first_three;
        int previous = -1;
        bool ok_one_hot = true, ok_no_repeat = true, ok_offline = true;
        for (int load = 0; load < 40; ++load) {
            p.enter();
            const int m = p.pick(offline, static_cast<std::uint32_t>(rng()));
            if (one_hot(p) != m) ok_one_hot = false;
            if (m == previous) ok_no_repeat = false;
            if (m < 0 || m > 2) ok_offline = false;
            if (load < 3) first_three.insert(m);
            previous = m;
        }
        check(ok_one_hot, "exactly one module flag per pick, the one returned");
        check(ok_no_repeat, "never the previous module while another is available");
        check(ok_offline, "offline only Coach Frank, Stats and Hint");
        check(first_three == std::set<int>{0, 1, 2}, "the first three loads show each offline module once");
        check(p.count[0] + p.count[1] + p.count[2] == 40 && p.count[3] == 0, "the counters count the shows");
    }
    { // no stats: Coach Frank and Hint alternate; a single available module repeats (bucket D)
        LoadingModulePicker p;
        int previous = -1; bool alternate = true;
        for (std::uint32_t r = 0; r < 20; ++r) { p.enter(); const int m = p.pick({true, false, true, false, false, false}, r * 7919u); if (m == previous || (m != 0 && m != 2)) alternate = false; previous = m; }
        check(alternate, "without stats Coach Frank and Hint alternate");
        LoadingModulePicker q;
        q.pick({false, false, true, false, false, false}, 3u);
        check(q.pick({false, false, true, false, false, false}, 5u) == 2, "the only available module is picked again");
        check(q.pick({false, false, false, false, false, false}, 5u) == -1 && one_hot(q) == -1, "nothing available: every native false");
    }
    { // within one load (re-picks every 9.5 s): a module picked this OnEnter is bucket C, after the never-shown ones
        LoadingModulePicker p;
        p.enter();
        const int a = p.pick(offline, 0u), b = p.pick(offline, 0u), c = p.pick(offline, 0u);
        check(a != b && b != c && a != c, "one long load cycles through all three before repeating");
    }
    if (argc > 1 && argv[1][0]) {
        const std::filesystem::path db_big = std::filesystem::path(argv[1]) / "big" / "db.big";
        if (std::filesystem::exists(db_big)) {
            const auto tips = read_loading_tips(load_attrib_database(db_big));
            std::printf("LOADING_TIPS coach_frank=%zu hints=%zu\n", tips.coach_frank.size(), tips.hints.size());
            check(tips.coach_frank.size() == 20, "tips_loader/default: 20 Coach Frank lines");
            check(std::all_of(tips.coach_frank.begin(), tips.coach_frank.end(), [](const std::string& s) { return s.rfind("ID_TIPS_COACHFRANK_", 0) == 0; }),
                  "Coach Frank ids are ID_TIPS_COACHFRANK_n");
            check(tips.hints.size() == 31, "tips_loader/default: 31 hints");
            check(!tips.hints.empty() && tips.hints.front().first.rfind("ID_HINTS_TITLE_", 0) == 0 && tips.hints.front().second.rfind("ID_HINTS_TEXT_", 0) == 0,
                  "hints are (ID_HINTS_TITLE_n, ID_HINTS_TEXT_n)");
        } else std::puts("SKIP the db.big texts (no game data)");
    }
    std::puts(failures ? "FAILED" : "All loading tips checks passed");
    return failures ? 1 : 0;
}
