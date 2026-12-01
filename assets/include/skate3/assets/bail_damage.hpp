// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>

namespace skate3::assets {

struct BailDamageConstants {
    float minimum{}, force_multiplier{}, decay{};
};

// HoM::EBoneIndex (TU3 82DAE9F0). The last two entries share the head and
// hips colliders and use their specific-point impact reports.
inline constexpr std::size_t kBailBoneCount = 25;
enum class BailDamageLevel : std::int32_t { none = -1, scrape, bruise, sprain, dislocate, break_part, break_all };

struct BailContactForce {
    float normal{}, specific{};
};

struct BailDamageResult {
    std::array<BailDamageLevel, kBailBoneCount> levels;
    std::uint32_t score{};
};

class BailDamage {
public:
    static BailDamage load(const std::filesystem::path& db_big, BailDamageConstants);
    void reset();
    void tick(const std::array<BailContactForce, 24>&);
    // DamageBone 82DAE6F0 from outside the contacts (the heavy landing's feet, 82DADB48)
    void hit(unsigned index, float amount) { if (index < kBailBoneCount && amount > 0.f) damage(index, index, amount); }
    float damage_scale() const { return vault_damage_scale_; } // scoring_wipeouts layout +0xBFC
    BailDamageResult result() const;

private:
    struct Connection { int index = -1; float scale{}; };
    struct DamageLevel { std::uint32_t points{}; float threshold{}; };
    struct BoneSettings {
        std::array<Connection, 4> connected;
        std::array<DamageLevel, 6> damage;
    };
    std::array<BoneSettings, kBailBoneCount> settings_;
    std::array<float, kBailBoneCount> running_{}, peak_{};
    BailDamageConstants constants_;
    float vault_damage_scale_{};
    void damage(unsigned index, unsigned source, float amount);
};

}
