// Tests of the RWAC Iir2, Pan2D1, DelayLine, Delay, ReverbModel1 and FrequencyShiftSsb ports: the
// #[cfg(test)] tests of skate2-audio `rwac/plugins/iir2.rs` and `rwac/plugins/reverb_model1.rs`
// (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). pan2d.rs, delay_line.rs, delay.rs and
// frequency_shift_ssb.rs have no tests; their headers are included so they compile here.
//
// The cross-check below runs every plug-in of these files over fixed inputs and attribute changes
// and compares an FNV-1a hash of each frame's output bits (plus the voice decay, latency and decay
// samples) with the hash Wispp's Rust code gives for the same run: the expected values were made by
// building skate2-audio's own iir2.rs, pan2d.rs, delay_line.rs, delay.rs, reverb_model1.rs and
// frequency_shift_ssb.rs (with its math.rs, kernels.rs, mixer.rs) unmodified into a harness.
// `plugins2_tests --frames` prints the per-frame hashes in that harness's format for diffing.
#include "../delay_line.hpp"
#include "../plugins/delay.hpp"
#include "../plugins/frequency_shift_ssb.hpp"
#include "../plugins/iir2.hpp"
#include "../plugins/pan2d.hpp"
#include "../plugins/reverb_model1.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

namespace {

namespace rwac = skate3::viewer::audio::rwac;

int g_failures = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

// iir2.rs tests: |H(e^jw)| of the biquad.
double magnitude(const rwac::Coefficients& c, float w_in) {
    const double w = static_cast<double>(w_in);
    const double b0 = c.b0, b1 = c.b1, b2 = c.b2;
    const double a1 = c.a1, a2 = c.a2;
    const double nr = b0 + b1 * std::cos(w) + b2 * std::cos(2.0 * w);
    const double ni = -(b1 * std::sin(w) + b2 * std::sin(2.0 * w));
    const double dr = 1.0 + a1 * std::cos(w) + a2 * std::cos(2.0 * w);
    const double di = -(a1 * std::sin(w) + a2 * std::sin(2.0 * w));
    return std::hypot(nr, ni) / std::hypot(dr, di);
}

// iir2.rs `peaking_cuts_its_band_to_the_gain_and_passes_the_rest`.
void peaking_cuts_its_band_to_the_gain_and_passes_the_rest() {
    const float w = rwac::omega(4500.f, 48000.f);
    const auto c = rwac::Coefficients::peaking(w, 0.1f, 20.f);
    CHECK(std::fabs(magnitude(c, w) - 0.1) < 1e-3);
    CHECK(std::fabs(magnitude(c, 0.f) - 1.0) < 1e-3);
    CHECK(std::fabs(magnitude(c, 3.f) - 1.0) < 1e-2);
}

// reverb_model1.rs `primes_match_the_table`.
void primes_match_the_table() {
    const auto primes = rwac::reverb_model1::primes();
    CHECK(primes.size() == 0x674);
    const std::array<float, 5> first{2.f, 3.f, 5.f, 7.f, 11.f};
    for (std::size_t i = 0; i < first.size(); ++i) CHECK(primes[i] == first[i]);
    CHECK(primes[0x673] == 13999.f);
}

// reverb_model1.rs `comb_lengths_are_rising_primes`.
void comb_lengths_are_rising_primes() {
    using namespace rwac::reverb_model1;
    float size = 45.f;
    const auto distances = calculate_comb_distances(size);
    std::array<std::int32_t, COMBS> delays{};
    calculate_comb_delays(distances, delays, DEFAULT_RATE);
    for (std::size_t i = 0; i + 1 < delays.size(); ++i) CHECK(delays[i] < delays[i + 1]);
    CHECK(delays[0] > rwac::as_i32(36.f * SECONDS_PER_METRE * DEFAULT_RATE));
}

// --- Bit-exact cross-check against the Rust reference ---------------------------------------------

struct Rng {
    std::uint32_t state;
    std::uint32_t next() {
        std::uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }
    float sample() { return static_cast<float>(next() >> 8) * (1.f / 16777216.f) * 2.f - 1.f; }
};

struct Fnv {
    std::uint64_t value{0xcbf29ce484222325ull};
    void word(std::uint32_t w) {
        for (int b = 0; b < 4; ++b) {
            value ^= (w >> (8 * b)) & 0xFFu;
            value *= 0x00000100000001b3ull;
        }
    }
    void sample(float v) { word(std::bit_cast<std::uint32_t>(v)); }
};

enum class Kind { HighPass, LowPass, HighShelf, Peaking, Pan, Delay, Reverb, Fss };
struct Event {
    std::size_t frame;
    std::size_t index;
    float value;
};
struct Scenario {
    const char* name;
    Kind kind;
    std::uint8_t inputs;
    std::uint8_t outputs;
    std::optional<std::array<float, 3>> ctor;
    bool timer;
    std::size_t disc_every;
    std::size_t frames;
    std::uint32_t seed;
    std::vector<Event> events;
    std::uint64_t expected;
};

// Generated with the Rust harness's table (same seeds, events and frame counts).
const std::vector<Event> kPanEvents{{1, 0, 30.f}, {1, 1, 0.5f}, {4, 0, -75.f}, {4, 2, 0.3f}, {8, 1, 1.5f},
                                     {8, 3, 20.f}, {12, 0, 170.f}, {12, 4, 0.5f}, {15, 5, 0.8f}, {15, 6, 0.4f},
                                     {18, 1, 0.f}, {21, 0, -120.f}, {21, 1, 0.9f}, {21, 2, 0.7f}, {24, 7, 60.f},
                                     {27, 8, 150.f}, {30, 1, 0.2f}, {30, 3, -45.f}, {33, 0, 90.f}};
const std::vector<Event> kReverbEvents{{2, 0, 1.5f}, {30, 1, 30.f}, {55, 2, 0.5f}, {75, 0, 0.f}, {78, 0, 2.f},
                                        {95, 1, 6.f}, {105, 0, 0.2f}, {110, 2, 1.f}};
const std::vector<Scenario> kScenarios{
    {"hp6", Kind::HighPass, 6, 6, std::nullopt, false, 0, 40, 11u,
     {{5, 0, 200.f}, {15, 0, 3000.f}, {20, 0, 0.f}, {25, 0, 30000.f}, {32, 0, 1000.5f}},
     0xb1b7763e1c181e27ull},
    {"lp2", Kind::LowPass, 2, 2, std::nullopt, false, 0, 40, 12u,
     {{5, 0, 500.f}, {15, 0, 12000.f}, {22, 0, 50.f}, {30, 0, 96000.f}, {34, 0, 8000.f}},
     0xf9b1c2879208b796ull},
    {"hs2", Kind::HighShelf, 2, 2, std::nullopt, false, 0, 32, 13u,
     {{4, 0, 3000.f}, {4, 1, 0.25f}, {12, 1, 1.f}, {16, 0, 6000.f}, {16, 1, 4.f}, {24, 0, 10.f}, {24, 1, 0.5f}},
     0xca1416ad24b14942ull},
    {"pk2", Kind::Peaking, 2, 2, std::nullopt, false, 0, 32, 14u,
     {{3, 0, 4500.f}, {3, 1, 0.1f}, {3, 2, 20.f}, {10, 2, 50.f}, {15, 0, 100.f}, {15, 1, 3.f}, {15, 2, 0.1f},
      {22, 1, 1.f}, {26, 0, 20000.f}, {26, 1, 0.5f}, {26, 2, 2.f}},
     0xbc577111795282b2ull},
    {"pan_1_2", Kind::Pan, 1, 2, std::nullopt, false, 7, 36, 21u,
     kPanEvents,
     0x1f81e9053f9caf9aull},
    {"pan_1_6", Kind::Pan, 1, 6, std::nullopt, false, 7, 36, 22u,
     kPanEvents,
     0x4cd4dd6ec07f317cull},
    {"pan_2_6", Kind::Pan, 2, 6, std::array<float, 3>{30.f, 110.f, 1.f}, false, 7, 36, 23u,
     kPanEvents,
     0x0cf2b012d0e3053full},
    {"pan_6_6", Kind::Pan, 6, 6, std::nullopt, false, 7, 36, 24u,
     kPanEvents,
     0xf126b00b3f88b8c6ull},
    {"pan_4_4", Kind::Pan, 4, 4, std::array<float, 3>{45.f, 135.f, 0.f}, false, 7, 36, 25u,
     kPanEvents,
     0x31acae57d0852299ull},
    {"pan_2_4", Kind::Pan, 2, 4, std::nullopt, false, 7, 36, 26u,
     kPanEvents,
     0x076fe96fd4e52306ull},
    {"pan_5_6", Kind::Pan, 5, 6, std::array<float, 3>{40.f, 120.f, 2.f}, false, 7, 36, 27u,
     kPanEvents,
     0xe848d99756acec9eull},
    {"pan_2_2", Kind::Pan, 2, 2, std::nullopt, false, 7, 36, 28u,
     kPanEvents,
     0x0384ffc824b188f4ull},
    {"pan_4_6", Kind::Pan, 4, 6, std::array<float, 3>{45.f, 135.f, 3.f}, false, 7, 36, 29u,
     kPanEvents,
     0x3951bc5c03f6e25dull},
    {"delay2", Kind::Delay, 2, 2, std::array<float, 3>{0.05f, 0.f, 0.f}, true, 0, 60, 31u,
     {{2, 0, 0.01f}, {2, 1, 0.5f}, {10, 0, 0.0105f}, {12, 1, -0.7f}, {16, 0, 0.0101f}, {20, 1, 1.5f},
      {22, 0, 0.002f}, {28, 0, 0.1f}, {30, 1, 0.f}, {35, 1, 0.3f}, {40, 0, 0.f}, {42, 0, 0.003f},
      {50, 0, 0.0045f}, {55, 1, -0.99f}},
     0xf591e9d149479f00ull},
    {"delay1_none", Kind::Delay, 1, 1, std::nullopt, true, 0, 30, 32u,
     {{1, 0, 0.004f}, {1, 1, 0.25f}, {8, 0, 0.02f}, {15, 1, -0.5f}, {20, 0, 0.001f}},
     0x2cd11370557a3f52ull},
    {"rev_1_1", Kind::Reverb, 1, 1, std::array<float, 3>{2.f, 0.f, 0.f}, true, 0, 120, 41u,
     kReverbEvents,
     0x267567cdf6a4b663ull},
    {"rev_1_2", Kind::Reverb, 1, 2, std::nullopt, true, 0, 120, 42u,
     kReverbEvents,
     0x9ced45eb5c6ffc1bull},
    {"rev_1_4", Kind::Reverb, 1, 4, std::array<float, 3>{45.f, 0.f, 0.f}, true, 0, 120, 43u,
     kReverbEvents,
     0xdf5b1c9ec62a0879ull},
    {"rev_1_6", Kind::Reverb, 1, 6, std::array<float, 3>{10.f, 0.f, 0.f}, true, 0, 120, 44u,
     kReverbEvents,
     0xb906fab6ae8c7cf6ull},
    {"rev_1_3", Kind::Reverb, 1, 3, std::array<float, 3>{15.f, 0.f, 0.f}, true, 0, 120, 45u,
     kReverbEvents,
     0x61ffac31c517f841ull},
    {"rev_2_2", Kind::Reverb, 2, 2, std::array<float, 3>{120.f, 0.f, 0.f}, true, 0, 120, 46u,
     kReverbEvents,
     0x251d7b0138383eb7ull},
    {"fss", Kind::Fss, 1, 1, std::array<float, 3>{0.f, 0.f, 0.f}, false, 0, 40, 51u,
     {{0, 0, 50.f}, {10, 0, -120.5f}, {20, 0, 1000.f}, {30, 0, 0.f}},
     0xb8bd293481a28593ull},
};

std::unique_ptr<rwac::PlugIn> make_plugin(const Scenario& s, rwac::VoiceCore& core) {
    const float c0 = s.ctor ? (*s.ctor)[0] : 0.f;
    switch (s.kind) {
    case Kind::HighPass: return std::make_unique<rwac::PassIir2>(core, true, s.inputs, s.outputs);
    case Kind::LowPass: return std::make_unique<rwac::PassIir2>(core, false, s.inputs, s.outputs);
    case Kind::HighShelf: return std::make_unique<rwac::HighShelfIir2>(core, s.inputs, s.outputs);
    case Kind::Peaking: return std::make_unique<rwac::PeakingIir2>(core, s.inputs, s.outputs);
    case Kind::Pan: return std::make_unique<rwac::Pan2D1>(s.inputs, s.outputs, s.ctor);
    case Kind::Delay: return std::make_unique<rwac::Delay>(s.inputs, s.outputs, s.ctor ? std::optional<float>(c0) : std::nullopt);
    case Kind::Reverb: return std::make_unique<rwac::ReverbModel1>(s.inputs, s.outputs, s.ctor ? std::optional<float>(c0) : std::nullopt);
    case Kind::Fss: return rwac::FrequencyShiftSsb::create(core, c0, s.inputs, s.outputs);
    }
    return nullptr;
}

std::uint64_t run_scenario(const Scenario& s, bool print_frames) {
    rwac::VoiceCore core{};
    auto plugin = make_plugin(s, core);
    if (!plugin) return 0;
    rwac::Mixer mixer;
    // The plug-ins here never touch the sub mixes or XMA contexts; the references only fill Services.
    alignas(std::max_align_t) static unsigned char unused[16]{};
    std::vector<float> dac(rwac::FRAME_SAMPLES * rwac::MASTER_CHANNELS, 0.f);
    bool dac_start = false;
    rwac::Services services{mixer, *reinterpret_cast<rwac::SubMixArena*>(unused), *reinterpret_cast<rwac::XmaContextPool*>(unused), 0.0,
                            dac, dac_start};
    Rng rng{s.seed};
    Fnv total;
    for (std::size_t f = 0; f < s.frames; ++f) {
        for (const auto& e : s.events)
            if (e.frame == f) plugin->base.attributes[e.index] = static_cast<double>(e.value);
        for (std::size_t c = 0; c < s.inputs; ++c)
            for (auto& v : mixer.current(c)) v = rng.sample();
        const bool discontinuity = s.disc_every != 0 && f % s.disc_every == 0;
        if (s.timer) plugin->timer(core, services);
        plugin->process(core, services, discontinuity);
        Fnv frame;
        for (std::size_t c = 0; c < s.outputs; ++c)
            for (const float v : mixer.current(c)) {
                frame.sample(v);
                total.sample(v);
            }
        for (const float v : {core.decay_samples, plugin->base.latency_samples, plugin->base.decay_samples}) {
            frame.sample(v);
            total.sample(v);
        }
        if (print_frames) std::printf("%s %zu %016llx\n", s.name, f, static_cast<unsigned long long>(frame.value));
    }
    if (print_frames) std::printf("%s total %016llx\n", s.name, static_cast<unsigned long long>(total.value));
    return total.value;
}

void plugins_match_the_rust_reference(bool print_frames) {
    for (const auto& s : kScenarios) {
        const std::uint64_t got = run_scenario(s, print_frames);
        if (got != s.expected) {
            std::printf("FAIL %s: hash %016llx, Rust %016llx\n", s.name, static_cast<unsigned long long>(got),
                        static_cast<unsigned long long>(s.expected));
            ++g_failures;
        }
    }
}

// frequency_shift_ssb.rs `FrequencyShiftSsb::new`: the band-pass constructor (1.0) is refused.
void frequency_shift_ssb_refuses_the_band_pass() {
    rwac::VoiceCore core{};
    CHECK(rwac::FrequencyShiftSsb::create(core, 1.f, 1, 1) == nullptr);
    CHECK(core.decay_samples == 0.f);
    CHECK(rwac::FrequencyShiftSsb::create(core, 0.f, 1, 1) != nullptr);
    CHECK(core.decay_samples == 690.f);
}

} // namespace

int main(int argc, char** argv) {
    const bool print_frames = argc > 1 && std::strcmp(argv[1], "--frames") == 0;
    peaking_cuts_its_band_to_the_gain_and_passes_the_rest();
    primes_match_the_table();
    comb_lengths_are_rising_primes();
    frequency_shift_ssb_refuses_the_band_pass();
    plugins_match_the_rust_reference(print_frames);
    if (g_failures != 0) {
        std::printf("plugins2_tests: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("plugins2_tests: all checks passed\n");
    return 0;
}
