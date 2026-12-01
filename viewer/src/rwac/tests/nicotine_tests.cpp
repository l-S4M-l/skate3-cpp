// Tests for the Nicotine port: the `#[cfg(test)]` tests of skate2-audio `nicotine/shape.rs` (Wispp's
// Skate 2 Rust port, GPL-3.0; license retained in docs/licenses/skate-audio-reference-GPL-3.0.txt),
// ported one for one (`map.rs` and `mod.rs` have none). With a MixMapSK8.mxb path as the first
// argument it also builds that map and checks a few things the Skate 3 file must give (port-side
// smoke test, not from the Rust).
//
// Plain main(); exits nonzero on any failure.
#include "../nicotine/nicotine.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

namespace {

using namespace skate3::viewer::audio::rwac::nicotine;

int failures = 0;

#define CHECK_EQ(a, b)                                                                                            \
    do {                                                                                                          \
        const auto check_a_ = (a);                                                                                \
        const auto check_b_ = (b);                                                                                \
        if (!(check_a_ == check_b_)) {                                                                            \
            std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, static_cast<long long>(check_a_), \
                        static_cast<long long>(check_b_));                                                        \
            ++failures;                                                                                           \
        }                                                                                                         \
    } while (0)

#define CHECK_EQ_F(a, b)                                                                                         \
    do {                                                                                                         \
        const float check_a_ = (a);                                                                              \
        const float check_b_ = (b);                                                                              \
        if (!(check_a_ == check_b_)) {                                                                           \
            std::printf("FAIL %s:%d: %s == %s (%.9g vs %.9g)\n", __FILE__, __LINE__, #a, #b, static_cast<double>(check_a_), \
                        static_cast<double>(check_b_));                                                          \
            ++failures;                                                                                          \
        }                                                                                                        \
    } while (0)

#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

// shape.rs `q15_db_round_trip_ends`
void q15_db_round_trip_ends() {
    CHECK_EQ(q15_to_db(0), -10000);
    CHECK_EQ(q15_to_db(0x8000), -10000);
    CHECK_EQ(q15_to_db(0x7FFF), Q15_TO_DB[511] - 602);
    CHECK_EQ(q15_to_db(1), Q15_TO_DB[511] - 9030);
    CHECK_EQ(db_to_q15(0), DB_TO_Q15[601]);
    CHECK_EQ(db_to_q15(-602), DB_TO_Q15[601] >> 1);
    CHECK_EQ(db_to_q15(-10000), 0);
}

// shape.rs `mirrored_curves`
void mirrored_curves() {
    for (const std::int32_t q : {0, 1, 100, 0x3FFF, 0x4000, 0x7FFE, 0x7FFF}) {
        CHECK_EQ(curve_output(9, q), q);
        CHECK_EQ(curve_output(1, q), curve_output(0, 0x7FFF - q));
        CHECK_EQ(curve_output(5, q), curve_output(4, 0x7FFF - q));
    }
    CHECK_EQ(curve_output(0, 0x7FFF), 0);
    CHECK_EQ(curve_output(10, 5), 0);
}

// shape.rs `pitch_octaves`
void pitch_octaves() {
    CHECK_EQ_F(pitch_mult_from_cents(0), 1.0f);
    CHECK_EQ_F(pitch_mult_from_cents(1200), 2.0f);
    CHECK_EQ_F(pitch_mult_from_cents(-1200), 0.5f);
    CHECK_EQ(int_pitch_mult_from_cents(0), 4096);
}

// Port-side: every DMixIO exists; the state counts the C++ viewer's old evaluator uses for TU3.
struct AllConnected final : MixerHost {
    std::int32_t state_count(std::size_t state) override {
        constexpr std::int32_t counts[] = {1, 2, 1, 10, 4, 15, 5, 5, 5, 3, 3, 0, 5, 7};
        return state < std::size(counts) ? counts[state] : 0;
    }
    bool connect_dmixio(std::uint32_t) override { return true; }
};

void retail_map_smoke(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::printf("FAIL: cannot open %s\n", path);
        ++failures;
        return;
    }
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    AllConnected host;
    DynamicMixer mixer;
    mixer.init_map(bytes, 14, host);
    CHECK(mixer.map() != nullptr);
    MixMap& map = *mixer.map_mut();
    const auto master = map.dmixio(0x4000'0020u);
    CHECK(master.has_value());
    if (!master) return;
    CHECK(map.has_output(*master));
    for (std::size_t input = 1; input <= 4; ++input) map.set_input(*master, input, 32767);
    for (int frame = 0; frame < 5; ++frame) mixer.process_mix_map(1.0f / 60.0f);
    // The Master object's first volume output is a Q15 gain.
    const std::int32_t level = map.output(*master, 0, PresetType::Volume);
    CHECK(level >= 0 && level <= 0x7FFF);
    std::printf("retail map: Master output 0 = %d\n", level);
    // `master_objects` reads every state's master channels whole.
    for (std::size_t state = 0; state < 14; ++state) {
        if (state == 11) continue;  // OBJECTINSTANCE has no master channels
        CHECK(master_objects(bytes, state).has_value());
    }
}

} // namespace

int main(int argc, char** argv) {
    q15_db_round_trip_ends();
    mirrored_curves();
    pitch_octaves();
    if (argc > 1) retail_map_smoke(argv[1]);
    if (failures != 0) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("nicotine tests passed\n");
    return 0;
}
