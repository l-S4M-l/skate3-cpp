// `GrainPlayer::AudBoard` (map library `GrainPlayer`): the rolling-sound granulator. Two
// one-shot "slices" of a `.grain` file alternate; each fades in, sustains and fades out while
// the next starts at a fresh offset inside a window that the intensity slides across the file.
// Offsets are drawn from the holes the recent grains leave, so the same stretch does not repeat.
//
// `Process` runs as a `TIMERSTAGE_BEFORECOMMANDS` timer ("Grain Player"), so the voices and
// events it issues execute in the same mixer frame.
// C++ port of skate2-audio `grain_player.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "core.hpp"
#include "decoder.hpp"
#include "plugins/snd_player.hpp"
#include "random.hpp"
#include "rwac_math.hpp"
#include "splicer.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// `GrainPlayer::UpdateParams`.
struct UpdateParams {
    float volume{};
    float pitch{};
    std::int32_t azimuth{};
    float intensity{};

    bool operator==(const UpdateParams&) const = default;
};

// `GrainPlayer::GrainParams` (the `aud_skateboard` grain attribute's five floats).
struct GrainParams {
    float fade_in_time{};
    float sustain_time{};
    float fade_out_time{};
    float window_size{};
    float percentage_drift{};

    bool operator==(const GrainParams&) const = default;
};

namespace grain_player_detail {

// `AudBoard::GrainDescription`.
struct GrainDescription {
    float start;
    float end;
    std::int16_t next;

    bool operator==(const GrainDescription&) const = default;
};

inline constexpr GrainDescription UNUSED{-1.0f, -1.0f, 0};
// `__real_30000000`: 2^-31.
inline constexpr float RANDOM_SCALE = std::bit_cast<float>(0x30000000u);
inline constexpr std::size_t MAX_HOLES = 64;

// `SampleDef::eEnvelopeState`.
inline constexpr std::int32_t FADING_IN = 1;
inline constexpr std::int32_t SUSTAINING = 2;
inline constexpr std::int32_t FADING_OUT = 3;

// `AudBoard::SampleDef`: one slice's voice (`SndPlayer1`, `Resample`, `GainFader`, `Send`).
struct SampleDef {
    std::optional<VoiceId> voice;
    float time_left_of_state;
    float start_time;
    float intensity;
    std::int32_t envelope_state;

    static const SampleDef EMPTY;

    std::optional<PluginRef> plugin(std::uint8_t index) const {
        if (voice) return PluginRef{*voice, index};
        return std::nullopt;
    }

    // `SampleDef::Reset` 0x829c90f8.
    void reset(AudioCore& core);

    // `SampleDef::FadeIn` 0x829c9210: the `GainFader` rises to 1 along curve 1.
    void fade_in(AudioCore& core, float time) {
        if (const auto fader = plugin(2)) {
            core.start_fade(*fader, 0.0, time, 1.0f, 1.0f);
        }
        time_left_of_state = time;
        envelope_state = FADING_IN;
    }

    // `SampleDef::FadeOut` 0x829c9290.
    void fade_out(AudioCore& core, float time) {
        time_left_of_state = time;
        envelope_state = FADING_OUT;
        if (const auto fader = plugin(2)) {
            core.start_fade(*fader, 0.0, time, 0.0f, 1.0f);
        }
    }
};

inline constexpr SampleDef SampleDef::EMPTY{std::nullopt, 0.0f, 0.0f, 0.0f, FADING_IN};

inline void SampleDef::reset(AudioCore& core) {
    if (voice) {
        core.release_voice(*voice);
    }
    *this = EMPTY;
}

// `AudBoard::CountHoles` 0x829c94b0 (defined below).
inline void count_holes(GrainDescription& hole, std::array<GrainDescription, MAX_HOLES>& free, std::size_t& count, float grain_size,
                        float window_start, float window_end);

} // namespace grain_player_detail

class AudBoard;

// A `.grain` file: its SNR offset, length in seconds, seek table from byte 8 and SNR sample.
struct GrainData {
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;

private:
    friend class AudBoard;

    std::uint32_t word(std::size_t at) const {
        if (!bytes || at > bytes->size() || bytes->size() - at < 4) return 0;
        const std::uint8_t* b = bytes->data() + at;
        return (static_cast<std::uint32_t>(b[0]) << 24) | (static_cast<std::uint32_t>(b[1]) << 16) |
               (static_cast<std::uint32_t>(b[2]) << 8) | static_cast<std::uint32_t>(b[3]);
    }
};

// `GrainPlayer::AudBoard`.
class AudBoard {
    using GrainDescription = grain_player_detail::GrainDescription;
    using SampleDef = grain_player_detail::SampleDef;
    static constexpr std::size_t MAX_HOLES = grain_player_detail::MAX_HOLES;

public:
    UpdateParams params;
    GrainParams grain_params;

private:
    bool is_debug_playback_;
    std::optional<PluginRef> sub_mix_;
    bool initialized_;
    float file_length_;
    std::optional<DataRef> sek_data_;
    std::optional<DataRef> snr_data_;
    std::array<SampleDef, 2> samples_;
    std::int32_t last_created_;
    // The timer id the owner gave `Initialize` (`mTimerHandle`).
    std::uint32_t timer_;
    std::array<GrainDescription, 16> usage_;
    std::int16_t start_used_list_;
    std::int16_t last_used_;
    std::int16_t start_of_unused_list_;

    // Rust's bounds-checked `self.usage[i as usize]` (a -1 link panics there; here it throws).
    GrainDescription& usage_at(std::int16_t i) { return usage_.at(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(i))); }

public:
    // `AudBoard::AudBoard` 0x829c9578 (Rust `new` / `Default`).
    AudBoard()
        : params{1.0f, 1.0f, 0, 0.0f},
          grain_params{
              std::bit_cast<float>(0x3C23D70Au),
              0.5f,
              std::bit_cast<float>(0x3C23D70Au),
              4.0f,
              std::bit_cast<float>(0x3D4CCCCDu),
          },
          is_debug_playback_(false),
          sub_mix_(std::nullopt),
          initialized_(false),
          file_length_(0.0f),
          sek_data_(std::nullopt),
          snr_data_(std::nullopt),
          samples_{SampleDef::EMPTY, SampleDef::EMPTY},
          last_created_(0),
          timer_(0),
          start_used_list_(0),
          last_used_(0),
          start_of_unused_list_(0) {
        usage_.fill(grain_player_detail::UNUSED);
    }

    [[nodiscard]] bool initialized() const { return initialized_; }

    [[nodiscard]] std::uint32_t timer() const { return timer_; }

private:
    // `AudBoard::InitVariables` 0x829c9d38: the usage table holds the sentinel grain 0
    // (-2..-1) and the free list 1..15; the timer starts.
    void init_variables(AudioCore& core, std::uint32_t timer_id) {
        last_created_ = 0;
        last_used_ = 0;
        start_used_list_ = 0;
        start_of_unused_list_ = 1;
        for (std::size_t index = 0; index < usage_.size(); ++index) {
            usage_[index] = GrainDescription{grain_player_detail::UNUSED.start, grain_player_detail::UNUSED.end,
                                             static_cast<std::int16_t>(static_cast<std::int16_t>(index) + 1)};
        }
        usage_[0].end = -1.0f;
        is_debug_playback_ = false;
        usage_[15].next = -1;
        usage_[0].next = -1;
        usage_[0].start = -2.0f;
        timer_ = timer_id;
        core.add_before_commands_timer(timer_id);
        initialized_ = true;
    }

public:
    // `AudBoard::Initialize` 0x829c9e20.
    void initialize(AudioCore& core, PluginRef sub_mix, const GrainData& data, std::uint32_t timer_id) {
        init_variables(core, timer_id);
        sub_mix_ = sub_mix;
        const auto snr_offset = static_cast<std::size_t>(data.word(0));
        file_length_ = std::bit_cast<float>(data.word(4));
        sek_data_ = DataRef{data.bytes, 8};
        snr_data_ = DataRef{data.bytes, snr_offset};
    }

    // `AudBoard::Update` 0x829799f0.
    void update(UpdateParams new_params) { params = new_params; }

    // `AudBoard::Start` 0x829c9aa0.
    void start(AudioCore& core, RwRandom& rng) {
        const float offset = next_grain_offset(rng);
        create_new_slice(core, 0, offset);
    }

    // `AudBoard::Destroy` 0x829c9160.
    void destroy(AudioCore& core) {
        if (!initialized_) {
            return;
        }
        for (auto& sample : samples_) {
            sample.reset(core);
        }
        core.remove_before_commands_timer(timer_);
        initialized_ = false;
    }

private:
    // `AudBoard::CreateNewSlice` 0x829c9300.
    void create_new_slice(AudioCore& core, std::size_t index, float start_time) {
        const std::array<PlugInConfig, 4> configs{
            PlugInConfig{kind::SndPlayer1{1.0f}, 1},
            PlugInConfig{kind::Resample{}, 1},
            PlugInConfig{kind::GainFader{}, 1},
            PlugInConfig{kind::Send{}, 1},
        };
        SampleDef& sample = samples_[index];
        sample.voice = core.create_voice(0, "Unknown", std::span<const PlugInConfig>(configs));
        if (!(start_time >= 0.0f)) {
            start_time = 0.0f;
        } else if (!(start_time <= file_length_)) {
            start_time = file_length_;
        }
        if (const auto player = sample.plugin(0)) {
            PlayParams play{};
            play.start_time = 0.0;
            play.stream_file_offset = 0.0;
            play.seek_time = static_cast<double>(start_time);
            play.stream_path = std::nullopt;
            play.ram_sample = snr_data_;
            play.seek_table = sek_data_;
            play.stream_pool = 0;
            play.expel_mode = 1.0f;
            core.play(*player, std::move(play));
        }
        if (const auto fader = sample.plugin(2)) {
            core.start_fade(*fader, 0.0, 0.0f, 0.0f, 0.0f);
        }
        sample.fade_in(core, grain_params.fade_in_time);
        if (const auto send = sample.plugin(3)) {
            core.connect_send(*send, sub_mix_);
            core.set_attribute(*send, 0, params.volume);
        }
        sample.start_time = start_time;
        sample.intensity = params.intensity;
        if (const auto elapsed = trace_elapsed()) {
            std::fprintf(stderr,
                         "%9.3f grain timer %u slice %zu start %.3f intensity %.3f volume %.4f pitch %.4f window %.2f sustain %.2f "
                         "fade %.2f/%.2f length %.2f\n",
                         *elapsed, static_cast<unsigned>(timer_), index, static_cast<double>(start_time),
                         static_cast<double>(params.intensity), static_cast<double>(params.volume), static_cast<double>(params.pitch),
                         static_cast<double>(grain_params.window_size), static_cast<double>(grain_params.sustain_time),
                         static_cast<double>(grain_params.fade_in_time), static_cast<double>(grain_params.fade_out_time),
                         static_cast<double>(file_length_));
        }
    }

    // `AudBoard::GetNextGrainOffset` 0x829c96c0: a free grain-sized stretch of the window,
    // chosen at random and recorded in the start-sorted usage list. With no free stretch, or
    // once all fifteen entries were used, the list restarts from the last grain; a window of
    // one grain or less then returns its start.
    float next_grain_offset(RwRandom& rng) {
        using grain_player_detail::count_holes;
        using grain_player_detail::UNUSED;
        for (;;) {
            const GrainParams& grain = grain_params;
            const float grain_size = (grain.sustain_time + grain.fade_out_time) + grain.fade_in_time;
            const float window_start = (file_length_ - grain.window_size) * params.intensity;
            const float window_end = grain.window_size + window_start;
            const std::int32_t grains_per_window = fctiwz(grain.window_size / grain_size);
            std::array<GrainDescription, MAX_HOLES> holes;
            holes.fill(UNUSED);
            std::size_t count = 0;
            const float first = usage_at(start_used_list_).start;
            if (!(window_start >= first)) {
                GrainDescription hole{window_start, first, 0};
                count_holes(hole, holes, count, grain_size, window_start, window_end);
            }
            {
                std::int16_t index = start_used_list_;
                while (index != -1) {
                    const GrainDescription entry = usage_at(index);
                    const float end = entry.next == -1 ? file_length_ : usage_at(entry.next).start;
                    GrainDescription hole{entry.end, end, 0};
                    count_holes(hole, holes, count, grain_size, window_start, window_end);
                    index = entry.next;
                }
            }
            if (count != 0 && last_used_ != 15) {
                return use_random_hole(rng, holes, count);
            }
            usage_[0] = usage_at(last_used_);
            usage_[0].next = -1;
            start_used_list_ = 0;
            last_used_ = 0;
            start_of_unused_list_ = 1;
            for (std::size_t index = 1; index < 16; ++index) {
                usage_[index] = GrainDescription{UNUSED.start, UNUSED.end, static_cast<std::int16_t>(static_cast<std::int16_t>(index) + 1)};
            }
            usage_[15].next = -1;
            if (grains_per_window <= 1) {
                return window_start;
            }
        }
    }

    // The tail of `GetNextGrainOffset`: `rw::math::Random` picks a hole, which takes the head
    // of the free list and is linked in by start.
    float use_random_hole(RwRandom& rng, const std::array<GrainDescription, MAX_HOLES>& holes, std::size_t count) {
        const float random = static_cast<float>(rng.next_u32());
        const std::int16_t new_ = start_of_unused_list_;
        start_of_unused_list_ = usage_at(new_).next;
        const std::int32_t pick = fctiwz(((random * grain_player_detail::RANDOM_SCALE) * 0.5f) * static_cast<float>(count));
        // A draw that rounds to 1.0 reads the next, still unused, hole as natively.
        const auto pick_index = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(pick));
        usage_at(new_) = pick_index < holes.size() ? holes[pick_index] : grain_player_detail::UNUSED;
        last_used_ = new_;
        const float start = usage_at(new_).start;
        std::int16_t previous = -1;
        std::int16_t current = start_used_list_;
        if (!(usage_at(current).start >= start)) {
            for (;;) {
                previous = current;
                current = usage_at(current).next;
                if (current == -1 || !(usage_at(current).start < start)) {
                    break;
                }
            }
        }
        if (current == -1) {
            usage_at(previous).next = new_;
            usage_at(new_).next = -1;
        } else if (previous == -1) {
            start_used_list_ = new_;
            usage_at(new_).next = current;
        } else {
            usage_at(new_).next = current;
            usage_at(previous).next = new_;
        }
        return start;
    }

public:
    // `AudBoard::Process` 0x829c9ad8 (the timer, with the timer period): a slice whose
    // intensity drifted too far from the current one fades out for a new slice; each live
    // slice follows the volume and pitch, and its envelope advances (sustain at the pitch's
    // rate). A slice whose sustain ends fades out and the other one restarts.
    void process(AudioCore& core, RwRandom& rng, float dt) {
        using grain_player_detail::FADING_IN;
        using grain_player_detail::FADING_OUT;
        using grain_player_detail::SUSTAINING;
        const auto last = static_cast<std::size_t>(last_created_);
        const float drift = grain_params.percentage_drift;
        const float difference = samples_[last].intensity - params.intensity;
        if ((difference > drift || !(difference >= -drift)) && !is_debug_playback_ && samples_[last].voice.has_value()) {
            const auto other = static_cast<std::size_t>((last_created_ + 1) % 2);
            if (samples_[other].voice.has_value()) {
                if (samples_[other].envelope_state != FADING_OUT) {
                    samples_[other].fade_out(core, grain_params.fade_out_time);
                }
            } else {
                if (samples_[last].envelope_state != FADING_OUT) {
                    samples_[last].fade_out(core, grain_params.fade_out_time);
                }
                const float offset = next_grain_offset(rng);
                create_new_slice(core, other, offset);
                last_created_ = (last_created_ + 1) % 2;
            }
        }
        for (std::size_t index = 0; index < 2; ++index) {
            if (!samples_[index].voice) {
                continue;
            }
            const VoiceId voice = *samples_[index].voice;
            core.set_attribute(PluginRef{voice, 3}, 0, params.volume);
            core.set_attribute(PluginRef{voice, 1}, 0, params.pitch);
            SampleDef& sample = samples_[index];
            const std::int32_t state = sample.envelope_state;
            sample.time_left_of_state =
                state == SUSTAINING ? -fmadd(params.pitch, dt, -sample.time_left_of_state) : sample.time_left_of_state - dt;
            if (!(sample.time_left_of_state < 0.0f)) {
                continue;
            }
            switch (state) {
            case FADING_IN:
                sample.envelope_state = SUSTAINING;
                sample.time_left_of_state = grain_params.sustain_time;
                break;
            case SUSTAINING:
                sample.fade_out(core, grain_params.fade_out_time);
                if (!is_debug_playback_) {
                    const std::size_t other = (index + 1) % 2;
                    if (samples_[other].voice.has_value()) {
                        samples_[other].reset(core);
                    }
                    const float offset = next_grain_offset(rng);
                    create_new_slice(core, other, offset);
                    last_created_ = static_cast<std::int32_t>(other);
                }
                break;
            case FADING_OUT:
                sample.reset(core);
                break;
            default:
                break;
            }
        }
    }
};

namespace grain_player_detail {

// `AudBoard::CountHoles` 0x829c94b0: the grain-sized pieces of `hole` (clipped to the window)
// that fit in it, up to 64 in all.
inline void count_holes(GrainDescription& hole, std::array<GrainDescription, MAX_HOLES>& free, std::size_t& count, float grain_size,
                        float window_start, float window_end) {
    if (count >= MAX_HOLES || hole.end < window_start || hole.start > window_end) {
        return;
    }
    if (!(hole.start >= window_start)) {
        hole.start = window_start;
    }
    if (!(hole.end <= window_end)) {
        hole.end = window_end;
    }
    if (hole.end - hole.start < grain_size) {
        return;
    }
    for (;;) {
        free[count].start = hole.start;
        free[count].end = hole.start + grain_size;
        count += 1;
        const float start = hole.start + grain_size;
        const float remaining = hole.end - start;
        hole.start = start;
        if (remaining < grain_size || start + grain_size > window_end || count >= MAX_HOLES) {
            return;
        }
    }
}

} // namespace grain_player_detail

} // namespace skate3::viewer::audio::rwac
