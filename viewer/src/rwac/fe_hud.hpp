// TU3's front-end / HUD one-shots: `AudioSystem::PlayFEHudSplice` (the first free of ten slots) and
// `AudioSystem::UpdateFEHudSplices` 0x824958F0, on the audio engine's SpliceManager.
//
// RECOVERED (TU3 824958F0): a slot waiting to play builds `new Splice(bank, index, sub mix)` into the mastering
// sub mix (or the menu flange voice when the slot asks for it, AudioSystem+0x?? not ported yet) and plays it
// with vol = slot volume x the Master object's output / 32767 (output 0 at Master +0x28 for bank 5 (sk8_menu)
// and 2 (Hall of Meat), else output 1 at +0x2C; AudioSystem+0x18 holds the Master object), pitch 1, az 0,
// delta 0, spread 1, no time stretch; a playing slot is updated with the same volume and the frame's delta; a
// finished one is deleted and replays when it loops, else NotifyMenuSoundFinished.
// HOST: the player's audio / SFX slider multiply the volume here (TU3 drives them through Master inputs 1..3).
#pragma once

#include "audio_engine.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace skate3::viewer::audio::rwac {

class FeHudSplices {
    struct Slot {
        std::uint64_t key{};
        std::int32_t bank{}, splice{};
        std::optional<SpliceId> active;
        float volume{};
        bool looping{}, play{};
    };
    std::array<Slot, 10> slots_{};

    static float master_scale(std::int32_t bank, std::int32_t master_out0, std::int32_t master_out1) {
        return static_cast<float>(bank == 5 || bank == 2 ? master_out0 : master_out1) * 0.00003051851f;
    }

public:
    // PlayFEHudSplice: the first slot that is neither waiting to play nor playing.
    bool play(std::uint64_t key, std::int32_t bank, std::int32_t splice, float volume, bool looping = false) {
        for (auto& s : slots_) {
            if (s.play || s.active) continue;
            s = Slot{key, bank, splice, std::nullopt, volume, looping, true};
            return true;
        }
        return false;
    }

    // UpdateFEHudSplices, once per audio update. `master_out0` / `master_out1` are the Master object's
    // outputs 0 / 1 (MixMap 0x40000020); `host_gain` the player's volume sliders. Caller holds the engine lock.
    void update(AudioEngine& engine, float dt, std::int32_t master_out0, std::int32_t master_out1, float host_gain) {
        for (auto& s : slots_) {
            if (s.play) {
                s.play = false;
                s.active = engine.splicer.create_splice(engine.core, static_cast<std::size_t>(s.bank), s.splice, engine.master_sub_mix);
                SpliceUpdateParams update{};
                update.vol = s.volume * master_scale(s.bank, master_out0, master_out1) * host_gain;
                update.pitch = 1.f; update.az = 0.f; update.delta = 0.f; update.spread = 1.f; update.time_stretch = 1.f;
                if (s.active) engine.splicer.play_splice(engine.core, *s.active, SplicePlayParams{}, update);
            } else if (s.active) {
                if (engine.splicer.is_playing(*s.active)) {
                    SpliceUpdateParams update{};
                    update.vol = s.volume * master_scale(s.bank, master_out0, master_out1) * host_gain;
                    update.pitch = 1.f; update.az = 0.f; update.delta = dt; update.spread = 1.f; update.time_stretch = 1.f;
                    engine.splicer.update_splice(engine.core, *s.active, update);
                } else {
                    engine.splicer.release_splice(engine.core, *s.active);
                    s.active.reset();
                    if (s.looping) play(s.key, s.bank, s.splice, s.volume, true);
                }
            }
        }
    }

    // StopMenuSoundImp: every slot playing (bank, splice) stops.
    void stop(AudioEngine& engine, std::int32_t bank, std::int32_t splice) {
        for (auto& s : slots_) {
            if (s.bank != bank || s.splice != splice) continue;
            if (s.active) engine.splicer.release_splice(engine.core, *s.active);
            s.active.reset();
            s.play = false;
            s.looping = false;
        }
    }
};

} // namespace skate3::viewer::audio::rwac
