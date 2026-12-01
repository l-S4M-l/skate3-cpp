// ==== trick analyzer ==== trick_analyzer.hpp (research/TRICK_ANALYZER.md). Always: the SetTrick quad list (8266B560), the
// trail sampler (82694260: start index, 5-tap mean with clamped ends, the "still" stop, the 200 cap), the 16 match slots and
// the resets of GameInputManager (826962D8 / 82696030 / 82694A30). With the game's data folder (argv[1]): the trail colour
// read from db.big at run time (player_tool_colours.trick_analyzer_user_gesture = 248, 148, 28).
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/trick_analyzer.hpp"
#include <bit>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

using namespace skate3::assets;
namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}
bool close_to(float a, float b, float e = 1e-5f) { return std::fabs(a - b) <= e; }
using V2 = std::array<float, 2>;
} // namespace

int main(int argc, char** argv) {
    try {
        { // SetTrick: newest first in, oldest first out; x * 50 -+ 2, y * 50; strip-ordered first quad, then reversed pairs
            const std::vector<V2> s{{0.f, -1.f}, {0.5f, 0.f}, {1.f, 0.5f}}; // newest .. oldest
            const auto q = trick_analyzer_quads(s);
            check(q.size() == 8, "4 * 3 - 4 vertices");
            const float want[8][2] = {{48.f, 25.f}, {52.f, 25.f}, {23.f, 0.f}, {27.f, 0.f}, {27.f, 0.f}, {23.f, 0.f}, {-2.f, -50.f}, {2.f, -50.f}};
            for (std::size_t i = 0; i < q.size() && i < 8; ++i)
                check(close_to(q[i][0], want[i][0]) && close_to(q[i][1], want[i][1]) && q[i][2] == 0.f && q[i][3] == 1.f,
                      "quad vertex " + std::to_string(i));
            check(trick_analyzer_quads(std::vector<V2>{{1.f, 1.f}}).empty(), "one sample: no list");
        }
        { // 82694260: start = max(now - 2, match) - match; 5-tap mean with indices clamped to [start, end - 1]
            std::deque<V2> h;
            for (int i = 0; i < 12; ++i) h.push_back({static_cast<float>(i) * 0.1f, static_cast<float>(-i) * 0.05f}); // index 0 = newest
            const auto t = TrickAnalyzerInput::trail(h, 105, 100); // start 3
            check(t.size() == 9, "trail covers indices 3 .. 11 (" + std::to_string(t.size()) + ")");
            if (t.size() == 9) {
                // index 3: taps 3, 3, 3, 4, 5 (the lower ones clamp to the start)
                const float x3 = ((((0.3f + 0.3f) + 0.3f) + 0.4f) + 0.5f) * 0.2f;
                check(close_to(t[0][0], x3), "first output clamps below the start");
                const float x6 = ((((0.5f + 0.4f) + 0.6f) + 0.7f) + 0.8f) * 0.2f; // index 6: ((x5 + x4) + x6) + x7) + x8
                check(close_to(t[3][0], x6), "middle output is the 5-tap mean in TU3's add order");
                const float x11 = ((((1.0f + 0.9f) + 1.1f) + 1.1f) + 1.1f) * 0.2f;
                check(close_to(t[8][0], x11), "last output clamps above the end");
            }
            check(TrickAnalyzerInput::trail(h, 101, 100).size() == 12, "now - 2 below the match tick: start at the match");
        }
        { // the stop: the 5th raw sample within 0.01 of the previous one (both axes, the first against (0, 0), never reset)
            std::deque<V2> h{{0.5f, 0.5f}, {0.5f, 0.5f}, {0.f, -1.f}, {0.f, -1.f}, {0.f, -1.f}, {0.f, -1.f}, {0.f, 0.f}, {0.f, 0.f}};
            const auto t = TrickAnalyzerInput::trail(h, 2, 0); // start 0
            // still counts at indices 1, 3, 4, 5 (4), the 5th at 7: outputs for 0..6
            check(t.size() == 7, "stops on the 5th still sample (" + std::to_string(t.size()) + ")");
            std::deque<V2> zero(30, V2{0.f, 0.f});
            check(TrickAnalyzerInput::trail(zero, 2, 0).size() == 4, "a centred stick: 4 outputs, then the 5th still sample");
        }
        { // the cap: 200 history samples at most
            std::deque<V2> h;
            for (int i = 0; i < 300; ++i) h.push_back({std::sin(static_cast<float>(i)), std::cos(static_cast<float>(i))});
            check(TrickAnalyzerInput::trail(h, 2, 0).size() == 200, "at most 200 samples");
        }
        { // slots, the trick-begun lookup, the reset on a new match while a trail is pending and the 180-tick clear
            const auto maps = [](std::string_view g, std::string_view t) { return g == "Kickflip" && (t == "kickflip" || t == "heelflip"); };
            TrickAnalyzerInput in;
            const std::vector<std::string> none, kickflip{"Kickflip"}, ollie{"Ollie"};
            for (int i = 0; i < 20; ++i) in.tick({0.f, 0.f}, none, true);
            in.tick({0.f, 1.f}, none, true);
            in.tick({0.5f, 0.2f}, ollie, true);    // slot 0: Ollie
            in.tick({-0.6f, -0.8f}, kickflip, true); // slot 1: Kickflip
            in.tick({-0.6f, -0.8f}, none, true);
            check(!in.trick_begun("ollie", maps, true), "no slot maps to the ollie here");
            check(!in.trick_begun("kickflip", maps, false), "analyzer off: nothing");
            const auto t = in.trick_begun("kickflip", maps, true);
            check(t && !t->empty() && in.pending(), "kickflip: a trail from the Kickflip slot, pending");
            check(in.trick_begun("heelflip", maps, true)->size() > t->size(), "a second begun trick appends to the same trail");
            int resets = 0;
            for (int i = 0; i < 180; ++i) resets += in.tick({0.f, 0.f}, none, true) ? 1 : 0;
            check(resets == 0 && in.pending(), "180 ticks pending");
            check(in.tick({0.f, 0.f}, none, true) && !in.pending(), "then the reset");
            check(!in.trick_begun("kickflip", maps, true), "the reset cleared the slots");
            in.tick({0.f, 0.f}, kickflip, true);
            check(in.trick_begun("kickflip", maps, true).has_value(), "a new match fills slot 0 again");
            check(in.tick({0.f, 0.f}, ollie, true) && !in.pending(), "a match while a trail is pending resets first");
            TrickAnalyzerInput off;
            off.tick({0.f, 0.f}, kickflip, false);
            check(!off.trick_begun("kickflip", maps, true), "matches are not stored while the analyzer is off");
            TrickAnalyzerInput full;
            for (int i = 0; i < 16; ++i) full.tick({0.f, 0.f}, ollie, true);
            full.tick({0.f, 0.f}, kickflip, true);
            check(!full.trick_begun("kickflip", maps, true), "a 17th match is dropped (16 slots)");
        }
        if (argc > 1 && argv[1][0]) { // the colour TrickAnalyzerHUD reads in its constructor (82669700)
            const std::filesystem::path data = argv[1];
            if (std::filesystem::exists(data / "big" / "db.big")) {
                const auto db = load_attrib_database(data / "big" / "db.big");
                const auto* c = db.find_collection(0x0058105591BB96CBull, 0x9C94534A5628B11Full);
                check(c != nullptr, "player_tool_colours.trick_analyzer_user_gesture in db.big");
                if (c) {
                    const auto f = db.resolve_field(*c, 0x5CCF6D6EB3511F3Dull);
                    check(f && f->value && f->value->raw.size() >= 12, "its Vector3 colour");
                    if (f && f->value && f->value->raw.size() >= 12) {
                        float rgb[3]{};
                        for (std::size_t k = 0; k < 3; ++k) {
                            const auto* p = f->value->raw.data() + 4 * k;
                            rgb[k] = std::bit_cast<float>(std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | std::uint32_t(p[3]));
                        }
                        check(rgb[0] == 248.f && rgb[1] == 148.f && rgb[2] == 28.f, "colour 248, 148, 28");
                    }
                }
            } else std::printf("trick_analyzer_tests: no db.big under %s, colour check skipped\n", data.string().c_str());
        }
    } catch (const std::exception& e) {
        std::printf("FAIL exception %s\n", e.what());
        ++failures;
    }
    std::printf("trick_analyzer_tests: %s\n", failures ? "FAILED" : "passed");
    return failures ? 1 : 0;
}
