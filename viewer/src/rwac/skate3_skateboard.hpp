// `Sk8::Audio::SFXObj_SkateBoard` (TU3 vtable 0x822FC770, constructor 0x824C5058; MixMap object state 1 / 0): the
// board's rolling sound, its grain-bed part. Two wheel slots roll (`mFrontLeft` and the other one; only the local skater
// runs the second). A slot on plywood, the asphalts and concretes, the wood ramp, aggregate or metal plays its surface's
// `.grain` through two `GrainPlayer::AudBoard`s (rolling and carving) into their RWAC voices; pushes, foot braking,
// turning, the surface pattern's ducking, the sense-of-speed distortion and volume modulation shape the grains.
//
// C++ port of skate2-audio `player/skateboard.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt): the constructor, InitSFX, Destroy, the grain timers, UpdateParams'
// UpdateGForce / UpdateSurfaceType / UpdateRolling / UpdateVoices / CheckForPatternScaling / UpdateDistortion /
// UpdateVolumeModulation / CalcAzimRate, and ProcessUpdate's grain slots and pattern-scaling turn-around. Each function
// was checked against the TU3 asm (research/private/tu3/symbols/sounds/rolling1..7, rattle5, rattle7, fxroute1); the TU3
// differences from Wispp's Skate 2 code:
//  - CreateSkateBoardVoice 0x824C8878: the stage-5 voice's last Send goes to the TU3 effect sub mix of effects-collection
//    key A5D3ADA63608617F (GlobalEffects sub_82491108, local player), not to the master mix.
//  - GetSurfaceType sub_824C82A8: no aud_skateboard SurfaceOverride; materials from 143 (not 132) roll as smooth asphalt
//    (the host maps the material, SkateBoardPhysics::rolling_material).
//  - UpdateRolling 0x824C6198: no foot-brake Slope (UpdateSurfaceType loads none); while foot braking against the motion
//    the brake intensity slews (0.05 a frame) to 1. No turn-off-dry-rolling cvar.
//  - sub_824CA6E0: a second latch beside IsInManual 0x824CA688 (set by PlayerPhysics +0x174, cleared once both feet are on
//    the deck) also counts as "in manual" for the manual volume, the manual frequency shift and the zero carve turn.
//  - CheckForPatternScaling 0x824CA448: no aud_cracks PatternOverride; the pattern collections are Attrib::hash64 of
//    TU3's pattern names (AudioSystem::SurfacePatternToKey 0x82497A58).
//  - UpdateDistortion 0x824CAEC0, UpdateVolumeModulation 0x824CB180: no cvars (both always run).
//  - PathLine stages are always linear (rwac/utils.hpp).
// Not here (other port objects own them): the AEMS rolling of surfaces 7, 8 and 10..13 (Class_rolling, the host's
// class-rolling path), the rattle, skids, squeaks, spider cracks, grit / rocks, board slide and whoosh.
//
// HOST: the caller holds the engine lock for every call. It fills SkateBoardPhysics (the SFXCTL_PlayerPhysics fields),
// snaps the SkateBoard mixer outputs (GetXFromMixer) and applies the SetDMixInput writes (SkateBoardMixerInputs) itself.
#pragma once

#include "core.hpp"
#include "global_effects.hpp"
#include "grain_player.hpp"
#include "random.hpp"
#include "rwac_math.hpp"
#include "splicer.hpp"
#include "utils.hpp"
#include "vault.hpp"
#include "vmx.hpp"
#include "skate3/assets/attrib_vlt.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

namespace skateboard {

inline constexpr std::uint64_t DEFAULT = 0xD7EDBD362D7D2152ull;
inline constexpr std::uint64_t AUD_SKATEBOARD = 0x7AB23C11B6ADA2DEull;
inline constexpr std::uint64_t AUD_CRACKS = 0x7242F32831ED3332ull;
inline constexpr std::uint64_t AUD_SENSEOFSPEED = 0x6E878344774A7999ull;
inline constexpr std::uint64_t AUD_GENERAL = 0xC1831BDB6CB1B1EAull;
// GlobalAttributeCollection +0x84, the sense-of-speed collection UpdateAttribValues 0x824CA938 reads. INFERRED: Wispp's
// aud_senseofspeed "default" (the same nine distortion and ten modulation keys); the +0x84 member is not traced.
inline constexpr Collection SENSE_OF_SPEED{AUD_SENSEOFSPEED, DEFAULT};
// The aud_general collection CalcAzimRate 0x824CBAC0 finds.
inline constexpr Collection AZIM_RATE{AUD_GENERAL, 0x1C20B475CE218459ull};
// GlobalAttributeCollection +0x8C (the TU3 effect indices) and CreateSkateBoardVoice's key in it.
inline constexpr Collection EFFECTS{0x42AFE160E647167Cull, DEFAULT};
inline constexpr std::uint64_t EFFECT_KEY = 0xA5D3ADA63608617Full;

// aud_skateboard attributes.
inline constexpr std::uint64_t GRAIN_PARAMS = 0xD18D1174735E5CDEull;
// The `GrainFile` text attribute (layout word 16, the string LoadDataForSurface 0x824C5BF8 sprintf's).
inline constexpr std::uint64_t GRAIN_FILE = 0x2C073BF8BC45063Bull;
inline constexpr std::uint64_t TURN_RISE = 0x281FF01081475899ull;
inline constexpr std::uint64_t TURN_FALL = 0x63764B8C7EB9EC9Bull;
inline constexpr std::uint64_t MAX_BOWL_COMPRESSION = 0x57A78D3BE8D47BB3ull;
inline constexpr std::uint64_t MAX_HILL_COMPRESSION = 0x8DD4C3FC8DAF4059ull;
inline constexpr std::uint64_t MANUAL_VOLUME = 0x6BDC44AE7C3C79D0ull;
inline constexpr std::uint64_t MANUAL_FREQUENCY_SHIFT = 0xF62BC5EBD8E5DDE8ull;
inline constexpr std::uint64_t GFORCE_CARVE_FREQUENCY_SHIFT = 0x7FFF3A8AD44809EFull;
inline constexpr std::uint64_t PUSH_MAX_SPEED = 0x2D751DEB89BB5E33ull;
inline constexpr std::uint64_t PUSH_SCALE_MIN = 0xE239B03F0E890686ull;
inline constexpr std::uint64_t PUSH_SCALE_MAX = 0xB87ECDDAAB0F8404ull;
inline constexpr std::array<std::uint64_t, 3> PUSH_SCALE_TIMES{0xB3D7468820AFC661ull, 0xDAC9DA910EF0316Cull, 0x0C3D5DBC262ED276ull};
inline constexpr std::uint64_t PUSH_FREQUENCY_MIN = 0xC658A7923FC7B99Eull;
inline constexpr std::uint64_t PUSH_FREQUENCY_MAX = 0xA15AD56E225ADBA6ull;
inline constexpr std::array<std::uint64_t, 3> PUSH_FREQUENCY_TIMES{0x09A5CC79BA2178E7ull, 0x3206FD96427EA4D2ull, 0xDB597F672CA47138ull};
// aud_skateboard layout words (the TU3 asm offsets / 4): `Speed_Ramp`'s second column, `MaxSpeed`, `GForce_Volume_Mult`,
// `GForce_Slow_Down_Velocity`, `GForce_Frequency_Shift`, `Carve_MaxTurn`, `Carve_FrequencyShift`.
inline constexpr std::array<std::uint32_t, 4> SPEED_RAMP{1, 5, 9, 13};
inline constexpr std::uint32_t MAX_SPEED = 17;
inline constexpr std::uint32_t GFORCE_VOLUME_MULT = 18;
inline constexpr std::uint32_t GFORCE_SLOW_DOWN_VELOCITY = 19;
inline constexpr std::uint32_t GFORCE_FREQUENCY_SHIFT = 20;
inline constexpr std::uint32_t CARVE_MAX_TURN = 21;
inline constexpr std::uint32_t CARVE_FREQUENCY_SHIFT = 22;
// aud_cracks.
inline constexpr std::uint64_t DUCKER_MIN = 0xFA3A57801765A2F8ull;
inline constexpr std::uint64_t DUCKER_MAX = 0x32A9692F1B826274ull;
inline constexpr std::uint64_t DUCKER_TIME_MIN = 0xF713CB547B1DF920ull;
inline constexpr std::uint64_t DUCKER_TIME_MAX = 0x0608B3129FF81F12ull;
// aud_general (CalcAzimRate).
inline constexpr std::uint64_t AZIM_RATE_MAX = 0x780F5C816E00BDFCull;
inline constexpr std::uint64_t AZIM_RATE_SLEW = 0x68756CFEB1FF3428ull;
// aud_senseofspeed, in UpdateAttribValues order (+0x5F0..+0x610).
inline constexpr std::array<std::uint64_t, 9> DISTORTION_KEYS{
    0x0D665393E2EDC605ull, 0x28E708782445747Full, 0xE64C04ED542DABC8ull, 0xD900C07BE7C5450Full, 0x88AA96B08FD16914ull,
    0x3FFB5107C82BA3E0ull, 0xD3E8894CA25A4F71ull, 0x55BEB30353F244A9ull, 0x45516395725ED16Bull,
};
inline constexpr std::uint64_t MODULATION_MIN_SPEED = 0x281A501B22B6CCDFull;
inline constexpr std::uint64_t MODULATION_MAX_SPEED = 0x54CDE019E31FC04Eull;
// Per modulation: min time, max time, min duck, max duck.
inline constexpr std::array<std::array<std::uint64_t, 4>, 2> MODULATION_KEYS{{
    {0x36AE41817640FE04ull, 0x71EE27313BD30F21ull, 0x437D128B53669C34ull, 0x02885338DD5D7DCAull},
    {0x2055BBF39C152FA9ull, 0xF5240AFADA3B3FFCull, 0xF916E153393C5F24ull, 0x0A36F90732016D85ull},
}};

// `eSurfaceTypes`.
inline constexpr std::int32_t SURFACE_METAL = 9;
inline constexpr std::int32_t SURFACE_NONE = 14;
// `eRollingType`.
inline constexpr std::int32_t ROLLING_AEMS = 0;
inline constexpr std::int32_t ROLLING_GRAIN = 1;

// The constructor's LoadDataForSurface calls (aud_skateboard collection, its two `pBoardData` slots), in TU3's order
// (0x824C5170..0x824C5340; the same as Skate 2's): the last one is left in `mSkateboardAttrib[0]`.
inline constexpr std::array<std::tuple<std::uint64_t, std::size_t, std::size_t>, 13> SURFACES{{
    {0x7EB8015B4C02405Eull, 0, 1},       {0x943B1CB05BA9A6BAull, 0xE, 0xF},   {0x7C5912FC2DABF98Cull, 4, 5},
    {0xDC1009D50E327F8Full, 0x12, 0x13}, {0xB303AED8241530E2ull, 0xA, 0xB},   {0x863C58AC34BAD599ull, 0x18, 0x19},
    {0x03721D0FA99A03C8ull, 2, 3},       {0xB29FADBBBC2F39C2ull, 0x10, 0x11}, {0xFFB5E3E62E0B4943ull, 6, 7},
    {0x607A6BC3D427DA49ull, 0x14, 0x15}, {0x1C9C52CC0E1CD4CFull, 0xC, 0xD},   {0x7947A259F181FDB4ull, 8, 9},
    {0x382B12636ED9D8DAull, 0x16, 0x17},
}};

// The plug-ins of CreateSkateBoardVoice's voices (TU3 0x824C8B08..0x824C8FD4).
inline constexpr std::uint8_t MAIN_HIGH_PASS = 1;
inline constexpr std::uint8_t MAIN_LOW_PASS = 2;
inline constexpr std::uint8_t MAIN_FREQUENCY_SHIFT = 3;
inline constexpr std::uint8_t MAIN_DISTORTION_SEND = 4;
inline constexpr std::uint8_t MAIN_GAIN = 5;
inline constexpr std::uint8_t MAIN_SEND = 6;
inline constexpr std::uint8_t STAGE2_FLANGE_SEND = 1;
inline constexpr std::uint8_t STAGE2_REVERB_SEND = 2;
inline constexpr std::uint8_t STAGE2_PAN = 3;
inline constexpr std::uint8_t STAGE2_EFFECT_SEND = 4;
inline constexpr std::uint8_t DISTORTION_CLIP = 1;
inline constexpr std::uint8_t DISTORTION_GAIN = 2;
inline constexpr std::uint8_t DISTORTION_HIGH_SHELF = 3;
inline constexpr std::uint8_t DISTORTION_SEND = 4;

// The mixer conversions (player/mod.rs): volume / 32767, pitch / 4096, azimuth x 180 / 32767.
inline constexpr float VOLUME_SCALE = std::bit_cast<float>(0x38000100u);
inline constexpr float PITCH_SCALE = std::bit_cast<float>(0x39800000u);
inline constexpr float AZIMUTH_SCALE = std::bit_cast<float>(0x3BB400B4u);

// `AudioSystem::SurfacePatternToKey` 0x82497A58: Attrib::hash64 of the pattern's name (patterns 1..15), else 0.
inline std::uint64_t surface_pattern_key(std::int32_t pattern) {
    static constexpr std::array<std::string_view, 15> NAMES{
        "spidercrack",    "square_2_x_2",     "square_4_x_4",    "square_8_x_8", "square_12_x_12",
        "square_24_x_24", "irregular_small",  "irregular_medium", "irregular_large", "slats",
        "sidewalk",       "brick_tile_random_size", "mini_tile",  "special_1",    "special_2",
    };
    static const std::array<std::uint64_t, 15> KEYS = [] {
        std::array<std::uint64_t, 15> keys{};
        for (std::size_t i = 0; i < NAMES.size(); ++i) keys[i] = skate3::assets::attrib_hash64(NAMES[i]);
        return keys;
    }();
    const auto index = static_cast<std::uint32_t>(pattern) - 1u;
    return index < KEYS.size() ? KEYS[index] : 0;
}

// `RollingSurfaceToAEMSIndex` (inlined in UpdateSurfaceType 0x824C5F00): the Class_rolling surface of an AEMS surface.
inline std::int32_t rolling_surface_to_aems_index(std::int32_t surface) {
    switch (surface) {
    case 7: return 1;
    case 8: return 2;
    case 10: return 10;
    case 11: return 12;
    case 12: return 11;
    case 13: return 9;
    default: return -1;
    }
}

// `rw::math::Random() % divisor` (`divwu`); the native `twllei` traps on a zero divisor (Rust: 0).
inline std::uint32_t random_below(RwRandom& rng, std::uint32_t divisor) {
    const std::uint32_t value = rng.next_u32();
    return divisor == 0 ? 0u : value % divisor;
}

inline float be_f32(const std::vector<std::uint8_t>& bytes, std::size_t word) {
    const std::size_t at = 4 * word;
    return std::bit_cast<float>((std::uint32_t(bytes[at]) << 24) | (std::uint32_t(bytes[at + 1]) << 16) |
                                (std::uint32_t(bytes[at + 2]) << 8) | std::uint32_t(bytes[at + 3]));
}

// HOST: a grain file's lookup name, the lower-case file name without folders or extension (AudioAssetManager::SyncLoad's
// bank 3 finds the `GrainFile` text; the port finds it among grains.big's `<name>.grain` members).
inline std::string grain_name(std::string_view path) {
    if (const auto slash = path.find_last_of("/\\"); slash != std::string_view::npos) path.remove_prefix(slash + 1);
    if (const auto dot = path.find_last_of('.'); dot != std::string_view::npos) path = path.substr(0, dot);
    std::string out(path);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace skateboard

// The SFXCTL_PlayerPhysics fields SFXObj_SkateBoard reads (TU3 offsets from the asm). HOST: filled by the port's host.
struct SkateBoardPhysics {
    float player_speed{};                 // +0xD0 mPlayerSpeed (m/s)
    vmx::Vec3 velocity{};                 // +0x60 mvVelocity
    vmx::Vec3 acceleration{};             // +0x80 mvAcceleration
    float turn{};                         // +0xCC mTurn
    std::int32_t num_wheels_on_ground{};  // +0xC8
    bool pushing_left{}, pushing_right{}; // +0x14D / +0x14E (UpdateRolling's input 4)
    bool push_started{};                  // +0x14F
    bool foot_braking{};                  // +0x150
    bool manual{};                        // +0x154 (IsInManual)
    bool rail_grind{};                    // +0x155
    bool flag_174{};                      // +0x174 (sub_824CA6E0's latch; audio record +0x98 bit 23, unnamed)
    std::array<bool, 4> landed{};         // +0x1D0..+0x1D3 mLanded
    bool left_foot_on_deck{true};         // +0x267
    bool right_foot_on_deck{true};        // +0x268
    // SurfaceMapping::GetRollingMaterial of the wheel materials +0x26C (wheel 0) and +0x278 (wheel 3); 3 (smooth asphalt)
    // for a material from 143.
    std::array<std::int32_t, 2> rolling_material{3, 3};
    std::int32_t surface_pattern{};       // +0x27C mSurfacePattern[0]
    float compression{};                  // +0x2C8 mCompression
    bool soft_wheels{};                   // SFXCTL_PlayerPhysics::GetWheelType 0x824B23C8 == 1
};

// The SkateBoard mixer object's outputs SFXObj_SkateBoard reads (GetAzimuth / Volume / Pitch / FrequencyFromMixer).
struct SkateBoardMixerOutputs {
    std::int32_t azimuth{};           // GetAzimuthFromMixer(0), 0..65536
    std::int32_t rolling{};           // GetVolumeFromMixer(1)
    std::int32_t carve{};             // GetVolumeFromMixer(2)
    std::int32_t pitch{4096};         // GetPitchFromMixer(3)
    std::int32_t low_pass{25000};     // GetFrequencyFromMixer(11)
    std::int32_t high_pass{25000};    // GetFrequencyFromMixer(12)
    std::int32_t reverb{};            // GetVolumeFromMixer(13)
    std::int32_t rolling_flange{};    // GetVolumeFromMixer(21)
    std::int32_t carve_flange{};      // GetVolumeFromMixer(22)
};

// One UpdateParams' SetDMixInput writes (the last value of each input written), for the host to apply.
struct SkateBoardMixerInputs {
    std::array<std::int32_t, 7> value{};
    std::array<bool, 7> written{};
    void set(std::size_t input, std::int32_t v) {
        value[input] = v;
        written[input] = true;
    }
};

// What one call may use of the engine (the caller holds its lock).
struct SkateBoardContext {
    AudioCore& core;
    GlobalEffects& global_effects;
    const Vault& vault;
    RwRandom& rng;
    // CSTATE_Player +0x48 / the state's +0x48 (the local skater): true for the port's player.
    bool local{true};
};

class SkateBoard {
public:
    // The `.grain` files, by grain_name.
    using GrainFiles = std::unordered_map<std::string, GrainData>;

private:
    using GrainPlayers = std::array<std::array<AudBoard, 2>, 2>;

    // `tSkateBoardVoices` (24 bytes): the voice, its stage-5 voice and the local skater's distortion voice.
    struct Voices {
        std::optional<VoiceId> main, stage2, distortion;
        // `FreeVoices` 0x824C4D50.
        void free(AudioCore& core) {
            for (const auto& voice : {main, stage2, distortion})
                if (voice) core.release_voice(*voice);
            *this = Voices{};
        }
    };

    // `tModulationValues` (0x9C bytes from +0x624).
    struct ModulationValues {
        std::int32_t min_time{}, max_time{};
        float min_duck{}, max_duck{};
        float cur_target{}, cur_value{}, cur_last_value{}, cur_unducked{};
        PathLine scale{};
    };

    std::uint32_t timer_base_;
    std::array<std::optional<GrainData>, 26> board_data_{};          // +0x28 pBoardData
    std::array<Collection, 2> attrib_{};                             // +0xB8 mSkateboardAttrib[0..1]
    std::uint64_t surface_key_{skateboard::DEFAULT};                 // +0x2F8 mSurfaceKey
    std::array<std::int32_t, 2> surface_type_{};                     // +0x300
    PathLine push_scale_{};                                          // +0x390
    PathLine push_frequency_{};                                      // +0x40C
    float last_turn_intensity_{};                                    // +0x488
    float turn_intensity_{};                                         // +0x48C
    float breaking_intensity_{};                                     // +0x490
    std::unique_ptr<GrainPlayers> grain_players_;                    // +0x498 mBoardGrainPlayer (InitSFX / Destroy)
    std::array<std::array<Voices, 2>, 2> voices_{};                  // +0x4A8
    std::array<std::int32_t, 2> current_rolling_type_{};             // +0x528
    std::array<bool, 2> grains_initialized_{};                       // +0x530
    std::int32_t current_surface_pattern_{};                         // +0x538
    PathLine pattern_scale_{};                                       // +0x53C
    bool ducking_for_surface_pattern_{};                             // +0x5B8
    float ducking_target_{};                                         // +0x5BC
    float volume_ducker_min_{}, volume_ducker_max_{};                // +0x5C0 / +0x5C4
    std::int32_t volume_ducker_min_time_{}, volume_ducker_max_time_{}; // +0x5C8 / +0x5CC
    std::array<std::int32_t, 2> aems_rolling_id_{};                  // +0x5D0
    std::array<bool, 2> is_rolling_{};                               // +0x5D8
    std::size_t front_left_{};                                       // +0x5DC mFrontLeft
    bool was_in_manual_{};                                           // +0x5E0
    bool latch_174_{};                                               // +0x5E1 (sub_824CA6E0)
    float gforce_bowl_{}, gforce_hill_{};                            // +0x5E4 / +0x5E8
    std::array<float, 9> distortion_{};                              // +0x5F0 mDistortionMinSpeed .. HighShelfGain
    float current_distortion_{};                                     // +0x614
    float current_distortion_duck_multiplier_{1.f};                  // +0x618
    float modulation_min_speed_{}, modulation_max_speed_{};          // +0x61C / +0x620
    std::array<ModulationValues, 2> modulation_{};                   // +0x624
    std::int32_t cur_azim_{}, last_azim_{};                          // +0x764 / +0x768
    float last_azim_rate_{};                                         // +0x76C
    // HOST: the grain files the vault named but grains.big lacks; the last ProcessUpdate's grain parameters (stats).
    std::vector<std::string> missing_grains_;
    std::array<UpdateParams, 2> last_rolling_{}, last_carve_{};

    static std::optional<PluginRef> plugin(std::optional<VoiceId> voice, std::uint8_t index) {
        if (voice) return PluginRef{*voice, index};
        return std::nullopt;
    }
    static void set_attribute(AudioCore& core, std::optional<PluginRef> target, std::size_t index, float value) {
        if (target) core.set_attribute(*target, index, value);
    }
    float layout(const SkateBoardContext& ctx, std::size_t slot, std::uint32_t word) const { return ctx.vault.layout_f32(attrib_[slot], word); }
    float attr(const SkateBoardContext& ctx, std::size_t slot, std::uint64_t key) const { return ctx.vault.f32(attrib_[slot], key); }

public:
    // The constructor 0x824C5058: each surface's grain file (LoadDataForSurface 0x824C5BF8 changes
    // `mSkateboardAttrib[mFrontLeft]` to the surface and loads its `GrainFile` into both of its slots), then
    // UpdateAttribValues. (TU3 also SyncLoads four patch banks here, PatchBank_Objects / _RocksBounce /
    // _Rolling_Surfaces / _SpiderCracks.abk, for the AEMS parts not in this port.) `timer_base`: the
    // TIMERSTAGE_BEFORECOMMANDS id of grain player [0][0]; [slot][kind] uses timer_base + 2 x slot + kind.
    SkateBoard(const Vault& vault, const GrainFiles& grains, std::uint32_t timer_base) : timer_base_(timer_base) {
        using namespace skateboard;
        attrib_.fill(Collection{AUD_SKATEBOARD, 0});
        for (const auto& [key, first, second] : SURFACES) {
            attrib_[front_left_] = Collection{AUD_SKATEBOARD, key};
            std::optional<GrainData> data;
            if (const auto name = vault.text(attrib_[front_left_], GRAIN_FILE)) {
                if (const auto it = grains.find(grain_name(*name)); it != grains.end()) data = it->second;
                else missing_grains_.push_back(*name);
            }
            board_data_[first] = data;
            board_data_[second] = data;
        }
        update_attrib_values(vault);
    }

    SkateBoard(const SkateBoard&) = delete;
    SkateBoard& operator=(const SkateBoard&) = delete;

    [[nodiscard]] std::uint32_t timer_base() const { return timer_base_; }
    [[nodiscard]] const std::vector<std::string>& missing_grains() const { return missing_grains_; }
    [[nodiscard]] float turn_intensity() const { return turn_intensity_; }
    [[nodiscard]] float breaking_intensity() const { return breaking_intensity_; }
    [[nodiscard]] bool grains_initialized(std::size_t slot) const { return grains_initialized_[slot]; }
    [[nodiscard]] std::int32_t surface_type(std::size_t slot) const { return surface_type_[slot]; }
    [[nodiscard]] std::size_t front_left() const { return front_left_; }
    [[nodiscard]] const UpdateParams& last_rolling(std::size_t slot) const { return last_rolling_[slot]; }
    [[nodiscard]] const UpdateParams& last_carve(std::size_t slot) const { return last_carve_[slot]; }

    // `UpdateAttribValues` 0x824CA938 (GlobalAttributeCollection +0x84).
    void update_attrib_values(const Vault& vault) {
        using namespace skateboard;
        for (std::size_t i = 0; i < DISTORTION_KEYS.size(); ++i) distortion_[i] = vault.f32(SENSE_OF_SPEED, DISTORTION_KEYS[i]);
        modulation_min_speed_ = vault.f32(SENSE_OF_SPEED, MODULATION_MIN_SPEED);
        modulation_max_speed_ = vault.f32(SENSE_OF_SPEED, MODULATION_MAX_SPEED);
        for (std::size_t i = 0; i < modulation_.size(); ++i) {
            auto& m = modulation_[i];
            m.min_time = vault.i32(SENSE_OF_SPEED, MODULATION_KEYS[i][0]);
            m.max_time = vault.i32(SENSE_OF_SPEED, MODULATION_KEYS[i][1]);
            m.min_duck = vault.f32(SENSE_OF_SPEED, MODULATION_KEYS[i][2]);
            m.max_duck = vault.f32(SENSE_OF_SPEED, MODULATION_KEYS[i][3]);
        }
    }

    // `InitSFX` 0x824C59C8: four new grain players, no surface, the default surface key, the push paths cleared, pattern
    // and modulation cleared. (The local skater's StartActiveSounds 0x824C9830, grit and rocks, is not here; nor is the
    // DMix output-enable, which the host's mixer has on.)
    void init_sfx() {
        grain_players_ = std::make_unique<GrainPlayers>();
        surface_type_.fill(skateboard::SURFACE_NONE);
        current_rolling_type_.fill(skateboard::ROLLING_GRAIN);
        turn_intensity_ = 0.f;
        surface_key_ = skateboard::DEFAULT;
        last_turn_intensity_ = 0.f;
        breaking_intensity_ = 0.f;
        push_scale_.clear_stages();
        push_frequency_.clear_stages();
        current_surface_pattern_ = 0;
        pattern_scale_.clear_stages();
        ducking_for_surface_pattern_ = false;
        init_volume_modulation();
        current_distortion_ = 0.f;
        current_distortion_duck_multiplier_ = 1.f;
    }

    // `Destroy` 0x824C54F8: each slot's grains and voices (and its AEMS rolling, not here), then the grain players.
    void destroy(AudioCore& core) {
        for (std::size_t slot = 0; slot < 2; ++slot) {
            if (grains_initialized_[slot]) {
                if (grain_players_)
                    for (auto& player : (*grain_players_)[slot]) player.destroy(core);
                grains_initialized_[slot] = false;
            }
            for (auto& voices : voices_[slot]) voices.free(core);
            is_rolling_[slot] = false;
        }
        if (grain_players_)
            for (auto& slot : *grain_players_)
                for (auto& player : slot) player.destroy(core);
        grain_players_.reset();
    }

    // The TIMERSTAGE_BEFORECOMMANDS timer of grain player `index` (slot x 2 + kind): AudBoard::Process 0x828EC6F0.
    void grain_timer(std::size_t index, AudioCore& core, RwRandom& rng, float period) {
        if (grain_players_ && index < 4) (*grain_players_)[index / 2][index % 2].process(core, rng, period);
    }

    // `UpdateParams` 0x824C6A78 (its rolling part). `mixer`: the outputs of the last mixer update (UpdateParams runs before
    // this frame's); `inputs`: the SetDMixInput writes.
    void update_params(float t, const SkateBoardPhysics& p, const SkateBoardMixerOutputs& mixer, SkateBoardMixerInputs& inputs,
                       SkateBoardContext& ctx) {
        update_gforce(p, inputs, ctx);
        update_surface_type(p, inputs, ctx);
        update_rolling(t, p, inputs, ctx);
        update_voices(p, mixer, ctx);
        // CheckForSkids 0x824C7438, CheckForSqueaks 0x824C7738, CheckForSpiderCracks 0x824C9F68: not here.
        check_for_pattern_scaling(t, p, ctx);
        update_distortion(p, ctx);
        update_volume_modulation(t, p, ctx);
        // CheckForBoardSlide 0x824CB3C8, CheckForWhoosh 0x824CB828: not here.
        calc_azim_rate(t, inputs, ctx);
    }

    // `ProcessUpdate` 0x824C6BD8 (its rolling part): both flanges follow the azimuth; each rolling grain slot's two grain
    // players get their intensity (the `Speed_Ramp` Bezier of the push-scaled speed against `MaxSpeed`), volume and
    // pitch; then the pattern ducker turns around (inlined UpdatePatternScaling). `mixer`: this frame's outputs.
    void process_update(const SkateBoardPhysics& p, const SkateBoardMixerOutputs& mixer, SkateBoardContext& ctx) {
        using namespace skateboard;
        const std::int32_t azimuth = mixer.azimuth;
        ctx.global_effects.set_flange_azimuth(0, (static_cast<float>(azimuth) * std::bit_cast<float>(0x37800000u)) * 360.f);
        last_azim_ = cur_azim_;
        cur_azim_ = azimuth;
        for (std::size_t slot = 0; slot < 2; ++slot) {
            if (!is_rolling_[slot]) continue;
            // An AEMS slot updates its Class_rolling here (the host's class-rolling path).
            if (current_rolling_type_[slot] == ROLLING_AEMS) continue;
            if (!grains_initialized_[slot]) continue;
            float speed = p.player_speed;
            if (!push_scale_.complete) speed = push_scale_.cur_value * speed;
            std::array<float, 4> ramp{};
            for (std::size_t i = 0; i < ramp.size(); ++i) ramp[i] = layout(ctx, slot, SPEED_RAMP[i]);
            const float v = clamp_fsel((speed / layout(ctx, slot, MAX_SPEED)) * 3.6f, 1.f);
            const float u = 1.f - v;
            const float w = 1.f - u;
            const float near_term = ramp[2] * u;
            const float u2 = u * u;
            const float w2 = w * w;
            float middle = std::fmaf(ramp[1], w, near_term);
            const float u3 = u2 * u;
            const float w3 = w2 * w;
            middle = (middle * w) * u;
            const float intensity = std::fmaf(u3, ramp[3], std::fmaf(middle, 3.f, w3 * ramp[0]));
            const float rolling_volume = static_cast<float>(mixer.rolling) * VOLUME_SCALE;
            const float turn = fsel(turn_intensity_ - breaking_intensity_, turn_intensity_, breaking_intensity_);
            float volume = (1.f - turn) * rolling_volume;
            if (in_manual(p) || latch_174(p)) volume = attr(ctx, slot, MANUAL_VOLUME) * volume;
            if (ducking_for_surface_pattern_) volume = pattern_scale_.cur_value * volume;
            UpdateParams params{volume, static_cast<float>(mixer.pitch) * PITCH_SCALE, 0, intensity};
            if (grain_players_) (*grain_players_)[slot][0].update(params);
            last_rolling_[slot] = params;
            params.intensity = intensity - std::bit_cast<float>(0x3DCCCCCDu);
            if (!(params.intensity >= 0.f)) params.intensity = 0.f;
            const float carve_volume = static_cast<float>(mixer.carve) * VOLUME_SCALE;
            float carve = turn_intensity_ * carve_volume;
            if (ducking_for_surface_pattern_) carve = pattern_scale_.cur_value * carve;
            if (!(gforce_bowl_ <= 0.f)) {
                const float slow_down = layout(ctx, front_left_, GFORCE_SLOW_DOWN_VELOCITY);
                const float mult = layout(ctx, front_left_, GFORCE_VOLUME_MULT);
                float scale = 1.f;
                if (!(slow_down <= 0.f)) scale = clamp_fsel((speed / slow_down) * 3.6f, 1.f);
                carve = std::fmaf((gforce_bowl_ * scale) * mult, volume, carve);
                if (!(carve <= 1.f)) carve = 1.f;
            }
            params.volume = carve;
            params.pitch = static_cast<float>(mixer.pitch) * PITCH_SCALE;
            if (grain_players_) (*grain_players_)[slot][1].update(params);
            last_carve_[slot] = params;
            if (const auto elapsed = trace_elapsed()) {
                std::fprintf(stderr,
                             "%9.3f board slot %zu surface %d speed %.3f intensity %.3f volume %.4f carve %.4f pitch %.4f out1 %d "
                             "out2 %d lp %d hp %d az %d turn %.3f brake %.3f\n",
                             *elapsed, slot, static_cast<int>(surface_type_[slot]), static_cast<double>(speed),
                             static_cast<double>(intensity), static_cast<double>(volume), static_cast<double>(carve),
                             static_cast<double>(params.pitch), static_cast<int>(mixer.rolling), static_cast<int>(mixer.carve),
                             static_cast<int>(mixer.low_pass), static_cast<int>(mixer.high_pass), static_cast<int>(mixer.azimuth),
                             static_cast<double>(turn_intensity_), static_cast<double>(breaking_intensity_));
            }
        }
        // UpdateSkids, UpdateSqueaks, UpdateRattle, UpdateActiveSounds, UpdateSpiderCracks: not here.
        update_pattern_scaling(ctx.rng);
        // UpdateBoardSlide 0x824CB4C0: not here.
    }

private:
    // `InitVolumeModulation` (inlined in InitSFX).
    void init_volume_modulation() {
        for (auto& m : modulation_) {
            m.scale.clear_stages();
            m.cur_target = 0.f;
            m.cur_value = 1.f;
            m.cur_last_value = 1.f;
            m.cur_unducked = 1.f;
        }
    }

    // `IsInManual` 0x824CA688: set in a manual (+0x154), cleared once every wheel is down or up (+0xC8 0 or 4).
    bool in_manual(const SkateBoardPhysics& p) {
        if (p.manual) {
            was_in_manual_ = true;
            return true;
        }
        if (was_in_manual_ && (p.num_wheels_on_ground == 0 || p.num_wheels_on_ground == 4)) was_in_manual_ = false;
        return was_in_manual_;
    }

    // sub_824CA6E0 (TU3 only): set by PlayerPhysics +0x174, cleared once +0x268 and +0x267 (both feet on the deck) are set.
    bool latch_174(const SkateBoardPhysics& p) {
        if (p.flag_174) {
            latch_174_ = true;
            return true;
        }
        if (latch_174_ && p.right_foot_on_deck && p.left_foot_on_deck) latch_174_ = false;
        return latch_174_;
    }

    // `UpdateGForce` 0x824CA738: the compression against the bowl (negative) or hill (positive) maximum, into inputs 2 / 3.
    void update_gforce(const SkateBoardPhysics& p, SkateBoardMixerInputs& inputs, const SkateBoardContext& ctx) {
        using namespace skateboard;
        gforce_bowl_ = 0.f;
        gforce_hill_ = 0.f;
        if (current_rolling_type_[front_left_] == ROLLING_GRAIN) {
            const float compression = p.compression;
            if (!(compression >= 0.f)) {
                gforce_bowl_ = clamp_fsel(compression / attr(ctx, front_left_, MAX_BOWL_COMPRESSION), 1.f);
            } else if (!(compression <= 0.f)) {
                gforce_hill_ = clamp_fsel(compression / attr(ctx, front_left_, MAX_HILL_COMPRESSION), 1.f);
            }
        }
        inputs.set(2, std::clamp(fctiwz(gforce_bowl_ * 32767.f), 0, 0x7FFF));
        inputs.set(3, std::clamp(fctiwz(gforce_hill_ * 32767.f), 0, 0x7FFF));
    }

    // `GetSurfaceType` sub_824C82A8: none for a lifted wheel in a manual (the local skater) or on a rail, else the wheel's
    // rolling material (front: wheel 0, back: wheel 3).
    std::int32_t surface_type_of(std::size_t wheel, const SkateBoardPhysics& p, const SkateBoardContext& ctx) {
        if (ctx.local && in_manual(p)) {
            const bool landed = wheel == front_left_ ? p.landed[0] : p.landed[3];
            if (!landed) return skateboard::SURFACE_NONE;
        }
        if (p.rail_grind) return skateboard::SURFACE_NONE;
        return wheel == front_left_ ? p.rolling_material[0] : p.rolling_material[1];
    }

    // `GetSurfaceKey` 0x824C8370: the surface's aud_skateboard collection for the wheel type and its two `pBoardData`
    // slots (0, 0 for the surfaces without a grain).
    static std::tuple<std::uint64_t, std::size_t, std::size_t> surface_key(std::int32_t surface, bool soft) {
        switch (surface) {
        case 1: return soft ? std::tuple{0x943B1CB05BA9A6BAull, 0xEu, 0xFu} : std::tuple{0x7EB8015B4C02405Eull, 0u, 1u};
        case 2: return soft ? std::tuple{0xB29FADBBBC2F39C2ull, 0x10u, 0x11u} : std::tuple{0x03721D0FA99A03C8ull, 2u, 3u};
        case 3: return soft ? std::tuple{0xDC1009D50E327F8Full, 0x12u, 0x13u} : std::tuple{0x7C5912FC2DABF98Cull, 4u, 5u};
        case 4: return soft ? std::tuple{0x607A6BC3D427DA49ull, 0x14u, 0x15u} : std::tuple{0xFFB5E3E62E0B4943ull, 6u, 7u};
        case 5: return soft ? std::tuple{0x382B12636ED9D8DAull, 0x16u, 0x17u} : std::tuple{0x7947A259F181FDB4ull, 8u, 9u};
        case 6: return soft ? std::tuple{0x863C58AC34BAD599ull, 0x18u, 0x19u} : std::tuple{0xB303AED8241530E2ull, 0xAu, 0xBu};
        case 9: return {0x1C9C52CC0E1CD4CFull, 0xCu, 0xDu};
        default: return {skateboard::DEFAULT, 0u, 0u};
        }
    }

    // UpdateSurfaceType's rolling type: AEMS for surfaces 7, 8 and 10..13, grains otherwise.
    static std::int32_t rolling_type_of(std::int32_t surface) {
        const auto index = static_cast<std::uint32_t>(surface) - 7u;
        if (index <= 6u) return surface == skateboard::SURFACE_METAL ? skateboard::ROLLING_GRAIN : skateboard::ROLLING_AEMS;
        return skateboard::ROLLING_GRAIN;
    }

    // `UpdateSurfaceType` 0x824C5CA8. Per wheel slot (the second only for the local skater), a new surface replaces the
    // slot's sound; input 0 pulses on a change away from a surface. The local skater hands a change to the other slot
    // when that one is idle (the old slot keeps its sound until the next pass). Input 6 is whether wheel 0 rolls on metal.
    void update_surface_type(const SkateBoardPhysics& p, SkateBoardMixerInputs& inputs, SkateBoardContext& ctx) {
        using namespace skateboard;
        inputs.set(0, 0);
        for (int pass = 0; pass < 2; ++pass) {
            std::size_t wheel = front_left_;
            if (pass == 1) wheel = front_left_ == 0 ? 1 : 0;
            std::size_t other = wheel == 0 ? 1 : 0;
            const std::int32_t surface = surface_type_of(wheel, p, ctx);
            if (surface != surface_type_[wheel]) {
                if (surface_type_[wheel] != SURFACE_NONE) {
                    inputs.set(0, 0x7FFF);
                    if (ctx.local && !is_rolling_[other]) {
                        std::swap(wheel, other);
                        front_left_ = front_left_ == 0 ? 1 : 0;
                    } else {
                        if (current_rolling_type_[wheel] != ROLLING_AEMS) {
                            if (grains_initialized_[wheel]) {
                                if (grain_players_)
                                    for (auto& player : (*grain_players_)[wheel]) player.destroy(ctx.core);
                                grains_initialized_[wheel] = false;
                                for (auto& voices : voices_[wheel]) voices.free(ctx.core);
                            }
                        }
                        // (An AEMS slot releases its Class_rolling here: the host's class-rolling path.)
                        is_rolling_[wheel] = false;
                    }
                }
                surface_type_[wheel] = surface;
                if (surface != SURFACE_NONE) {
                    const auto [key, load, no_load] = surface_key(surface, p.soft_wheels);
                    surface_key_ = key;
                    attrib_[wheel] = Collection{AUD_SKATEBOARD, key};
                    const std::int32_t rolling_type = rolling_type_of(surface);
                    if (surface != surface_type_[other]) {
                        if (rolling_type == ROLLING_GRAIN) {
                            create_skateboard_voice(wheel, 0, ctx);
                            start_grain_player(wheel, 0, load, ctx);
                            create_skateboard_voice(wheel, 1, ctx);
                            start_grain_player(wheel, 1, no_load, ctx);
                            grains_initialized_[wheel] = true;
                        } else {
                            // (TU3 creates the slot's Class_rolling here: the host's class-rolling path.)
                            aems_rolling_id_[wheel] = rolling_surface_to_aems_index(surface);
                        }
                        is_rolling_[wheel] = true;
                    }
                    current_rolling_type_[wheel] = rolling_type;
                }
            }
            if (!ctx.local) break;
        }
        inputs.set(6, surface_type_of(0, p, ctx) == SURFACE_METAL ? 0x7FFF : 0);
    }

    // AudBoard::Initialize on the voice's sub mix and the slot's grain data, the surface's GrainParams element `kind`,
    // then the first slice (UpdateSurfaceType 0x824C5FF0..0x824C6108). HOST: a grain file grains.big lacks leaves the
    // player off (TU3 would read a null pointer).
    void start_grain_player(std::size_t slot, std::size_t kind, std::size_t data, SkateBoardContext& ctx) {
        const auto bytes = ctx.vault.bytes(attrib_[slot], skateboard::GRAIN_PARAMS, static_cast<std::uint32_t>(kind), 20);
        const GrainParams params{skateboard::be_f32(bytes, 0), skateboard::be_f32(bytes, 1), skateboard::be_f32(bytes, 2),
                                 skateboard::be_f32(bytes, 3), skateboard::be_f32(bytes, 4)};
        const auto timer = timer_base_ + static_cast<std::uint32_t>(2 * slot + kind);
        const auto sub_mix = plugin(voices_[slot][kind].main, 0);
        if (!sub_mix || !grain_players_ || !board_data_[data]) return;
        auto& player = (*grain_players_)[slot][kind];
        player.initialize(ctx.core, *sub_mix, *board_data_[data], timer);
        player.grain_params = params;
        player.start(ctx.core, ctx.rng);
    }

    // `CreateSkateBoardVoice` 0x824C8878: the grains' sub mix through high and low pass and the frequency shift (stage 2)
    // into a stage-5 voice: its Sends to flange 0 (level 0), the environment reverb and the TU3 effect sub mix, and its
    // six-channel pan. The local skater adds the distortion voice (stage 3) between them.
    void create_skateboard_voice(std::size_t slot, std::size_t type, SkateBoardContext& ctx) {
        using namespace skateboard;
        const auto mono = [](PlugInKind k) { return PlugInConfig{std::move(k), 1}; };
        const auto main_voice = ctx.core.create_voice(2, "SkateBoard", {
            mono(rwac::kind::SubMix{""}),
            mono(rwac::kind::HighPassIir2{}),
            mono(rwac::kind::LowPassIir2{}),
            mono(rwac::kind::FrequencyShiftSsb{0.f}),
            mono(rwac::kind::Send{}),
            mono(rwac::kind::Gain{}),
            mono(rwac::kind::Send{}),
        });
        const auto stage2 = ctx.core.create_voice(5, "SkateBoard", {
            mono(rwac::kind::SubMix{""}),
            mono(rwac::kind::Send{}),
            mono(rwac::kind::Send{}),
            PlugInConfig{rwac::kind::Pan2D1{std::nullopt}, 6},
            PlugInConfig{rwac::kind::Send{}, 6},
        });
        auto& voices = voices_[slot][type];
        voices.main = main_voice;
        voices.stage2 = stage2;
        if (const auto send = plugin(main_voice, MAIN_SEND)) ctx.core.connect_send(*send, plugin(stage2, 0));
        const PluginRef effect =
            ctx.global_effects.skate3_effect(ctx.core, ctx.vault.i32(EFFECTS, EFFECT_KEY), ctx.local, ctx.vault, ctx.rng);
        if (const auto send = plugin(stage2, STAGE2_EFFECT_SEND)) ctx.core.connect_send(*send, effect);
        if (const auto send = plugin(stage2, STAGE2_REVERB_SEND)) ctx.core.connect_send(*send, ctx.global_effects.reverb_sub_mix());
        if (const auto send = plugin(stage2, STAGE2_FLANGE_SEND)) ctx.core.connect_send(*send, ctx.global_effects.flange_sub_mix(0x2000));
        set_attribute(ctx.core, plugin(stage2, STAGE2_FLANGE_SEND), 0, 0.f);
        if (ctx.local) {
            const auto distortion = ctx.core.create_voice(3, "SkateBoard", {
                mono(rwac::kind::SubMix{""}),
                mono(rwac::kind::DistortionClip{}),
                mono(rwac::kind::Gain{}),
                mono(rwac::kind::HighShelfIir2{}),
                mono(rwac::kind::Send{}),
            });
            voices.distortion = distortion;
            if (const auto send = plugin(main_voice, MAIN_DISTORTION_SEND)) ctx.core.connect_send(*send, plugin(distortion, 0));
            set_attribute(ctx.core, plugin(main_voice, MAIN_DISTORTION_SEND), 0, current_distortion_);
            if (const auto send = plugin(distortion, DISTORTION_SEND)) ctx.core.connect_send(*send, plugin(stage2, 0));
            set_attribute(ctx.core, plugin(distortion, DISTORTION_CLIP), 0, distortion_[2]);
            set_attribute(ctx.core, plugin(distortion, DISTORTION_HIGH_SHELF), 0, distortion_[7]);
            set_attribute(ctx.core, plugin(distortion, DISTORTION_HIGH_SHELF), 1, distortion_[8]);
        }
    }

    // `UpdateRolling` 0x824C6198: input 4 while pushing; a push start rebuilds the push scale (1 or its current value, to a
    // speed-dependent level and back to 1) and the push frequency shift (0 to a level and back); then the turn and
    // foot-brake intensities. (The push start's rattle restart is not here.)
    void update_rolling(float t, const SkateBoardPhysics& p, SkateBoardMixerInputs& inputs, const SkateBoardContext& ctx) {
        using namespace skateboard;
        inputs.set(4, p.pushing_left || p.pushing_right ? 0x7FFF : 0);
        if (p.push_started) {
            const float start = push_scale_.complete ? 1.f : push_scale_.cur_value;
            const std::size_t slot = front_left_;
            const float excess = p.player_speed - 1.f;
            const float max_speed = attr(ctx, slot, PUSH_MAX_SPEED);
            const float speed = excess * 3.6f;
            const float t_push = clamp_fsel(speed / max_speed, 1.f);
            const auto length = [&](std::uint64_t key) { return ctx.vault.i32(attrib_[slot], key); };
            float low = attr(ctx, slot, PUSH_SCALE_MIN);
            float high = attr(ctx, slot, PUSH_SCALE_MAX);
            float target = std::fmaf(high - attr(ctx, slot, PUSH_SCALE_MIN), t_push, low);
            push_scale_.clear_stages();
            push_scale_.add_stage(start, target, length(PUSH_SCALE_TIMES[0]), CURVE_LINEAR);
            push_scale_.add_linked_stage(target, length(PUSH_SCALE_TIMES[1]), CURVE_LINEAR);
            push_scale_.add_linked_stage(1.f, length(PUSH_SCALE_TIMES[2]), CURVE_LINEAR);
            low = attr(ctx, slot, PUSH_FREQUENCY_MIN);
            high = attr(ctx, slot, PUSH_FREQUENCY_MAX);
            target = std::fmaf(high - attr(ctx, slot, PUSH_FREQUENCY_MIN), t_push, low);
            push_frequency_.clear_stages();
            push_frequency_.add_stage(0.f, target, length(PUSH_FREQUENCY_TIMES[0]), CURVE_LINEAR);
            push_frequency_.add_linked_stage(target, length(PUSH_FREQUENCY_TIMES[1]), CURVE_LINEAR);
            push_frequency_.add_linked_stage(0.f, length(PUSH_FREQUENCY_TIMES[2]), CURVE_LINEAR);
        }
        if (!push_scale_.complete) push_scale_.update(t);
        if (!push_frequency_.complete) push_frequency_.update(t);
        turn_intensity_ = turn_intensity(p, ctx);
        // `kHighFreqOffset`: the brake intensity's step a frame.
        const float step = std::bit_cast<float>(0x3D4CCCCDu);
        bool braking = false;
        if (p.foot_braking) {
            const float along = vmx::dot3(vmx::normalize_unguarded(p.acceleration), vmx::normalize_unguarded(p.velocity));
            braking = !(along >= 0.f);
        }
        const float current = breaking_intensity_;
        if (braking) {
            if (!(1.f - current <= step)) breaking_intensity_ = current + step;
            else if (!(current - 1.f <= step)) breaking_intensity_ = current - step;
            else breaking_intensity_ = 1.f;
        } else if (!(-current <= step)) {
            breaking_intensity_ = current + step;
        } else if (!(current <= step)) {
            breaking_intensity_ = current - step;
        } else {
            breaking_intensity_ = 0.f;
        }
    }

    // `GetTurnIntensity` 0x824C8588: the turn scaled by speed and limited to `Carve_MaxTurn` (none in a manual or while
    // sub_824CA6E0's latch holds), slewed at the rise or fall rate. Returns its magnitude.
    float turn_intensity(const SkateBoardPhysics& p, const SkateBoardContext& ctx) {
        using namespace skateboard;
        const std::size_t slot = front_left_;
        const float speed = vmx::length(p.velocity);
        const float max_turn = layout(ctx, slot, CARVE_MAX_TURN);
        const float limited = clamp_fsel(speed * std::bit_cast<float>(0x3E75C28Fu), max_turn);
        float turn = limited * p.turn;
        if (!(turn <= max_turn)) turn = max_turn;
        const float min_turn = max_turn * -1.f;
        if (!(turn >= min_turn)) turn = min_turn;
        if (in_manual(p) || latch_174(p)) turn = 0.f;
        const float last = last_turn_intensity_;
        const float rate = attr(ctx, front_left_, !(turn <= last) ? TURN_RISE : TURN_FALL);
        if (!(turn - last <= rate)) turn = last + rate;
        else if (!(last - turn <= rate)) turn = last - rate;
        last_turn_intensity_ = turn;
        return std::abs(turn);
    }

    // `UpdateVoices` 0x824C9058: the grain voices' filters (outputs 12 and 11), frequency shifts (manual, push and bowl for
    // rolling; carve, push and bowl for carving), pan (output 0), reverb send (output 13) and the local skater's flange
    // sends (outputs 21 and 22).
    void update_voices(const SkateBoardPhysics& p, const SkateBoardMixerOutputs& m, const SkateBoardContext& ctx) {
        using namespace skateboard;
        for (std::size_t slot = 0; slot < 2; ++slot) {
            if (!(grains_initialized_[slot] && current_rolling_type_[slot] == ROLLING_GRAIN)) continue;
            const float high_pass = static_cast<float>(m.high_pass);
            const float low_pass = static_cast<float>(m.low_pass);
            const Voices rolling = voices_[slot][0];
            const Voices carve = voices_[slot][1];
            set_attribute(ctx.core, plugin(rolling.main, MAIN_HIGH_PASS), 0, high_pass);
            set_attribute(ctx.core, plugin(rolling.main, MAIN_LOW_PASS), 0, low_pass);
            set_attribute(ctx.core, plugin(carve.main, MAIN_HIGH_PASS), 0, high_pass);
            set_attribute(ctx.core, plugin(carve.main, MAIN_LOW_PASS), 0, low_pass);
            float shift = 0.f;
            if (in_manual(p) || latch_174(p)) shift = attr(ctx, slot, MANUAL_FREQUENCY_SHIFT);
            if (!push_frequency_.complete) shift = push_frequency_.cur_value + shift;
            if (!(gforce_bowl_ <= 0.f)) shift = std::fmaf(layout(ctx, front_left_, GFORCE_FREQUENCY_SHIFT), gforce_bowl_, shift);
            set_attribute(ctx.core, plugin(rolling.main, MAIN_FREQUENCY_SHIFT), 0, shift);
            float carve_shift = layout(ctx, slot, CARVE_FREQUENCY_SHIFT);
            if (!push_frequency_.complete) carve_shift = push_frequency_.cur_value + carve_shift;
            if (!(gforce_bowl_ <= 0.f))
                carve_shift = std::fmaf(gforce_bowl_, attr(ctx, front_left_, GFORCE_CARVE_FREQUENCY_SHIFT), carve_shift);
            set_attribute(ctx.core, plugin(carve.main, MAIN_FREQUENCY_SHIFT), 0, carve_shift);
            if (const auto elapsed = trace_elapsed()) {
                std::fprintf(stderr, "%9.3f board voices slot %zu shift %.2f carve_shift %.2f bowl %.3f distortion %.3f\n", *elapsed, slot,
                             static_cast<double>(shift), static_cast<double>(carve_shift), static_cast<double>(gforce_bowl_),
                             static_cast<double>(current_distortion_));
            }
            const float pan = static_cast<float>(m.azimuth) * AZIMUTH_SCALE;
            set_attribute(ctx.core, plugin(rolling.stage2, STAGE2_PAN), 0, pan);
            set_attribute(ctx.core, plugin(carve.stage2, STAGE2_PAN), 0, pan);
            const float reverb = static_cast<float>(m.reverb) * VOLUME_SCALE;
            set_attribute(ctx.core, plugin(rolling.stage2, STAGE2_REVERB_SEND), 0, reverb);
            set_attribute(ctx.core, plugin(carve.stage2, STAGE2_REVERB_SEND), 0, reverb);
            if (ctx.local) {
                const float rolling_flange = static_cast<float>(m.rolling_flange) * VOLUME_SCALE;
                const float carve_flange = static_cast<float>(m.carve_flange) * VOLUME_SCALE;
                set_attribute(ctx.core, plugin(rolling.stage2, STAGE2_FLANGE_SEND), 0, rolling_flange);
                set_attribute(ctx.core, plugin(carve.stage2, STAGE2_FLANGE_SEND), 0, carve_flange);
            }
        }
    }

    // `CalcDuckerValues` 0x824CA318: a random level between the pattern's ducker minimum and maximum (in hundredths) and
    // a random time between its times.
    std::pair<float, std::int32_t> ducker_values(RwRandom& rng) const {
        using skateboard::random_below;
        float ducker = volume_ducker_min_;
        if (volume_ducker_min_ != volume_ducker_max_) {
            const std::int32_t range = fctiwz((volume_ducker_max_ - volume_ducker_min_) * 100.f);
            float pick{};
            if (range > 0) {
                pick = static_cast<float>(static_cast<std::int32_t>(random_below(rng, static_cast<std::uint32_t>(range)))) *
                       std::bit_cast<float>(0x3C23D70Au);
            } else {
                const auto divisor = 0u - static_cast<std::uint32_t>(range);
                pick = static_cast<float>(static_cast<std::int32_t>(random_below(rng, divisor))) * std::bit_cast<float>(0xBC23D70Au);
            }
            ducker = pick + volume_ducker_min_;
        }
        std::int32_t timer = volume_ducker_min_time_;
        if (volume_ducker_max_time_ != volume_ducker_min_time_) {
            const auto difference = static_cast<std::uint32_t>(volume_ducker_max_time_) - static_cast<std::uint32_t>(volume_ducker_min_time_);
            const auto range = static_cast<std::int32_t>(difference) < 0 ? 0u - difference : difference;
            timer = static_cast<std::int32_t>(static_cast<std::uint32_t>(volume_ducker_min_time_) + random_below(rng, range));
        }
        return {ducker, timer};
    }

    // `CheckForPatternScaling` 0x824CA448 (local skater): a new surface pattern (wheel 0's) loads its ducker and starts
    // ducking when it has one.
    void check_for_pattern_scaling(float t, const SkateBoardPhysics& p, SkateBoardContext& ctx) {
        using namespace skateboard;
        if (!ctx.local) return;
        const std::int32_t pattern = p.surface_pattern;
        if (pattern == current_surface_pattern_) {
            if (!pattern_scale_.complete) pattern_scale_.update(t);
            return;
        }
        pattern_scale_.clear_stages();
        current_surface_pattern_ = pattern;
        ducking_for_surface_pattern_ = false;
        if (pattern == 0) return;
        const Collection cracks{AUD_CRACKS, surface_pattern_key(pattern)};
        volume_ducker_min_ = ctx.vault.f32(cracks, DUCKER_MIN);
        volume_ducker_max_ = ctx.vault.f32(cracks, DUCKER_MAX);
        volume_ducker_min_time_ = ctx.vault.i32(cracks, DUCKER_TIME_MIN);
        volume_ducker_max_time_ = ctx.vault.i32(cracks, DUCKER_TIME_MAX);
        if (volume_ducker_min_ != 1.f || volume_ducker_max_ != 1.f) {
            ducking_for_surface_pattern_ = true;
            const auto [ducker, timer] = ducker_values(ctx.rng);
            pattern_scale_.clear_stages();
            pattern_scale_.add_stage(1.f, ducker, timer, CURVE_LINEAR);
            ducking_target_ = ducker;
        }
    }

    // UpdatePatternScaling (inlined at the end of ProcessUpdate, 0x824C725C): a finished duck turns around (down to a new
    // level, or back up to 1).
    void update_pattern_scaling(RwRandom& rng) {
        if (!(ducking_for_surface_pattern_ && pattern_scale_.complete)) return;
        const auto [ducker, timer] = ducker_values(rng);
        pattern_scale_.clear_stages();
        if (ducking_target_ >= 1.f) {
            pattern_scale_.add_stage(1.f, ducker, timer, CURVE_LINEAR);
            ducking_target_ = ducker;
        } else {
            pattern_scale_.add_stage(ducking_target_, 1.f, timer, CURVE_LINEAR);
            ducking_target_ = 1.f;
        }
    }

    // `UpdateDistortion` 0x824CAEC0 (local skater): the distortion send rises with the speed in km/h between its speeds;
    // the dry rolling ducks between the duck speeds.
    void update_distortion(const SkateBoardPhysics& p, const SkateBoardContext& ctx) {
        if (!ctx.local) return;
        const float min_speed = distortion_[0], max_speed = distortion_[1], max_volume = distortion_[3];
        const float duck_min_speed = distortion_[4], duck_max_speed = distortion_[5], max_duck = distortion_[6];
        const float speed = p.player_speed * 3.6f;
        float distortion = 0.f;
        if (!(speed < max_speed)) distortion = max_volume;
        else if (!(speed < min_speed)) distortion = ((speed - min_speed) / (max_speed - min_speed)) * max_volume;
        if (!(speed < duck_max_speed)) {
            current_distortion_duck_multiplier_ = max_duck;
        } else if (!(speed < duck_min_speed)) {
            const float x = (speed - duck_min_speed) / (duck_max_speed - duck_min_speed);
            current_distortion_duck_multiplier_ = fnmsub(x, 1.f - max_duck, 1.f);
        }
        if (distortion != current_distortion_) {
            current_distortion_ = distortion;
            for (const auto& slot : voices_)
                for (const auto& voices : slot)
                    set_attribute(ctx.core, plugin(voices.main, skateboard::MAIN_DISTORTION_SEND), 0, current_distortion_);
        }
    }

    // `UpdateModulation` 0x824CB078: each finished modulation moves to a random depth (the opposite sign of the last) over
    // a random time.
    void update_modulation(float t, RwRandom& rng) {
        using skateboard::random_below;
        for (auto& m : modulation_) {
            if (!m.scale.complete) {
                m.scale.update(t);
                continue;
            }
            const auto range = static_cast<std::uint32_t>(m.max_time) - static_cast<std::uint32_t>(m.min_time);
            const auto time = static_cast<std::int32_t>(random_below(rng, range) + static_cast<std::uint32_t>(m.min_time));
            const std::int32_t depth_range = fctiwz((m.max_duck - m.min_duck) * 100.f);
            const auto pick = static_cast<float>(static_cast<std::int32_t>(random_below(rng, static_cast<std::uint32_t>(depth_range))));
            float target = std::fmaf(pick, std::bit_cast<float>(0x3C23D70Au), m.min_duck);
            if (!(m.cur_target < 0.f)) target *= -1.f;
            m.scale.clear_stages();
            m.scale.add_stage(m.cur_target, target, time, CURVE_LINEAR);
            m.cur_target = target;
        }
    }

    // `UpdateVolumeModulation` 0x824CB180 (local skater): the modulations scaled by speed, ducked by the distortion, onto
    // the grain voices' gains (the distortion voice gets the unducked value). The last-value check is shared by both
    // slots, so only slot 0's voices ever change (as natively).
    void update_volume_modulation(float t, const SkateBoardPhysics& p, SkateBoardContext& ctx) {
        if (!ctx.local) {
            for (auto& m : modulation_) m.cur_value = 1.f;
            current_distortion_duck_multiplier_ = 1.f;
            return;
        }
        update_modulation(t, ctx.rng);
        const float speed = p.player_speed * 3.6f;
        float amount = 0.f;
        if (!(speed < modulation_max_speed_)) amount = 1.f;
        else if (!(speed < modulation_min_speed_)) amount = (speed - modulation_min_speed_) / (modulation_max_speed_ - modulation_min_speed_);
        for (auto& m : modulation_) m.cur_value = std::fmaf(m.scale.cur_value, amount, 1.f);
        for (auto& m : modulation_) {
            m.cur_unducked = m.cur_value;
            m.cur_value *= current_distortion_duck_multiplier_;
        }
        for (std::size_t slot = 0; slot < 2; ++slot) {
            for (std::size_t kind = 0; kind < 2; ++kind) {
                auto& m = modulation_[kind];
                if (m.cur_unducked == m.cur_last_value) continue;
                m.cur_last_value = m.cur_unducked;
                const Voices& voices = voices_[slot][kind];
                if (voices.main) {
                    set_attribute(ctx.core, plugin(voices.main, skateboard::MAIN_GAIN), 0, m.cur_value);
                    set_attribute(ctx.core, plugin(voices.distortion, skateboard::DISTORTION_GAIN), 0, m.cur_unducked);
                }
            }
        }
    }

    // `CalcAzimRate` 0x824CBAC0: how fast the azimuth moves, limited and slewed, into input 5.
    void calc_azim_rate(float t, SkateBoardMixerInputs& inputs, const SkateBoardContext& ctx) {
        using namespace skateboard;
        const auto difference = static_cast<std::uint32_t>(cur_azim_) - static_cast<std::uint32_t>(last_azim_);
        const auto change = static_cast<std::int32_t>(static_cast<std::int32_t>(difference) < 0 ? 0u - difference : difference);
        float rate = static_cast<float>(change) / t;
        const float max_rate = ctx.vault.f32(AZIM_RATE, AZIM_RATE_MAX);
        if (!(rate <= max_rate)) rate = max_rate;
        const float slew = ctx.vault.f32(AZIM_RATE, AZIM_RATE_SLEW) * t;
        const float last = last_azim_rate_;
        if (!(rate <= last)) {
            if (!(rate - last <= slew)) rate = last + slew;
        } else if (rate < last && !(last - rate <= slew)) {
            rate = last - slew;
        }
        last_azim_rate_ = rate;
        inputs.set(5, std::clamp(fctiwz((rate / max_rate) * 32767.f), 0, 0x7FFF));
    }
};

} // namespace skate3::viewer::audio::rwac
