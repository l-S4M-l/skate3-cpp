#pragma once

#include "collision_material_table.hpp"
#include "skate3/assets/game_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::audio {

struct CollisionMaterial {
    std::int32_t kind{-1};
    // [tier 2, tier 0 × collision class 0/1/2, tier 1 × class 0/1/2].
    std::array<std::int32_t, 7> ids{};
    std::int32_t gain{}, pitch{4096}, pitch_alt{}, category{};
    bool pitch_flag{}, landing{};
    // Record offsets 0..36, 44..56; offset 40 is `scale`.
    std::array<std::int32_t, 14> windows{};
    float scale{};
    std::array<float, 4> bands{};

    std::int32_t window(std::size_t offset) const {
        const auto index = offset < 40 ? offset / 4 : offset / 4 - 1;
        return index < windows.size() ? windows[index] : 0;
    }
};

struct CollisionImpactBand {
    std::int32_t tier{3};
    float low{}, high{};
};

struct GrindSurfaceTuning {
    std::array<float, 4> v{1.f, 1.f, 1.f, 1.f}, f{1.f, 1.f, 1.f, 1.f};
    std::array<std::array<std::array<std::int32_t, 4>, 2>, 2> contact_ids{}; // on/off, then Skate_Collisions/Metal
    std::array<float, 4> on_gain{1.f, 1.f, 1.f, 1.f}, off_gain{1.f, 1.f, 1.f, 1.f};
    std::array<float, 2> on_level{0.1f, 1.f}, off_level{0.1f, 1.f};
    std::array<float, 2> on_pitch{0.8f, 1.f}, off_pitch{0.8f, 1.f};
    bool metal{};
    GrindSurfaceTuning() {
        for (auto& event : contact_ids) for (auto& bank : event) bank.fill(-1);
    }
};

struct CollisionAudioTuning {
    std::vector<CollisionMaterial> materials;
    std::vector<std::int32_t> surface_class;
    std::vector<std::int32_t> surface_footstep;
    std::vector<std::int32_t> surface_grind; // AudioSurfaceMap word 4 (aud_rails sfx_map +16)
    std::vector<std::array<std::int32_t, 5>> surface_eq;
    std::array<GrindSurfaceTuning, 14> grind_surfaces{};
    std::int32_t grind_contact_eq{};
    float grind_speed_divisor{45.f}, grind_split{0.25f}, grind_high{1.f};
    std::unordered_map<std::uint64_t, std::int32_t> audio_tricks;
    std::unordered_map<std::uint64_t, std::int32_t> audio_tricks_2;
    std::int32_t landing_board{95};
    float landing_air{}, landing_split{}, landing_high{}, landing_scale_a{1.f}, landing_scale_b{1.f};
    float wheel_bucket_high{0.5f}, wheel_bucket_low{0.31f};
    // RECOVERED (TU3 SFXObj_Contacts, IsDark = Processed2484 0x00200000 -> PhysOut_State+80
    // -> audio record +152 0x20 -> PlayerPhysics +769 -> Contacts +484 latch):
    // PlayFootCatch 824B9268 / sub_824C0B90 soft tap sets, PlayFootScrapeSound 824B97A8
    // soft scrape ids, LandGround 824BAC18 dark-landing ids and air threshold.
    std::array<std::array<std::int32_t, 3>, 3> tap_ids_soft{{{{1159, 1160, 1161}}, {{1162, 1163, 1164}}, {{1165, 1166, 1167}}}};
    std::array<std::int32_t, 2> scuff_ids_soft{{97, 96}};
    std::int32_t dark_land_id{-1}, dark_land_long_id{-1}, dark_land_occluded_id{-1}, dark_land_occluded_long_id{-1};
    float dark_land_air{};
    // RECOVERED (TU3 SFXObj_OffBoard::CheckForJumps 824E9678, db.big aud_clothing `default`): the jump cloth's sk8_foley
    // cues going up / coming down: [0] the jump off the board on foot (200AB82413E0FF3D / A3A1BB4E3ACD6927), [1..3] the
    // short / normal / high hippy jump (FCBAFB90598F3B83 / F0F46BA2D527E511, 65E8997F265A4191 / 9913D205D51E5F24,
    // 76DE6529A45AC896 / 8AA9F40C9CEABCA6), which a foot plant's end plays too.
    std::array<std::int32_t, 4> jump_up_ids{{65, 67, 69, 71}}, jump_down_ids{{66, 68, 70, 72}};
    // RECOVERED (PhysOutConditioner_Audio::UpdateHippyJumpStrength 82772D30): the hippy jump strength (PhysOut_Audio
    // +0x30 -> PlayerPhysics +0x130) is the animation's jump strength (Processed 2624, copied to PhysOut_Ground +0x12C by
    // Update5_ProcessOutput 82DB74E4) against aud_clothing 468752B0BEE65CDB's two values: above [1] high (2), above [0]
    // normal (1), else short (0).
    std::array<float, 2> hippy_strength{{0.45f, 0.75f}};
    std::int32_t jump_cloth_fields{}; // how many of those 10 values db.big gave (the start-up log line shows it)
    std::int32_t hippy_level(float jump_strength) const {
        return !(jump_strength <= hippy_strength[1]) ? 2 : jump_strength > hippy_strength[0] ? 1 : 0;
    }

    std::int32_t audio_trick_id(std::string_view scorable_name) const {
        if (scorable_name.empty()) return -1;
        std::string lowercase(scorable_name);
        for (auto& ch : lowercase)
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        const auto found = audio_tricks.find(skate3::assets::attrib_hash64(lowercase));
        return found == audio_tricks.end() ? -1 : found->second;
    }
    std::int32_t audio_trick_id_2(std::string_view scorable_name) const {
        if (scorable_name.empty()) return -1;
        std::string lowercase(scorable_name);
        for (auto& ch : lowercase)
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        const auto found = audio_tricks_2.find(skate3::assets::attrib_hash64(lowercase));
        return found == audio_tricks_2.end() ? -1 : found->second;
    }

    // RECOVERED SurfaceMapping::GetGrindMaterial 82494E18 with the Rail caller 824C39E0:
    // PhysOut grind material (Grinds +216 -> PlayerPhysics +692), 143 (none) -> Rail1 (4),
    // materials above 93 read row 94. Returns 0..13, or -1 for Untagged (14: no loop).
    std::int32_t grind_material(std::uint32_t audio_material) const {
        if (audio_material == 143u) return 4;
        const auto row = std::min<std::uint32_t>(audio_material, 94u);
        if (row >= surface_grind.size()) return -1;
        const auto g = surface_grind[row];
        return g >= 0 && g < 14 ? g : -1;
    }

    const CollisionMaterial* material(std::int32_t id) const {
        return id >= 0 && static_cast<std::size_t>(id) < materials.size() ? &materials[id] : nullptr;
    }
    std::int32_t collision_class(std::int32_t id) const {
        static constexpr std::array<std::int32_t, 19> class_95{
            1, 2, 1, 0, 1, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, -1, -1, -1, 1};
        if (id >= 95 && id <= 113 && class_95[static_cast<std::size_t>(id - 95)] >= 0)
            return class_95[static_cast<std::size_t>(id - 95)];
        const auto entry = id >= 0 && id < 94 ? static_cast<std::size_t>(id) : std::size_t{94};
        return entry < surface_class.size() ? surface_class[entry] : 0;
    }
    CollisionImpactBand impact_band(std::int32_t id, float impact) const {
        const auto* m = material(id);
        if (!m) return {};
        const auto [b0, b4, b8, b12] = m->bands;
        if (impact < b12) return {};
        if (impact > b0) return {2, b0, b4};
        if (impact > b8) return {1, b8, b0};
        return {0, b12, b8};
    }
    std::int32_t contact_level(std::int32_t id, std::int32_t other, std::int32_t tier,
                               float low, float high, float value) const {
        if (id < 0 || tier == 3) return 0;
        const auto* m = material(id);
        if (!m) return 0;
        value = value < high ? value : high;
        const auto cls = (id >= 97 || other == 143) ? 0 : collision_class(other);
        std::size_t lo{}, hi{};
        if (tier == 0) {
            if (cls == 0) { lo = 8; hi = 12; }
            else if (cls == 1) { lo = 24; hi = 28; }
            else { lo = 52; hi = 56; }
        } else if (tier == 1) {
            if (cls == 0) { lo = 0; hi = 4; }
            else if (cls == 1) { lo = 16; hi = 20; }
            else { lo = 44; hi = 48; }
        } else if (tier == 2) { lo = 32; hi = 36; }
        else return 0;
        const auto a = m->window(lo), b = m->window(hi);
        if (high > low) return static_cast<std::int32_t>(std::fma(static_cast<float>(b - a) / (high - low), value - low, static_cast<float>(a)));
        return b;
    }
    std::optional<std::array<std::int32_t, 4>> sample(std::int32_t id, std::int32_t other,
                                                       std::int32_t tier, bool local) const {
        const auto* m = material(id);
        if (!m || id >= 143 || m->kind < 0 || tier == 3) return std::nullopt;
        const auto cls = other == 143 ? 0 : collision_class(other);
        std::size_t index{};
        if (tier == 2) index = 0;
        else if (tier == 0) index = 1 + static_cast<std::size_t>(std::clamp(cls, 0, 2));
        else index = 4 + static_cast<std::size_t>(std::clamp(cls, 0, 2));
        const auto sound = m->ids[index];
        if (sound == -1) return std::nullopt;
        return std::array<std::int32_t, 4>{m->kind, sound, std::clamp(m->gain, 0, 32767), local && m->pitch_flag ? m->pitch_alt : m->pitch};
    }
};

namespace collision_asset_detail {
inline constexpr std::uint64_t kMaterialClass = 0xD40CB4C0FFE45676ull;
inline constexpr std::uint64_t kWindowClass = 0x13E20D398E385A56ull;
inline constexpr std::uint64_t kBandClass = 0x7DAFF70B3A91CD5Dull;
inline constexpr std::uint64_t kAudioSurfaceMapClass = 0xC1831BDB6CB1B1EAull;
inline constexpr std::uint64_t kAudioSurfaceMap = 0xC489459A0C07D154ull;
inline constexpr std::uint64_t kAudioSurfaceMapField = 0x4CA607558B1CF440ull;
inline constexpr std::uint64_t kWheelClass = 0xC26949FCB638A2CAull;
inline constexpr std::uint64_t kAudioTrickClass = 0x6918469984A8C596ull;
inline constexpr std::uint64_t kGrindClass = 0x049861E8F9A8D16Bull;
inline constexpr std::array<std::uint64_t, 14> kGrindSurfaces{
    0x72766EB54205429Aull,0x849358CD45882044ull,0x8DB0436F6B3405D5ull,0xA36240FD856EEBA2ull,
    0x8212F939B27CB441ull,0x8710D7DAA28B90E7ull,0x80AD71A0341B4AEBull,0x29FC132BB19BE7C9ull,
    0xFD4F9F04AE61311Bull,0x7CBD549861AE837Eull,0xBDDCF1000271E0F7ull,0x0C4C7B1701C3EA1Bull,
    0x3696D249613957DDull,0xEDB51E711C25AA58ull};
inline constexpr std::array<std::uint64_t, 4> kGrindV{
    0x0ECECDAC28B2B979ull,0x58070BF511809903ull,0x72BA0780A8FA25D6ull,0x721A50C80028AD69ull};
inline constexpr std::array<std::uint64_t, 4> kGrindF{
    0x69969AF1BE6BB367ull,0x0555484D6D4A3128ull,0xC21983A2160ED3ACull,0x69A5FC53091ED1F8ull};
inline constexpr std::uint64_t kGrindMetal = 0x02BAC36BCC8A30DEull;
inline constexpr std::array<std::array<std::array<std::uint64_t, 4>, 2>, 2> kGrindContactIds{{
    {{{0x013C2E46521A9080ull,0x71F2DBB8CA385137ull,0xF9FED84DD3E93919ull,0x2162F0EFBDDE72C6ull},
      {0xF344EC2BC1BD4B6Eull,0x4A76108CDB52FDD3ull,0x8375C9A4AD144F7Dull,0x991C563B70C40DEDull}}},
    {{{0xFDDA1C015F450486ull,0x9086C01E46C97B05ull,0xB2DB39923B3A2C3Full,0xFFD9CE934742D506ull},
      {0xA7639B2F6ABFF8E8ull,0xF314474F29EB8D64ull,0x60470BE7D8CA45C4ull,0x92258B0B80C10301ull}}}
}};
inline constexpr std::array<std::array<std::uint64_t, 4>, 2> kGrindContactGain{{
    {{0x3D63FBC14F6A6CEAull,0x0BD0F347C3AC6D00ull,0x18A94AE8DEED0D27ull,0xAA81C2EC8304ADF0ull}},
    {{0x958D61F2EC118BFFull,0x94E3254CD727BEA6ull,0x751C968D0992C231ull,0x624BCB9A663D35DBull}}}};
inline constexpr std::array<std::array<std::uint64_t, 2>, 2> kGrindContactLevel{{
    {{0x60418B2EF89EFE2Dull,0xFF11B09A395C5F7Bull}},{{0xD0BD38748095DCE3ull,0xE02ABA94997FABE7ull}}}};
inline constexpr std::array<std::array<std::uint64_t, 2>, 2> kGrindContactPitch{{
    {{0xAA380B47376A7415ull,0xE5E8E505DDEE595Bull}},{{0x9F866C1CA0A23F3Cull,0x196D60DE7611D2D3ull}}}};
inline constexpr std::uint64_t kGrindContactEqClass = 0x42AFE160E647167Cull;
inline constexpr std::uint64_t kGrindContactEqField = 0xD1A87641CCB98787ull;
inline constexpr std::uint64_t kAudioTrickId = 0x8C3025DB4D1761AFull;
inline constexpr std::uint64_t kAudioTrickId2 = 0xA2C5C22C5BE725F8ull;
inline const std::uint64_t kDefault = skate3::assets::attrib_hash64("default");
inline constexpr std::uint64_t kIds[3][7] = {
    {0x9203DF6FD029B377ull,0xBFABF634D2B1E45Aull,0x9ABFC64574AB2F9Full,0xBCD5E888294F7B15ull,0xEF9BD81F9CFF725Full,0xA3ADCA7B19287B5Dull,0xC676C87F862C0490ull},
    {0xF54277A83E0170FDull,0x66A95889604DED36ull,0x595537EBA0196BE7ull,0x79DD0E6659793D0Eull,0xB722B88FE44B046Eull,0x1411108A7E9CC74Aull,0x50796F92F3DE449Bull},
    {0x3EA2579C2F3BB23Bull,0x137C683BFB506ECAull,0x2A2830137430BB02ull,0x79BDE00B04DF51B9ull,0x5432B35224E4B1C1ull,0x3FCBE0407F833721ull,0x53311C6761F135A1ull}};
inline constexpr std::uint64_t kWindowFields[14] = {
    0x036F313CEBC664FDull,0x8001982DA2E91D6Aull,0xE24D9CB4000A53ACull,0x1A83AD0330976744ull,
    0x24B725E05CEB027Eull,0xCBBB19E302CE1A17ull,0x75DC915E876A9DC9ull,0x711F1F54903E76C9ull,
    0xC8DED1BC20B9D6A5ull,0xB8870D2001033E0Full,0x41F2E2456A97752Aull,0x2638FF12C8FBBCCBull,
    0x166BAB2FD5B60560ull,0x0D6EF57A39AF0C93ull};
inline constexpr std::uint64_t kWindowScale = 0x1A5F7E8CCABBB0A2ull;
inline constexpr std::uint64_t kBandFields[4] = {
    0xC8DED1BC20B9D6A5ull,0xB8870D2001033E0Full,0x7D8DEDD338D45482ull,0xD660AC459139BDF4ull};
inline constexpr std::uint64_t kGain = 0x875BA75341DC8391ull;
inline constexpr std::uint64_t kPitchFlag = 0x57E3031C18C769A1ull;
inline constexpr std::uint64_t kPitch = 0xC090F2C1F048F17Bull;
inline constexpr std::uint64_t kPitchAlt = 0x3A3DD47E8DAFE796ull;
inline constexpr std::uint64_t kCategory = 0xD5EF686287A57AFEull;
inline constexpr std::uint64_t kLanding = 0x1EBF9D2EB0DD56BAull;
inline constexpr std::uint64_t kLandingAir = 0x6D68BC2D1A23C29Aull;
inline constexpr std::uint64_t kLandingBoard = 0x85FDC8BF696BCA5Cull;
inline constexpr std::uint64_t kLandingSplit = 0x3462CBB16DCA696Eull;
inline constexpr std::uint64_t kLandingHigh = 0x590495E420B399E5ull;
inline constexpr std::uint64_t kLandingScaleA = 0x31DEEF8FA219950Full;
inline constexpr std::uint64_t kLandingScaleB = 0x0EC6EEF5366FEA85ull;
inline constexpr std::uint64_t kWheelBucketHigh = 0x6D3D91A9BA7ADCDCull;
inline constexpr std::uint64_t kWheelBucketLow = 0x2A70BB8A382574E4ull;

inline const skate3::assets::AttribValue* value(const skate3::assets::AttribDatabase& db,
                                                 const skate3::assets::AttribCollection* collection,
                                                 std::uint64_t field) {
    if (!collection) return nullptr;
    const auto resolved = db.resolve_field(*collection, field);
    return resolved && resolved->value ? resolved->value : nullptr;
}
inline std::int32_t word(const skate3::assets::AttribDatabase& db,
                         const skate3::assets::AttribCollection* collection,
                         std::uint64_t field, std::int32_t fallback = 0) {
    const auto* v = value(db, collection, field);
    if (!v) return fallback;
    auto bytes = v->raw;
    if (v->array) {
        if (v->array->items.empty()) return fallback;
        bytes = v->array->items.front();
    }
    if (bytes.empty() || bytes.size() > 4) return fallback;
    // Layout-backed bool/byte/short fields retain their declared width in the
    // AttribValue span. Decode them big-endian rather than silently treating
    // them as absent (the inline VLT entry form is always four bytes).
    std::uint32_t u = 0;
    for (const auto byte : bytes) u = (u << 8) | byte;
    return static_cast<std::int32_t>(u);
}
inline std::vector<std::int32_t> words(const skate3::assets::AttribDatabase& db,
                                       const skate3::assets::AttribCollection* collection,
                                       std::uint64_t field) {
    std::vector<std::int32_t> out;
    const auto* v = value(db, collection, field);
    if (!v) return out;
    const auto decode = [&](const auto& bytes) {
        if (bytes.empty() || bytes.size() > 4) return;
        std::uint32_t u = 0;
        for (const auto byte : bytes) u = (u << 8) | byte;
        out.push_back(static_cast<std::int32_t>(u));
    };
    if (v->array) for (const auto& item : v->array->items) decode(item);
    else decode(v->raw);
    return out;
}
inline float real(const skate3::assets::AttribDatabase& db,
                  const skate3::assets::AttribCollection* collection,
                  std::uint64_t field, float fallback = 0.f) {
    const auto* v = value(db, collection, field);
    if (!v) return fallback;
    auto bytes = v->raw;
    if (v->array) {
        if (v->array->items.empty()) return fallback;
        bytes = v->array->items.front();
    }
    if (bytes.size() < 4) return fallback;
    const auto u = (std::uint32_t(bytes[0]) << 24) | (std::uint32_t(bytes[1]) << 16) |
                   (std::uint32_t(bytes[2]) << 8) | std::uint32_t(bytes[3]);
    const auto type = db.name(v->type);
    return type.find("Float") != std::string::npos ? std::bit_cast<float>(u) : static_cast<float>(static_cast<std::int32_t>(u));
}
inline const skate3::assets::AttribCollection* ref_collection(const skate3::assets::AttribDatabase& db,
                                                               const skate3::assets::AttribValue* field) {
    // Several material rows use the same optional field slot for a scalar
    // value. Only attempt RefSpec decoding when the stored payload has the
    // full non-array RefSpec shape.
    if (!field || field->array || field->raw.size() < 24) return nullptr;
    const auto ref = field->refspec();
    if (!ref.key || !ref.class_key) return nullptr;
    return db.find_collection(ref.class_key, ref.key);
}
} // namespace collision_asset_detail

inline CollisionAudioTuning load_collision_audio_tuning(const std::filesystem::path& db_big) {
    using namespace collision_asset_detail;
    const auto db_shared = skate3::assets::shared_attrib_database(db_big); const auto& db = *db_shared;
    CollisionAudioTuning out;
    for (const auto& collection : db.collections()) {
        if (collection.class_key != kAudioTrickClass) continue;
        const auto id = word(db, &collection, kAudioTrickId, -1);
        if (id >= 0) out.audio_tricks.emplace(collection.key, id);
        const auto id_2 = word(db, &collection, kAudioTrickId2, -1);
        if (id_2 >= 0) out.audio_tricks_2.emplace(collection.key, id_2);
    }
    out.materials.resize(collision_detail::kMaterialKeys.size());
    for (std::size_t i = 0; i < out.materials.size(); ++i) {
        auto& m = out.materials[i];
        m.kind = collision_detail::kMaterialKinds[i];
        const auto* collection = db.find_collection(kMaterialClass, collision_detail::kMaterialKeys[i]);
        if (m.kind >= 0 && m.kind < 3) {
            for (std::size_t n = 0; n < m.ids.size(); ++n)
                m.ids[n] = word(db, collection, kIds[m.kind][n]);
        }
        m.gain = word(db, collection, kGain);
        m.pitch = word(db, collection, kPitch, 4096);
        m.pitch_flag = word(db, collection, kPitchFlag) != 0;
        m.pitch_alt = word(db, collection, kPitchAlt);
        m.category = word(db, collection, kCategory);
        m.landing = word(db, collection, kLanding) != 0;

        const auto* windows = ref_collection(db, value(db, collection, 0x82B1451A90152514ull));
        if (windows) {
            for (std::size_t n = 0; n < m.windows.size(); ++n) m.windows[n] = word(db, windows, kWindowFields[n]);
            m.scale = real(db, windows, kWindowScale);
        }
        const auto* bands = ref_collection(db, value(db, collection, 0xE228508FE0F53970ull));
        if (bands) for (std::size_t n = 0; n < m.bands.size(); ++n) m.bands[n] = real(db, bands, kBandFields[n]);
    }

    const auto* grind_default = db.find_collection(kGrindClass, kDefault);
    out.grind_split = real(db, grind_default, 0x086B66C3D4FFEE8Full, out.grind_split);
    out.grind_high = real(db, grind_default, 0xB2ACAFDBCD963C93ull, out.grind_high);
    out.grind_speed_divisor = real(db, grind_default, 0x4890392C91829954ull, out.grind_speed_divisor);
    for (std::size_t surface_id = 0; surface_id < out.grind_surfaces.size(); ++surface_id) {
        auto& grind = out.grind_surfaces[surface_id];
        const auto* surface = db.find_collection(kGrindClass, kGrindSurfaces[surface_id]);
        grind.metal = word(db, surface, kGrindMetal) != 0;
        for (std::size_t layer = 0; layer < 4; ++layer) {
            grind.v[layer] = real(db, surface, kGrindV[layer], 1.f);
            grind.f[layer] = real(db, surface, kGrindF[layer], 1.f);
            grind.on_gain[layer] = real(db, surface, kGrindContactGain[0][layer], 1.f);
            grind.off_gain[layer] = real(db, surface, kGrindContactGain[1][layer], 1.f);
            for (std::size_t event = 0; event < 2; ++event)
                for (std::size_t bank = 0; bank < 2; ++bank)
                    grind.contact_ids[event][bank][layer] = word(db, surface, kGrindContactIds[event][bank][layer], -1);
        }
        for (std::size_t end = 0; end < 2; ++end) {
            grind.on_level[end] = real(db, surface, kGrindContactLevel[0][end], grind.on_level[end]);
            grind.off_level[end] = real(db, surface, kGrindContactLevel[1][end], grind.off_level[end]);
            grind.on_pitch[end] = real(db, surface, kGrindContactPitch[0][end], grind.on_pitch[end]);
            grind.off_pitch[end] = real(db, surface, kGrindContactPitch[1][end], grind.off_pitch[end]);
        }
    }
    const auto* grind_eq = db.find_collection(kGrindContactEqClass, kDefault);
    out.grind_contact_eq = word(db, grind_eq, kGrindContactEqField, 0);

    const auto* map = db.find_collection(kAudioSurfaceMapClass, kAudioSurfaceMap);
    const auto* rows_field = value(db, map, kAudioSurfaceMapField);
    if (!rows_field || !rows_field->array || rows_field->array->items.size() != 95)
        throw std::runtime_error("db.big: missing collision AudioSurfaceMap rows");
    out.surface_class.reserve(95);
    out.surface_footstep.reserve(95);
    out.surface_eq.reserve(95);
    for (const auto row : rows_field->array->items) {
        if (row.size() != 72) throw std::runtime_error("db.big: malformed collision AudioSurfaceMap row");
        const auto read = [&](std::size_t word_index) {
            const auto at = word_index * 4;
            const auto u = (std::uint32_t(row[at]) << 24) | (std::uint32_t(row[at + 1]) << 16) |
                           (std::uint32_t(row[at + 2]) << 8) | std::uint32_t(row[at + 3]);
            return static_cast<std::int32_t>(u);
        };
        out.surface_footstep.push_back(read(6));
        out.surface_grind.push_back(read(4));
        out.surface_class.push_back(read(7));
        std::array<std::int32_t, 5> eq{};
        for (std::size_t n = 0; n < eq.size(); ++n) eq[n] = read(12 + n);
        out.surface_eq.push_back(eq);
    }

    const auto* wheel = db.find_collection(kWheelClass, kDefault);
    out.landing_air = real(db, wheel, kLandingAir);
    out.landing_board = word(db, wheel, kLandingBoard, 95);
    out.landing_split = real(db, wheel, kLandingSplit);
    out.landing_high = real(db, wheel, kLandingHigh);
    out.landing_scale_a = real(db, wheel, kLandingScaleA, 1.f);
    out.landing_scale_b = real(db, wheel, kLandingScaleB, 1.f);
    out.wheel_bucket_high = real(db, wheel, kWheelBucketHigh, 0.5f);
    out.wheel_bucket_low = real(db, wheel, kWheelBucketLow, 0.31f);
    // aud_contacts default (class C26949FCB638A2CA) and the foot-catch collection.
    out.dark_land_id = word(db, wheel, 0xF262042EAA295711ull, -1);
    out.dark_land_long_id = word(db, wheel, 0x3A2F1C788E21D92Dull, -1);
    out.dark_land_occluded_id = word(db, wheel, 0x1E86469556ACD80Aull, -1);
    out.dark_land_occluded_long_id = word(db, wheel, 0xBF22DD8BC69DDE53ull, -1);
    out.dark_land_air = real(db, wheel, 0x224B06562D9D5E0Eull);
    if (const auto soft = words(db, wheel, 0xF2866EE0540CDF05ull); soft.size() >= 2)
        out.scuff_ids_soft = {soft[0], soft[1]};
    const auto* catches = db.find_collection(0x923CCB46EF5BF5BAull, 0xF1647BFB782BE97Full);
    constexpr std::array<std::uint64_t, 3> soft_tap_fields{0xDB56952676D7122Eull, 0x0ACFCB7E532B7A0Bull, 0x7EA37827E4228614ull};
    for (std::size_t kind = 0; kind < soft_tap_fields.size(); ++kind)
        if (const auto ids = words(db, catches, soft_tap_fields[kind]); ids.size() >= 3)
            out.tap_ids_soft[kind] = {ids[0], ids[1], ids[2]};
    // aud_clothing `default`: the jump cloth's cues and the hippy jump strength thresholds (CheckForJumps 824E9678,
    // UpdateHippyJumpStrength 82772D30). The members' defaults are the retail file's own values.
    if (const auto* clothing = db.find_collection("aud_clothing", "default")) {
        constexpr std::array<std::uint64_t, 4> up{0x200AB82413E0FF3Dull, 0xFCBAFB90598F3B83ull, 0x65E8997F265A4191ull, 0x76DE6529A45AC896ull};
        constexpr std::array<std::uint64_t, 4> down{0xA3A1BB4E3ACD6927ull, 0xF0F46BA2D527E511ull, 0x9913D205D51E5F24ull, 0x8AA9F40C9CEABCA6ull};
        for (std::size_t i = 0; i < up.size(); ++i) {
            out.jump_cloth_fields += (value(db, clothing, up[i]) != nullptr) + (value(db, clothing, down[i]) != nullptr);
            out.jump_up_ids[i] = word(db, clothing, up[i], out.jump_up_ids[i]);
            out.jump_down_ids[i] = word(db, clothing, down[i], out.jump_down_ids[i]);
        }
        if (const auto* v = value(db, clothing, 0x468752B0BEE65CDBull); v && v->array && v->array->items.size() >= 2)
            for (std::size_t i = 0; i < 2; ++i)
                if (const auto bytes = v->array->items[i]; bytes.size() >= 4) {
                    out.hippy_strength[i] = std::bit_cast<float>((std::uint32_t(bytes[0]) << 24) | (std::uint32_t(bytes[1]) << 16) |
                                                                 (std::uint32_t(bytes[2]) << 8) | std::uint32_t(bytes[3]));
                    ++out.jump_cloth_fields;
                }
    }
    if (!(out.landing_air > 0.f) || !(out.landing_high > out.landing_split))
        throw std::runtime_error("db.big: invalid board landing audio tuning");
    return out;
}

} // namespace skate3::viewer::audio
