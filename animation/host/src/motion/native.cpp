// Native riding leaves (motion_native.rs) and ScoringTrick (motion_scoring_trick.rs).
#include "skate3/anim/motion/native.hpp"
#include "skate3/anim/core/board_motion_output.hpp"
#include <algorithm>
#include <cmath>

namespace skate3::anim::motion::native {

namespace {
// 82BBFB28's source enum.
constexpr std::array<std::string_view, 10> augmentations{"FSPowerslide", "BSPowerslide", "FSRevert", "BSRevert",
                                                         "NoseManual",   "TailManual",   "Wipeout",  "Landing",
                                                         "RideIdle",     "Switching"};
std::uint32_t decode_augmentation(std::string_view name) {
    const auto it = std::find(augmentations.begin(), augmentations.end(), name);
    if (it == augmentations.end()) throw std::runtime_error("Unknown authored score augmentation " + std::string(name));
    return static_cast<std::uint32_t>(it - augmentations.begin());
}
} // namespace

std::optional<Operation> parse(const graph::Attributes& a) {
    const auto name = a.text("name").value_or("");
    Operation op;
    if (name == "StoreLandingData") {
        op.kind = Operation::Kind::StoreLandingData;
    } else if (name == "EndShimmy") {
        op.kind = Operation::Kind::EndShimmy;
        op.blend_time = float_attribute_bits(a, "blendtime", 0x3e4ccccdu);
    } else if (name == "SetScoreAugmentation") {
        op.kind = Operation::Kind::Score;
        op.regular = decode_augmentation(a.text("augment").value_or(""));
        const auto mirror = a.text("mirrorAugment");
        if (!mirror) {
            op.mirrored = op.regular; // absent mirrorAugment inherits augment
        } else if (*mirror == "Switching") {
            // Original 82BBFE98 writes the regular slot for this name, leaving
            // the mirror slot uninitialized: do not invent a deterministic value.
            throw std::runtime_error("Native mirrorAugment=Switching has no initialized mirrored value");
        } else {
            op.mirrored = decode_augmentation(*mirror);
        }
    } else {
        return std::nullopt;
    }
    return op;
}

void ScorePacket::set(std::uint32_t value) {
    // 82595D08 sets a name and ORs a bit in the graph's score packet.
    static constexpr std::array<std::uint32_t, 10> bits{31, 30, 29, 28, 27, 26, 23, 21, 22, 20};
    if (value >= bits.size()) return;
    flags |= 1u << bits[value];
    if (value != 2 && value != 3) name = value;
}

void store_landing_data(LandingData& state, std::uint32_t category, const Physical& p, riding::RidingState& riding) {
    // motion_native.rs LandingData::update (StoreLandingData 82BAFFF0).
    const bool air = category == 2;
    if (!state.was_air && air) riding.last_good_landing_velocity = 0.0f;
    state.was_air = air;
    // ground_correction_math::dot_product = native_arithmetic::dot3 over
    // PhysOutSystemReckoning 16 (COM velocity) and 96 (system up).
    const float velocity = core::board_motion_output::dot(
        {p.centre_of_mass_velocity[0], p.centre_of_mass_velocity[1], p.centre_of_mass_velocity[2]},
        {p.system_up[0], p.system_up[1], p.system_up[2]});
    if (velocity < 0.0f && velocity < state.previous_velocity) riding.last_good_landing_velocity = std::fabs(velocity);
    state.previous_velocity = velocity;
}

void end_shimmy(MotionAnimation& animation, float seconds) {
    // 82BBCC58; virtual 40 uses EndChannelWithTime, not instantaneous removal.
    for (const char* name : {"SKCH_2H_SHIMMY_LEFT_CHANNEL", "SKCH_2H_SHIMMY_RIGHT_CHANNEL"})
        animation.channels.end_with(name, seconds, true); // 82BBCC98
}

ScoringTrick parse_scoring_trick(const graph::Attributes& a) {
    const auto trick = a.text("trick");
    if (!trick) throw std::runtime_error("ScoringTrick requires authored trick");
    return ScoringTrick{encode_name(*trick)};
}

void execute(const ScoringTrick& operation, ScoreNames& names, std::uint32_t& flags, Phase phase) {
    // Vtable 823214D0: Update at +52; Begin +48 and End +56 are blr.
    if (phase != update_phase) return;
    // 8258FA20: oris flags,0x100; 82BBFA88 supplies two copies of the same name.
    flags |= 0x01000000u;
    names.first = operation.trick;
    names.second = operation.trick;
}

} // namespace skate3::anim::motion::native
