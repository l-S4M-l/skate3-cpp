// `rw::audio::core::ReverbModel1` (`CreateInstance` 0x82bfeba8, `Process` 0x82bf99e8,
// `RwacTimerClient` 0x82bf9428): six low-pass comb filters (`CombFilterUnoptimized` 0x82bd9a00)
// summed, then one all-pass per output pair (`AllPassFilterFunc` 0x82bd8b68). Attribute 0 is
// the reverb time, 1 the space size (comb lengths), 2 the brightness.
//
// A changed attribute is configured over three frames: `ConfigModelProcSide` 0x82bf9508
// recomputes after the frame (state 1 to 2), the timer's `ConfigureModel` 0x82bf11b0 applies the
// gains and lengths (to 3), and the next `Process` books the latency and decay (to 4).
// C++ port of skate2-audio `rwac/plugins/reverb_model1.rs` (Wispp's Skate 2 Rust port, GPL-3.0;
// license retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../delay_line.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace skate3::viewer::audio::rwac {

// The module-private items of reverb_model1.rs.
namespace reverb_model1 {

inline constexpr std::size_t COMBS = 6;
// `__real_3e2aaaab`: each comb's share of the sum.
inline constexpr float COMB_SCALE = std::bit_cast<float>(0x3E2AAAABu);
// `G1_SAMPLERATES` and the reciprocals of their spacings (`__real_388bcf65`, `__real_3827c5ac`).
inline constexpr std::array<float, 3> G1_RATES{10000.f, 25000.f, 50000.f};
inline constexpr float G1_LOW_SPACING = std::bit_cast<float>(0x388BCF65u);
inline constexpr float G1_HIGH_SPACING = std::bit_cast<float>(0x3827C5ACu);
// `mG1Values`: the comb distance axis (metres), then the low-pass gain at each distance for each
// rate.
inline constexpr std::array<float, 9> G1_DISTANCES{0.f, 12.5f, 25.f, 37.5f, 50.f, 62.5f, 75.f, 87.5f, 100.f};
inline constexpr std::array<std::array<std::uint32_t, 9>, 3> G1_VALUES{{
    {0, 0x3CF5C28F, 0x3D8F5C29, 0x3DE147AE, 0x3E0F5C29, 0x3E23D70A, 0x3E3851EC, 0x3E6147AE, 0x3E75C28F},
    {0, 0x3DF5C28F, 0x3E6B851F, 0x3E99999A, 0x3EB33333, 0x3ECCCCCD, 0x3EDC28F6, 0x3EEB851F, 0x3F000000},
    {0, 0x3E9EB852, 0x3EE66666, 0x3F07AE14, 0x3F11EB85, 0x3F1C28F6, 0x3F23D70A, 0x3F2B851F, 0x3F333333},
}};
// `__real_3a83126f`: how far the brightness divisor stays above the last comb's gain.
inline constexpr float BRIGHTNESS_MARGIN = std::bit_cast<float>(0x3A83126Fu);
// `__real_3b3e11d2`: seconds per metre.
inline constexpr float SECONDS_PER_METRE = std::bit_cast<float>(0x3B3E11D2u);
// `__real_3ebb645a`: the shortest reverb time `CalculateG2Values` uses.
inline constexpr float MIN_TIME = std::bit_cast<float>(0x3EBB645Au);
// `ALLPASSDELAY_BASE`, `ALLPASSGAIN_BASE` and the other all-pass delays and gains
// (`__real_3bda740e`, `__real_3f2147ae`, `__real_3bb0f27b`, `__real_3f471c72`).
inline constexpr float ALL_PASS_DELAY_BASE = std::bit_cast<float>(0x3BC49BA6u);
inline constexpr float ALL_PASS_GAIN_BASE = std::bit_cast<float>(0x3F333333u);
inline constexpr float ALL_PASS_DELAY_FRONT = std::bit_cast<float>(0x3BDA740Eu);
inline constexpr float ALL_PASS_GAIN_FRONT = std::bit_cast<float>(0x3F2147AEu);
inline constexpr float ALL_PASS_DELAY_REAR = std::bit_cast<float>(0x3BB0F27Bu);
inline constexpr float ALL_PASS_GAIN_REAR = std::bit_cast<float>(0x3F471C72u);
// `__real_219392ef`, added and taken away to flush tiny all-pass values.
inline constexpr float DENORMAL = std::bit_cast<float>(0x219392EFu);
// The `log10` scale of the decay (`Compressor1::MAX_ATTACKTIME`'s 10.0, folded).
inline constexpr float DECAY_SCALE = 10.f;
inline constexpr float DEFAULT_RATE = 48000.f;

// `mPrimesTo14000`: the 0x674 primes below 14000.
inline std::span<const float> primes() {
    // Never destroyed (the engine's worker may still run while the process's statics are torn down).
    static const std::vector<float>* const table = new std::vector<float>([] {
        std::vector<bool> composite(14000, false);
        std::vector<float> found;
        for (std::size_t n = 2; n < 14000; ++n) {
            if (!composite[n]) {
                found.push_back(static_cast<float>(n));
                for (std::size_t multiple = n * n; multiple < 14000; multiple += n) composite[multiple] = true;
            }
        }
        return found;
    }());
    return *table;
}

// `CombFilter` (`SetGains` 0x82bd9db0, `CombFilterResetFunc` 0x82bd9da0).
struct Comb {
    // +0x10, +0x14, +0x18, +0x1C.
    float a_1{};
    float a_m{};
    float b_m_plus_1{};
    float scale{};
    // +0x20: the last sample written.
    float previous{};
};

// `AllPassFilter` (`SetGains` 0x82bd8f78): +0x10 gain, +0x14 scale.
struct AllPass {
    float gain{};
    float scale{};
};

// `CalculateCombDistances` 0x82bf1598: the size clamped to 2..83.3 metres; the combs span 0.8 to
// 1.2 times it in five equal steps (at most 100 metres).
inline std::array<float, COMBS> calculate_comb_distances(float& size) {
    if (size > std::bit_cast<float>(0x42A6999Au)) {
        size = std::bit_cast<float>(0x42A6999Au);
    } else if (!(size >= 2.f)) {
        size = 2.f;
    }
    float shortest = size * std::bit_cast<float>(0x3F4CCCCDu);
    float longest = shortest * 1.5f;
    if (longest > 100.f) {
        longest = 100.f;
        shortest = std::bit_cast<float>(0x42855555u);
        size = std::bit_cast<float>(0x42A6AAAAu);
    }
    const float step = (longest - shortest) * std::bit_cast<float>(0x3E4CCCCDu);
    std::array<float, COMBS> distances{shortest, 0.f, 0.f, 0.f, 0.f, longest};
    for (std::size_t i = 1; i < 5; ++i) distances[i] = distances[i - 1] + step;
    return distances;
}

// `CalculateCombDelays` 0x82bf1648: each comb's travel time in samples rounded up to the next
// prime, every comb a later prime than the one before (a comb past the table keeps its delay, the
// last starting from 0); rates above 48 kHz scale the 48 kHz primes.
inline void calculate_comb_delays(const std::array<float, COMBS>& distances, std::array<std::int32_t, COMBS>& delays, float rate) {
    const auto table = primes();
    delays[5] = 0;
    std::size_t next = 0;
    for (std::size_t comb = 0; comb < COMBS; ++comb) {
        std::int32_t& delay = delays[comb];
        const float seconds = distances[comb] * SECONDS_PER_METRE;
        const float base = rate > DEFAULT_RATE ? DEFAULT_RATE : rate;
        const float scale = rate > DEFAULT_RATE ? rate * std::bit_cast<float>(0x37AEC33Eu) : 1.f;
        const float samples = base * seconds;
        while (next < table.size()) {
            const float prime = table[next];
            next += 1;
            if (prime > samples) {
                delay = as_i32(prime);
                break;
            }
        }
        if (scale > 1.f) delay = as_i32(static_cast<float>(delay) * scale);
    }
}

// `CalculateG2Values` 0x82bf1508: the feedback gain that rings for the reverb time (at least
// 0.366 s) under each comb's low-pass.
inline std::array<float, COMBS> calculate_g2_values(float time, const std::array<float, COMBS>& g1) {
    const float t = time > MIN_TIME ? time : MIN_TIME;
    const float decay = 1.f - MIN_TIME / t;
    std::array<float, COMBS> g2{};
    for (std::size_t i = 0; i < COMBS; ++i) g2[i] = (1.f - g1[i]) * decay;
    return g2;
}

// `CombFilterApplyFunc` 0x82bd9d18 / `CombFilterUnoptimized`: `w = x - a_1 w[-1] - a_M w[-M]`,
// out `scale * (b w[-M-1] + w[-M])` written (mode 0) or added (mode 1). A cross-fading line
// outputs silence and leaves its write buffer unset (natively stale scratch memory, here 0).
inline void comb_filter(Location& location, std::span<const float> input, std::span<float> output, Chunk chunk, Comb& comb,
                        bool accumulate) {
    const std::size_t end = chunk.start + chunk.count;
    if (chunk.fade) {
        std::fill(output.begin() + static_cast<std::ptrdiff_t>(chunk.start), output.begin() + static_cast<std::ptrdiff_t>(end), 0.f);
        return;
    }
    float previous = comb.previous;
    for (std::size_t i = chunk.start; i < end; ++i) {
        const float feedback = location.tap(i + 1, chunk.delay);
        const float written = fnmsub(feedback, comb.a_m, fnmsub(previous, comb.a_1, input[i]));
        location.write[i] = written;
        const float out = fmadd(location.tap(i, chunk.delay), comb.b_m_plus_1, location.tap(i + 1, chunk.delay));
        output[i] = accumulate ? fmadd(out, comb.scale, output[i]) : out * comb.scale;
        previous = written;
    }
    comb.previous = location.write[chunk.start + chunk.count - 1];
}

// `AllPassFilterApplyFunc` 0x82bd8f30 / `AllPassFilterFunc`: `w = x - g d`, out `scale * (g w + d)`,
// the delayed sample and `w` flushed of tiny values. A cross-fading line outputs silence.
inline void all_pass_filter(Location& location, std::span<const float> input, std::span<float> output, Chunk chunk, AllPass all_pass) {
    const std::size_t end = chunk.start + chunk.count;
    if (chunk.fade) {
        std::fill(output.begin() + static_cast<std::ptrdiff_t>(chunk.start), output.begin() + static_cast<std::ptrdiff_t>(end), 0.f);
        return;
    }
    for (std::size_t i = chunk.start; i < end; ++i) {
        const float delayed = (location.tap(i, chunk.delay) + DENORMAL) - DENORMAL;
        location.set_tap(i, chunk.delay, delayed);
        const float written = (fnmsub(delayed, all_pass.gain, input[i]) + DENORMAL) - DENORMAL;
        location.write[i] = written;
        output[i] = fmadd(written, all_pass.gain, delayed) * all_pass.scale;
    }
}

} // namespace reverb_model1

// The Rust field `all_pass` is `all_pass_` here: the method `all_pass` has the same name.
class ReverbModel1 : public PlugIn {
    static constexpr std::size_t COMBS = reverb_model1::COMBS;

    // +0x40, +0x88.
    std::array<reverb_model1::AllPass, 3> all_pass_{};
    std::array<DelayLine, 3> all_pass_lines{};
    // +0x154..+0x160: what the last configuration was made for. The size is not initialised
    // natively; any real size differs from 0.
    float last_rate{0.f};
    float last_time{0.f};
    float last_size{0.f};
    float last_brightness{1.f};
    // +0x164, +0x17C, +0x1AC, +0x1C4.
    std::array<float, COMBS> distances{};
    std::array<std::int32_t, COMBS> comb_delays{};
    std::array<float, COMBS> g1{};
    std::array<float, COMBS> g2{};
    // +0x1DC, +0x2B4.
    std::array<reverb_model1::Comb, COMBS> combs{};
    std::array<DelayLine, COMBS> comb_lines{};
    // +0x41C, +0x428, +0x434.
    std::array<float, 3> all_pass_gains{};
    std::array<std::int32_t, 3> all_pass_delays{};
    float all_pass_scale{};
    // +0x438: the all-passes are set up.
    bool configured{false};
    // +0x439.
    std::size_t all_pass_count{};
    // +0x43C: 0 silent, 1 reconfiguring, 2 waiting for `ConfigureModel`, 3 configured, 4 running.
    std::uint32_t state{0};
    // +0x444.
    float sample_rate{reverb_model1::DEFAULT_RATE};

public:
    // `CreateInstance`: one all-pass for mono, two for stereo and quad, three otherwise; the combs'
    // lines hold the constructor's space size (none without it).
    ReverbModel1(std::uint8_t input_channels, std::uint8_t output_channels, std::optional<float> space_size)
        : PlugIn(descs::REVERB_MODEL1, input_channels, output_channels) {
        using namespace reverb_model1;
        all_pass_count = output_channels == 1 ? 1 : (output_channels == 2 || output_channels == 4) ? 2 : 3;
        std::array<std::int32_t, COMBS> initial_delays{};
        if (space_size) {
            float size = *space_size;
            const auto initial_distances = calculate_comb_distances(size);
            calculate_comb_delays(initial_distances, initial_delays, DEFAULT_RATE);
            for (auto& delay : initial_delays) delay += 3;
        }
        for (std::size_t i = 0; i < COMBS; ++i) comb_lines[i].init(1, initial_delays[i], 2);
        for (std::size_t i = 0; i < all_pass_count; ++i) all_pass_lines[i].init(1, 0, 1);
        const float channels = static_cast<float>(output_channels);
        all_pass_scale = output_channels > 4 ? 2.f / (channels - 1.f) : 2.f / channels;
    }

private:
    // `CalculateG1Values` 0x82bf1300: each comb's low-pass gain from its distance, the table
    // interpolated by rate; a brightness change divides them by the brightness (at least the last
    // gain plus 0.001) and silences the combs.
    void calculate_g1_values(float rate) {
        using namespace reverb_model1;
        std::size_t row;
        float weight;
        if (!(rate < G1_RATES[2])) {
            row = 1;
            weight = (G1_RATES[2] - G1_RATES[2]) * G1_HIGH_SPACING;
        } else if (!(rate > G1_RATES[0])) {
            row = 0;
            weight = (G1_RATES[1] - G1_RATES[0]) * G1_LOW_SPACING;
        } else if (rate > G1_RATES[1]) {
            row = 1;
            weight = (G1_RATES[2] - rate) * G1_HIGH_SPACING;
        } else {
            row = 0;
            weight = (G1_RATES[1] - rate) * G1_LOW_SPACING;
        }
        const float rest = 1.f - weight;
        std::array<float, 9> values{};
        for (std::size_t k = 0; k < values.size(); ++k) {
            const float low = std::bit_cast<float>(G1_VALUES[row][k]) * weight;
            values[k] = fmadd(std::bit_cast<float>(G1_VALUES[row + 1][k]), rest, low);
        }
        const float spacing = 1.f / (G1_DISTANCES[1] - G1_DISTANCES[0]);
        for (std::size_t comb = 0; comb < COMBS; ++comb) {
            const float distance = distances[comb];
            std::size_t j = 1;
            while (j < 8 && distance > G1_DISTANCES[j]) j += 1;
            const float part = (G1_DISTANCES[j] - distance) * spacing;
            g1[comb] = fmadd(values[j], 1.f - part, values[j - 1] * part);
        }
        const float brightness = base.attr(2);
        if (brightness != last_brightness) {
            float divisor = g1[5] + BRIGHTNESS_MARGIN;
            if (brightness > divisor) divisor = brightness;
            const float inverse = 1.f / divisor;
            for (std::size_t comb = 0; comb < COMBS; ++comb) {
                combs[comb].previous = 0.f;
                g1[comb] *= inverse;
            }
            for (std::size_t comb = 0; comb < COMBS; ++comb) {
                const std::int32_t delay = comb_delays[comb];
                if (!comb_lines[comb].resize_needed(delay + 3)) comb_lines[comb].reset(delay + 1);
            }
        }
    }

    // `ConfigModelProcSide`: a size change recomputes the comb lengths and gains, a rate change also
    // redoes the all-passes, a brightness change only the gains; the feedback gains always.
    void config_model_proc_side() {
        using namespace reverb_model1;
        if (state != 1) return;
        bool size_changed = false;
        const float size = base.attr(1);
        if (size != last_size) {
            float clamped_size = size;
            distances = calculate_comb_distances(clamped_size);
            base.attributes[1] = static_cast<double>(clamped_size);
            calculate_comb_delays(distances, comb_delays, sample_rate);
            calculate_g1_values(sample_rate);
            size_changed = true;
        } else if (sample_rate != last_rate) {
            calculate_comb_delays(distances, comb_delays, sample_rate);
            calculate_g1_values(sample_rate);
            configured = false;
        } else if (base.attr(2) != last_brightness) {
            calculate_g1_values(sample_rate);
        }
        g2 = calculate_g2_values(base.attr(0), g1);
        if (!configured) {
            const float rate = sample_rate;
            const auto samples = [rate](float seconds) {
                const float scaled = rate * seconds;
                return scaled < 0.f ? as_i32(scaled - 0.5f) : as_i32(scaled + 0.5f);
            };
            std::size_t count;
            std::array<float, 3> gains{};
            std::array<std::int32_t, 3> delays{};
            switch (base.output_channels) {
            case 1:
                count = 1;
                gains = {ALL_PASS_GAIN_BASE, 0.f, 0.f};
                delays = {samples(ALL_PASS_DELAY_BASE), 0, 0};
                break;
            case 2:
            case 4:
                count = 2;
                gains = {ALL_PASS_GAIN_FRONT, ALL_PASS_GAIN_REAR, 0.f};
                delays = {samples(ALL_PASS_DELAY_FRONT), samples(ALL_PASS_DELAY_REAR), 0};
                break;
            default:
                count = 3;
                gains = {ALL_PASS_GAIN_FRONT, ALL_PASS_GAIN_BASE, ALL_PASS_GAIN_REAR};
                delays = {samples(ALL_PASS_DELAY_FRONT), samples(ALL_PASS_DELAY_BASE), samples(ALL_PASS_DELAY_REAR)};
                break;
            }
            all_pass_count = count;
            std::copy_n(gains.begin(), count, all_pass_gains.begin());
            std::copy_n(delays.begin(), count, all_pass_delays.begin());
        } else if (size_changed) {
            for (std::size_t i = 0; i < all_pass_count; ++i) all_pass_lines[i].reset(all_pass_delays[i]);
        }
        state = 2;
        last_time = base.attr(0);
        last_size = base.attr(1);
        last_brightness = base.attr(2);
        last_rate = sample_rate;
    }

    // `ConfigureModel`: the comb gains (feedback through a one-pole low-pass, 1/6 each), new comb
    // lengths, and the all-passes once.
    void configure_model() {
        for (std::size_t i = 0; i < COMBS; ++i) {
            auto& comb = combs[i];
            comb.a_1 = -g1[i];
            comb.a_m = -g2[i];
            comb.b_m_plus_1 = -g1[i];
            comb.scale = reverb_model1::COMB_SCALE;
            const std::int32_t delay = comb_delays[i];
            if (comb_lines[i].delay() != delay + 1) {
                comb_lines[i].resize(delay + 3);
                comb_lines[i].reset(delay + 1);
            }
        }
        if (!configured) {
            for (std::size_t i = 0; i < all_pass_count; ++i) {
                all_pass_[i] = reverb_model1::AllPass{all_pass_gains[i], all_pass_scale};
                all_pass_lines[i].resize(all_pass_delays[i] + 2);
                all_pass_lines[i].reset(all_pass_delays[i]);
            }
            configured = true;
        }
    }

    // `UpdateLatencyAndDecay` 0x82bf98c0: the longest comb's and all-pass's ring-out
    // (`length - 10 * length / log10(gain)`), the first comb's feedback gain and the largest all-pass
    // gain.
    void update_latency_and_decay(VoiceCore& voice) {
        using reverb_model1::DECAY_SCALE;
        const float comb_length = static_cast<float>(comb_delays[5]);
        const float comb_decay = comb_length - (comb_length * DECAY_SCALE) / static_cast<float>(std::log10(static_cast<double>(g2[0])));
        const std::size_t count = all_pass_count;
        float gain = 0.f;
        for (std::size_t i = 0; i < count; ++i) gain = all_pass_gains[i] > gain ? all_pass_gains[i] : gain;
        std::int32_t longest = 0;
        for (std::size_t i = 0; i < count; ++i) longest = all_pass_delays[i] > longest ? all_pass_delays[i] : longest;
        const float length = static_cast<float>(longest);
        const float decay = (length - (length * DECAY_SCALE) / static_cast<float>(std::log10(static_cast<double>(gain)))) + comb_decay;
        voice.decay_samples = (decay - base.decay_samples) + voice.decay_samples;
        base.decay_samples = decay;
    }

    // Copies output channel 0 of the scratch buffer to `channel`.
    static void copy_first_channel(Services& services, std::size_t channel) {
        std::array<float, FRAME_SAMPLES> first{};
        const std::span<const float> scratch = services.mixer.scratch(0);
        std::copy(scratch.begin(), scratch.end(), first.begin());
        const std::span<float> destination = services.mixer.scratch(channel);
        std::copy(first.begin(), first.end(), destination.begin());
    }

    void all_pass(std::size_t index, Services& services) {
        const reverb_model1::AllPass filter = all_pass_[index];
        all_pass_lines[index].apply_filter(services.mixer, [filter](Location& location, std::span<const float> input,
                                                                    std::span<float> output, Chunk chunk) {
            reverb_model1::all_pass_filter(location, input, output, chunk, filter);
        });
    }

public:
    // `Process`: silence (and state 0) while the time is not positive; a changed attribute in state
    // 0 silences the frame and starts configuring, otherwise the frame runs on the old
    // configuration. The combs read input channel 0; the all-passes fill the outputs from the comb
    // sum.
    BufferStatus process(VoiceCore& voice, Services& services, bool /*discontinuity*/) override {
        if (state == 3) {
            update_latency_and_decay(voice);
            state = 4;
        }
        const auto outputs = static_cast<std::size_t>(base.output_channels);
        const float time = base.attr(0);
        if (!(time > 0.f)) {
            for (std::size_t channel = 0; channel < outputs; ++channel) {
                const std::span<float> current = services.mixer.current(channel);
                std::fill(current.begin(), current.end(), 0.f);
            }
            state = 0;
            return BufferStatus::Available;
        }
        const bool changed =
            time != last_time || base.attr(1) != last_size || base.attr(2) != last_brightness || sample_rate != last_rate;
        if (changed) {
            if (state == 0) {
                for (std::size_t channel = 0; channel < outputs; ++channel) {
                    const std::span<float> current = services.mixer.current(channel);
                    std::fill(current.begin(), current.end(), 0.f);
                }
                state = 1;
                config_model_proc_side();
                return BufferStatus::Available;
            }
            state = 1;
        }
        for (std::size_t index = 0; index < COMBS; ++index) {
            reverb_model1::Comb& comb = combs[index];
            const bool accumulate = index != 0;
            comb_lines[index].apply_filter(services.mixer, [&comb, accumulate](Location& location, std::span<const float> input,
                                                                               std::span<float> output, Chunk chunk) {
                reverb_model1::comb_filter(location, input, output, chunk, comb, accumulate);
            });
        }
        services.mixer.swap();
        switch (outputs) {
        case 1:
            all_pass(0, services);
            break;
        case 2:
            all_pass(1, services);
            copy_first_channel(services, 1);
            all_pass(0, services);
            break;
        case 4:
            all_pass(1, services);
            copy_first_channel(services, 1);
            copy_first_channel(services, 3);
            all_pass(0, services);
            copy_first_channel(services, 2);
            break;
        default: {
            all_pass(2, services);
            copy_first_channel(services, 2);
            copy_first_channel(services, 4);
            all_pass(1, services);
            copy_first_channel(services, 1);
            all_pass(0, services);
            copy_first_channel(services, 3);
            const std::span<float> lfe = services.mixer.scratch(5);
            std::fill(lfe.begin(), lfe.end(), 0.f);
            break;
        }
        }
        services.mixer.swap();
        config_model_proc_side();
        return BufferStatus::Available;
    }

    // `RwacTimerClient`: runs `ConfigureModel` for a waiting configuration; with no reverb time
    // after one, silences every line each frame.
    void timer(VoiceCore& /*voice*/, Services& /*services*/) override {
        sample_rate = reverb_model1::DEFAULT_RATE;
        if (base.attr(0) > 0.f) {
            if (state == 2) {
                configure_model();
                state = 3;
            }
        } else if (last_time > 0.f) {
            for (std::size_t i = 0; i < COMBS; ++i) {
                comb_lines[i].reset(comb_delays[i] + 1);
                combs[i].previous = 0.f;
            }
            for (std::size_t i = 0; i < all_pass_count; ++i) all_pass_lines[i].reset(all_pass_delays[i]);
        }
    }
};

} // namespace skate3::viewer::audio::rwac
