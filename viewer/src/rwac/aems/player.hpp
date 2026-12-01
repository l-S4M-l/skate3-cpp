// The AEMS PLAYER node (`SNDAEMSI_updateplayer`, inlined in `InterpretModule`), `Snd9::PlayerPlay`
// 0x82c19818, `Snd9::PlayerUpdate` 0x82c19948, `Snd9::PlayerSetInput` 0x82c17358, and Skate's
// sample player (`Sk8::Audio::SkateSamplePlayerFactory::CreateInstance` 0x824f91d0,
// `SkateSamplePlayer` 0x824e9f88..0x824ea5e0): one RWAC voice per started sample.
//
// `PLAYERSTATE`: `pModuleBank` +0, `psamplegroup` +4, `pSamplePlayer` +8, `prevplaycontrol[2]`
// +0xC, `numinputs` +0xE, `updateoutputs` +0xF, `numuseroutputs` +0x11, `sampleselect` +0x14,
// `playcontrol` +0x18, then `numinputs` `PLAYERINPUTSTATE`s {u8 type, prevvalue, value}, then
// `PLAYEROUTPUTS` {timeleft, timecurr} when `updateoutputs`, then the user outputs.
//
// Not ported: the flange sends of patches 4096/0x2000/0x4000, the notch pair of patch 1024
// (`PeakingIir2`) and the moveable object voices of patches 512/2048.
// C++ port of skate2-audio `aems/player.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../core.hpp"
#include "../decoder.hpp"
#include "../formats/snr.hpp"
#include "../plugins/snd_player.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <tuple>
#include <vector>

namespace skate3::viewer::audio::rwac::aems {

// The constants and free functions of the Rust module `aems::player`.
namespace player_ops {

// `__real_38000100`: 1 / 32767.
inline constexpr float Q15 = std::bit_cast<float>(0x3800'0100u);
// `__real_3bb40000`: 360 / 65536.
inline constexpr float AZIMUTH_DEGREES = std::bit_cast<float>(0x3BB4'0000u);
// TU3: the Pan2D1 front / rear angles. Skate 2 used `Pan2D1::mDefaultConstructorFrontAngle` / `RearAngle` (45 /
// 135); TU3's `SkateSamplePlayerFactory::CreateInstance` 0x824A3140 constructs Pan2D1 with {30, 110, 0} (floats at
// 0x820D4924 / 0x82235358, MIN_WET_DRY_MIX 0) and `SkateSamplePlayer::SetAzimuth` 0x824A2C58 restores 30 / 110.
inline constexpr float FRONT_ANGLE = 30.0f;
inline constexpr float REAR_ANGLE = 110.0f;

// `IAemsSamplePlayer::InputSelector`.
inline constexpr std::uint8_t INPUT_PITCHMULT = 0;
inline constexpr std::uint8_t INPUT_VOL = 2;
inline constexpr std::uint8_t INPUT_AZIMUTH = 3;
inline constexpr std::uint8_t INPUT_FXWET0 = 5;
inline constexpr std::uint8_t INPUT_LOWPASS = 6;
inline constexpr std::uint8_t INPUT_HIGHPASS = 7;
inline constexpr std::uint8_t INPUT_DRYLEVEL = 8;

// `SndPlayer1::GetFileInfo` of an EAAC header: channels, rate, samples.
inline std::optional<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> file_info(const DataRef& sample) {
    const std::size_t size = sample.bytes ? sample.bytes->size() : 0;
    if (sample.offset > size) return std::nullopt;
    BitGetter bits(sample.slice());
    const auto version = bits.get(4);
    const auto codec = bits.get(4);
    static_cast<void>(version);
    static_cast<void>(codec);
    const auto channels = bits.get(6) + 1;
    const auto rate = bits.get(18);
    const auto play_type = bits.get(2);
    const auto looping = bits.get(1);
    static_cast<void>(play_type);
    static_cast<void>(looping);
    const auto samples = bits.get(29);
    return std::tuple{channels, rate, samples};
}

} // namespace player_ops

// `Sk8::Audio::SkateSamplePlayer` (0x88 bytes).
struct SamplePlayer {
    std::optional<VoiceId> voice;
    PluginRef snd;
    PluginRef resample;
    PluginRef high_pass;
    PluginRef low_pass;
    // +0x18 (the env-send wet send; absent without `GlobalEffects`).
    std::optional<PluginRef> send_wet;
    // +0x1C.
    PluginRef gain;
    PluginRef pan;
    // +0x24 (the pitch `Unpause` restores), +0x28 volume, +0x2C dry, +0x30 wet.
    float pitch{};
    float volume{};
    float dry{};
    float wet{};
    // +0x34: the play request handle.
    float request_handle{};
    // +0x38: `numSamples / sampleRate`.
    double sample_length{};
    // +0x40.
    bool paused{};
    // +0x45: the default front and rear angles are still to be applied by `SetAzimuth`.
    bool angles_pending{};
    // TU3 +0x54 / +0x58 / +0x50: the flange send (patches 0x1000 / 0x2000 / 0x4000 with the next user input 1), its
    // flange sub mix and its level (user input 11, SetInput 0x824A29A8).
    std::optional<PluginRef> flange_send;
    float flange_level{};
};

} // namespace skate3::viewer::audio::rwac::aems

#include "aems.hpp"

namespace skate3::viewer::audio::rwac::aems {

inline const SamplePlayer* Aems::player(std::uint32_t id) const {
    if (id == 0) return nullptr;
    const auto index = static_cast<std::size_t>(id) - 1;
    return index < players.size() && players[index] ? &*players[index] : nullptr;
}

inline SamplePlayer* Aems::player_mut(std::uint32_t id) {
    if (id == 0) return nullptr;
    const auto index = static_cast<std::size_t>(id) - 1;
    return index < players.size() && players[index] ? &*players[index] : nullptr;
}

// `AemsStandardSamplePlayer::Release` 0x82c1ade8 (vtable 0): `Voice::Release` and free.
inline void Aems::release_player(AudioCore& core, std::uint32_t id) {
    const auto index = static_cast<std::size_t>(id) - 1; // (wrapping_sub: id 0 indexes nothing)
    if (index < players.size() && players[index]) {
        const auto taken = std::exchange(players[index], std::nullopt);
        if (taken->voice) core.release_voice(*taken->voice);
    }
}

// `SkateSamplePlayer::Pause` 0x824ea4a0: the dry and wet gains and the pitch go to 0.
inline void Aems::pause_player(AudioCore& core, std::uint32_t id) {
    auto* found = player_mut(id);
    if (!found) return;
    found->paused = true;
    const SamplePlayer p = *found;
    core.set_attribute(p.gain, 0, 0.0f);
    if (p.send_wet) core.set_attribute(*p.send_wet, 0, 0.0f);
    core.set_attribute(p.resample, 0, 0.0f);
}

// `SkateSamplePlayer::Unpause` 0x824ea540.
inline void Aems::unpause_player(AudioCore& core, std::uint32_t id) {
    auto* found = player_mut(id);
    if (!found) return;
    found->paused = false;
    const SamplePlayer p = *found;
    core.set_attribute(p.gain, 0, p.dry * p.volume);
    if (p.send_wet) core.set_attribute(*p.send_wet, 0, p.wet * p.volume);
    core.set_attribute(p.resample, 0, p.pitch);
}

// `Snd9::PlayerSetInput` 0x82c17358 (clamps) into `SkateSamplePlayer::SetInput`
// 0x824ea058 / `SetAzimuth` 0x824ea270.
inline void Aems::player_set_input(AudioCore& core, std::uint32_t id, std::uint8_t input, std::int32_t value) {
    using namespace player_ops;
    auto* p = player_mut(id);
    if (!p) return;
    switch (input) {
    case INPUT_PITCHMULT:
        core.set_attribute(p->resample, 0, static_cast<float>(std::clamp(value, 0, 0xFFFF)) * std::bit_cast<float>(0x3980'0000u));
        break;
    case 1:
    case 4: break;
    case INPUT_VOL:
        p->volume = static_cast<float>(std::clamp(value, 0, 0x7FFF)) * Q15;
        if (p->send_wet) core.set_attribute(*p->send_wet, 0, p->wet * p->volume);
        core.set_attribute(p->gain, 0, p->dry * p->volume);
        break;
    case INPUT_AZIMUTH:
        if (p->angles_pending) {
            core.set_attribute(p->pan, 7, FRONT_ANGLE);
            core.set_attribute(p->pan, 8, REAR_ANGLE);
            p->angles_pending = false;
        }
        core.set_attribute(p->pan, 0, static_cast<float>(value) * AZIMUTH_DEGREES);
        break;
    case INPUT_FXWET0:
        p->wet = static_cast<float>(std::clamp(value, 0, 0x7FFF)) * Q15;
        if (p->send_wet) core.set_attribute(*p->send_wet, 0, p->volume * p->wet);
        break;
    case INPUT_LOWPASS: core.set_attribute(p->low_pass, 0, static_cast<float>(std::clamp(value, 0, 0xFFFF))); break;
    case INPUT_HIGHPASS: core.set_attribute(p->high_pass, 0, static_cast<float>(std::clamp(value, 0, 0xFFFF))); break;
    case INPUT_DRYLEVEL:
        p->dry = static_cast<float>(std::clamp(value, 0, 0x7FFF)) * Q15;
        core.set_attribute(p->gain, 0, p->volume * p->dry);
        break;
    // User inputs 9..=136 reach SetInput, which only uses input 11 for flange patches (TU3 SetInput 0x824A29A8:
    // with a flange send, input 11 is its level / 32767).
    default:
        if (input == 11 && p->flange_send) {
            p->flange_level = static_cast<float>(value) * 0.00003051851f;
            core.set_attribute(*p->flange_send, 0, p->flange_level);
        }
        break;
    }
}

// `SkateSamplePlayer::GetOutputs` 0x824ea350 (11 outputs): playing, then the time left and
// the time played in ms once the request has started.
inline std::array<std::int32_t, 11> Aems::player_outputs(const AudioCore& core, std::uint32_t id) const {
    std::array<std::int32_t, 11> outputs{};
    const auto* p = player(id);
    if (!p) return outputs;
    const auto state = p->voice ? core.voice_state(*p->voice) : std::nullopt;
    if (!state || *state == VoiceState::Expelled) return outputs;
    outputs[0] = 1;
    const auto handle = core.attribute(p->snd, 0);
    if (handle < p->request_handle) {
        outputs[1] = as_i32(p->sample_length * 1000.0);
        return outputs;
    }
    const auto played = core.attribute_f64(p->snd, 1);
    outputs[2] = as_i32(played * 1000.0);
    outputs[1] = as_i32((p->sample_length - played) * 1000.0);
    return outputs;
}

// `SkateSamplePlayerFactory::CreateInstance` (Skate 2 0x824f91d0; TU3 0x824A3140):
// [SndPlayer1, Rechannel, Resample, HighPassIir2, LowPassIir2, (Send env), Gain, (Send flange), Pan2D1 (6),
// Send (6)], the pan at the sample's azimuth, priority / 100. With `GlobalEffects`, a Send to its reverb sub
// mix (the wet send, silent until input 5) follows the low pass.
// TU3 (0x824A3140): before building, the player's user inputs (selector >= 9) are scanned in order. A value of
// 0x1000 / 0x2000 / 0x4000 takes the next two inputs: when the first is 1, a flange Send (level 0) goes after the
// Gain into GlobalEffects' flange 1 for 0x4000, else flange 0, its level later from input 11. 0x800 / 0x200 route
// to the moveable-object voices (HOST: not ported, dry). 0x100 / 0x400 do nothing. 0..7 route the last Send into
// TU3 effect sub mix n (sub_82491108(n, 0)), 10..17 into effect n - 10 switched on for the local player
// (sub_82491108(n - 10, 1)); 8 and 9 into the mastering mix. Pan2D1 is built {30, 110, 0}.
inline std::optional<std::uint32_t> Aems::create_sample_player(AudioCore& core, DataRef sample, std::int32_t priority,
                                                               std::array<std::int32_t, 6> azimuths,
                                                               std::span<const std::pair<std::uint8_t, std::int32_t>> inputs) {
    using namespace player_ops;
    std::optional<PluginRef> target;
    std::optional<PluginRef> flange_target;
    for (std::size_t i = 0; i < inputs.size();) {
        const auto [selector, value] = inputs[i];
        ++i;
        if (selector < 9) continue;
        if (value == 0x1000 || value == 0x2000 || value == 0x4000) {
            const auto on = i < inputs.size() ? inputs[i].second : 0;
            i += 2;
            if (on == 1 && flange_sub_mix) flange_target = flange_sub_mix(value);
        } else if (value == 0x800 || value == 0x200 || value == 0x100 || value == 0x400) {
            // moveable-object voices (0x800 / 0x200) are not ported; 0x100 / 0x400 do nothing
        } else if (route_effect) {
            if (static_cast<std::uint32_t>(value) < 8u) target = route_effect(value, false);
            else if (value >= 10 && value < 18) target = route_effect(value - 10, true);
        }
    }
    const auto info = file_info(sample);
    if (!info) return std::nullopt;
    const auto [channels32, rate, samples] = *info;
    std::array<std::size_t, 3> azimuth_indices;
    switch (channels32) {
    case 1: azimuth_indices = {0, 0, 0}; break;
    case 2: azimuth_indices = {0, 1, 0}; break;
    case 4: azimuth_indices = {0, 1, 3}; break;
    default: azimuth_indices = {1, 2, 4}; break;
    }
    if (channels32 > 0xFF) return std::nullopt;
    const auto channels = static_cast<std::uint8_t>(channels32);
    const auto config = [](PlugInKind k, std::uint8_t output_channels) { return PlugInConfig{std::move(k), output_channels}; };
    std::vector<PlugInConfig> configs{
        config(kind::SndPlayer1{1.0f}, channels),
        config(kind::Rechannel{}, channels),
        config(kind::Resample{}, channels),
        config(kind::HighPassIir2{}, channels),
        config(kind::LowPassIir2{}, channels),
    };
    if (env_send_sub_mix) configs.push_back(config(kind::Send{}, channels));
    const auto gain = static_cast<std::uint8_t>(configs.size());
    configs.push_back(config(kind::Gain{}, channels));
    std::optional<std::uint8_t> flange_index;
    if (flange_target) {
        flange_index = static_cast<std::uint8_t>(configs.size());
        configs.push_back(config(kind::Send{}, channels));
    }
    const auto pan_index = static_cast<std::uint8_t>(configs.size());
    configs.push_back(config(kind::Pan2D1{std::array<float, 3>{FRONT_ANGLE, REAR_ANGLE, 0.0f}}, 6));
    configs.push_back(config(kind::Send{}, 6));
    const auto created = core.create_voice(0, "Aems Player", std::span<const PlugInConfig>(configs));
    if (!created) return std::nullopt;
    const auto voice = *created;
    const auto plugin = [&](std::uint8_t index) { return PluginRef{voice, index}; };
    SamplePlayer p;
    p.voice = voice;
    p.snd = plugin(0);
    p.resample = plugin(2);
    p.high_pass = plugin(3);
    p.low_pass = plugin(4);
    if (env_send_sub_mix) p.send_wet = plugin(5);
    p.gain = plugin(gain);
    p.pan = plugin(pan_index);
    p.pitch = 1.0f;
    p.volume = 1.0f;
    p.dry = 1.0f;
    p.wet = 0.0f;
    p.request_handle = -1.0f;
    p.sample_length = static_cast<double>(samples) / static_cast<double>(rate);
    p.paused = false;
    p.angles_pending = true;
    core.set_priority(voice, static_cast<float>(priority) * std::bit_cast<float>(0x3C23'D70Au));
    PlayParams params;
    params.ram_sample = std::move(sample);
    params.stream_pool = 0x4145'4D53;
    params.expel_mode = 1.0f;
    p.request_handle = core.play(p.snd, std::move(params));
    if (flange_index) {
        p.flange_send = plugin(*flange_index);
        core.connect_send(*p.flange_send, flange_target);
        core.set_attribute(*p.flange_send, 0, 0.0f);
    }
    if (p.send_wet) {
        core.connect_send(*p.send_wet, env_send_sub_mix);
        core.set_attribute(*p.send_wet, 0, 0.0f);
    }
    if (channels <= 1) {
        core.set_attribute(p.pan, 0, static_cast<float>(azimuths[azimuth_indices[0]]) * AZIMUTH_DEGREES);
        p.angles_pending = false;
    } else {
        core.set_attribute(p.pan, 1, 0.0f);
        core.set_attribute(p.pan, 7, static_cast<float>(azimuths[azimuth_indices[1]]) * AZIMUTH_DEGREES);
        if (channels > 2) core.set_attribute(p.pan, 8, static_cast<float>(azimuths[azimuth_indices[2]]) * AZIMUTH_DEGREES);
    }
    core.connect_send(plugin(static_cast<std::uint8_t>(pan_index + 1)), target ? target : dry_sub_mix);
    std::size_t slot = 0;
    while (slot < players.size() && players[slot]) ++slot;
    if (slot == players.size()) {
        players.push_back(std::move(p));
    } else {
        players[slot] = std::move(p);
    }
    return static_cast<std::uint32_t>(slot) + 1;
}

// `Snd9::PlayerPlay` 0x82c19818: the factory's player for the group entry (a
// `Snd10SampleEntry` {s16 sampleNum, u8 priority, u8 azimuth[6]...}), then every input.
inline std::uint32_t Aems::player_play(AudioCore& core, std::size_t slot, std::size_t at, std::size_t entry) {
    if (!instances[slot]) return 0;
    const auto& instance = *instances[slot];
    const auto bank_index = static_cast<std::size_t>(rd32(instance.data, at));
    if (bank_index == 0 || bank_index - 1 >= banks.size() || !banks[bank_index - 1]) return 0;
    const auto& bank = *banks[bank_index - 1];
    const std::span<const std::uint8_t> resident(bank.resident);
    const auto sample_number = static_cast<std::int16_t>(rd16(resident, entry));
    const auto priority = std::int32_t{rd8(resident, entry + 2)};
    std::array<std::int32_t, 6> azimuths{};
    for (std::size_t i = 0; i < azimuths.size(); ++i) azimuths[i] = std::int32_t{rd8(resident, entry + 3 + i)} << 8;
    std::optional<DataRef> sample;
    if (bank.sample_bank) {
        const auto header = *bank.sample_bank;
        const auto offset = rd32(detail::bytes_of(bank.file),
                                 header + static_cast<std::size_t>(static_cast<std::ptrdiff_t>(sample_number) + 3) * 4);
        DataRef found;
        found.bytes = bank.file;
        found.offset = header + static_cast<std::size_t>(offset);
        sample = std::move(found);
    }
    if (const auto elapsed = detail::trace_elapsed()) {
        std::int32_t module_id = 0;
        if (instance.bank < banks.size() && banks[instance.bank] && instance.module < banks[instance.bank]->modules.size())
            module_id = banks[instance.bank]->modules[instance.module].id;
        // FNV-1a of the sample's first bytes: the same audio in two banks hashes alike.
        std::uint32_t hash = 0;
        if (sample && sample->bytes && sample->offset <= sample->bytes->size()) {
            hash = 0x811c'9dc5u;
            const auto bytes = sample->slice();
            for (std::size_t i = 0; i < bytes.size() && i < 512; ++i) hash = (hash ^ std::uint32_t{bytes[i]}) * 0x0100'0193u;
        }
        std::fprintf(stderr, "%9.3f aems play %s#%d sample %d data %08x\n", *elapsed, bank.name.c_str(), module_id,
                     static_cast<int>(sample_number), hash);
    }
    const auto inputs = std::size_t{rd8(instance.data, at + 0xE)};
    // TU3 CreateInstance reads the PLAYERINPUTSTATEs ({u8 selector, prevvalue, value}) for its routing.
    std::vector<std::pair<std::uint8_t, std::int32_t>> input_states;
    for (std::size_t input = 0; input < inputs; ++input) {
        const auto state = at + 0x1C + 12 * input;
        input_states.emplace_back(rd8(instance.data, state), rd32(instance.data, state + 8));
    }
    std::optional<std::uint32_t> id;
    if (sample) id = create_sample_player(core, std::move(*sample), priority, azimuths, input_states);
    if (!id) {
        reset_player_outputs(core, slot, at);
        return 0;
    }
    for (std::size_t input = 0; input < inputs; ++input) {
        const auto state = at + 0x1C + 12 * input;
        const auto d = data_of(slot);
        const auto kind = rd8(d, state);
        const auto value = rd32(d, state + 8);
        player_set_input(core, *id, kind, value);
        if (instances[slot]) wr32(instances[slot]->data, state + 4, value);
    }
    return *id;
}

inline std::span<const std::uint8_t> Aems::data_of(std::size_t slot) const {
    return instances[slot] ? std::span<const std::uint8_t>(instances[slot]->data) : std::span<const std::uint8_t>{};
}

// `SNDAEMSI_playerresetoutputs` 0x82c18758: release the player, zero the outputs.
inline void Aems::reset_player_outputs(AudioCore& core, std::size_t slot, std::size_t at) {
    const auto id = static_cast<std::uint32_t>(rd32(data_of(slot), at + 8));
    if (id != 0) {
        release_player(core, id);
        if (instances[slot]) wr32(instances[slot]->data, at + 8, 0);
    }
    if (instances[slot]) {
        auto& d = instances[slot]->data;
        if (rd8(d, at + 0xF) != 0) {
            const auto outputs = at + 0x1C + 12 * std::size_t{rd8(d, at + 0xE)};
            wr32(d, outputs + 4, 0);
            wr32(d, outputs, 0);
        }
    }
}

// `Snd9::PlayerUpdate` 0x82c19948: changed inputs, then the outputs; a finished player is
// released (0), otherwise 1.
inline std::int32_t Aems::player_update(AudioCore& core, std::size_t slot, std::size_t at) {
    const auto id = static_cast<std::uint32_t>(rd32(data_of(slot), at + 8));
    const auto inputs = std::size_t{rd8(data_of(slot), at + 0xE)};
    for (std::size_t input = 0; input < inputs; ++input) {
        const auto state = at + 0x1C + 12 * input;
        const auto d = data_of(slot);
        const auto kind = rd8(d, state);
        const auto previous = rd32(d, state + 4);
        const auto value = rd32(d, state + 8);
        if (value != previous) {
            player_set_input(core, id, kind, value);
            if (instances[slot]) wr32(instances[slot]->data, state + 4, value);
        }
    }
    const auto outputs = player_outputs(core, id);
    const auto outputs_at = at + 0x1C + 12 * inputs;
    if (outputs[0] == 0) {
        reset_player_outputs(core, slot, at);
        return 0;
    }
    if (!instances[slot]) return 1;
    auto& d = instances[slot]->data;
    auto user = outputs_at;
    if (rd8(d, at + 0xF) != 0) {
        wr32(d, outputs_at + 4, outputs[2]);
        wr32(d, outputs_at, outputs[1]);
        user = outputs_at + 8;
    }
    if (rd8(d, at + 0x11) != 0) {
        for (std::size_t i = 0; i < 8; ++i) wr32(d, user + 4 * i, outputs[3 + i]);
    }
    return 1;
}

// The PLAYER node: `playcontrol` clamped to 0 (stop), 1 (play) or 2 (pause); a change
// releases, pauses, resumes or starts the player (sample `sampleselect` of the group, clamped);
// a playing player updates. The value is the play state, 0 without a player.
inline std::int32_t Aems::player_node(AudioCore& core, std::size_t slot, std::size_t at) {
    const auto d = data_of(slot);
    const auto control = std::clamp(rd32(d, at + 0x18), 0, 2);
    const auto previous = std::int32_t{static_cast<std::int8_t>(rd8(d, at + 0xC))};
    auto state = control;
    if (control != previous) {
        const auto id = static_cast<std::uint32_t>(rd32(d, at + 8));
        switch (control) {
        case 0:
            if (id != 0) reset_player_outputs(core, slot, at);
            break;
        case 1:
            if (id != 0) {
                unpause_player(core, id);
            } else if (!(previous == 2 && rd8(d, at + 0xD) == 1)) {
                const auto group = static_cast<std::size_t>(rd32(d, at + 4));
                const auto select = rd32(d, at + 0x14);
                const auto bank = bank_bytes_of(slot);
                const auto count = rd32(bank, group);
                const auto selected = select >= count ? detail::wrapping_sub(count, 1) : (select < 0 ? 0 : select);
                const auto entry = group + 4 + 12 * static_cast<std::size_t>(std::max(selected, 0));
                if (rd16(bank, entry) == 0xFFFF) {
                    reset_player_outputs(core, slot, at);
                } else {
                    const auto started = player_play(core, slot, at, entry);
                    if (instances[slot]) wr32(instances[slot]->data, at + 8, static_cast<std::int32_t>(started));
                }
            }
            break;
        default:
            if (id != 0) pause_player(core, id);
            break;
        }
        if (instances[slot]) {
            auto& bytes = instances[slot]->data;
            const auto old = rd8(bytes, at + 0xC);
            wr8(bytes, at + 0xC, static_cast<std::uint8_t>(control));
            wr8(bytes, at + 0xD, old);
        }
    }
    if (state == 1 && rd32(data_of(slot), at + 8) != 0) state = player_update(core, slot, at);
    if (rd32(data_of(slot), at + 8) == 0) return 0;
    return state;
}

inline std::span<const std::uint8_t> Aems::bank_bytes_of(std::size_t slot) const {
    if (!instances[slot]) return {};
    const auto bank = instances[slot]->bank;
    if (bank >= banks.size() || !banks[bank]) return {};
    return banks[bank]->resident;
}

} // namespace skate3::viewer::audio::rwac::aems
