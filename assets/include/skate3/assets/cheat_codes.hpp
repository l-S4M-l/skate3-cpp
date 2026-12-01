// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// TU3 cheat codes: Options > Extras > Enter Cheat Code (FrontEndState_Extras, FE state 18). Evidence and the per-cheat port status:
// research/CHEAT_CODES.md. Everything here is RECOVERED from the TU3 image unless marked.
//
// Flow (TU3): option 0 pushes the system keyboard; KeyboardAcceptCallback 0x82655F98 copies at most 32 characters of the typed text
// into the Extras state (+92) and posts FE event 0x416E18F6; the Extras message handler 0x82655288 calls 0x82656080, which scans the
// table below with rw::core::stdc::StringCompare 0x82AE89B0 (a plain byte strcmp: CASE-SENSITIVE, no trimming). No match -> record 0
// (id -1) -> popup ID_VALIDATE_CODE_TITLE / ID_UNLOCK_CODE_FAILED / ID_COMMON_CONTINUE. A match -> the effect handler 0x82656198.
// 0x82656198: switch on the id; then the popup (title = record title, text = enabled or disabled text, option ID_COMMON_OK), Plasma
// telemetry ('CHET', 'ENBL' / 'DSBL', the code; online only: not ported), FrontEndManager+0x1A0 = 1 (a generic FE flag many states set:
// not a cheat marker) and, for every valid id, a profile save request (unlocks persist; the toggles are session globals and are not in
// the save). Nothing disables achievements or career saving (no reader of the toggles outside the effects below).
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets::cheats {

// Cheat-table record (0x83025F00, 8 records of 20 bytes): code, id, popup title, text when the cheat ends enabled, text when disabled.
struct Entry {
    const char* code;      // null: never matched by text (records 0 and 1)
    int id;
    const char* title;
    const char* enabled;
    const char* disabled;
};
enum Id : int {
    kInvalid = -1,
    kGesturesAndThrowback = 0, // case 0: cac_throwback_pack_inventory (cat 6) + 5 gestures (cat 4); no text code reaches it (record 1)
    kEmericaShoe = 1,          // case 1: Unlock(1, dword_8309A7B8); promo path (online, Flow 134..136), no text code
    kEtniesShoe = 2,           // case 2: Unlock(0, dword_8309A7F4); promo path, no text code
    kPreSell = 3,              // case 3: byte_83083C37 = 1 (a render-loop toggle 827FF1D0); promo path, no text code
    kStreetSweeper = 4,
    kZombie = 5,
    kMiniSkaters = 6,
    kHoverboards = 7,
    kDeadSpaceToo = 8,
    kDontBeSoMayo = 9,
};
inline constexpr std::array<Entry, 8> kTable{{
    {nullptr, kInvalid, "ID_INVALID_CODE_TITLE", "ID_INVALID_CODE_DESC", "ID_INVALID_CODE_DESC"},
    {nullptr, kGesturesAndThrowback, "ID_VALID_CODE_TITLE", "ID_VALID_CODE_DESC", "ID_VALID_CODE_DESC"},
    {"streetsweeper", kStreetSweeper, "ID_VALID_CODE_TITLE", "ID_VALID_CODE_CHEAT_STREETSWEEPER", "ID_VALID_CODE_CHEAT_STREETSWEEPER"},
    {"zombie", kZombie, "ID_VALID_CODE_TITLE", "ID_VALID_CODE_CHEAT_ZOMBIEMODE", "ID_VALID_CODE_CHEAT_ZOMBIEMODE_DISABLED"},
    {"miniskaters", kMiniSkaters, "ID_VALID_CODE_TITLE", "ID_VALID_CODE_CHEAT_MINISKATERS", "ID_VALID_CODE_CHEAT_MINISKATERS_DISABLED"},
    {"mcfly", kHoverboards, "ID_VALID_CODE_TITLE", "ID_VALID_CODE_CHEAT_HOVERBOARDS", "ID_VALID_CODE_CHEAT_HOVERBOARDS_DISABLED"},
    {"deadspacetoo", kDeadSpaceToo, "ID_VALID_CODE_TITLE", "ID_VALID_CODE_CHEAT_DEADSPACETOO", "ID_VALID_CODE_CHEAT_DEADSPACETOO"},
    // The retail record really carries the literal "#Shouldn't see this!" (0x821F9600 / 0x821F9618) and 0x82656198 shows it for
    // case 9 like any other valid code: TU3 pops up "Shouldn't see this!" under "Valid Code".
    {"dontbesomayo", kDontBeSoMayo, "ID_VALID_CODE_TITLE", "#Shouldn't see this!", "#Shouldn't see this!"},
}};
inline constexpr std::size_t kMaxCodeLength = 32; // 0x82655F98 copies at most 32 bytes (+124 = 0 terminates)

// 0x82656080: the first record whose code equals `code` byte for byte, else record 0 (id -1).
const Entry& find(std::string_view code);

// The session toggles. TU3: byte_830B98A0 (mini skaters), byte_830B98A1 (hoverboards), LivingWorld::Manager+0x21640 (zombie mode;
// vtable 0x8230C520: +0x9C IsZombieMode 0x826C1438 = free skate && flag, +0xA0 SetZombieMode 0x826C1490, +0xA4 toggle 0x8269B548).
struct State {
    bool zombie = false;
    bool miniskaters = false;
    bool hoverboards = false;
};

// "Free skate" as 0x82656198 / 0x8278E270 / 0x826C1438 test it: sGameInfo.gameMode is GM_NoProfileFreeSkate (0), GM_ProfileFreeSkate
// (3) or GM_OnlineFreeSkate (4). Career, challenges, party play, the park editor's own modes are not.

struct Unlock { std::uint32_t category; const char* name; }; // UnlockablesBackEndCore::Unlock(category, FNV-1(name), fromDLC 0)
struct Outcome {
    int id = kInvalid;           // the matched record's id (-1: no match)
    bool refused = false;        // ids 5..7 outside free skate: the "only in Freeplay Mode" popup, nothing changes, no save
    bool enabled = true;         // v9: which text the popup shows (the new toggle state for 5..7, true otherwise)
    std::string title, text, option; // the popup (FE string ids, or "#literal")
    std::vector<Unlock> unlocks;     // grants for the profile (cases 0, 8, 9)
    bool reset_dynamic_objects = false; // case 4: DynamicObjectsBackEnd::ResetAllDynamicObjects 0x82510850
    bool zombie_changed = false;        // case 5: SetZombieMode ran (its cleanup: research/CHEAT_CODES.md)
    bool save_profile = false;          // every valid id: the profile save request after the popup
};

// 0x82656080 + 0x82656198 for one accepted keyboard text. `free_skate` as above. Updates `state` and returns what the host must
// apply (unlocks, the dynamic-object reset, the save) and show (the popup).
Outcome enter(std::string_view code, bool free_skate, State& state);

// Outside free skate the toggles go off: 0x8278E270 clears byte_830B98A0 / byte_830B98A1 on every pose pass when the game mode is not
// free skate; the LW manager update 0x826BDB50 clears the zombie flag when IsZombieMode (free-skate gated) is false. Returns true when
// something was switched off.
bool enforce_free_skate(bool free_skate, State& state);

// ---- mini skaters (SkaterPresentation pose pass 0x8278E270; bone indices 0x8278DEA0; constants 0x8232F800..0x8232F850) ----
// Each listed bone's LOCAL scale (the pose entry is {scale, rotation, translation}, 48 bytes; 0x8278D100 resets it to (1,1,1,1))
// is multiplied by the factor, so children inherit it: small body, 1.5x head (0.75 x 2/3 x 3), big hands and feet.
struct BoneScale { const char* bone; float scale; };
inline constexpr std::array<BoneScale, 17> kMiniSkaterScales{{
    {"hips", 0.75f},          // 8232F850
    {"Neck1", 3.0f},          // 8232F840
    {"Spine", 2.0f / 3.0f},   // 8232F830 (0.6666667)
    {"RightUpLeg", 2.0f / 3.0f}, {"LeftUpLeg", 2.0f / 3.0f},
    {"RightToeBase", 2.0f}, {"LeftToeBase", 2.0f}, // 8232F820
    {"RightFoot", 2.0f}, {"LeftFoot", 2.0f},
    {"RightArm", 1.2f}, {"RightForeArm", 1.2f}, {"LeftArm", 1.2f}, {"LeftForeArm", 1.2f}, // 8232F810
    {"RightHand", 2.0f}, {"LeftHand", 2.0f},
    {"LeftNose", 1.5f}, {"RightNose", 1.5f}, // 8232F800
}};
// The hips' local TRANSLATION is multiplied by this (xyz): 0.55 (0x82181614) when the skater is not wiping out; while wiping out
// 0.55 + 0.45 (0x8208E95C) * min(t / 15, 1) (1/15 = 0x822F926C) where t = the skater's GetTimeInState in its wipeout (presentation
// record +0xC0, written by SkaterPresentation::WriteData 0x827897B0), so the hips go back to full height over the first 15 ticks.
float miniskater_hips_translation(unsigned wipeout_ticks);
// TU3 runs the pass only when every one of the 24 bones (the 17 above, 4 wheels, 2 trucks) resolved (byte_83034FB4).

// ---- hoverboards (same pass 0x8278E270) ----
// The local scale of Truck_Front and Truck_Back becomes (0, 0, 0, 1): both trucks, and the wheels under them in the skater
// presentation hierarchy, disappear; the deck stays. No physics change (byte_830B98A1 has no other reader).
inline constexpr std::array<const char*, 2> kHoverboardZeroScale{"Truck_Front", "Truck_Back"};

// ---- zombie mode (ZombieFollow behaviour, vtable 0x8230A0F0: OnEnter 0x826A91A8, Update 0x826A9250) ----
struct ZombieFollow {
    static constexpr float kNearDistance = 8.0f;  // farther: the target is the skater; nearer: a random point 1..8 m around him
    static constexpr float kRandomMin = 1.0f, kRandomMax = 8.0f; // Sk8::LW::GetRandomPos(.., skater, 1.0, 8.0)
    static constexpr float kFarDistance = 15.0f;  // within: navigator speed 3.0 and the ZombieChannel layer; beyond: speed 8.0
    static constexpr float kNearSpeed = 3.0f, kFarSpeed = 8.0f;
    static constexpr float kChannelBlendIn = 0.2f, kChannelBlendOut = 0.2f, kChannelWeight = 1.0f; // "ZombieChannel" (vt+240)
    static constexpr const char* kChannelClip = "ZOMBIE_WNDR_CHN_N_0_CYC"; // livingworld_entity_animation/zombie ZombieChannel
    static constexpr std::size_t kPedestrianCeiling = 30; // CensusMan::SpawnPedestrian 826B8038 in zombie mode
    static constexpr std::size_t kKeepOnDisable = 15;     // SetZombieMode(false) 826C1490: pedestrians beyond 15 fade out (0.5)
    static constexpr float kRemoveSeconds = 0.5f;         // the 0.5 written to +5988 / +3116 there and in 8269E170
};

} // namespace skate3::assets::cheats
