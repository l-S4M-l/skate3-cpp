// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Hall of Meat: what the objective scripts read of the running bail. RECOVERED (TU3): the ObjectiveHOM natives (binding table built with
// 82C67300) read BailScoringOutData (PhysOut scoring +12336), which OutputBailData 82DADC48 writes on every wipeout tick, the one that ends
// it included, and 82DACCC0 puts back to these defaults before every tick: outside a bail there is no score and no broken bone.
// research/HOM_BAIL_VISUALS.md "Hall of Meat missions" lists the natives and their offsets.
#include "skate3/missions/runtime.hpp"
#include <algorithm>
#include <array>

namespace skate3::missions {
struct BailOutput {
    int score = 0;                    // +1196: bone score + bonus
    float seconds = 0.f;              // +1252: the moving part of the wipeout
    int tweak = -1;                   // +1296: the body tweak done now (EWipeoutBodyTweakIndex)
    std::array<int, 25> bones = [] { std::array<int, 25> none{}; none.fill(-1); return none; }(); // EDamageLevel by EBoneIndex, -1 unhurt
    int pedestrians = 0, vehicles = 0, dmos = 0; // entities hit in this bail, each once
    bool pushed_off = false;          // Skeleton out +605
    float push_off_score = 0.f;       // Skeleton out +588
};

// `function` of ObjectiveHOM; nullopt: no producer (no objective of the retail data asks for the others).
inline std::optional<NativeValue> bail_native(const BailOutput& bail, std::string_view function, const std::vector<NativeValue>& args) {
    const auto* n = args.empty() ? nullptr : std::get_if<double>(&args.front());
    const int argument = n ? static_cast<int>(*n) : -1;
    const auto number = [](auto v) { return NativeValue{static_cast<double>(v)}; };
    if (function == "GetScore") return number(bail.score);
    if (function == "GetWipeoutDuration") return number(bail.seconds);
    if (function == "GetBoneState") return number(argument >= 0 && argument < 25 ? bail.bones[static_cast<std::size_t>(argument)] : -1);
    if (function == "GetNumBonesAtDamageLevel") return number(std::count(bail.bones.begin(), bail.bones.end(), argument));
    if (function == "GetNumBonesGTOEDamageLevel") return number(std::count_if(bail.bones.begin(), bail.bones.end(), [&](int level) { return level >= argument; }));
    if (function == "DidSpecificBodyTweakThisFrame") return NativeValue{argument >= 0 && bail.tweak == argument};
    if (function == "GetNumPedestriansHit") return number(bail.pedestrians);
    if (function == "GetNumVehiclesHit") return number(bail.vehicles);
    if (function == "GetNumDMOsHit") return number(bail.dmos);
    if (function == "DidPushOffThisFrame") return NativeValue{bail.pushed_off};
    if (function == "GetPushOffScore") return number(bail.push_off_score);
    return std::nullopt;
}
} // namespace skate3::missions
