// TU3's `Sk8::Audio::SFXObj_Rail` grind contact voices on the audio engine: a splice when a rail grind starts (voice A,
// one per Class_grind instance: the board, and a 50-50's second truck) and another when it ends (voice B), each in a
// TU3 splice voice into the rail effect sub mix, following the Rail MixMap object every frame.
//
// Skate 2 has no such sounds: skate2-audio `player/rail.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt) ports only the Class_grind loop. Its grind speed member, grind type to
// parts mapping and Class_grind slot handling are what this port shares with it (`grind_speed`, `grind_parts`,
// UpdateParams / ProcessUpdate); the voices are TU3's alone. The splice voice is rwac/skate3_splice.hpp (0x82497F48).
//
// RECOVERED from the TU3 image (IDB copies sk83_tu3-fxroute / sk83_tu3-wheelsrail; dumps research/private/tu3/symbols/
// sounds/{fxroute1,fxroute5,wheelsrail1}):
//  * UpdateParams 0x824C28B0: while PlayerPhysics +0x155 (rail grind) the speed member +0x8C = fctiwz(fsel-limited(((+0xD0
//    - 0.5) / MaxSpeed) x 3.6) x 10000), at most 9000 (MaxSpeed 4890392C91829954, GlobalAttributeCollection +0x28 = aud_rails
//    default). No Class_grind yet (+0x24) and grinding: the grind material (+0x2B4; 143 -> eGrindMaterial_Rail1 = 4, else
//    SurfaceMapping::GetGrindMaterial; Untagged = 14 -> nothing), the grind type +0xC0 into +0x38, its parts / layer (1, 2,
//    4 -> 0; 5 -> 3; else 2), Class_grind slot 0 and voice A 0x824C3FC8(0, material, layer); grind type 0 (50-50) also
//    Class_grind slot 1 and voice A(1, material, 1). A Class_grind and not grinding: each slot's Class_grind released and
//    voice B 0x824C4138(slot); +0x38 = -1.
//  * ProcessUpdate 0x824C39E0, grinding with Class_grind slot 0: a new grind type other than 0 after a 50-50 releases slot
//    1 and plays voice B(1); a new 50-50 with no slot 1 makes it and voice A(1, material (143 -> 4, NOT clamped from 14),
//    the layer of type 0 = 2); then the Class_grind data; then, always, 0x824C42A8.
//  * Voice A 0x824C3FC8(slot, material, layer): nothing while PlayerPhysics +0x32A (the player record's +0xAC bit 31,
//    written by 0x824B0DA8; meaning not traced); else the slot's old voice A deleted, layer to +0x60 + 24 slot, material to
//    +0x5C, gain 0x824C2FA0 to +0x64, pitch 0x824C3380 to +0x6C, bank / cue 0x824C35D0, a splice voice (0x82497F48) at
//    +0x3C + 4 slot into effects-collection (+0x8C) key D1A87641CCB98787 for the local player flag (CSTATE_Player +0x48).
//  * Voice B 0x824C4138(slot): the old voice B deleted; from the slot's stored material and layer the gain 0x824C3190 to
//    +0x68, pitch 0x824C34A8 to +0x70, bank / cue 0x824C37D8; the splice voice at +0x44 + 4 slot, same effect.
//  * 0x824C42A8 each frame, slot 0 then 1, voice A then B: a voice whose splice stopped is deleted; else 0x82498140 with
//    volume = slot gain x (GetVolumeFromMixer(1) x 1/32767), pitch = slot pitch x (GetPitchFromMixer(2) x 2^-12), azimuth =
//    GetAzimuthFromMixer(0) x 180/32767, the state's delta time, spread 0, time stretch 1, env send GetVolumeFromMixer(5) x
//    1/32767.
//  * The helpers read the per-surface aud_rails collection qword_82249F90[material] (class 049861E8F9A8D16B):
//    cue A / B (0x824C35D0 / 0x824C37D8, material >= 14 -> 4): bank 1 (Skate_Metal) when byte 02BAC36BCC8A30DE is set, else
//    that byte (0, Skate_Collisions); the cue by layer from CUE_A / CUE_B (a layer above 3 leaves the cue 0);
//    gain A / B (0x824C2FA0 / 0x824C3190, material >= 14 -> 4): fmadd((10000 - speed) x 0.0001, slow - fast, fast) x the
//    layer's gain (1.0 for a layer above 3), a missing attribute or collection reading 0;
//    pitch A / B (0x824C3380 / 0x824C34A8, material NOT clamped): fmadd((10000 - speed) x 0.0001, slow - fast, fast).
//    qword_82249F90 holds the 14 surface keys; [14] reads the bytes after it ("SFXObj_S", no such collection: 0).
// HOST: every call is made with the engine lock held (the caller reads the MixMap first and holds no other lock). A
// negative material reads no collection (TU3 would index before the table). The port maps its untagged grind row -1 to 14.
#pragma once

#include "skate3_splice.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace skate3::viewer::audio::rwac {

namespace rail_detail {
// aud_rails, and GlobalAttributeCollection +0x28 (aud_rails default: MaxSpeed).
inline constexpr std::uint64_t RAILS_CLASS = 0x049861E8F9A8D16Bull;
inline constexpr Collection RAILS_DEFAULT{RAILS_CLASS, 0xD7EDBD362D7D2152ull};
inline constexpr std::uint64_t MAX_SPEED = 0x4890392C91829954ull;
// qword_82249F90: the per-surface aud_rails collections by eGrindMaterial, then (index 14) the eight bytes that follow
// the table in the image ("SFXObj_S"), which the pitch helpers read for eGrindMaterial_Untagged.
inline constexpr std::array<std::uint64_t, 15> SURFACES{
    0x72766EB54205429Aull, 0x849358CD45882044ull, 0x8DB0436F6B3405D5ull, 0xA36240FD856EEBA2ull, 0x8212F939B27CB441ull,
    0x8710D7DAA28B90E7ull, 0x80AD71A0341B4AEBull, 0x29FC132BB19BE7C9ull, 0xFD4F9F04AE61311Bull, 0x7CBD549861AE837Eull,
    0xBDDCF1000271E0F7ull, 0x0C4C7B1701C3EA1Bull, 0x3696D249613957DDull, 0xEDB51E711C25AA58ull, 0x5346584F626A5F53ull};
// The byte that picks bank 1 (Skate_Metal).
inline constexpr std::uint64_t METAL = 0x02BAC36BCC8A30DEull;
// The cues by layer: [bank 0 (byte clear), bank 1 (byte set)][layer].
inline constexpr std::array<std::array<std::uint64_t, 4>, 2> CUE_A{{
    {{0x013C2E46521A9080ull, 0x71F2DBB8CA385137ull, 0xF9FED84DD3E93919ull, 0x2162F0EFBDDE72C6ull}},
    {{0xF344EC2BC1BD4B6Eull, 0x4A76108CDB52FDD3ull, 0x8375C9A4AD144F7Dull, 0x991C563B70C40DEDull}}}};
inline constexpr std::array<std::array<std::uint64_t, 4>, 2> CUE_B{{
    {{0xFDDA1C015F450486ull, 0x9086C01E46C97B05ull, 0xB2DB39923B3A2C3Full, 0xFFD9CE934742D506ull}},
    {{0xA7639B2F6ABFF8E8ull, 0xF314474F29EB8D64ull, 0x60470BE7D8CA45C4ull, 0x92258B0B80C10301ull}}}};
// The layer gains, and the {fast, slow} ends of the speed blend (fast at speed 10000, slow at 0).
inline constexpr std::array<std::uint64_t, 4> GAIN_A{0x3D63FBC14F6A6CEAull, 0x0BD0F347C3AC6D00ull, 0x18A94AE8DEED0D27ull,
                                                     0xAA81C2EC8304ADF0ull};
inline constexpr std::array<std::uint64_t, 4> GAIN_B{0x958D61F2EC118BFFull, 0x94E3254CD727BEA6ull, 0x751C968D0992C231ull,
                                                     0x624BCB9A663D35DBull};
inline constexpr std::array<std::uint64_t, 2> LEVEL_A{0x60418B2EF89EFE2Dull, 0xFF11B09A395C5F7Bull};
inline constexpr std::array<std::uint64_t, 2> LEVEL_B{0xD0BD38748095DCE3ull, 0xE02ABA94997FABE7ull};
inline constexpr std::array<std::uint64_t, 2> PITCH_A{0xAA380B47376A7415ull, 0xE5E8E505DDEE595Bull};
inline constexpr std::array<std::uint64_t, 2> PITCH_B{0x9F866C1CA0A23F3Cull, 0x196D60DE7611D2D3ull};
// GlobalAttributeCollection +0x8C (the effects collection) and the grind voices' effect.
inline constexpr Collection EFFECTS{0x42AFE160E647167Cull, 0xD7EDBD362D7D2152ull};
inline constexpr std::uint64_t RAIL_EFFECT = 0xD1A87641CCB98787ull;

// eGrindMaterial_Rail1 and eGrindMaterial_Untagged; eGrindType 50-50 and none.
inline constexpr std::int32_t GRIND_MATERIAL_RAIL1 = 4;
inline constexpr std::int32_t GRIND_MATERIAL_UNTAGGED = 14;
inline constexpr std::int32_t GRIND_TYPE_5050 = 0;
inline constexpr std::int32_t GRIND_TYPE_NONE = -1;

// The constants these functions load: k5_OSideJumpScalar 0.5, flt_822F8628 3.6, the 10000 and 0.0001 of the speed blend,
// the mixer scales (0x38000100 = 1/32767, 0x39800000 = 2^-12, 0x3BB400B4 = 180/32767).
inline const float SPEED_OFFSET = 0.5f;
inline const float SPEED_SCALE = std::bit_cast<float>(0x40666666u);
inline const float SPEED_UNITS = 10000.f;
inline const float SPEED_UNIT = 0.0001f;
inline const float VOLUME_SCALE = std::bit_cast<float>(0x38000100u);
inline const float PITCH_SCALE = std::bit_cast<float>(0x39800000u);
inline const float AZIMUTH_SCALE = std::bit_cast<float>(0x3BB400B4u);

// `fsel d, a, c, b`: c when a >= 0 (-0 included), else b (a NaN picks b).
inline float fsel(float a, float c, float b) { return a >= 0.f ? c : b; }

// The collection qword_82249F90[material] names; `clamp`: material >= 14 -> 4 first (the cue and gain helpers).
inline Collection surface(std::int32_t material, bool clamp) {
    if (clamp && material >= GRIND_MATERIAL_UNTAGGED) material = GRIND_MATERIAL_RAIL1;
    if (material < 0 || material >= static_cast<std::int32_t>(SURFACES.size())) return Collection{RAILS_CLASS, 0};
    return Collection{RAILS_CLASS, SURFACES[static_cast<std::size_t>(material)]};
}
} // namespace rail_detail

// The grind's parts (the layer of a cue and gain): 0 on boardslide, tipslide and backslash (1, 2, 4), 3 on 5, else 2.
inline std::int32_t rail_layer(std::int32_t grind_type) {
    if (grind_type == 1 || grind_type == 2 || grind_type == 4) return 0;
    return grind_type == 5 ? 3 : 2;
}

// UpdateParams' speed member (+0x8C): (board speed - 0.5) / MaxSpeed x 3.6 limited to 0..1 by two fsels, in
// ten-thousandths (fctiwz), at most 9000.
inline std::int32_t rail_grind_speed(const Vault& v, float board_speed) {
    namespace rd = rail_detail;
    const float scaled = ((board_speed - rd::SPEED_OFFSET) / v.f32(rd::RAILS_DEFAULT, rd::MAX_SPEED)) * rd::SPEED_SCALE;
    const float low = rd::fsel(-scaled, 0.f, scaled);
    const float unit = rd::fsel(1.f - low, low, 1.f);
    const std::int32_t speed = fctiwz(unit * rd::SPEED_UNITS);
    return speed > 9000 ? 9000 : speed;
}

// 0x824C35D0 (A, `cues` CUE_A) / 0x824C37D8 (B, CUE_B): the splice bank (1 for Skate_Metal, else the metal byte, 0) and
// the cue for the layer (0 for a layer above 3 or a missing value).
inline std::pair<std::int32_t, std::int32_t> rail_cue(const Vault& v, const std::array<std::array<std::uint64_t, 4>, 2>& cues,
                                                      std::int32_t material, std::int32_t layer) {
    const auto c = rail_detail::surface(material, true);
    const bool metal = v.boolean(c, rail_detail::METAL);
    const std::int32_t bank = metal ? 1 : 0;
    if (static_cast<std::uint32_t>(layer) > 3u) return {bank, 0};
    return {bank, v.i32(c, cues[metal ? 1 : 0][static_cast<std::size_t>(layer)])};
}

// 0x824C2FA0 (A: GAIN_A, LEVEL_A) / 0x824C3190 (B: GAIN_B, LEVEL_B): the speed blend of the level ends times the layer's
// gain (1.0 for a layer above 3).
inline float rail_gain(const Vault& v, const std::array<std::uint64_t, 4>& gains, const std::array<std::uint64_t, 2>& level,
                       std::int32_t material, std::int32_t layer, std::int32_t speed) {
    namespace rd = rail_detail;
    const auto c = rd::surface(material, true);
    float layer_gain = 1.f;
    if (static_cast<std::uint32_t>(layer) <= 3u) layer_gain = v.f32(c, gains[static_cast<std::size_t>(layer)]);
    const float fast = v.f32(c, level[0]);
    const float slow = v.f32(c, level[1]);
    const float blend = fmadd((rd::SPEED_UNITS - static_cast<float>(speed)) * rd::SPEED_UNIT, slow - fast, fast);
    return blend * layer_gain;
}

// 0x824C3380 (A: PITCH_A) / 0x824C34A8 (B: PITCH_B): the speed blend of the pitch ends; the material is not clamped.
inline float rail_pitch(const Vault& v, const std::array<std::uint64_t, 2>& pitch, std::int32_t material, std::int32_t speed) {
    namespace rd = rail_detail;
    const auto c = rd::surface(material, false);
    const float fast = v.f32(c, pitch[0]);
    const float slow = v.f32(c, pitch[1]);
    return fmadd((rd::SPEED_UNITS - static_cast<float>(speed)) * rd::SPEED_UNIT, slow - fast, fast);
}

// The PlayerPhysics fields and the player state SFXObj_Rail reads.
struct RailFrame {
    bool grinding{};                   // +0x155 (rail grind)
    std::int32_t grind_material{14};   // eGrindMaterial of +0x2B4 (143 -> 4); 14 (or the port's -1) untagged
    std::int32_t grind_type{-1};       // +0xC0 eGrindType
    float board_speed{};               // +0xD0 (m/s)
    bool local{true};                  // CSTATE_Player +0x48
    bool no_start{};                   // +0x32A (player record +0xAC bit 31): voice A does not start
};

// The Rail MixMap object's outputs (state 1 object 3, 0x40010030): GetAzimuthFromMixer(0), GetVolumeFromMixer(1),
// GetPitchFromMixer(2), GetVolumeFromMixer(5).
struct RailOutputs {
    std::int32_t azimuth0{}, volume1{}, pitch2{4096}, volume5{};
};

class Skate3RailContacts {
    // Per Class_grind slot: +0x5C material, +0x60 layer, +0x64 / +0x68 gain A / B, +0x6C / +0x70 pitch A / B.
    struct Slot {
        std::int32_t material{}, layer{};
        float gain_a{}, gain_b{}, pitch_a{}, pitch_b{};
    };
    std::array<Slot, 2> slots_{};
    std::array<std::optional<Skate3Splice>, 2> a_{}, b_{}; // +0x3C, +0x44
    // A Class_grind instance lives in the slot (+0x24 / +0x28; the loop itself is played elsewhere).
    std::array<bool, 2> grind_{};
    std::int32_t current_grind_type_{rail_detail::GRIND_TYPE_NONE}; // +0x38
    std::int32_t speed_{};                                          // +0x8C
    std::uint64_t starts_{};

    static PluginRef effect(AudioEngine& e, bool local) {
        return e.global_effects.skate3_effect(e.core, e.vault.i32(rail_detail::EFFECTS, rail_detail::RAIL_EFFECT), local, e.vault, e.rng);
    }

public:
    // The splice banks the cues name (AudioAssetManager::SyncLoad slots 0 Skate_Collisions and 1 Skate_Metal), loaded
    // once; needs open_game_audio and open_db done. Caller holds the engine lock.
    static bool open(AudioEngine& e) {
        return e.splice_bank(0, "data/audio/Skate_Collisions.bnk") && e.splice_bank(1, "data/audio/Skate_Metal.bnk");
    }

    // 0x824C3FC8: voice A of `slot` (0 the board, 1 a 50-50's second truck) for `material` (eGrindMaterial) and `layer`
    // (rail_layer of the grind type), at the current speed member. Caller holds the engine lock.
    void start(AudioEngine& e, std::size_t slot, std::int32_t material, std::int32_t layer, bool local, bool no_start = false) {
        namespace rd = rail_detail;
        if (no_start || slot >= slots_.size()) return;
        release(e, a_[slot]);
        auto& s = slots_[slot];
        s.layer = layer;
        s.material = material;
        s.gain_a = rail_gain(e.vault, rd::GAIN_A, rd::LEVEL_A, material, layer, speed_);
        s.pitch_a = rail_pitch(e.vault, rd::PITCH_A, material, speed_);
        const auto [bank, cue] = rail_cue(e.vault, rd::CUE_A, material, layer);
        a_[slot] = Skate3Splice::create(e, static_cast<std::size_t>(bank), cue, effect(e, local));
        ++starts_;
    }

    // 0x824C4138: voice B of `slot`, from the material and layer its voice A stored. Caller holds the engine lock.
    void end(AudioEngine& e, std::size_t slot, bool local) {
        namespace rd = rail_detail;
        if (slot >= slots_.size()) return;
        release(e, b_[slot]);
        auto& s = slots_[slot];
        s.gain_b = rail_gain(e.vault, rd::GAIN_B, rd::LEVEL_B, s.material, s.layer, speed_);
        s.pitch_b = rail_pitch(e.vault, rd::PITCH_B, s.material, speed_);
        const auto [bank, cue] = rail_cue(e.vault, rd::CUE_B, s.material, s.layer);
        b_[slot] = Skate3Splice::create(e, static_cast<std::size_t>(bank), cue, effect(e, local));
        ++starts_;
    }

    // 0x824C42A8: each slot's voice A then B follows the Rail outputs until its splice stops. Caller holds the engine lock.
    void update(AudioEngine& e, const RailOutputs& out, float delta) {
        namespace rd = rail_detail;
        for (std::size_t slot = 0; slot < slots_.size(); ++slot) {
            follow(e, a_[slot], slots_[slot].gain_a, slots_[slot].pitch_a, out, delta);
            follow(e, b_[slot], slots_[slot].gain_b, slots_[slot].pitch_b, out, delta);
        }
    }

    // UpdateParams 0x824C28B0 (its Class_grind slot part): the speed member while grinding, voice A at a grind's start,
    // voice B for each slot at its end. Caller holds the engine lock.
    void update_params(AudioEngine& e, const RailFrame& f) {
        namespace rd = rail_detail;
        if (f.grinding) speed_ = rail_grind_speed(e.vault, f.board_speed);
        if (grind_[0]) {
            if (!f.grinding) {
                for (std::size_t slot = 0; slot < grind_.size(); ++slot) {
                    if (!grind_[slot]) continue;
                    grind_[slot] = false;
                    end(e, slot, f.local);
                }
                current_grind_type_ = rd::GRIND_TYPE_NONE;
            }
            return;
        }
        if (!f.grinding) return;
        const std::int32_t material = f.grind_material < 0 ? rd::GRIND_MATERIAL_UNTAGGED : f.grind_material;
        if (material == rd::GRIND_MATERIAL_UNTAGGED) return;
        const std::int32_t type = f.grind_type;
        current_grind_type_ = type;
        grind_[0] = true;
        start(e, 0, material, rail_layer(type), f.local, f.no_start);
        if (type == rd::GRIND_TYPE_5050) {
            grind_[1] = true;
            start(e, 1, material, 1, f.local, f.no_start);
        }
    }

    // ProcessUpdate 0x824C39E0 (its Class_grind slot part), then 0x824C42A8. Caller holds the engine lock.
    void process_update(AudioEngine& e, const RailFrame& f, const RailOutputs& out, float delta) {
        namespace rd = rail_detail;
        if (f.grinding && grind_[0]) {
            const std::int32_t type = f.grind_type;
            if (type != current_grind_type_) {
                if (type != rd::GRIND_TYPE_5050) {
                    if (current_grind_type_ == rd::GRIND_TYPE_5050 && grind_[1]) {
                        grind_[1] = false;
                        end(e, 1, f.local);
                    }
                } else if (!grind_[1]) {
                    grind_[1] = true;
                    const std::int32_t material = f.grind_material < 0 ? rd::GRIND_MATERIAL_UNTAGGED : f.grind_material;
                    start(e, 1, material, rail_layer(type), f.local, f.no_start);
                }
                current_grind_type_ = type;
            }
        }
        update(e, out, delta);
    }

    // One frame of the object (TU3 runs UpdateParams, then ProcessUpdate after the MixMap update). Caller holds the
    // engine lock.
    void frame(AudioEngine& e, const RailFrame& f, const RailOutputs& out, float delta) {
        update_params(e, f);
        process_update(e, f, out, delta);
    }

    // Destroy: every voice, the slots cleared (HOST: TU3's Rail Destroy is not traced here). Caller holds the engine lock.
    void release_all(AudioEngine& e) {
        for (auto& s : a_) release(e, s);
        for (auto& s : b_) release(e, s);
        grind_ = {};
        current_grind_type_ = rail_detail::GRIND_TYPE_NONE;
    }

    std::uint64_t starts() const { return starts_; }
    std::int32_t speed() const { return speed_; }
    bool grinding() const { return grind_[0]; }

private:
    // One voice of 0x824C42A8: deleted once its splice stops, else Splice::Update and the env send.
    static void follow(AudioEngine& e, std::optional<Skate3Splice>& sound, float gain, float pitch, const RailOutputs& out,
                       float delta) {
        namespace rd = rail_detail;
        if (!sound) return;
        if (!sound->is_playing(e)) {
            sound->destroy(e);
            sound.reset();
            return;
        }
        SpliceUpdateParams update{};
        update.vol = gain * (static_cast<float>(out.volume1) * rd::VOLUME_SCALE);
        update.pitch = pitch * (static_cast<float>(out.pitch2) * rd::PITCH_SCALE);
        update.az = static_cast<float>(out.azimuth0) * rd::AZIMUTH_SCALE;
        update.delta = delta;
        update.spread = 0.f;
        update.time_stretch = 1.f;
        sound->update(e, update, static_cast<float>(out.volume5) * rd::VOLUME_SCALE);
    }
};

} // namespace skate3::viewer::audio::rwac
