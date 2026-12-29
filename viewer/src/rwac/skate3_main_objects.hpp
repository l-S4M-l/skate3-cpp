// Two of TU3's MAIN-state mixer objects (MixMap state 0): SFXObj_Jitter (object 14) and SFXObj_VU (object 10).
//
// SFXObj_Jitter (InitSFX sub_824EF0B8, UpdateParams 0x824EF378, Jitterer::Update 0x824EF4C8, value lookup
// sub_824EF458): up to thirty jitterers, one per leaf collection of `aud_jitter` under "default". Each holds a value
// that wanders between midpoint - range and midpoint + range by random steps. The `nicotine1..6` jitterers write
// their value to the object's DMix input of their index every update (the MixMap flutters the rolling, cloth and
// camera-man levels and pitches with them); the `chain1_*` ones are read by GlobalEffects for the EQ of the effect
// sub mixes that do not take their own attributes (sub_82491180). TU3's Jitterer is Skate 2's (skate2-audio
// main_objects.rs `Jitterer::update`, Wispp, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt) with its collection key in front and no multiplier: the input is
// the position itself, held in 0..32767.
//
// SFXObj_VU (UpdateParams 0x824EDBE8): the Music Master's VuMeter (rw::audio::core::VuMeter: the RMS of each channel
// over its window, 30 ms rounded to mix frames when built without parameters) averaged over channels 0..4, times the
// `aud_general` "vu" scale (music 50, speech 85), as a 0..32767 input (0 music, 1 speech), each moving at most its
// Max_*_VU_Change_Per_Frame an update (music 100, speech 2000). The MixMap ducks the world ambience under loud music
// with input 0 and lifts the FE sounds.
#pragma once

#include "random.hpp"
#include "rwac_math.hpp"
#include "utils.hpp"
#include "vault.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <vector>

namespace skate3::viewer::audio::rwac {

struct Skate3Jitterer {
    std::uint64_t key{};
    float pos{}, delta{}, max_delta{}, min_delta{}, mid{}, range{};
    bool nicotine{};      // attribute 8F956FBAD301AE26: writes a DMix input
    std::int32_t index{}; // attribute E7D491E2EB228F54: which input

    // `Jitterer::Update` 0x824EF4C8: a step of (Random() % 2001 - 1000) / 1000 of the delta span, pushed away from zero
    // by the minimum delta, joins the delta, which stays within the maximum; a position past either bound reflects back
    // and reverses the delta.
    void update(RwRandom& rng) {
        const auto draw = static_cast<std::int32_t>(rng.next_u32() % 2001u) - 1000;
        float step = (max_delta - min_delta) * (static_cast<float>(draw) * std::bit_cast<float>(0x3A83126Fu));
        step = step < 0.f ? step - min_delta : min_delta + step;
        float d = step + delta;
        const float low = -max_delta;
        d = fsel(low - d, low, d);
        d = fsel(max_delta - d, d, max_delta);
        delta = d;
        const float upper = mid + range;
        const float lower = mid - range;
        float p = d + pos;
        if (!(p <= upper)) {
            delta = d * -1.f;
            p = upper - (p - upper);
        } else if (p < lower) {
            delta = d * -1.f;
            p = (lower - p) + lower;
        }
        p = fsel(lower - p, lower, p);
        pos = fsel(upper - p, p, upper);
    }
};

class Skate3Jitter {
    static constexpr std::uint64_t AUD_JITTER = 0x0AB9F005A2C8FBC7ull;
    static constexpr std::uint64_t PARAMS = 0xB66AAD957873A8B3ull;   // eJitterParams: midpoint, range, max delta, min delta
    static constexpr std::uint64_t NICOTINE = 0x8F956FBAD301AE26ull;
    static constexpr std::uint64_t INDEX = 0xE7D491E2EB228F54ull;
    // The leaf collections under "default" (AttribSysUtils::GetLeafCollections). HOST: their order in TU3's list is not
    // recovered; it only decides which random draw each jitterer takes.
    static constexpr std::array<std::uint64_t, 24> LEAVES{
        0x6AEEEEB9D17C464Dull, 0xB5E641CC0B983A3Full, 0xFB7567C027EF051Cull, 0x5FBCB3B89B066128ull, 0x02D9546BE518D5A1ull,
        0xC20C6630396E9EDBull, // nicotine1..6
        0xE17029CE4388E1E8ull, 0xC27373E7FD2DCE47ull, 0xEA2ED27D25247927ull, // chain1 frequency / gain / q eq1
        0x816A58ECCCD4112Dull, 0x8802BC5475904597ull, 0xD4ED2F0BA77ACAB5ull, // chain1 frequency / gain / q eq2
        0xF88F9621DE824070ull, 0x0DFA1456B4DE6D74ull, 0x88008F15F2A4394Aull, // chain2 eq1
        0xE5C4194AB80920EAull, 0xDB37CAD093CEAC1Dull, 0x7253590E0399A524ull, // chain2 eq2
        0x655F9BEE06BE269Cull, 0xE58A308607FDB428ull, 0x25355B0B6BBB82A7ull, // chain3 eq1
        0x7276EC7A5EA8BBDCull, 0xFA0359BD8FB40469ull, 0xE0A49CF4F825146Bull, // chain3 eq2
    };
    std::vector<Skate3Jitterer> jitterers_;

public:
    // The chain the effect sub mixes read (sub_82491180): frequency, gain and Q of its two PeakingIir2s.
    static constexpr std::array<std::array<std::uint64_t, 3>, 2> CHAIN1{{
        {0xE17029CE4388E1E8ull, 0xC27373E7FD2DCE47ull, 0xEA2ED27D25247927ull},
        {0x816A58ECCCD4112Dull, 0x8802BC5475904597ull, 0xD4ED2F0BA77ACAB5ull},
    }};

    bool initialised() const { return !jitterers_.empty(); }

    // `InitSFX` sub_824EF0B8: each leaf's parameters, starting at its midpoint with no delta. Returns false while the
    // vault has no jitter collections (db.big not open yet).
    bool init(const Vault& vault) {
        if (initialised()) return true;
        for (const auto key : LEAVES) {
            const Collection c{AUD_JITTER, key};
            if (!vault.has_collection(c)) continue;
            const auto bytes = vault.bytes(c, PARAMS, 0, 16);
            const auto word = [&](std::size_t at) {
                const std::uint32_t u = (std::uint32_t(bytes[at]) << 24) | (std::uint32_t(bytes[at + 1]) << 16) |
                                        (std::uint32_t(bytes[at + 2]) << 8) | std::uint32_t(bytes[at + 3]);
                return std::bit_cast<float>(u);
            };
            Skate3Jitterer j;
            j.key = key;
            j.mid = word(0);
            j.range = word(4);
            j.max_delta = word(8);
            j.min_delta = word(12);
            j.pos = j.mid;
            j.nicotine = vault.boolean(c, NICOTINE);
            j.index = vault.i32(c, INDEX);
            jitterers_.push_back(j);
        }
        return initialised();
    }

    // `UpdateParams` 0x824EF378: every jitterer steps; a nicotine one sets DMix input `index` to its position held in
    // 0..32767. `set_input(index, value)`.
    template <class SetInput> void update(RwRandom& rng, SetInput&& set_input) {
        for (auto& j : jitterers_) {
            if (j.key != 0) j.update(rng);
            if (!j.nicotine) continue;
            float value = fsel(-j.pos, 0.f, j.pos);
            value = fsel(32767.f - value, value, 32767.f);
            std::int32_t word = fctiwz(value);
            if (word < 0) word = 0;
            else if (word > 0x7FFF) word = 0x7FFF;
            set_input(j.index, word);
        }
    }

    // sub_824EF458: the position of the jitterer of collection `key`, 0 when there is none.
    float value(std::uint64_t key) const {
        for (const auto& j : jitterers_)
            if (j.key == key) return j.pos;
        return 0.f;
    }
};

class Skate3Vu {
    static constexpr Collection VU{0xC1831BDB6CB1B1EAull, 0x0848917DC9CE302Aull}; // aud_general "vu"
    std::int32_t last_music_{}, last_speech_{};

    static std::int32_t limited(std::int32_t value, std::int32_t last, std::int32_t max) {
        if (value <= last) {
            if (value < last && last - value > max) value = last - max;
        } else if (value - last > max) {
            value = max + last;
        }
        return value;
    }
    static std::int32_t q15(float v) {
        const std::int32_t word = fctiwz(v);
        return word < 0 ? 0 : word > 0x7FFF ? 0x7FFF : word;
    }

public:
    // `UpdateParams` 0x824EDBE8. `music_vu` / `speech_vu`: the masters' VuMeter RMS averaged over channels 0..4.
    template <class SetInput> void update(const Vault& vault, float music_vu, float speech_vu, SetInput&& set_input) {
        std::int32_t music = q15((vault.f32(VU, 0x778205B5D178A261ull) * music_vu) * 32767.f);
        music = limited(music, last_music_, vault.i32(VU, 0x5789355ED71A35F2ull));
        last_music_ = music;
        set_input(0, music < 0 ? 0 : music > 0x7FFF ? 0x7FFF : music);
        std::int32_t speech = q15((vault.f32(VU, 0x9358382E1EFEB068ull) * speech_vu) * 32767.f);
        speech = limited(speech, last_speech_, vault.i32(VU, 0xEAA1E0298B6AC1B8ull));
        last_speech_ = speech;
        set_input(1, speech < 0 ? 0 : speech > 0x7FFF ? 0x7FFF : speech);
    }
};

// The combo-multiplier part of TU3's `SFXObj_Music::UpdateParams` 0x824D1208: Music DMix input 3 (sub_824898C8: the x3
// flag) and input 6, a level slewed toward the aud_general "rockstar" target of the current multiplier. In the retail
// MixMap these open the "L4" pop / landing layers of the Contacts object and lift the board while a big line runs.
class Skate3ComboEmphasis {
    static constexpr Collection ROCKSTAR{0xC1831BDB6CB1B1EAull, 0x47EC76B4F9FC79F6ull}; // aud_general "rockstar"
    std::int32_t last_{}; // this + 176

public:
    // `flags`: the game's combo multiplier word (game + 0x2F0D0): 0x8000 = x1.5, 0x4000 = x2, 0x2000 = x3.
    // sub_824898C8's other terms: audio state 8, a lesson's slowed time, is MainMixObjects's; HOST: a challenge's replay on show (the port plays the ride's sounds as they were recorded).
    template <class SetInput> void update(const Vault& vault, std::uint32_t flags, float dt, SetInput&& set_input) {
        const bool x3 = (flags & 0x2000u) != 0;
        set_input(3, x3 ? 0x7FFF : 0);
        std::int32_t value = 0;
        if (dt > 0.f) {
            if (x3) value = vault.i32(ROCKSTAR, 0xA6AA0C534DEA29E7ull);               // 32767
            else if (flags & 0x8000u) value = vault.i32(ROCKSTAR, 0x6EE4718F1A7EB772ull); // 5000
            else if (flags & 0x4000u) value = vault.i32(ROCKSTAR, 0x50F6520E2DD3D54Cull); // 12000
            const std::int32_t down = fctiwz(vault.f32(ROCKSTAR, 0x7C44AE016D99A9EEull) * dt); // 9000 a second
            const std::int32_t up = fctiwz(dt * vault.f32(ROCKSTAR, 0x1666A4A45EC309AEull));   // 3000 a second
            if (value >= last_) {
                if (value > last_ && value - last_ > up) value = last_ + up;
            } else if (last_ - value > down) {
                value = last_ - down;
            }
        }
        last_ = value;
        set_input(6, value < 0 ? 0 : value > 0x7FFF ? 0x7FFF : value);
    }
};

} // namespace skate3::viewer::audio::rwac
