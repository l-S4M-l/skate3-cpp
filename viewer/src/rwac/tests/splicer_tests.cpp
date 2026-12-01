// Tests of the Splicer, the RenderWare random generator, the SPLC reader and the GrainPlayer port.
// C++ port of the #[cfg(test)] tests of skate2-audio `splicer.rs` and `random.rs` (Wispp's Skate 2 Rust
// port, GPL-3.0; license retained in docs/licenses/skate-audio-reference-GPL-3.0.txt). `formats/splc.rs`
// and `grain_player.rs` have no tests; their headers are compiled here.
#include "../formats/splc.hpp"
#include "../grain_player.hpp"
#include "../random.hpp"
#include "../splicer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace skate3::viewer::audio::rwac {
// Test access to `RwRandom::seed` (the Rust test reads the private field in its module).
struct RwRandomTestAccess {
    static const std::array<std::uint32_t, 6>& seed(const RwRandom& random) { return random.seed; }
};
} // namespace skate3::viewer::audio::rwac

namespace {

using namespace skate3::viewer::audio::rwac;

int failures = 0;

#define CHECK(cond, ...)                                                                                   \
    do {                                                                                                   \
        if (!(cond)) {                                                                                     \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s ", __FILE__, __LINE__, #cond);                  \
            std::fprintf(stderr, "" __VA_ARGS__);                                                          \
            std::fprintf(stderr, "\n");                                                                    \
            ++failures;                                                                                    \
        }                                                                                                  \
    } while (0)

// splicer.rs tests

void history_selection_uses_each_half_without_repeats() {
    CrtRand rand{};
    std::uint32_t history = 0x1'0000;
    std::vector<std::uint8_t> picks;
    for (int i = 0; i < 9; ++i) picks.push_back(splicer_detail::generate_random_index(rand, 3, 2, history));
    CHECK(picks[0] == 0);
    std::vector<std::uint8_t> second(picks.begin() + 1, picks.begin() + 3);
    std::sort(second.begin(), second.end());
    CHECK((second == std::vector<std::uint8_t>{1, 2}));
    CHECK(picks[3] == 0);
}

void sequential_selection_counts_from_the_history() {
    CrtRand rand{};
    std::uint32_t history = 0x1'0000;
    std::vector<std::uint8_t> picks;
    for (int i = 0; i < 4; ++i) picks.push_back(splicer_detail::generate_random_index(rand, 2, 1, history));
    CHECK((picks == std::vector<std::uint8_t>{1, 0, 1, 0}));
}

void curves_span_zero_to_one() {
    // SPLICER_HALF_PI is 1.5707951, a little short of pi/2, so the ends miss by up to 2.5e-6.
    for (std::uint8_t kind = 0; kind < 5; ++kind) {
        CHECK(std::fabs(curve(kind, 0.0f)) < 3e-6f, "%u", static_cast<unsigned>(kind));
        CHECK(std::fabs(curve(kind, 1.0f) - 1.0f) < 3e-6f, "%u", static_cast<unsigned>(kind));
    }
    CHECK(curve(2, 0.25f) == 0.25f);
    CHECK(curve(2, 2.0f) == 1.0f);
    CHECK(curve(2, -1.0f) == 0.0f);
    const float c = splicer_detail::xm_vector_cos(0.5f);
    CHECK(std::fabs(c - std::cos(0.5f)) < 1e-6f);
}

// random.rs tests

void seed_zero_matches_the_static_array() {
    const RwRandom random(0);
    const std::array<std::uint32_t, 6> expected{0xF22D0E56u, 0x883126E9u, 0xC624DD2Fu, 0x0702C49Cu, 0x9E353F7Du, 0x6FDF3B64u};
    CHECK(RwRandomTestAccess::seed(random) == expected);
}

} // namespace

int main() {
    history_selection_uses_each_half_without_repeats();
    sequential_selection_counts_from_the_history();
    curves_span_zero_to_one();
    seed_zero_matches_the_static_array();
    if (failures != 0) {
        std::fprintf(stderr, "splicer_tests: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("splicer_tests: 4 tests passed\n");
    return 0;
}
