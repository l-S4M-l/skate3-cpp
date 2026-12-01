// SPDX-License-Identifier: GPL-3.0-only
// TU3 cheat codes (cheat_codes.hpp; research/CHEAT_CODES.md).
#include "skate3/assets/cheat_codes.hpp"

#include <algorithm>

namespace skate3::assets::cheats {

const Entry& find(std::string_view code) { // 0x82656080
    for (const auto& e : kTable)
        if (e.code && code == e.code) return e; // StringCompare 0x82AE89B0: byte compare, case-sensitive
    return kTable[0];
}

Outcome enter(std::string_view code, bool free_skate, State& state) {
    const auto& e = find(code);
    Outcome o;
    o.id = e.id;
    if (e.id == kInvalid) { // 0x82656080 itself: ID_UNLOCK_CODE_FAILED under ID_VALIDATE_CODE_TITLE, one ID_COMMON_CONTINUE option
        o.enabled = false;
        o.title = "ID_VALIDATE_CODE_TITLE";
        o.text = "ID_UNLOCK_CODE_FAILED";
        o.option = "ID_COMMON_CONTINUE";
        return o;
    }
    bool enabled = true; // v9 in 0x82656198
    switch (e.id) {
    case kGesturesAndThrowback: // case 0 (no text code reaches it; kept for completeness)
        o.unlocks = {{6, "cac_throwback_pack_inventory"}, {4, "gesture_spock"}, {4, "gesture_peace"}, {4, "gesture_shaka"},
                     {4, "gesture_airguitar"}, {4, "gesture_raisetheroof"}};
        break;
    case kStreetSweeper: o.reset_dynamic_objects = true; break; // dword_8306709C vt+0x14 = ResetAllDynamicObjects 0x82510850
    case kZombie:
    case kMiniSkaters:
    case kHoverboards:
        if (!free_skate) { // ID_INVALID_CODE_CHEAT_ZOMBIEMODE for 5, ID_INVALID_CODE_CHEAT_MUST_BE_IN_FREESKATE for 6 / 7; then return
            o.refused = true;
            o.enabled = false;
            o.title = "ID_INVALID_CODE_TITLE";
            o.text = e.id == kZombie ? "ID_INVALID_CODE_CHEAT_ZOMBIEMODE" : "ID_INVALID_CODE_CHEAT_MUST_BE_IN_FREESKATE";
            o.option = "ID_COMMON_OK";
            return o;
        }
        if (e.id == kZombie) { state.zombie = !state.zombie; enabled = state.zombie; o.zombie_changed = true; } // LW vt+0xA4 -> +0xA0
        else if (e.id == kMiniSkaters) { state.miniskaters = !state.miniskaters; enabled = state.miniskaters; } // cntlzw toggle 830B98A0
        else { state.hoverboards = !state.hoverboards; enabled = state.hoverboards; }                            // 830B98A1
        break;
    case kDeadSpaceToo: o.unlocks = {{1, "z_legend"}}; break; // Isaac Clarke
    case kDontBeSoMayo: o.unlocks = {{7, "skatepark_unlock_miraclewhip_dlc"}, {5, "cac_dlc_unlock_clothing_miraclewhip"}}; break;
    default: break; // ids 1..3 grant data the promo-code flow carries; not reachable from text
    }
    o.enabled = enabled;
    o.title = e.title;
    o.text = enabled ? e.enabled : e.disabled;
    o.option = "ID_COMMON_OK";
    o.save_profile = true; // a2[1] != -1: Extras +52 = 1, +84 = 1, SaveLoadManager request (when using a saved profile)
    return o;
}

bool enforce_free_skate(bool free_skate, State& state) {
    if (free_skate || !(state.zombie || state.miniskaters || state.hoverboards)) return false;
    state = {};
    return true;
}

float miniskater_hips_translation(unsigned wipeout_ticks) {
    float f = 0.55f;                                                        // 0x82181614
    if (wipeout_ticks != 0) {
        const float t = wipeout_ticks >= 15 ? 1.0f : static_cast<float>(wipeout_ticks) * 0.06666667f; // 0x8231A844 / 0x822F926C
        f = t * 0.45f + 0.55f;                                              // fmadds with 0x8208E95C
    }
    return f;
}

} // namespace skate3::assets::cheats
