// `Sk8::Audio::Utils`: the `fsel` clamps the audio objects use and `PathLine`, a value that moves through up to five
// timed stages (TU3 `ClearStages` 0x8248D368, `AddStage` 0x8248D3C0, `AddLinkedStage` 0x8248D498, `Update` 0x8248D510).
// C++ port of skate2-audio `utils.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt), with the TU3 difference: TU3 `AddStage` stores curve type 0 (linear)
// whatever it is passed, so every TU3 stage is linear and `Update`'s other curves (parabolic, inverse parabolic, the
// mix-table curve) are never reached; they are not ported. `Slope` is not ported (TU3's SFXObj_SkateBoard has no foot-brake
// slope).
#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace skate3::viewer::audio::rwac {

// `eCURVETYPE` 0, the only curve a TU3 stage gets.
inline constexpr std::int32_t CURVE_LINEAR = 0;

// `fsel(a, b, c)`: `b` when `a >= 0`, otherwise (and for NaN) `c`.
[[nodiscard]] inline float fsel(float a, float b, float c) { return a >= 0.f ? b : c; }

// The `fsel` pair the audio code clamps ratios with: below 0 gives 0, above `max` gives `max`, NaN gives `max`.
[[nodiscard]] inline float clamp_fsel(float value, float max) {
    const float low = fsel(-value, 0.f, value);
    return fsel(max - low, low, max);
}

// `Sk8::Audio::Utils::PathLine` (124 bytes: elapsed time, 6 lengths / starts / finishes, linked flags, curve types,
// stage count, current stage, `CurValue` at +0x74, `bComplete` at +0x78).
struct PathLine {
    float elapsed_time{};
    std::array<float, 6> length{};
    std::array<float, 6> start{};
    std::array<float, 6> finish{};
    std::array<bool, 6> is_linked{};
    std::array<std::int32_t, 6> curve_types{};
    std::int32_t num_stages{};
    std::int32_t cur_stage{};
    // `CurValue`.
    float cur_value{};
    // `bComplete`.
    bool complete{true};

    // `ClearStages` 0x8248D368 (also the constructor).
    void clear_stages() { *this = PathLine{}; }

    // `AddStage` 0x8248D3C0: lengths are milliseconds (x 0.001); a length that is not positive becomes 10 ms. The
    // first stage sets the value to its start. Five stages at most (-1 after). TU3 stores curve 0, ignoring `curve`.
    std::int32_t add_stage(float stage_start, float stage_finish, std::int32_t length_ms, std::int32_t /*curve*/) {
        if (num_stages == 5) return -1;
        const auto stage = static_cast<std::size_t>(num_stages);
        length[stage] = static_cast<float>(length_ms) * std::bit_cast<float>(0x3A83126Fu);
        if (!(length[stage] > 0.f)) length[stage] = std::bit_cast<float>(0x3C23D70Au);
        finish[stage] = stage_finish;
        start[stage] = stage_start;
        curve_types[stage] = CURVE_LINEAR;
        is_linked[stage] = false;
        complete = false;
        if (stage == 0) cur_value = start[0];
        num_stages += 1;
        return num_stages;
    }

    // `AddLinkedStage` 0x8248D498: a stage that starts where the previous one finished (at the time it is reached).
    std::int32_t add_linked_stage(float stage_finish, std::int32_t length_ms, std::int32_t curve) {
        if (num_stages == 0) return -1;
        add_stage(0.f, stage_finish, length_ms, curve);
        is_linked[static_cast<std::size_t>(num_stages - 1)] = true;
        return num_stages;
    }

    // `Update` 0x8248D510: the time left over at the end of a stage carries into the next one.
    void update(float delta_time) {
        if (complete || num_stages == 0) return;
        const auto stage = static_cast<std::size_t>(cur_stage);
        elapsed_time += delta_time;
        const float elapsed = elapsed_time;
        const float stage_length = length[stage];
        if (!(elapsed <= stage_length)) {
            cur_value = finish[stage];
            if (cur_stage < num_stages - 1) {
                elapsed_time = elapsed - stage_length;
                cur_stage += 1;
                const auto next = static_cast<std::size_t>(cur_stage);
                if (is_linked[next]) start[next] = finish[next - 1];
            } else {
                complete = true;
            }
            return;
        }
        // CURVE_LINEAR (the only TU3 curve): (finish - start) x (elapsed / length) + start, fused as Rust's mul_add.
        cur_value = std::fmaf(finish[stage] - start[stage], elapsed / stage_length, start[stage]);
    }
};

} // namespace skate3::viewer::audio::rwac
