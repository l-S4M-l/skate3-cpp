// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== saves ==== The profile save's components (SKATER.P, research/SAVE_FORMAT.md): what each one is and the typed codecs for
// the ones decoded so far. A codec reads a leaf's tuples into a struct (TupleReader) and writes the struct back into the same
// tuple layout (TupleWriter), so decode then encode gives the original leaf (assets/tests/memcard_save_tests.cpp checks every
// codec on every sample save). Unknown components stay MemcardChunk tuples. The skaters (CACBackEnd) are in save_cac.hpp.
//
// Every typed struct ends with SaveLeafRest: the number of tuples the leaf had (the game reads tuples in order and keeps the
// default of any missing at the end, e.g. Settings v12 has one tuple fewer than v13) and any tuples after the known ones, so
// both survive a write. A struct built from scratch writes all of its fields.
#include "skate3/assets/memcard_save.hpp"
#include <array>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace skate3::assets {

struct SaveComponentInfo {
    std::uint32_t group = 0, tag = 0, version = 0;   // version: the one TU3 writes
    std::string_view name;                           // TU3 class / meaning
    std::string_view spec;                           // the research file with its field table
    enum class Status { typed, hooked, raw } status = Status::raw; // typed: codec here; hooked: codec + hook that applies it; raw: bytes kept
};
// Every component a TU3 save holds, in file order (= the order the loader asks for them inside each group).
std::span<const SaveComponentInfo> save_component_table();
const SaveComponentInfo* save_component_info(std::uint32_t tag);
// MemcardProfile's savables (registry order, research/SAVE_PROFILE_AND_CONTAINER.md 2.4): the top-level groups after the
// version group. The loader matches file chunk i + 1 to entry i in lock step, so a writer keeps every group, in this order.
inline constexpr std::array<std::uint32_t, 8> kSaveRegistry{0xA87DCAF2u, 0x00009946u, 0xE9F3BBB9u, 0xBDF5EEA4u,
                                                            0xF20E404Au, 0x1CF68BAEu, 0x34DD3DFDu, 0x710A6B95u};
inline constexpr std::uint32_t kSaveVersionTag = 0x2F201190u, kSaveVersionValue = 0x401; // IMemcardSavable::SaveMemcardSaveVersion

struct SaveLeafRest {
    // tuples the leaf had (max = write every field). A list is always written whole; one that grows in front of other fields: raise it
    std::size_t tuples = std::numeric_limits<std::size_t>::max();
    std::vector<std::vector<std::uint8_t>> extra;                  // tuples after the known fields, kept
};
// A fixed 32-byte name buffer (NUL-terminated; the game leaves stale bytes after the NUL on a shorter rename).
struct SaveName32 {
    std::array<std::uint8_t, 32> raw{};
    std::string text() const;
    void set(std::string_view); // at most 31 characters; zeroes the tail (SAVE_PROFILE_AND_CONTAINER.md 4.2.2)
};

// ---- SKATER_PROFILE group e9f3bbb9 = ProfileBackEnd (research/SAVE_PROFILE_AND_CONTAINER.md 4.2) ----
// Settings b769659d v13 (SaveSettings 825004B0, LoadSettings 824FFD10); the OBJ offsets are ProfileBackEnd's. Defaults = Reset.
struct SaveSettings : SaveLeafRest {
    float sfx_volume = 1.f, dialogue_volume = 1.f, music_volume = 1.f; // +128 +132 +136, 0..1 (Options sliders 7, 8, 9)
    std::uint64_t sfx_pack = 0xD7EDBD362D7D2152ull;  // +144 Attrib SFXPACK collection key (Options 10)
    float video_calibration = 0.f;                   // +152 sent to the renderer after load (message 0x1AC27549)
    bool subtitles = false, mini_map = true, trick_analyzer = false; // +157 +158 +159
    std::uint8_t unknown160 = 0;                     // +160 NF
    bool manual_meter = false, hud = true;           // +161 +164
    std::uint8_t unknown162 = 1;                     // +162 NF
    bool vibration = true;                           // +163 posted to the simulation after load (message 0xB40F549C)
    std::int32_t units = 1;                          // +168 0 metric, 1 imperial
    std::uint8_t unknown172 = 1;                     // +172 NF
    std::int32_t unknown176 = 0;                     // +176 NF
    std::int32_t difficulty = 1;                     // +180 0 Easy, 1 Normal, 2 Hardcore, 3 Motorized (the port plays Easy = 0)
    std::int32_t hom_mode = 0;                       // +184 Hall of Meat mode option 0 / 1
    std::int32_t camera_height = 0;                  // +188 0 low, 1 high
    bool invert_y = false, invert_x = false;         // +192 +193 off-board camera
    bool auto_sign_in = true, grind_transparency = false; // +194 +195
    bool feed_bootflow = true, feed_chyron = true, feed_incoming = true, feed_outgoing = true; // +196..+199 skate.feed
    bool cam_man = false;                            // +165
    std::uint8_t unknown166 = 0;                     // +166 NF
    bool feed_status = true;                         // +200 (v13 only; a v12 file keeps the default)
};
inline constexpr std::uint32_t kSaveSettingsTag = 0xB769659Du;
// ProfileData 900625f7 v5 (v3 also accepted by the loader).
struct SaveProfileData : SaveLeafRest {
    SaveName32 name, nickname;                       // +40 profile name ("PLAYER 1"), +72 nickname
    std::int32_t new_profile = 1;                    // +104 mNewProfile, cleared on entering the game root flow
    std::int32_t flags = 0;                          // +108 bit 0 front-end first run, bit 1 online thumbnails, bit 2 renamed
    std::int32_t one_shot = 0, popup_shown = 0;      // +112 (setter 8264A838), +116 (popup 0x132 once)
    std::uint64_t online_user_id = 0;                // +120 (0 offline)
};
inline constexpr std::uint32_t kSaveProfileDataTag = 0x900625F7u;
// MusicPlayer 942814da v3.
struct SaveMusicPlayer : SaveLeafRest {
    std::int32_t song_index = 0, mode = 1;           // +208, +212 (0 off, 1 world music, 2 music player)
    SaveName32 playlist;                             // +216
    std::array<std::uint32_t, 100> songs{};          // +248 soundtrack song ids in playlist order
    std::int32_t count = 0;                          // +648 songs in use (46 retail)
};
inline constexpr std::uint32_t kSaveMusicPlayerTag = 0x942814DAu;
// GodHandSettings b3332152 v2: 8 bytes written by sub_825CB440 (front-end camera), consumer NF: kept opaque.
struct SaveGodHand : SaveLeafRest { std::array<std::uint8_t, 8> raw{0xC0, 0, 0, 0, 0x3F, 0x80, 0, 0}; };
inline constexpr std::uint32_t kSaveGodHandTag = 0xB3332152u;
// online bdf5eea4 / bdf5eea4 v1 (online back end, I): one flag word (bits NF).
struct SaveOnline : SaveLeafRest { std::int32_t flags = 0; };
inline constexpr std::uint32_t kSaveOnlineTag = 0xBDF5EEA4u;

// ---- STATISTICS f20e404a / 128302a4 v21 = StatsBackEnd::Data (research/SAVE_SKATER_TEAM_GRAPHICS.md 4) ----
struct SaveStats : SaveLeafRest {
    std::vector<float> statistics;                   // 65 career counters (tStatsInfo values; names NF)
    std::vector<float> dmo;                          // 13 (accumulators, names NF)
    std::vector<float> personal_bests;               // 35 (only raised by UpdatePersonalBests; some hold sentinels)
    std::vector<float> time_moving;                  // 52 seconds each movable object type was moved
    std::vector<std::uint8_t> bail;                  // sBailStatsData, 44 bytes (u32 size then the block): 11 words, see the spec
    std::uint32_t hom_count = 0, hom_size = 1408;    // live Hall of Meat records, element size
    std::array<std::vector<std::uint8_t>, 10> hom;   // HOMResultsData x10 (all ten always written)
    std::vector<std::array<std::uint32_t, 3>> tricks; // 332, per trick name in the table at 0x820862BC (I: attempts, landed, bailed)
};
inline constexpr std::uint32_t kSaveStatsTag = 0x128302A4u;

// ---- DYNAMICOBJECTS 1cf68bae / 42159ea4 v4 = moved / knocked world objects (same doc, section 5) ----
struct SaveDynamicObjects : SaveLeafRest {
    std::vector<std::array<std::uint8_t, 112>> locators; // tPersistentLocatorData, <= 512, hash-table order
    std::uint32_t tick = 0;                          // LWDynamicObjectLocatorMan.mTick
};
inline constexpr std::uint32_t kSaveDynamicObjectsTag = 0x42159EA4u;
struct SaveDynamicLocator {                          // the known fields of one 112-byte locator
    std::array<float, 4> rotation{}, position{}, initial_rotation{}, initial_position{}; // quaternion xyzw, position xyz1
    std::uint64_t locator_id = 0, model_id = 0;      // +64, +72
    std::int32_t attachment_time = 0, priority = 0, safety = 0; // +80, +96, +100
};
SaveDynamicLocator read_dynamic_locator(const std::array<std::uint8_t, 112>&);
void write_dynamic_locator(const SaveDynamicLocator&, std::array<std::uint8_t, 112>&); // the unknown bytes stay

// ---- Sk8ChallengeSystem 34dd3dfd (same doc, section 6) ----
// cChallengeDynamicHullManager::Data ad4fab48 v3: one 3096-byte PackHullStates buffer.
struct SaveChallengeHulls : SaveLeafRest {
    std::vector<std::uint8_t> buffer = std::vector<std::uint8_t>(3096, 0); // u32 3, u32 game type flags, u32 n, 256 x {u64, u32}
    struct State { std::uint64_t hull = 0; std::uint32_t state = 0; };
    std::vector<State> states() const;               // the n real entries (hull-name hash key -> state)
    void set_states(std::vector<State>);             // repacks (key order, the rest FF), keeps the last 12 bytes
};
inline constexpr std::uint32_t kSaveChallengeHullsTag = 0xAD4FAB48u;
// cChallengeDiscoveryManager 5f4cad58 v1.
struct SaveChallengeDiscovery : SaveLeafRest {
    bool flag = true;                                // a1+32 (0 in one-skater saves)
    std::vector<std::pair<std::uint64_t, std::uint32_t>> entries; // capacity 512, sorted by key, padded with (0, 0); 1 Discovered, 2 SeenIntro (eDiscoveryStatus 82838788)
};
inline constexpr std::uint32_t kSaveChallengeDiscoveryTag = 0x5F4CAD58u;

// ---- ProgressionManager 710a6b95 (research/SAVE_CAREER.md; ids are attrib_hash64(collection name)) ----
// Observatory::ChallengeStatusData cf5ea754 has its own codec: native_challenge_status_save.hpp.
// Observatory::ActionData 3ebbfceb v0 (82C1BD10 / 82C1BDF8): 128 + 128 progression_action ids, zero-padded, file order kept.
struct SaveObservatoryActions : SaveLeafRest {
    std::array<std::uint64_t, 128> pending{};        // activated, triggers not satisfied yet
    std::array<std::uint64_t, 128> fired{};          // persistent actions that already ran (starting_action first)
};
inline constexpr std::uint32_t kSaveObservatoryActionsTag = 0x3EBBFCEBu;
// Observatory::RewardData cfa69f92 v1 (82C1DA68 / 82C1DB60).
struct SaveRewardData : SaveLeafRest {
    std::uint32_t board_sales_first_completion = 0, board_sales_tier1_upgrade = 0, board_sales_bonus_and_royalty = 0;
    std::uint32_t board_sales_online_profile = 0;    // set from the online profile (server value)
    std::uint32_t cash = 0, lifetime_cash = 0;       // balance (the shop subtracts), lifetime earned
    std::uint64_t total_board_sales() const {
        return std::uint64_t(board_sales_first_completion) + board_sales_tier1_upgrade + board_sales_bonus_and_royalty + board_sales_online_profile;
    }
};
inline constexpr std::uint32_t kSaveRewardDataTag = 0xCFA69F92u;
// cObservatoryStategraphEvaluator::Data 51b2ebb6 v1 (82C1BA88 / 82C1B910): the Lua "SharedVars" table every progression
// stategraph handler gets, serialized by LuaBindUtil::SerializeTable 82D9FAF0 (grammar: SAVE_CAREER.md 3.6).
struct SaveSharedVars : SaveLeafRest {
    std::vector<std::uint8_t> table;                 // the serialized table, kept verbatim unless a flag is set
    std::optional<bool> flag(std::string_view name) const; // a top-level boolean, e.g. "CompletedFirstFTL" (nullopt: absent)
    void set_flag(std::string_view name, bool value);       // in place (the value is a header bit) or appended with a raw key
    std::vector<std::pair<std::string, bool>> flags() const; // every top-level boolean, in table order
};
inline constexpr std::uint32_t kSaveSharedVarsTag = 0x51B2EBB6u;
// Progression::TeamData a3bdd9cf v8 (827CAFE0 / 827CB0E0): team name, logo, five members (0 = the player), 12 textures.
struct SaveTeamData : SaveLeafRest {
    struct Member { std::array<std::uint8_t, 17> name{}; std::uint8_t active = 0; };
    struct Slot { std::uint32_t width = 0, height = 0, format = 0, mips = 0; std::vector<std::uint8_t> bytes; };
    std::array<std::uint8_t, 17> name{};             // NUL-terminated, stale bytes after it kept
    std::uint64_t logo = 0xD7EDBD362D7D2152ull;      // challenge_team_logos collection key (attrib_hash64(name); "default")
    std::array<Member, 5> members{};
    // 0,2,4,6,8: member photo cards 128 x 256 DXT1 (0x1A200152, 8 mips, 40960 bytes); 1,3,5,7,9: portraits 128 x 256 A8R8G8B8
    // (0x18280086, 131072 bytes); 10 / 11 tall / wide posters (DXT1). In use when width and height are non-zero.
    std::array<Slot, 12> slots{};
    static std::string text(const std::array<std::uint8_t, 17>&);
    static void set_text(std::array<std::uint8_t, 17>&, std::string_view); // at most 16 characters
};
inline constexpr std::uint32_t kSaveTeamDataTag = 0xA3BDD9CFu;
// Progression::TeamBrandManagerData 8862c6f1 v0: 512-bit set of unlocked team-brand assets (challenge_team_brand BitIndex).
struct SaveTeamBrand : SaveLeafRest {
    std::array<std::uint8_t, 64> bits{};
    bool test(unsigned n) const { return n < 512 && (bits[n >> 3] >> (n & 7) & 1); }
    void set(unsigned n, bool on = true) { if (n < 512) bits[n >> 3] = static_cast<std::uint8_t>(on ? bits[n >> 3] | 1 << (n & 7) : bits[n >> 3] & ~(1 << (n & 7))); }
};
inline constexpr std::uint32_t kSaveTeamBrandTag = 0x8862C6F1u;
// Progression::RewardTracker 7d79549f v0 (load 827C59F0): pending reward-speech popup state (zero in every sample).
struct SaveRewardTracker : SaveLeafRest {
    std::uint32_t consumed = 0, pending = 0;
    std::array<std::uint64_t, 64> speeches{};
};
inline constexpr std::uint32_t kSaveRewardTrackerTag = 0x7D79549Fu;
// Progression::PlayerTimeManager 039f1665 v1 (load 827C5408): 20 (seconds, sessions) pairs, telemetry only.
struct SavePlayerTime : SaveLeafRest {
    struct Pair { std::uint32_t seconds = 0, entered = 0; };
    std::vector<Pair> pairs;                         // 20: 0 real total, 1 simulation total, 2..11 mode, 12..15 front end, 16..19 music
};
inline constexpr std::uint32_t kSavePlayerTimeTag = 0x039F1665u;
// Progression::Data 40dd4ce8 v2 (in 827CE7B0): the current world location (district key + locator name).
struct SaveProgressionLocation : SaveLeafRest {
    std::uint64_t district = 0;                      // skatercollections key: University CB473E68A2EAFABA, Industrial A8B1F47090679026, Downtown 4773016A41B2E05E
    std::array<std::uint8_t, 256> name{};            // locator name up to the NUL, stale bytes after it kept
    std::string text() const;
};
inline constexpr std::uint32_t kSaveProgressionLocationTag = 0x40DD4CE8u;

// decode_*: throws std::runtime_error when the leaf does not have the layout (wrong tuple widths); encode_* replaces leaf.tuples.
SaveSettings decode_save_settings(const MemcardChunk&);
void encode_save_settings(const SaveSettings&, MemcardChunk&);
SaveProfileData decode_save_profile_data(const MemcardChunk&);
void encode_save_profile_data(const SaveProfileData&, MemcardChunk&);
SaveMusicPlayer decode_save_music_player(const MemcardChunk&);
void encode_save_music_player(const SaveMusicPlayer&, MemcardChunk&);
SaveGodHand decode_save_god_hand(const MemcardChunk&);
void encode_save_god_hand(const SaveGodHand&, MemcardChunk&);
SaveOnline decode_save_online(const MemcardChunk&);
void encode_save_online(const SaveOnline&, MemcardChunk&);
SaveStats decode_save_stats(const MemcardChunk&);
void encode_save_stats(const SaveStats&, MemcardChunk&);
SaveDynamicObjects decode_save_dynamic_objects(const MemcardChunk&);
void encode_save_dynamic_objects(const SaveDynamicObjects&, MemcardChunk&);
SaveChallengeHulls decode_save_challenge_hulls(const MemcardChunk&);
void encode_save_challenge_hulls(const SaveChallengeHulls&, MemcardChunk&);
SaveChallengeDiscovery decode_save_challenge_discovery(const MemcardChunk&);
void encode_save_challenge_discovery(const SaveChallengeDiscovery&, MemcardChunk&);
SaveObservatoryActions decode_save_observatory_actions(const MemcardChunk&);
void encode_save_observatory_actions(const SaveObservatoryActions&, MemcardChunk&);
SaveRewardData decode_save_reward_data(const MemcardChunk&);
void encode_save_reward_data(const SaveRewardData&, MemcardChunk&);
SaveSharedVars decode_save_shared_vars(const MemcardChunk&);
void encode_save_shared_vars(const SaveSharedVars&, MemcardChunk&);
SaveTeamData decode_save_team_data(const MemcardChunk&);
void encode_save_team_data(const SaveTeamData&, MemcardChunk&);
SaveTeamBrand decode_save_team_brand(const MemcardChunk&);
void encode_save_team_brand(const SaveTeamBrand&, MemcardChunk&);
SaveRewardTracker decode_save_reward_tracker(const MemcardChunk&);
void encode_save_reward_tracker(const SaveRewardTracker&, MemcardChunk&);
SavePlayerTime decode_save_player_time(const MemcardChunk&);
void encode_save_player_time(const SavePlayerTime&, MemcardChunk&);
SaveProgressionLocation decode_save_progression_location(const MemcardChunk&);
void encode_save_progression_location(const SaveProgressionLocation&, MemcardChunk&);

} // namespace skate3::assets
