// Splicer (`splicer` 3.00.00, 0x82a7aa90-0x82a7d468). A splice plays one sample ref from each of
// its sample clusters; every sample gets its own RWAC voice at processing stage 0
// (`SndPlayer1`, `Resample`, `Gain`, `Pan2D1` for mono, `Send` to the splice's SubMix). Samples
// queue when their trigger time comes; `SpliceManager::Update` starts the queued ones once per
// game frame, culling by priority beyond 60. The owner of a splice updates it every frame.
//
// The game uses the base `SpliceManager` (`AudioCore::InitializeAudioCore` 0x82a7f094): its user
// plug-in hooks (vtable slots 1-3) are empty, so no user plug-ins are ever added.
// C++ port of skate2-audio `splicer.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "core.hpp"
#include "decoder.hpp"
#include "formats/splc.hpp"
#include "plugins/snd_player.hpp"
#include "rwac_math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace skate3::viewer::audio::rwac {

// `mSplicesContainers[30]`: one loaded bank per splice type.
inline constexpr std::size_t SPLICE_TYPES = 30;

namespace splicer_detail {
inline constexpr std::size_t MAX_QUEUED = 40;
inline constexpr std::size_t MAX_ACTIVE = 60;
// `Splice::mSampleRefs[20]`.
inline constexpr std::size_t MAX_SAMPLE_REFS = 20;
// `rand() * (1 / 32768)`, the scale every caller applies (`__real_38000000`).
inline constexpr float RAND_SCALE = 1.0f / 32768.0f;
} // namespace splicer_detail

// `Splicer::SpliceUpdateParams`.
struct SpliceUpdateParams {
    // The values `SpliceSamplePair`'s constructor 0x82a7b848 starts from (Rust `Default`).
    float vol{1.0f};
    float pitch{1.0f};
    float az{0.0f};
    float delta{0.016f};
    float spread{1.0f};
    float time_stretch{1.0f};

    bool operator==(const SpliceUpdateParams&) const = default;
};

// `Splicer::SplicePlayParams`.
struct SplicePlayParams {
    bool allow_time_stretch{false};

    bool operator==(const SplicePlayParams&) const = default;
};

// `Splicer::Curve::Get` 0x82a7b058 (defined below).
inline float curve(std::uint8_t kind, float value);

namespace splicer_detail {

// `Splicer::eSampleState`.
enum class SampleState : std::uint8_t {
    Off = 0,
    WaitingToBeQueued = 1,
    Queued = 2,
    Playing = 3,
    Finished = 4,
    Culled = 5,
};

// `mppPlugins[]` slots (`Splicer::PlugInIndex`).
inline constexpr std::size_t SND_PLAYER = 0;
inline constexpr std::size_t RESAMPLE = 1;
inline constexpr std::size_t TIME_STRETCH = 2;
inline constexpr std::size_t GAIN = 3;
inline constexpr std::size_t PAN = 4;
inline constexpr std::size_t ROUTE = 5;
inline constexpr std::size_t SEND = 6;

// `Splicer::SpliceSample`.
struct SpliceSample {
    std::optional<VoiceId> voice;
    std::array<std::optional<PluginRef>, 7> plugins;
    std::array<float, 7> previous_parameters;
    float local_pitch;
    float local_random_volume;
    float last_pitch;
    SampleState state;
    float time_to_trigger;
    float time_into_playback;
    SampleRef data;
    PluginRef sub_mix;
    bool is_stereo;
    bool world{true}; // HOST: false for a front-end bank's sample (Splicer::fe_bank): the pause gate leaves it alone

    // `SpliceSample::new`: the construction in `Splice::Construct` 0x82a7c2f8.
    SpliceSample(SampleRef data_, PluginRef sub_mix_)
        : voice(std::nullopt),
          plugins{},
          previous_parameters{-1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f},
          local_pitch(0.0f),
          local_random_volume(0.0f),
          last_pitch(0.0f),
          state(SampleState::Off),
          time_to_trigger(-1.0f),
          time_into_playback(0.0f),
          data(std::move(data_)),
          sub_mix(sub_mix_),
          is_stereo(false) {}

    // `GetEnvelopeVolume` 0x82a7bd88.
    void envelope_volume(float& volume) const {
        const SampleRef& d = data;
        const std::uint8_t curve_type = d.fade_curve_types & 0xF;
        if (d.fade_in != 0.0f && time_into_playback < d.fade_in) {
            const float value = (time_into_playback - d.seek_point) / (d.fade_in - d.seek_point);
            volume *= curve(curve_type, value);
        } else if (d.fade_out != 0.0f && time_into_playback > d.fade_out) {
            const float value = 1.0f - (time_into_playback - d.fade_out) / (d.duration - d.fade_out);
            volume *= curve(curve_type, value);
        }
    }
};

} // namespace splicer_detail

class SpliceManager;

// `Splicer::Splice`.
class Splice {
    friend class SpliceManager;

    SplicePlayParams play_params_;
    std::array<std::optional<splicer_detail::SpliceSample>, splicer_detail::MAX_SAMPLE_REFS> samples_;
    std::size_t num_sample_clusters_;
    float volume_;
    float pitch_;
    float rnd_pitch_;
    float local_pitch_;

    Splice(SplicePlayParams play_params, std::array<std::optional<splicer_detail::SpliceSample>, splicer_detail::MAX_SAMPLE_REFS> samples,
           std::size_t num_sample_clusters, float volume, float pitch, float rnd_pitch, float local_pitch)
        : play_params_(play_params),
          samples_(std::move(samples)),
          num_sample_clusters_(num_sample_clusters),
          volume_(volume),
          pitch_(pitch),
          rnd_pitch_(rnd_pitch),
          local_pitch_(local_pitch) {}
};

// A splice owned by the [`SpliceManager`].
class SpliceId {
    friend class SpliceManager;
    friend struct std::hash<SpliceId>;

    std::uint32_t value_;

    explicit constexpr SpliceId(std::uint32_t value) : value_(value) {}

public:
    friend constexpr bool operator==(const SpliceId&, const SpliceId&) = default;
};

} // namespace skate3::viewer::audio::rwac

template<> struct std::hash<skate3::viewer::audio::rwac::SpliceId> {
    std::size_t operator()(const skate3::viewer::audio::rwac::SpliceId& id) const noexcept { return std::hash<std::uint32_t>{}(id.value_); }
};

namespace skate3::viewer::audio::rwac {

namespace splicer_detail {

// A sample of a splice: the native `SpliceSample*`.
struct SampleId {
    SpliceId splice;
    std::uint8_t index;

    friend constexpr bool operator==(const SampleId&, const SampleId&) = default;
};

// `SpliceManager::SpliceSamplePair`.
struct SpliceSamplePair {
    std::optional<SampleId> sample;
    std::int8_t priority;
    SpliceUpdateParams update;

    static const SpliceSamplePair EMPTY;
};

inline constexpr SpliceSamplePair SpliceSamplePair::EMPTY{
    std::nullopt,
    -1,
    SpliceUpdateParams{1.0f, 1.0f, 0.0f, 0.016f, 1.0f, 1.0f},
};

// Rust release builds shift by the amount modulo 32 (no overflow checks); the selection masks hold
// 16 bits, so a slot of 32 or more never matches either way.
inline std::uint32_t shl1(std::uint32_t slot) { return std::uint32_t{1} << (slot & 31u); }

// `2f64.powi(n as i32) as f32 as i64 as u32`: an f32 out of range is infinite, the i64 conversion
// saturates and the u32 one keeps the low 32 bits.
inline std::uint32_t pow2_f32_i64_u32(std::uint32_t n) {
    const double p = std::ldexp(1.0, static_cast<int>(n));
    const float f = p > static_cast<double>(std::numeric_limits<float>::max()) ? std::numeric_limits<float>::infinity()
                                                                                 : static_cast<float>(p);
    std::int64_t i = 0;
    if (std::isnan(f)) i = 0;
    else if (f >= 9223372036854775808.0f) i = std::numeric_limits<std::int64_t>::max();
    else if (f < -9223372036854775808.0f) i = std::numeric_limits<std::int64_t>::min();
    else i = static_cast<std::int64_t>(f);
    return static_cast<std::uint32_t>(i);
}

// `Splicer::GenerateRandomIndex` 0x82a7ade8: picks one of `count` entries. Type 0 is random,
// type 2 cycles through the halves of the set without repeats (the history holds a 16-bit mask
// of the unused entries of the current half and the half in bit 0), any other type is
// sequential.
inline std::uint8_t generate_random_index(CrtRand& rand, std::uint8_t count, std::uint8_t kind, std::uint32_t& history) {
    if (count == 1) {
        return 0;
    }
    switch (kind) {
    case 0: {
        const float r = static_cast<float>(rand.rand());
        return static_cast<std::uint8_t>(as_i32((r * RAND_SCALE) * static_cast<float>(count)));
    }
    case 2: {
        const std::uint32_t mask = history >> 16;
        const std::uint32_t half = static_cast<std::uint32_t>(count) >> 1;
        const std::uint32_t bit = history & 1u;
        const std::uint32_t size = half + (bit & static_cast<std::uint32_t>(count) & 1u);
        const float r = static_cast<float>(rand.rand());
        const auto start = static_cast<std::uint32_t>(as_i32((r * RAND_SCALE) * static_cast<float>(size + 1u)));
        if (size == 0) {
            return 0;
        }
        std::optional<std::uint32_t> found;
        for (std::uint32_t i = 0; i < size; ++i) {
            const std::uint32_t slot = (i + start) % size;
            if ((shl1(slot) & mask) != 0) {
                found = slot;
                break;
            }
        }
        if (!found) {
            return 0;
        }
        const std::uint32_t slot = *found;
        std::uint32_t remaining = mask & ~shl1(slot);
        const std::uint32_t index = (static_cast<std::uint32_t>(bit != 0) * half) + slot;
        std::uint32_t new_bit = bit;
        if (remaining == 0) {
            new_bit = static_cast<std::uint32_t>(bit == 0);
            const std::uint32_t next_size = half + (new_bit & static_cast<std::uint32_t>(count) & 1u);
            const std::uint32_t full = pow2_f32_i64_u32(next_size);
            remaining = full - 1u;
        }
        history = static_cast<std::uint32_t>(new_bit != 0) | (remaining << 16);
        return static_cast<std::uint8_t>(index);
    }
    default: {
        // Rust `wrapping_rem` panics on a zero divisor.
        if (count == 0) throw std::domain_error("generate_random_index: remainder with a divisor of zero");
        const std::int32_t next = static_cast<std::int32_t>(history + 1u) % static_cast<std::int32_t>(count);
        history = static_cast<std::uint32_t>(next);
        return static_cast<std::uint8_t>(next);
    }
    }
}

// `XMVectorCos` 0x824b0130 (XNA Math, one lane): the angle reduced by whole turns, then the
// 22nd-degree polynomial with the VMX code's fused multiply-adds.
inline float xm_vector_cos(float v) {
    constexpr float TWO_PI = std::bit_cast<float>(0x40c90fdbu);
    constexpr float RECIPROCAL_TWO_PI = std::bit_cast<float>(0x3e22f983u);
    constexpr std::array<std::uint32_t, 11> C{
        0xbf000000u, 0x3d2aaaabu, 0xbab60b61u, 0x37d00d01u, 0xb493f27eu, 0x310f76c8u, 0xad49cba5u, 0x29573f9fu,
        0xa53413c3u, 0x20f2a15du, 0x9c8671cbu,
    };
    const auto c = [&](std::size_t i) { return std::bit_cast<float>(C[i]); };
    const float turns = std::nearbyint(v * RECIPROCAL_TWO_PI); // round_ties_even
    const float x = fnmsub(TWO_PI, turns, v);
    const float x2 = x * x;
    const float x4 = x2 * x2;
    float r = fmadd(c(0), x2, 1.0f);
    const float x6 = x4 * x2;
    r = fmadd(c(1), x4, r);
    const float x8 = x4 * x4;
    const float x10 = x6 * x4;
    r = fmadd(c(2), x6, r);
    const float x12 = x6 * x6;
    const float x14 = x8 * x6;
    const float x16 = x8 * x8;
    const float x18 = x10 * x8;
    r = fmadd(c(3), x8, r);
    const float x20 = x10 * x10;
    const float x22 = x12 * x10;
    r = fmadd(c(4), x10, r);
    r = fmadd(c(5), x12, r);
    r = fmadd(c(6), x14, r);
    r = fmadd(c(7), x16, r);
    r = fmadd(c(8), x18, r);
    r = fmadd(c(9), x20, r);
    return fmadd(c(10), x22, r);
}

} // namespace splicer_detail

// `Splicer::Curve::Get` 0x82a7b058 (`eCurve`): 0 one minus equal power, 1 its square, 2 linear,
// 3 power, 4 its square. The value is clamped to [0, 1].
inline float curve(std::uint8_t kind, float value) {
    using splicer_detail::xm_vector_cos;
    constexpr float HALF_PI = std::bit_cast<float>(0x3fc90fd0u);
    const float v = value >= 0.0f ? (value <= 1.0f ? value : 1.0f) : 0.0f;
    switch (kind) {
    case 0:
        return 1.0f - xm_vector_cos(v * HALF_PI);
    case 1: {
        const float t = 1.0f - xm_vector_cos(v * HALF_PI);
        return t * t;
    }
    case 3:
        return xm_vector_cos((v - 1.0f) * HALF_PI);
    case 4: {
        const float c = xm_vector_cos((v - 1.0f) * HALF_PI);
        return c * c;
    }
    default:
        return v;
    }
}

// Seconds since the first call while `SKATE2_TRACE_AUDIO` is set (a diagnostic log of what
// plays, on stderr).
inline std::optional<double> trace_elapsed() {
    static const std::optional<std::chrono::steady_clock::time_point> START =
        []() -> std::optional<std::chrono::steady_clock::time_point> {
        char* v = nullptr;
        std::size_t n = 0;
        const bool set = _dupenv_s(&v, &n, "SKATE2_TRACE_AUDIO") == 0 && v;
        std::free(v);
        if (!set) return std::nullopt;
        return std::chrono::steady_clock::now();
    }();
    if (!START) return std::nullopt;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - *START).count();
}

// `Splicer::SpliceManager`.
class SpliceManager {
    using SampleId = splicer_detail::SampleId;
    using SampleState = splicer_detail::SampleState;
    using SpliceSample = splicer_detail::SpliceSample;
    using SpliceSamplePair = splicer_detail::SpliceSamplePair;
    static constexpr std::size_t MAX_QUEUED = splicer_detail::MAX_QUEUED;
    static constexpr std::size_t MAX_ACTIVE = splicer_detail::MAX_ACTIVE;
    static constexpr std::size_t MAX_SAMPLE_REFS = splicer_detail::MAX_SAMPLE_REFS;
    static constexpr float RAND_SCALE = splicer_detail::RAND_SCALE;

    std::vector<std::optional<SpliceBank>> containers_;
    std::array<SpliceSamplePair, MAX_QUEUED> queued_;
    std::array<SpliceSamplePair, MAX_ACTIVE> active_;
    std::size_t num_queued_;
    std::size_t num_active_;
    std::vector<std::optional<Splice>> splices_;

public:
    // `SpliceManager::SpliceManager` 0x82a7be70 (Rust `new` / `Default`).
    SpliceManager() : containers_(SPLICE_TYPES), num_queued_(0), num_active_(0) {
        queued_.fill(SpliceSamplePair::EMPTY);
        active_.fill(SpliceSamplePair::EMPTY);
    }

    // `LoadSpliceBank` 0x82a7cd08 with `AddToContainer` 0x82a7bf60. Rust `Result<(), SplcError>`:
    // nullopt is `Ok(())`.
    std::optional<SplcError> load_bank(std::shared_ptr<const std::vector<std::uint8_t>> bytes, std::size_t splice_type) {
        auto bank = SpliceBank::parse(std::move(bytes), static_cast<std::int8_t>(splice_type));
        if (const auto* error = std::get_if<SplcError>(&bank)) {
            return *error;
        }
        containers_.at(splice_type) = std::move(std::get<SpliceBank>(bank));
        return std::nullopt;
    }

    // Drops a bank whose asset was unloaded.
    void unload_bank(std::size_t splice_type) { containers_.at(splice_type) = std::nullopt; }

    const SpliceBank* bank(std::size_t splice_type) const {
        if (splice_type >= containers_.size() || !containers_[splice_type]) return nullptr;
        return &*containers_[splice_type];
    }

private:
    // `SpliceManager::FindSplice` 0x82a7c138: indices past the splices address splice clusters,
    // which pick one of their splices; anything beyond is the last splice.
    std::optional<std::size_t> find_splice(AudioCore& core, std::size_t splice_type, std::int32_t index) {
        if (splice_type >= containers_.size() || !containers_[splice_type]) return std::nullopt;
        SpliceBank& bank = *containers_[splice_type];
        const auto splices = static_cast<std::int32_t>(bank.splices.size());
        if (index >= splices) {
            if (index < static_cast<std::int32_t>(bank.clusters.size()) + splices) {
                SpliceCluster& cluster = bank.clusters[static_cast<std::size_t>(index - splices)];
                const auto count = static_cast<std::uint8_t>(cluster.splice_indices.size());
                const std::uint8_t pick =
                    splicer_detail::generate_random_index(core.rand, count, cluster.randomization_type, cluster.random_history);
                index = pick < cluster.splice_indices.size() ? static_cast<std::int32_t>(cluster.splice_indices[pick]) : 0;
            } else {
                index = splices - 1;
            }
        }
        if (index >= 0 && index < splices) return static_cast<std::size_t>(index);
        return std::nullopt;
    }

public:
    // `Splice::Splice` 0x82a7cf78 with `Splice::Construct` 0x82a7c2f8: chooses one sample ref per
    // sample cluster, each kept only if `rand()` passes its probability of playing.
    // HOST: the splice banks of the front end (sk8_menu, slot 5): their voices are not world sounds, the pause gate leaves them alone.
    std::array<bool, 16> fe_banks{};
    std::optional<SpliceId> create_splice(AudioCore& core, std::size_t splice_type, std::int32_t index, PluginRef sub_mix) {
        const auto id = create_splice_inner(core, splice_type, index, sub_mix);
        if (const auto elapsed = trace_elapsed()) {
            std::string refs;
            if (id && id->value_ < splices_.size() && splices_[id->value_]) {
                bool first = true;
                for (const auto& s : splices_[id->value_]->samples_) {
                    if (!s) continue;
                    char buffer[64];
                    std::snprintf(buffer, sizeof buffer, "%u+%.3fs", static_cast<unsigned>(s->data.sample_index),
                                  static_cast<double>(s->data.offset));
                    if (!first) refs += ' ';
                    refs += buffer;
                    first = false;
                }
            }
            std::fprintf(stderr, "%9.3f audio splice bank %zu index %d samples [%s]\n", *elapsed, splice_type, index, refs.c_str());
        }
        return id;
    }

private:
    std::optional<SpliceId> create_splice_inner(AudioCore& core, std::size_t splice_type, std::int32_t index, PluginRef sub_mix) {
        const auto splice_index = find_splice(core, splice_type, index);
        if (!splice_index) return std::nullopt;
        auto& container = containers_.at(splice_type);
        if (!container) return std::nullopt;
        SpliceData& data = container->splices[*splice_index];
        std::array<std::optional<SpliceSample>, MAX_SAMPLE_REFS> samples{};
        const std::size_t num_sample_clusters = data.clusters.size();
        // A skipped sample leaves the cluster pointer where it is: the next sample cluster
        // chooses from the same refs.
        std::size_t cluster = 0;
        const std::size_t take = std::min(num_sample_clusters, MAX_SAMPLE_REFS);
        for (std::size_t s = 0; s < take; ++s) {
            auto& slot = samples[s];
            if (cluster >= data.clusters.size()) {
                break;
            }
            SampleCluster& current = data.clusters[cluster];
            const auto count = static_cast<std::uint8_t>(current.refs.size());
            const std::uint8_t pick =
                splicer_detail::generate_random_index(core.rand, count, current.randomization_type, current.randomization_field);
            if (pick >= current.refs.size()) {
                continue;
            }
            SampleRef sample_ref = current.refs[pick];
            const float roll = static_cast<float>(core.rand.rand()) * RAND_SCALE;
            if (roll <= sample_ref.probability_of_playing) {
                slot.emplace(std::move(sample_ref), sub_mix);
                slot->world = !(splice_type < fe_banks.size() && fe_banks[splice_type]);
                cluster += 1;
            }
        }
        Splice splice(SplicePlayParams{}, std::move(samples), num_sample_clusters, data.volume, data.pitch, data.rnd_pitch, 0.0f);
        std::size_t slot = 0;
        while (slot < splices_.size() && splices_[slot]) ++slot;
        if (slot == splices_.size()) {
            splices_.push_back(std::optional<Splice>(std::move(splice)));
        } else {
            splices_[slot] = std::optional<Splice>(std::move(splice));
        }
        return SpliceId(static_cast<std::uint32_t>(slot));
    }

    Splice* splice_mut(SpliceId id) {
        if (id.value_ >= splices_.size() || !splices_[id.value_]) return nullptr;
        return &*splices_[id.value_];
    }

    SpliceSample* sample_mut(SampleId id) {
        Splice* splice = splice_mut(id.splice);
        if (!splice || id.index >= splice->samples_.size() || !splice->samples_[id.index]) return nullptr;
        return &*splice->samples_[id.index];
    }

public:
    // `Splice::Play` 0x82a7cfd8.
    void play_splice(AudioCore& core, SpliceId id, SplicePlayParams play, const SpliceUpdateParams& update) {
        Splice* splice = splice_mut(id);
        if (!splice) {
            return;
        }
        const float r = static_cast<float>(core.rand.rand()) * RAND_SCALE;
        splice->local_pitch_ = fmadd(r, splice->rnd_pitch_, splice->pitch_);
        splice->play_params_ = play;
        const auto count = static_cast<std::uint8_t>(splice->num_sample_clusters_);
        for (std::uint8_t index = 0; index < count; ++index) {
            play_sample(core, SampleId{id, index}, update);
        }
    }

private:
    // `SpliceSample::Play` 0x82a7c520: the random volume, pitch and trigger time.
    void play_sample(AudioCore& core, SampleId id, const SpliceUpdateParams& update) {
        SpliceSample* sample = sample_mut(id);
        if (!sample) {
            return;
        }
        sample->state = SampleState::WaitingToBeQueued;
        float r = static_cast<float>(core.rand.rand()) * RAND_SCALE;
        const float rnd_vol = sample->data.rnd_vol;
        const float one_minus = 1.0f - rnd_vol;
        const float x = fmadd(r, 2.0f, -1.0f);
        sample->local_random_volume = 1.0f;
        if (x <= 0.0f) {
            sample->local_random_volume = fnmsub(-x, one_minus, 1.0f);
        } else if (rnd_vol == 0.0f) {
            sample->local_random_volume = 4.0f;
        } else {
            const float range = 1.0f / (1.0f - one_minus) - 1.0f;
            sample->local_random_volume = fmadd(range, x, 1.0f);
        }
        r = static_cast<float>(core.rand.rand()) * RAND_SCALE;
        sample->local_pitch = fmadd(r, sample->data.rnd_pitch, sample->data.pitch);
        sample->last_pitch = sample->local_pitch;
        sample->time_to_trigger = sample->data.offset == 0.0f ? 0.0f : sample->data.offset;
        if (sample->data.rnd_offset != 0.0f) {
            r = static_cast<float>(core.rand.rand()) * RAND_SCALE;
            sample->time_to_trigger = fmadd(r, sample->data.rnd_offset, sample->time_to_trigger);
        }
        if (sample->time_to_trigger == 0.0f) {
            const auto priority = static_cast<std::int8_t>(sample->data.priority);
            add_queued_sample(core, SpliceSamplePair{id, priority, update});
        }
    }

    // `SpliceManager::AddQueuedSample` 0x82a7c218.
    bool add_queued_sample(AudioCore& core, SpliceSamplePair pair) {
        if (!pair.sample) {
            return false;
        }
        const SampleId id = *pair.sample;
        if (num_queued_ < MAX_QUEUED) {
            queued_[num_queued_] = pair;
            num_queued_ += 1;
            if (SpliceSample* sample = sample_mut(id)) {
                sample->state = SampleState::Queued;
            }
            return true;
        }
        if (SpliceSample* sample = sample_mut(id)) {
            sample->state = SampleState::Culled;
        }
        begin_destroy(core, id);
        return false;
    }

    // `SpliceManager::RemoveEntry` 0x82a7b5c0.
    void remove_entry(SampleId id) {
        for (auto& slot : active_) {
            if (slot.sample == id) {
                slot = SpliceSamplePair{std::nullopt, -1, slot.update};
                num_active_ -= 1;
                return;
            }
        }
        for (std::size_t position = 0; position < num_queued_; ++position) {
            if (queued_[position].sample == id) {
                queued_[position].sample = std::nullopt;
                queued_[position].priority = -1;
                std::copy(queued_.begin() + static_cast<std::ptrdiff_t>(position + 1),
                          queued_.begin() + static_cast<std::ptrdiff_t>(num_queued_),
                          queued_.begin() + static_cast<std::ptrdiff_t>(position));
                num_queued_ -= 1;
                return;
            }
        }
    }

    // `SpliceSample::ReleaseRWACVoice` 0x82a7ad50.
    void release_voice(AudioCore& core, SampleId id) {
        SpliceSample* sample = sample_mut(id);
        if (!sample) {
            return;
        }
        if (sample->voice) {
            const VoiceId voice = *sample->voice;
            sample->voice.reset();
            core.release_voice(voice);
            sample->plugins.fill(std::nullopt);
        }
    }

    // `SpliceSample::BeginDestory` 0x82a7b960.
    void begin_destroy(AudioCore& core, SampleId id) {
        const SpliceSample* found = sample_mut(id);
        if (!found) {
            return;
        }
        const SampleState state = found->state;
        bool finished = false;
        switch (state) {
        case SampleState::Off:
        case SampleState::WaitingToBeQueued:
            finished = true;
            break;
        case SampleState::Queued:
            remove_entry(id);
            finished = true;
            break;
        case SampleState::Playing:
            remove_entry(id);
            release_voice(core, id);
            finished = true;
            break;
        case SampleState::Culled:
            release_voice(core, id);
            finished = false;
            break;
        case SampleState::Finished:
            finished = false;
            break;
        }
        if (finished) {
            if (SpliceSample* sample = sample_mut(id)) {
                sample->state = SampleState::Finished;
            }
        }
    }

    // `SpliceSample::CreateVoiceInstance` 0x82a7ba80.
    void create_voice_instance(AudioCore& core, SampleId id, SplicePlayParams play) {
        using namespace splicer_detail;
        SpliceSample* sample = sample_mut(id);
        if (!sample) {
            return;
        }
        const bool stereo = sample->data.az == -127.0f;
        sample->is_stereo = stereo;
        const std::uint8_t channels = stereo ? std::uint8_t{2} : std::uint8_t{1};
        std::array<std::optional<std::uint8_t>, 7> map{};
        map[SND_PLAYER] = std::uint8_t{0};
        std::vector<PlugInConfig> configs{PlugInConfig{kind::SndPlayer1{1.0f}, channels}};
        if (sample->data.lfe_only) {
            configs.push_back(PlugInConfig{kind::Gain{}, channels});
            configs.push_back(PlugInConfig{kind::Route{}, 1});
            map[GAIN] = std::uint8_t{1};
            map[ROUTE] = std::uint8_t{2};
        } else {
            configs.push_back(PlugInConfig{kind::Resample{}, channels});
            map[RESAMPLE] = std::uint8_t{1};
            if (play.allow_time_stretch || sample->data.time_stretch != 1.0f) {
                // `TimeStretch` ('TSt0') is not ported; no bank sample or caller needs it.
                map[TIME_STRETCH] = std::nullopt;
            }
            map[GAIN] = static_cast<std::uint8_t>(configs.size());
            configs.push_back(PlugInConfig{kind::Gain{}, channels});
            if (!stereo) {
                map[PAN] = static_cast<std::uint8_t>(configs.size());
                configs.push_back(PlugInConfig{kind::Pan2D1{std::nullopt}, 6});
            }
            map[SEND] = static_cast<std::uint8_t>(configs.size());
            configs.push_back(PlugInConfig{kind::Send{}, stereo ? std::uint8_t{2} : std::uint8_t{6}});
        }
        const std::optional<VoiceId> voice = core.create_voice(0, "Splice", std::span<const PlugInConfig>(configs));
        sample = sample_mut(id);
        if (!sample) {
            return;
        }
        sample->voice = voice;
        if (voice && !sample->world) if (auto* v = core.voice_mut(*voice)) v->core.world = false; // a front-end splice: not paused
        for (std::size_t i = 0; i < sample->plugins.size(); ++i) {
            sample->plugins[i] = voice && map[i] ? std::optional<PluginRef>(PluginRef{*voice, *map[i]}) : std::nullopt;
        }
    }

    std::optional<std::pair<DataRef, DataRef>> sample_data(const SampleRef& sample) const {
        // `sample.splice_type as usize`: a negative type sign-extends past every container.
        const auto splice_type = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(sample.splice_type));
        if (splice_type >= containers_.size() || !containers_[splice_type]) return std::nullopt;
        const SpliceBank& bank = *containers_[splice_type];
        if (sample.sample_index >= bank.toc.size()) return std::nullopt;
        const TocEntry& toc = bank.toc[sample.sample_index];
        const DataRef base{bank.bytes, bank.sample_base};
        return std::pair<DataRef, DataRef>(base.at(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(toc.sample_data))),
                                           base.at(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(toc.seek_table))));
    }

    // `SpliceSample::StartVoice` 0x82a7c6e0.
    void start_voice(AudioCore& core, SampleId id, SplicePlayParams play, const SpliceUpdateParams& update) {
        using namespace splicer_detail;
        SpliceSample* sample = sample_mut(id);
        if (!sample) {
            return;
        }
        sample->time_into_playback = sample->data.seek_point;
        sample->state = SampleState::Playing;
        create_voice_instance(core, id, play);
        sample = sample_mut(id);
        if (!sample) {
            return;
        }
        const SampleRef data = sample->data;
        std::optional<DataRef> ram_sample;
        std::optional<DataRef> seek_table;
        if (auto pair = sample_data(data)) {
            ram_sample = std::move(pair->first);
            seek_table = std::move(pair->second);
        }
        PlayParams params{};
        params.ram_sample = std::move(ram_sample);
        params.expel_mode = 1.0f;
        if (data.seek_point != 0.0f) {
            params.seek_time = static_cast<double>((data.pitch / data.time_stretch) * data.seek_point);
            params.seek_table = std::move(seek_table);
        }
        sample = sample_mut(id);
        if (!sample) {
            return;
        }
        const auto plugins = sample->plugins;
        if (const auto player = plugins[SND_PLAYER]) {
            core.play(*player, std::move(params));
        }
        if (const auto resample = plugins[RESAMPLE]) {
            const float pitch = sample->local_pitch * update.pitch;
            core.set_attribute(*resample, 0, pitch);
            sample->previous_parameters[RESAMPLE] = pitch;
        }
        if (const auto send = plugins[SEND]) {
            core.connect_send(*send, sample->sub_mix);
            core.set_attribute(*send, 0, 1.0f);
            sample->previous_parameters[SEND] = 1.0f;
        }
        if (const auto route = plugins[ROUTE]) {
            core.connect_route(*route, sample->sub_mix, 0.0f, 5.0f, 1.0f);
        }
        float volume = (sample->local_random_volume * sample->data.volume) * update.vol;
        sample->envelope_volume(volume);
        if (const auto gain = plugins[GAIN]) {
            core.set_attribute(*gain, 0, volume);
        }
        sample->previous_parameters[GAIN] = volume;
        if (const auto pan = plugins[PAN]) {
            const float az = fmadd(update.spread, sample->data.az, update.az);
            core.set_attribute(*pan, 0, az);
            sample->previous_parameters[PAN] = az;
        }
        if (const auto stretch = plugins[TIME_STRETCH]) {
            const float value = std::clamp(update.time_stretch * sample->data.time_stretch, 0.5f, 2.0f);
            core.set_attribute(*stretch, 0, value);
            sample->previous_parameters[TIME_STRETCH] = value;
        }
    }

    // `SpliceSample::Update` 0x82a7ca00.
    void update_sample(AudioCore& core, SampleId id, const SpliceUpdateParams& input) {
        using namespace splicer_detail;
        SpliceSample* sample = sample_mut(id);
        if (!sample) {
            return;
        }
        SpliceUpdateParams params = input;
        if (sample->time_to_trigger > 0.0f || std::isnan(sample->time_to_trigger)) {
            sample->time_to_trigger -= params.delta;
            if (sample->time_to_trigger <= 0.0f) {
                const auto priority = static_cast<std::int8_t>(sample->data.priority);
                add_queued_sample(core, SpliceSamplePair{id, priority, input});
            }
            return;
        }
        if (sample->state != SampleState::Playing) {
            return;
        }
        const float pitch = sample->local_pitch * params.pitch;
        const float last_pitch = sample->last_pitch;
        sample->last_pitch = params.pitch;
        sample->time_into_playback = fmadd(last_pitch, params.delta, sample->time_into_playback);
        const float time_stretch = sample->data.time_stretch * params.time_stretch;
        params.vol *= sample->data.volume * sample->local_random_volume;
        params.az = fmadd(sample->data.az, params.spread, params.az);
        params.pitch = pitch;
        params.time_stretch = time_stretch;
        sample->envelope_volume(params.vol);
        const float length = (sample->data.pitch / sample->local_pitch) * sample->data.duration;
        const bool expelled = sample->voice && core.voice_state(*sample->voice) == VoiceState::Expelled;
        const auto plugins = sample->plugins;
        if (length + 0.16f < sample->time_into_playback || expelled) {
            if (const auto resample = plugins[RESAMPLE]) {
                core.set_attribute(*resample, 0, 0.0f);
            }
            if (const auto gain = plugins[GAIN]) {
                core.set_attribute(*gain, 0, 0.0f);
            }
            if (const auto player = plugins[SND_PLAYER]) {
                core.stop(*player);
            }
            begin_destroy(core, id);
            return;
        }
        if (const auto pan = plugins[PAN]) {
            if (sample->previous_parameters[PAN] != params.az) {
                sample->previous_parameters[PAN] = params.az;
                core.set_attribute(*pan, 0, params.az);
            }
        }
        if (const auto stretch = plugins[TIME_STRETCH]) {
            const float value = std::clamp(params.time_stretch, 0.5f, 2.0f);
            core.set_attribute(*stretch, 0, value);
            sample->previous_parameters[TIME_STRETCH] = value;
        }
        if (const auto resample = plugins[RESAMPLE]) {
            if (sample->previous_parameters[RESAMPLE] != params.pitch) {
                sample->previous_parameters[RESAMPLE] = params.pitch;
                core.set_attribute(*resample, 0, params.pitch);
            }
        }
        if (sample->previous_parameters[GAIN] != params.vol) {
            sample->previous_parameters[GAIN] = params.vol;
            if (const auto gain = plugins[GAIN]) {
                core.set_attribute(*gain, 0, params.vol);
            }
        }
    }

public:
    // `Splice::Update` 0x82a7d088: applies the splice's volume and pitch to `update` (the
    // caller's parameters, as natively) and updates the samples; finished samples are deleted.
    void update_splice(AudioCore& core, SpliceId id, SpliceUpdateParams& update) {
        Splice* splice = splice_mut(id);
        if (!splice) {
            return;
        }
        update.vol *= splice->volume_;
        update.pitch *= splice->local_pitch_;
        const auto count = static_cast<std::uint8_t>(splice->num_sample_clusters_);
        for (std::uint8_t index = 0; index < count; ++index) {
            const SampleId sample{id, index};
            if (!sample_mut(sample)) {
                continue;
            }
            update_sample(core, sample, update);
            if (const SpliceSample* s = sample_mut(sample); s && s->state >= SampleState::Finished) {
                begin_destroy(core, sample);
                if (Splice* owner = splice_mut(id)) {
                    owner->samples_[index] = std::nullopt;
                }
            }
        }
    }

    // `Splice::IsPlaying` 0x82a7b8f8.
    bool is_playing(SpliceId id) const {
        if (id.value_ >= splices_.size() || !splices_[id.value_]) return false;
        const Splice& splice = *splices_[id.value_];
        const std::size_t count = std::min(splice.num_sample_clusters_, splice.samples_.size());
        for (std::size_t i = 0; i < count; ++i) {
            if (splice.samples_[i] && splice.samples_[i]->state < SampleState::Finished) return true;
        }
        return false;
    }

    // `Splice::~Splice` 0x82a7ac68: destroys the remaining samples.
    void release_splice(AudioCore& core, SpliceId id) {
        const Splice* splice = splice_mut(id);
        if (!splice) {
            return;
        }
        const auto count = static_cast<std::uint8_t>(splice->num_sample_clusters_);
        for (std::uint8_t index = 0; index < count; ++index) {
            const SampleId sample{id, index};
            if (sample_mut(sample)) {
                begin_destroy(core, sample);
            }
        }
        splices_.at(id.value_) = std::nullopt;
    }

private:
    // `SpliceManager::AddToActivelyPlaying` 0x82a7ce68: starts the sample's voice and takes the
    // first free active slot from `start`.
    void add_to_actively_playing(AudioCore& core, SpliceSamplePair pair, std::size_t start) {
        if (!pair.sample) {
            return;
        }
        const SampleId id = *pair.sample;
        const Splice* splice = splice_mut(id.splice);
        const SplicePlayParams play = splice ? splice->play_params_ : SplicePlayParams{};
        start_voice(core, id, play, pair.update);
        for (std::size_t i = start; i < active_.size(); ++i) {
            if (static_cast<std::uint8_t>(active_[i].priority) == 255) {
                active_[i] = pair;
                num_active_ += 1;
                break;
            }
        }
    }

    // `SpliceManager::Partition` 0x82a7aa90: moves entries of higher priority than the pivot
    // (signed compare) to the front.
    static std::size_t partition(std::span<SpliceSamplePair> array, std::size_t left, std::size_t right, std::size_t pivot) {
        const std::int8_t pivot_priority = array[pivot].priority;
        std::swap(array[pivot], array[right]);
        std::size_t store = left;
        for (std::size_t i = left; i <= right; ++i) {
            if (array[i].priority > pivot_priority) {
                std::swap(array[i], array[store]);
                store += 1;
            }
        }
        std::swap(array[store], array[right]);
        return store;
    }

    // `SpliceManager::QuickSort` 0x82a7b568: descending by priority.
    static void quick_sort(std::span<SpliceSamplePair> array, std::ptrdiff_t left, std::ptrdiff_t right) {
        while (right > left) {
            const auto pivot = static_cast<std::ptrdiff_t>(
                partition(array, static_cast<std::size_t>(left), static_cast<std::size_t>(right), static_cast<std::size_t>(left)));
            quick_sort(array, left, pivot - 1);
            left = pivot + 1;
        }
    }

    void cull(AudioCore& core, SpliceSamplePair pair) {
        if (pair.sample) {
            const SampleId id = *pair.sample;
            if (SpliceSample* sample = sample_mut(id)) {
                sample->state = SampleState::Culled;
            }
            begin_destroy(core, id);
        }
    }

public:
    // `SpliceManager::Update` 0x82a7d430 = `ProcessQueued` 0x82a7d1d8: starts the queued samples;
    // beyond 60 playing, the queue and the active table are sorted by priority and the lowest
    // are culled.
    void update(AudioCore& core) {
        const std::size_t queued = num_queued_;
        if (queued == 0) {
            return;
        }
        if (queued + num_active_ <= MAX_ACTIVE) {
            const std::size_t end = num_queued_;
            for (std::size_t i = 0; i < end; ++i) {
                const SpliceSamplePair pair = queued_[i];
                add_to_actively_playing(core, pair, 0);
                queued_[i].sample = std::nullopt;
                queued_[i].priority = -1;
            }
            num_queued_ = 0;
            return;
        }
        quick_sort(queued_, 0, static_cast<std::ptrdiff_t>(queued) - 1);
        const std::size_t free = MAX_ACTIVE - num_active_;
        std::size_t next = 0;
        for (std::size_t i = 0; i < free; ++i) {
            const SpliceSamplePair pair = queued_[i];
            add_to_actively_playing(core, pair, 0);
            queued_[i].sample = std::nullopt;
            queued_[i].priority = -1;
            next = i + 1;
        }
        quick_sort(active_, 0, static_cast<std::ptrdiff_t>(MAX_ACTIVE) - 1);
        std::size_t last = MAX_ACTIVE - 1;
        while (next != num_queued_) {
            if (last == 0 || active_[last].priority >= queued_[next].priority) {
                break;
            }
            const SpliceSamplePair victim = active_[last];
            cull(core, victim);
            active_[last] = SpliceSamplePair{std::nullopt, -1, victim.update};
            num_active_ -= 1;
            const SpliceSamplePair pair = queued_[next];
            add_to_actively_playing(core, pair, last);
            queued_[next].sample = std::nullopt;
            queued_[next].priority = -1;
            next += 1;
            last -= 1;
        }
        const std::size_t end = num_queued_;
        for (std::size_t i = next; i < end; ++i) {
            const SpliceSamplePair pair = queued_[i];
            cull(core, pair);
            queued_[i].sample = std::nullopt;
            queued_[i].priority = -1;
        }
        num_queued_ = 0;
    }
};

} // namespace skate3::viewer::audio::rwac
