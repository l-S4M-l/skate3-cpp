// SPDX-License-Identifier: GPL-3.0-only
// TU3 cheat codes (cheat_codes.hpp): the table 0x83025F00, the case-sensitive compare 0x82656080 and the handler 0x82656198.
#include "skate3/assets/cheat_codes.hpp"

#include <cmath>
#include <iostream>
#include <string>

namespace {
int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++g_failures; std::cerr << "FAIL " << what << '\n'; }
}
} // namespace

int main() {
    namespace c = skate3::assets::cheats;
    // The table: 8 records, the six text codes with their ids.
    check(c::kTable.size() == 8, "8 records");
    check(c::find("streetsweeper").id == 4 && c::find("zombie").id == 5 && c::find("miniskaters").id == 6 && c::find("mcfly").id == 7 &&
              c::find("deadspacetoo").id == 8 && c::find("dontbesomayo").id == 9, "codes -> ids");
    // StringCompare is a byte compare: no case folding, no trimming, no prefix match; records 0 / 1 (null codes) never match.
    check(c::find("MCFLY").id == -1 && c::find("McFly").id == -1, "case-sensitive");
    check(c::find("mcfly ").id == -1 && c::find("mcfl").id == -1 && c::find("").id == -1, "exact");

    c::State s;
    auto o = c::enter("nope", true, s);
    check(o.id == -1 && o.title == "ID_VALIDATE_CODE_TITLE" && o.text == "ID_UNLOCK_CODE_FAILED" && o.option == "ID_COMMON_CONTINUE" && !o.save_profile,
          "invalid popup");
    // Toggles: free skate only; the popup text follows the new state; every valid code saves.
    o = c::enter("mcfly", true, s);
    check(s.hoverboards && o.enabled && o.text == "ID_VALID_CODE_CHEAT_HOVERBOARDS" && o.title == "ID_VALID_CODE_TITLE" && o.option == "ID_COMMON_OK" && o.save_profile,
          "mcfly on");
    o = c::enter("mcfly", true, s);
    check(!s.hoverboards && !o.enabled && o.text == "ID_VALID_CODE_CHEAT_HOVERBOARDS_DISABLED" && o.save_profile, "mcfly off");
    o = c::enter("zombie", true, s);
    check(s.zombie && o.zombie_changed && o.text == "ID_VALID_CODE_CHEAT_ZOMBIEMODE", "zombie on");
    o = c::enter("miniskaters", false, s);
    check(!s.miniskaters && o.refused && !o.save_profile && o.title == "ID_INVALID_CODE_TITLE" && o.text == "ID_INVALID_CODE_CHEAT_MUST_BE_IN_FREESKATE",
          "miniskaters refused outside free skate");
    o = c::enter("zombie", false, s);
    check(s.zombie && o.refused && o.text == "ID_INVALID_CODE_CHEAT_ZOMBIEMODE", "zombie refused outside free skate (its own text)");
    check(c::enforce_free_skate(false, s) && !s.zombie && !s.miniskaters && !s.hoverboards, "leaving free skate clears the toggles");
    check(!c::enforce_free_skate(false, s), "nothing left to clear");
    // Unlocks.
    o = c::enter("deadspacetoo", false, s); // no free-skate gate on unlocks
    check(o.unlocks.size() == 1 && o.unlocks[0].category == 1 && std::string(o.unlocks[0].name) == "z_legend" && o.text == "ID_VALID_CODE_CHEAT_DEADSPACETOO",
          "deadspacetoo");
    o = c::enter("dontbesomayo", true, s);
    check(o.unlocks.size() == 2 && o.unlocks[0].category == 7 && std::string(o.unlocks[0].name) == "skatepark_unlock_miraclewhip_dlc" && o.unlocks[1].category == 5 &&
              std::string(o.unlocks[1].name) == "cac_dlc_unlock_clothing_miraclewhip" && o.text == "#Shouldn't see this!",
          "dontbesomayo (the retail record's literal text)");
    o = c::enter("streetsweeper", false, s);
    check(o.reset_dynamic_objects && o.save_profile && o.text == "ID_VALID_CODE_CHEAT_STREETSWEEPER", "streetsweeper (no free-skate gate)");
    // Mini skaters' hips translation factor.
    check(std::abs(c::miniskater_hips_translation(0) - 0.55f) < 1e-6f, "hips 0.55 standing");
    check(std::abs(c::miniskater_hips_translation(15) - 1.f) < 1e-6f && std::abs(c::miniskater_hips_translation(40) - 1.f) < 1e-6f, "hips 1 after 15 ticks");
    check(std::abs(c::miniskater_hips_translation(5) - (0.55f + 0.45f * 5.f * 0.06666667f)) < 1e-6f, "hips ramp");
    if (g_failures == 0) std::cout << "cheat_codes_tests OK\n";
    return g_failures == 0 ? 0 : 1;
}
