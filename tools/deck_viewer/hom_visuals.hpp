// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== Hall of Meat ==== what TU3 shows on a bail while the Hall of Meat visuals are on (RECOVERED, research/HOM_BAIL_VISUALS.md):
//  - the screen effect (VisualFX_Animation 0x827F5450's Hall of Meat branch): how far the picture has gone to the Hall of Meat grade,
//    the larger of a curve of the bail's score and one of its seconds, and a red edge flash while a broken bone's 30-tick hold runs;
//  - the bones x-ray (0x82786E70): each bone hurt to a sprain or worse, drawn through everything in its damage's colour.
// The drawing is the viewer's (DebugViewer::set_hom_bail, set_hom_skeleton).

#include "marquee_skater.hpp"
#include "skate3/assets/bail_damage.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/scoring.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace skate3::viewer::hom {

// The parts of the marquee model dem_bones_hom, and the one each damage bone shows (the constructor 0x82785C40, in bone order).
inline constexpr std::array<const char*, 19> kBoneParts{
    "Bones_Skull", "Bones_Neck", "Bones_Hand_Left", "Bones_Forearm_Left", "Bones_Bicep_Left", "Bones_Hand_Right", "Bones_Forearm_Right",
    "Bones_Bicep_Right", "Bones_Rib_Cage", "Bones_Lower_Spine", "Bones_Toes_Left", "Bones_Ankle_Left", "Bones_Calf_Left", "Bones_Thigh_Left",
    "Bones_Toes_Right", "Bones_Ankle_Right", "Bones_Calf_Right", "Bones_Thigh_Right", "Bones_Hips"};
inline constexpr std::array<std::uint8_t, assets::kBailBoneCount> kPartOfBone{0, 1, 2, 3, 4, 4, 5, 6, 7, 7, 8, 8, 9, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 0, 18};
// The `fe` sound of each bone (GlobalFEPlaySound; the high half of the record's key).
inline constexpr std::array<std::uint32_t, assets::kBailBoneCount> kBoneSound{
    0x2393416Bu, 0x2393416Bu, 0x90D6D924u, 0x90F73915u, 0x9EFAC820u, 0xD1C703A9u, 0xDD7D2DDFu, 0xF2BDACA1u, 0x2B4AA22Du,
    0x25093C92u, 0x1A1EF35Cu, 0x1A1EF35Cu, 0x1A1EF35Cu, 0x1A1EF35Cu, 0x966C9864u, 0xA71985FEu, 0xBEBA9534u, 0x414B631Eu,
    0x21F5C706u, 0x12A7DFD1u, 0xDBBFD13Eu, 0xC3692AC5u, 0x47CF327Au, 0x8F003AB1u, 0xD60C8D2Eu};

using BoneColours = std::array<std::optional<std::array<float, 3>>, kBoneParts.size()>; // per part; none = not drawn

class BailVisuals {
public:
    static BailVisuals load(const std::filesystem::path& db_big) {
        const auto db = assets::shared_attrib_database(db_big);
        const auto floats = [&](const char* cls, const char* name, std::uint64_t key, std::size_t at, std::size_t count) {
            const auto* row = db->find_collection(cls, name);
            const auto f = row ? db->resolve_field(*row, key) : std::nullopt;
            if (!f || !f->value || f->value->raw.size() < at + 4 * count) throw std::runtime_error(std::string("Missing ") + cls + "/" + name);
            std::array<float, 4> out{};
            for (std::size_t i = 0; i < count; ++i) {
                const auto* r = f->value->raw.data() + at + 4 * i;
                out[i] = std::bit_cast<float>(std::uint32_t(r[0]) << 24 | std::uint32_t(r[1]) << 16 | std::uint32_t(r[2]) << 8 | std::uint32_t(r[3]));
            }
            return out;
        };
        const auto curve = [&](std::uint64_t key) { // four points (PointGraphEval::Evaluate 0x82481E10 with numPoints 4): the last one repeats
            const auto x = floats("post_fx", "functions_hall_of_meat", key, 0x10, 4), y = floats("post_fx", "functions_hall_of_meat", key, 0x20, 4);
            scoring::PointGraph g;
            for (std::size_t i = 0; i < 8; ++i) g.x[i] = x[std::min<std::size_t>(i, 3)], g.y[i] = y[std::min<std::size_t>(i, 3)];
            return g;
        };
        BailVisuals v;
        v.by_score_ = curve(0x259ACD98CA3CFA0Cull);
        v.by_seconds_ = curve(0x137FD3AE19DDA9A5ull);
        v.flash_step_ = floats("post_fx", "hom_slomo_effect", 0x517EA8D1AB2CC890ull, 0, 1)[0];
        const auto hurt = floats("rendering", "hall_of_meat_skeleton", 0xF1C8F879829F12A0ull, 0, 3);
        const auto broken = floats("rendering", "hall_of_meat_skeleton", 0x9C9AB482CDC3CF48ull, 0, 3);
        v.hurt_ = {hurt[0], hurt[1], hurt[2]};
        v.broken_ = {broken[0], broken[1], broken[2]};
        return v;
    }

    // Once per game tick. `on`: the visuals are enabled and a bail is in progress. Score = the bones' and the bonus.
    void tick(bool on, float score, float seconds, bool bone_hold, const std::array<assets::BailDamageLevel, assets::kBailBoneCount>& levels) {
        sound_.reset();
        const bool any = std::exchange(on_, on) && any_bone_;
        bones_ = {};
        any_bone_ = false;
        // the flash steps once per console frame (30 a second): half a step per tick
        flash_ = on && bone_hold ? 1.f : std::max(0.f, flash_ - 0.5f * flash_step_);
        if (!on) { effect_ = flash_ = 0.f; return; }
        effect_ = std::max(by_score_.evaluate(score), by_seconds_.evaluate(seconds));
        for (std::size_t i = 0; i < levels.size(); ++i) { // in bone order: of two bones on one part the later one's colour stays
            if (levels[i] < assets::BailDamageLevel::sprain) continue;
            bones_[kPartOfBone[i]] = levels[i] >= assets::BailDamageLevel::break_part ? broken_ : hurt_;
            any_bone_ = true;
            if (!any) sound_ = kBoneSound[i]; // once a bail, when the first bone shows
        }
    }
    bool on() const { return on_; }
    float effect() const { return effect_; }
    float flash() const { return flash_; }
    const BoneColours& bones() const { return bones_; }
    std::optional<std::uint32_t> sound() const { return sound_; } // this tick's

private:
    scoring::PointGraph by_score_{}, by_seconds_{};
    float flash_step_ = 0.f, effect_ = 0.f, flash_ = 0.f;
    std::array<float, 3> hurt_{}, broken_{};
    bool on_ = false, any_bone_ = false;
    BoneColours bones_{};
    std::optional<std::uint32_t> sound_;
};

// dem_bones_hom from the game's marquee.big: the bones as one skinned model (material n + 1 = kBoneParts[n]) and their diffuse.
struct Skeleton {
    std::shared_ptr<const assets::SkaterModel> model;
    assets::SkateTexture diffuse;
};
inline Skeleton load_skeleton(const std::filesystem::path& marquee_big) {
    const assets::BigArchive marquee(marquee_big);
    const auto read = [&](const std::string& path) {
        const auto* entry = marquee.find(path);
        if (!entry) throw std::runtime_error("marquee.big has no " + path);
        return marquee.read(*entry);
    };
    const auto xml = read("data/content/recipe/marquee/dem_bones_hom.xml");
    const auto db = assets::parse_cas_db(std::string_view(reinterpret_cast<const char*>(xml.data()), xml.size()));
    std::vector<assets::CasPartGeometry> parts;
    for (const std::string name : kBoneParts) {
        const auto it = std::find_if(db.models.begin(), db.models.end(), [&](const auto& m) { return m.second.slot == name; });
        if (it == db.models.end()) throw std::runtime_error("dem_bones_hom has no " + name);
        parts.push_back(assets::read_cas_part_geometry(read(host::marquee_id_path("data/content/marquee/model/dem_bones_hom/" + name + "/", it->second.lod0_arena)), name, false, true));
        parts.back().morphs.clear();
    }
    std::vector<const assets::CasPartGeometry*> raw;
    for (const auto& p : parts) raw.push_back(&p);
    Skeleton out;
    auto model = std::make_shared<assets::SkaterModel>(assets::compose_cas_skater(raw, assets::CasMorphValues{}, {}, {}));
    if (model->materials.size() != kBoneParts.size()) throw std::runtime_error("dem_bones_hom: not one material per bone part");
    out.model = std::move(model);
    for (const auto& [id, material] : db.materials)
        for (const auto& [channel, texture] : material.textures)
            if (channel == "diffuse") out.diffuse = assets::decode_cas_texture(read(host::marquee_id_path("data/content/marquee/texture/", texture)), "hom_bones");
    if (!out.diffuse.width) throw std::runtime_error("dem_bones_hom has no diffuse texture");
    return out;
}

} // namespace skate3::viewer::hom
