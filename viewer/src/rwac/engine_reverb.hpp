// TU3's SFXObj_Reverb driving the audio engine's GlobalEffects: the `aud_reverb` preset of the skater's reverb
// region in two slots that cross-fade over one second, the Reverb MixMap inputs, and ProcessUpdate's flange dry /
// wet and global reverb volume. The preset reading (`VerbInit` / `VerbUpdate`, layout offsets), the slot
// transition (`SetupWPVerb` / `ProcTimeTrans`), `InitializeFlange` and `ProcessUpdate` are C++ ports of
// skate2-audio `reverb.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt); TU3 `VerbInit` 0x824de140 reads the same offsets. TU3 differs
// from Skate 2 in the default preset (reverb01, not the class's first collection) and the Reverb inputs
// (sub_824DF468: in0..in6 by the target preset's type word, not Skate 2's four categories), both kept from the
// port's earlier TU3 work (aems_env_bus.hpp). The key outside the map's reverb volumes comes from the region layer at
// the skater; inside one (the emitter system's eVolumeType 5 volumes) `update` runs reverb.rs's `UpdateParams`: a
// distance transition into the volume's `reverbType`, a sphere-to-sphere one between two volumes, a distance
// transition back out, each fading and panning the two slots by the volume's distance and bearing (`ProcDistTrans`,
// `ResetDistTrans`, `ProcSprhSphrTrans`, `PanTransition`).
#pragma once

#include "audio_engine.hpp"
#include "vmx.hpp"

#include <bit>
#include <cmath>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// A reverb volume the listener is inside, as SFXObj_Reverb reads a `tEmitterVolumeStatus`: its id, the `aud_reverb`
// collection its emitter record names (`aud_emitter::reverbType`), its normalised distance (0 in the core, towards 1
// at the surface) and its position. The host passes them in the emitter system's status order (oldest first).
struct ReverbVolume {
    std::uint32_t id{};
    std::uint64_t reverb{};
    float distance{};
    std::array<float, 3> pos{};
};

class EngineReverb {
public:
    // The local skater's board position and look (AudioPresentation::mLocal +0x30 / +0x40), none without one.
    using Board = std::optional<std::pair<std::array<float, 3>, std::array<float, 3>>>;

private:
    static constexpr std::uint64_t AUD_REVERB = 0x204CAC1FD77088B8ull;
    static constexpr std::uint64_t AUD_FLANGE = 0x4CDD7CDC1A955D5Cull;
    static constexpr std::array<std::uint64_t, 2> FLANGES{0xDFDFFAD67CCBA322ull, 0xC6290FFCB9E84CD9ull};
    static constexpr std::array<std::uint32_t, 2> FLANGE_PATCHES{0x3000, 0x4000};
    static constexpr float LEFT = 270.f;
    static constexpr float RIGHT = 90.f;

    // `SFXObj_Reverb::eType`: how a transition advances.
    static constexpr std::uint32_t TRANS_TIME = 0, TRANS_DIST = 1, TRANS_SPHERE = 2;
    struct Slot {
        std::uint64_t reverb{};
        EnvRvrbRuntimeParms errp{};
        std::uint32_t kind{};
        float current{}, length{1.f};
    };
    // `mSphereIndex` and `mpevs`: the slot and the reverb volumes a transition follows (a volume the emitter system
    // has dropped keeps its last values, as the freed status does).
    std::size_t sphere_index_{};
    std::array<std::optional<ReverbVolume>, 2> pevs_{};
    std::array<Slot, 2> slots_{};
    std::uint64_t active_key_{}, target_key_{};
    std::size_t active_index_{}, target_index_{};
    bool initialized_{};

    static float layout(const Vault& vault, std::uint64_t key, std::uint32_t offset) {
        return vault.layout_f32(Collection{AUD_REVERB, key}, offset / 4);
    }

    // `VerbInit`: slot n's collection into the preset parameters (filters panned 270 / 90 degrees, radius 1,
    // LFE 0.5) and its runtime pans and delays, then GlobalEffects::SetupReverb.
    void verb_init(AudioEngine& e, std::size_t n, float fxlevel) {
        const auto key = slots_[n].reverb;
        const auto f = [&](std::uint32_t o) { return layout(e.vault, key, o); };
        const auto filter = [&](std::uint32_t lpf, std::uint32_t hpf, std::uint32_t gain, float az) {
            FilterParms p; p.lpf_freq = f(lpf); p.hpf_freq = f(hpf); p.gain = f(gain); p.panazimuth = az; p.panradius = 1.f; p.lfe_level = 0.5f;
            return p;
        };
        const auto delay = [&](std::array<std::uint32_t, 7> o, float az) {
            DelayParms p;
            p.time = f(o[0]); p.fbgain = f(o[1]); p.time_lfodepth = f(o[3]); p.time_lfofreq = f(o[2]);
            p.lpf_freq = f(o[4]); p.hpf_freq = f(o[5]); p.gain = f(o[6]); p.panazimuth = az; p.panradius = 1.f; p.lfe_level = 0.5f;
            p.pan_lfodepth = f(0x5C); p.pan_lfofreq = f(0x58);
            return p;
        };
        EnvRvrbPresetParms tpp;
        tpp.inst = n; tpp.fxlevel = fxlevel; tpp.fxgain = f(0x54);
        tpp.notch_freq = f(0x50); tpp.notch_gain = f(0x4C); tpp.notch_q = f(0x40);
        tpp.notch_freq_lfodepth = f(0x48); tpp.notch_freq_lfofreq = f(0x44);
        tpp.send_reverb = f(0x34); tpp.send_delay = {f(0x3C), f(0x38)};
        tpp.predelay_time = f(0xC); tpp.predelay_fbgain = f(0x10);
        tpp.reverb_time = f(0x14); tpp.reverb_size = f(0x18); tpp.reverb_brightness = f(0x20); tpp.reverb_gain = f(0x1C);
        tpp.filter = {filter(0x24, 0x28, 0x2C, LEFT), filter(0, 4, 8, RIGHT)};
        tpp.delay = {delay({0xA8, 0xAC, 0x98, 0x9C, 0x94, 0xA0, 0xA4}, LEFT), delay({0x80, 0x84, 0x70, 0x74, 0x6C, 0x78, 0x7C}, RIGHT)};
        auto& errp = slots_[n].errp;
        errp.notch_freq = tpp.notch_freq;
        errp.left_gain = 1.f; errp.left_panazimuth = tpp.filter[0].panazimuth;
        errp.right_gain = 1.f; errp.right_panazimuth = tpp.filter[1].panazimuth;
        for (std::size_t side = 0; side < 2; ++side) { errp.delay_time[side] = tpp.delay[side].time; errp.delay_panazimuth[side] = tpp.delay[side].panazimuth; }
        e.global_effects.setup_reverb(e.core, tpp);
    }

    // `VerbUpdate`: the instance's level from its slot, gains, delays and notch from its collection.
    void verb_update(AudioEngine& e, EnvRvrbRuntimeParms& parms) {
        const auto& slot = slots_[parms.inst];
        const auto f = [&](std::uint32_t o) { return layout(e.vault, slot.reverb, o); };
        parms.fxlevel = slot.errp.fxlevel;
        parms.left_gain = f(0x2C); parms.right_gain = f(8);
        parms.delay_panazimuth[0] = LEFT; parms.delay_time[0] = f(0xA8);
        parms.delay_panazimuth[1] = RIGHT; parms.delay_time[1] = f(0x80);
        parms.notch_freq = f(0x50);
        e.global_effects.update_reverb(e.core, parms);
    }

    // `InitializeFlange`: the first aud_flange collection is patch 0x3000 (flange 0), the next 0x4000.
    static void initialize_flange(AudioEngine& e) {
        for (std::size_t i = 0; i < FLANGES.size(); ++i) {
            const auto f = [&](std::uint32_t o) { return e.vault.layout_f32(Collection{AUD_FLANGE, FLANGES[i]}, o / 4); };
            FlangePresetParms p;
            p.patch_id = FLANGE_PATCHES[i];
            p.delay_time = f(0x14); p.delay_feedback = f(0x20); p.notch_freq = f(0x10); p.notch_gain = f(0xC); p.notch_q = f(0);
            p.wet_depth = 0.f; p.dry_depth = 0.f;
            p.delay_lfo = LfoShape{1.f / f(0x18), f(0x1C), p.delay_time, p.delay_time};
            p.notch_lfo = LfoShape{1.f / f(4), f(8), p.notch_freq, p.notch_freq};
            e.global_effects.set_flange_parms(p);
        }
    }

    // `InitSFX`'s state without its `initialized_` guard (the transitions restart with it).
    void restart(AudioEngine& e) {
        initialized_ = true;
        active_key_ = target_key_ = kDefaultPreset;
        slots_[0] = Slot{};
        slots_[1] = Slot{};
        slots_[0].reverb = slots_[1].reverb = kDefaultPreset;
        pevs_ = {};
        active_index_ = target_index_ = sphere_index_ = 0;
        verb_init(e, 0, 1.f);
        verb_init(e, 1, 0.f);
        slots_[0].errp.fxlevel = 1.f;
        initialize_flange(e);
    }

    // `SetupWPVerb`: the other slot takes the collection at level 0 and a one-second transition of `kind`.
    void setup_wp_verb(AudioEngine& e, std::uint64_t key, std::uint32_t kind) {
        target_key_ = key;
        target_index_ = (active_index_ + 1) & 1;
        const auto target = target_index_;
        slots_[target].reverb = key;
        slots_[target].kind = kind;
        verb_init(e, target, 0.f);
        slots_[target].current = 0.f;
        slots_[target].length = 1.f;
        slots_[target].errp.inst = target;
        slots_[target].errp.fxlevel = 0.f;
    }

    // `VerbUpdate` of `first` then `second` with the default pans.
    void verb_update_pair(AudioEngine& e, std::size_t first, std::size_t second) {
        EnvRvrbRuntimeParms parms{};
        parms.inst = first; parms.left_panazimuth = LEFT; parms.right_panazimuth = RIGHT;
        verb_update(e, parms);
        parms.inst = second;
        verb_update(e, parms);
    }

    // `ProcTimeTrans`: the target fades in linearly and the active slot out; at full level the target becomes active.
    void proc_time_trans(AudioEngine& e, float dt) {
        const auto target = target_index_, active = active_index_;
        auto& slot = slots_[target];
        slot.current += dt;
        slot.errp.fxlevel = slot.current / slot.length;
        const float level = slot.errp.fxlevel;
        if (!(level < 1.f)) { slots_[target].errp.fxlevel = 1.f; slots_[active].errp.fxlevel = 0.f; }
        else slots_[active].errp.fxlevel = 1.f - level;
        verb_update_pair(e, target, active);
        if (!(slots_[target].errp.fxlevel < 1.f)) {
            active_index_ = target;
            active_key_ = target_key_;
        }
    }

    // `ResetDistTrans`: the sphere slot's side wins at once and the volumes are dropped.
    void reset_dist_trans(AudioEngine& e) {
        const auto active = active_index_, target = target_index_;
        if (sphere_index_ == active) {
            slots_[active].errp.fxlevel = 0.f;
            slots_[target].errp.fxlevel = 1.f;
            verb_update_pair(e, active, target);
            active_index_ = target;
            active_key_ = target_key_;
        } else {
            slots_[target].errp.fxlevel = 0.f;
            slots_[active].errp.fxlevel = 1.f;
            verb_update_pair(e, target, active);
            target_index_ = active;
            target_key_ = active_key_;
        }
        pevs_ = {};
    }

    // `PanTransition`: slot `target` fades to 1 - current and the other to current, the target's filters panned by the
    // volume's bearing from the local board (acos of the normalised x-z vectors in degrees, signed by their cross
    // product). Without the volume or a local skater, `InitSFX`.
    void pan_transition(AudioEngine& e, std::size_t target, const std::optional<ReverbVolume>& source, const Board& board) {
        if (!source || !board) { restart(e); return; }
        const auto other = (target + 1) & 1;
        std::array<float, 2> look{board->second[0], board->second[2]};
        std::array<float, 2> delta{source->pos[0] - board->first[0], source->pos[2] - board->first[2]};
        const float look_scale = vmx::rsqrt(look[0] * look[0] + look[1] * look[1]);
        const float delta_scale = vmx::rsqrt(delta[0] * delta[0] + delta[1] * delta[1]);
        look = {look[0] * look_scale, look[1] * look_scale};
        delta = {delta[0] * delta_scale, delta[1] * delta_scale};
        const float dot = vmx::vmin(1.f, vmx::vmax(-1.f, delta[0] * look[0] + delta[1] * look[1]));
        const float angle = std::bit_cast<float>(0x3EA2F983u) * (vmx::xm_acos(dot) * 180.f);
        const float cross = delta[0] * look[1] - delta[1] * look[0];
        float left = angle - 270.f;
        float right = 90.f - angle;
        if (cross > 0.f) {
            if (angle > 270.f) right = (360.f - angle) + 90.f;
        } else if (angle < 90.f) {
            left = angle + 90.f;
        }
        const float current = slots_[target].current;
        right = std::fma(-current, right, 90.f);
        left = std::fma(current, left, 270.f);
        if (right > 360.f) right -= 360.f;
        if (right < 0.f) right += 360.f;
        if (left > 360.f) left -= 360.f;
        if (left < 0.f) left += 360.f;
        slots_[target].errp.fxlevel = 1.f - current;
        slots_[other].errp.fxlevel = current;
        EnvRvrbRuntimeParms parms{};
        parms.inst = target; parms.left_panazimuth = left; parms.right_panazimuth = right;
        verb_update(e, parms);
        parms.left_panazimuth = LEFT; parms.right_panazimuth = RIGHT; parms.inst = other;
        verb_update(e, parms);
    }

    // `ProcDistTrans`: while the followed volume stays current (or is replaced by one of the same reverb) its distance
    // drives `PanTransition`; at distance 0 the sphere slot wins. Otherwise `ResetDistTrans`.
    void proc_dist_trans(AudioEngine& e, const ReverbVolume* first, const ReverbVolume* second, const Board& board) {
        if (!first) { reset_dist_trans(e); return; }
        if (!pevs_[0] || pevs_[0]->id != first->id) {
            if (second) {
                if (!pevs_[0] || pevs_[0]->id != second->id) { reset_dist_trans(e); return; }
            } else {
                if (!pevs_[0] || pevs_[0]->reverb != first->reverb) { reset_dist_trans(e); return; }
                pevs_[0] = *first;
            }
        }
        const auto sphere = sphere_index_;
        slots_[sphere].current = pevs_[0] ? pevs_[0]->distance : 0.f;
        if (slots_[sphere].current != 0.f) { pan_transition(e, sphere, pevs_[0], board); return; }
        if (target_index_ == sphere) {
            active_index_ = target_index_;
            active_key_ = target_key_;
        } else {
            target_key_ = active_key_;
            target_index_ = active_index_;
        }
        const auto active = active_index_, other = (active + 1) & 1;
        slots_[active].errp.fxlevel = 1.f;
        slots_[other].errp.fxlevel = 0.f;
        verb_update_pair(e, active, other);
    }

    // `ProcSprhSphrTrans`: with one volume left its reverb wins; with both followed volumes current, equal reverbs keep
    // the active slot, the second volume's centre makes it active, and otherwise its distance drives `PanTransition`.
    // Any other change restarts (`InitSFX`).
    void proc_sphere_trans(AudioEngine& e, const ReverbVolume* first, const ReverbVolume* second, const Board& board) {
        if (!first) { restart(e); return; }
        const auto active = active_index_, target = target_index_;
        if (!second) {
            if (!pevs_[0] || pevs_[0]->id != first->id) pevs_[0] = pevs_[1];
            const std::uint64_t reverb = pevs_[0] ? pevs_[0]->reverb : 0;
            const auto on = active_key_ == reverb ? active : target, off = active_key_ == reverb ? target : active;
            slots_[on].errp.fxlevel = 1.f;
            slots_[off].errp.fxlevel = 0.f;
            verb_update_pair(e, target, active);
            pevs_[1].reset();
            target_index_ = active;
            target_key_ = active_key_;
            sphere_index_ = active;
            return;
        }
        const auto current = [&](const std::optional<ReverbVolume>& held) { return held && (held->id == first->id || held->id == second->id); };
        if (!current(pevs_[0]) || !current(pevs_[1])) { restart(e); return; }
        if (pevs_[0]->reverb == pevs_[1]->reverb) {
            slots_[active].errp.fxlevel = 1.f;
            slots_[target].errp.fxlevel = 0.f;
            verb_update_pair(e, target, active);
            sphere_index_ = active;
            target_index_ = active;
            target_key_ = active_key_;
            return;
        }
        const float distance = pevs_[1]->distance;
        if (distance != 0.f) {
            slots_[target].current = distance;
            pan_transition(e, target, pevs_[1], board);
            return;
        }
        slots_[active].errp.fxlevel = 0.f;
        slots_[target].errp.fxlevel = 1.f;
        verb_update_pair(e, target, active);
        const auto followed = pevs_[1];
        pevs_[1].reset();
        active_index_ = target;
        sphere_index_ = target;
        active_key_ = target_key_;
        pevs_[0] = followed;
    }

public:
    // TU3's default preset (reverb01) when the skater is in no reverb region.
    static constexpr std::uint64_t kDefaultPreset = 0xA2782D75A971CC8Cull;

    bool has_preset(const AudioEngine& e, std::uint64_t key) const { return e.vault.has_collection(Collection{AUD_REVERB, key}); }

    // `InitSFX`: the default preset in both slots, instance 0 at full level and instance 1 silent; the flanges.
    // Caller holds the engine lock.
    void init(AudioEngine& e) {
        if (!initialized_) restart(e);
    }

    // `UpdateParams` 0x8254e1e0 (reverb.rs `update_params`). With no transition running: outside the reverb volumes a
    // new key starts a time transition; entering one starts a distance transition to its reverb; a second volume starts
    // a sphere-to-sphere one; leaving the centre of the only one starts a distance transition back to the key. A running
    // transition advances by its type. `reverb_key`: the region layer's preset at the skater (unknown keys fall back to
    // the default); `volumes`: the reverb volumes the listener is in, oldest first; `board`: the local skater's board
    // position and look. Caller holds the lock.
    void update(AudioEngine& e, float dt, std::uint64_t reverb_key, std::span<const ReverbVolume> volumes, const Board& board) {
        init(e);
        if (!has_preset(e, reverb_key)) reverb_key = kDefaultPreset;
        // `GetCurrentReverbVolume`: the first (and the next other) volume whose reverb is known.
        const ReverbVolume* first = nullptr;
        const ReverbVolume* second = nullptr;
        for (const auto& v : volumes) {
            if (!has_preset(e, v.reverb)) continue;
            if (!first) first = &v;
            else if (v.id != first->id) { second = &v; break; }
        }
        for (auto& held : pevs_)
            if (held)
                for (const auto& v : volumes)
                    if (v.id == held->id) held = v;
        if (active_key_ != target_key_) {
            switch (slots_[target_index_].kind) {
            case TRANS_TIME: proc_time_trans(e, dt); break;
            case TRANS_DIST: proc_dist_trans(e, first, second, board); break;
            case TRANS_SPHERE: proc_sphere_trans(e, first, second, board); break;
            default: target_index_ = active_index_; break;
            }
            return;
        }
        if (!first) {
            pevs_ = {};
            if (reverb_key != 0 && active_key_ != reverb_key) setup_wp_verb(e, reverb_key, TRANS_TIME);
            return;
        }
        if (!pevs_[0]) {
            pevs_[0] = *first;
            setup_wp_verb(e, first->reverb, TRANS_DIST);
            sphere_index_ = target_index_;
            return;
        }
        if (second) {
            if (first->reverb == second->reverb) {
                if (active_key_ == first->reverb) { target_index_ = active_index_; return; }
            } else if (active_key_ == first->reverb) {
                setup_wp_verb(e, second->reverb, TRANS_SPHERE);
                pevs_[1] = *second;
                return;
            }
            setup_wp_verb(e, first->reverb, TRANS_SPHERE);
            pevs_[1] = *first;
            return;
        }
        if (pevs_[0]->distance > 0.f && sphere_index_ == active_index_ && reverb_key != 0) {
            setup_wp_verb(e, reverb_key, TRANS_DIST);
            sphere_index_ = active_index_;
        }
    }

    std::uint64_t active_key() const { return active_key_; }
    std::uint64_t target_key() const { return target_key_; }

    // TU3 sub_824DF468: Reverb in0..in6 for the target preset's type word (+0x30).
    std::array<std::int32_t, 7> reverb_inputs(const AudioEngine& e) const {
        std::array<std::int32_t, 7> v{};
        if (!initialized_) return v;
        const auto key = target_key_ != active_key_ ? target_key_ : active_key_;
        const int n = static_cast<int>(e.vault.layout_word(Collection{AUD_REVERB, key}, 12));
        int input = -1;
        if (n >= 1 && n <= 5) input = 4; else if (n >= 6 && n <= 8) input = 0;
        else if (n == 9 || n == 13 || n == 14 || n == 17 || n == 18) input = 1; else if (n == 10) input = 2; else if (n == 21) input = 3;
        else if (n == 11 || n == 12 || n == 15 || n == 16 || n == 22) input = 5; else if (n == 19 || n == 20 || n == 23 || n == 24) input = 6;
        if (input >= 0) v[static_cast<std::size_t>(input)] = 32767;
        return v;
    }

    // `ProcessUpdate`: Reverb outputs 0-3 are flange 0's dry and wet and flange 1's, output 4 the global reverb
    // volume; then the sends of the target and active instances. `out` = Reverb MixMap levels 0..4.
    void process_update(AudioEngine& e, const std::array<std::int32_t, 5>& out) {
        if (!initialized_) return;
        const auto q = [](std::int32_t v) { return static_cast<float>(v) * std::bit_cast<float>(0x38000100u); };
        e.global_effects.set_flange_dry(0x2000, q(out[0]));
        e.global_effects.set_flange_wet(0x2000, q(out[1]));
        e.global_effects.set_flange_dry(0x4000, q(out[2]));
        e.global_effects.set_flange_wet(0x4000, q(out[3]));
        e.global_effects.update_flange(e.core);
        e.global_effects.set_global_reverb_volume(q(out[4]));
        e.global_effects.update_gain(e.core, target_index_);
        if (target_index_ != active_index_) e.global_effects.update_gain(e.core, active_index_);
    }
};

} // namespace skate3::viewer::audio::rwac
