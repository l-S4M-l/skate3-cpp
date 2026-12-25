// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== The mission NPC tables, built at run time straight from the user's retail files: who stands at each
// challenge's sign-up (and where, with which idle set), the follow-the-leader leaders, the sign-up indicators and the placed
// props (DMOs) of each mission group. They replace four converted sidecars that only ever existed on the machine that ran
// the Python exporters:
//
//   private/missions/signup-characters.tsv (+ signup-characters-keep-others.txt)   tools/mission_data/export_signup_characters.py
//   private/missions/mission-leaders.tsv                                            tools/mission_data/export_mission_leaders.py
//   private/missions/signup-indicators.tsv                                          tools/mission_data/export_signup_indicators.py
//   private/missions/mission-dmos.tsv                                               tools/mission_data/export_mission_dmos.py
//
// Sources (RECOVERED, read from db.big / the DLC packs' vaults through assets::ChallengeDb, and from content/missions.big):
//   * challenge_global_data 555C505A36C3353A = Sk8::Challenge::tGlobalSpawnCharacterInfo[] (40 bytes: Attrib::RefSpec
//     {class 60D703C77CAB1631 livingworld_entities, key, 0}, u32 location-name pointer +24, u32 OnStartType +28 (0 Remove,
//     1 Keep, 2 AlternateLocation), u32 alternate-location pointer +32). TU3 consumers: cChallengeCharacterManager
//     AddActivityEntries 825543E0 / ReevaluateActivityPrereqs 82553DD0 (research/CHALLENGE_SIGNUP_CHARACTERS.md).
//   * livingworld_entities (vault data/db/skatercollections): Name, Model 7DFFA6187E2DE132 -> livingworld_models,
//     AnimationInfo 00367B8F33E79C43 -> livingworld_entity_animation (marquee, marquee_board, marquee_horn,
//     marquee_photographer; its IdleBasicCyc ECC7EF02769736DB = Anim::tAnimAttributes[], each starting with the clip-name
//     pointer: the idle variants RemapAnim 82E39FA8 draws from). livingworld_models: 62F7C585686F3371 = the character recipe (data/content/recipe/marquee/
//     <recipe>.xml in content/marquee.big: giovanni_reda, dan_drehobl for the entity `drehobl`, attiba_jefferson_prop ...),
//     F6897CC7B637850C = Sk8::LivingWorld::eLivingWorldModelCategory. characters_marquee: recipe 6C9F05D8DBE7A492, natural
//     stance A43E91B7F8380244.
//   * challenge_global_data SignUpIndicator -> ribbon_indicator (3297556BECB605E2): spline 8D090C8B5931547A -> ribbon_spline
//     (1AFE1B981FB92727 = the spline GUID in visual_indicators_sk82.rx2), Offset, 6C09761AE6E69545 (billboard, INFERRED),
//     style 66FC5F54E2D8B317 -> visualindicators (51573D0DA2F211E1 words 4..7 = fade / visible distances).
//   * challenge_local_data Bool 16E7E79B28332502 (IsAllowedToSpawnWithCurrentChallengeState 82556A68: while it is false the
//     other challenges' sign-up characters stay).
//   * content/missions.big data/content/missions/<group>/ Sim arenas: pegasus tDMOData 0x00EB001D (assets::parse_arena_dmos).
//
// The locators are the catalogue build's (RetailCatalogStats::locators / spots: content/global_locators and the packs'), so
// nothing is read twice. Nothing is converted, cached or written. The Python exporters are the specification of each row;
// tools/deck_viewer/retail_npcs_check.cpp compares the tables with exporter output row by row.
#pragma once
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::challenge {

// One tGlobalSpawnCharacterInfo record of a challenge (a row of signup-characters.tsv when `located`).
struct SpawnCharacter {
    std::string challenge;            // the challenge id; "" for Coach Frank in Skate School, who stands there between the challenges
    std::uint32_t index{};            // element of the challenge's record array
    std::string entity;               // livingworld_entities Name (giovanni_reda, drehobl, skate_ambassador_otl ...)
    std::uint32_t on_start_type{};    // 0 Remove, 1 Keep, 2 AlternateLocation
    std::string anim_set;             // livingworld_entity_animation collection name ("-" when the entity has none)
    std::vector<std::string> idle_clips; // that record's IdleBasicCyc variants (Anim::tAnimAttributes[]: the clip names), chain-resolved
    std::uint32_t model_category{};   // eLivingWorldModelCategory through the livingworld_models inheritance chain
    std::string district;             // the challenge's world stream ("" when it has none)
    std::string locator;              // the record's Location name ("" for the hub records)
    std::string alternate_locator;    // AlternateLocation name (the photo challenges' `<challenge>_photographer`: 24 records)
    std::array<float, 16> alternate_matrix{}; // that locator (a mission group locator), when found
    bool alternate_located = false;
    std::array<float, 16> matrix{};   // the locator, row major as stored (translation in row 3); identity when !located
    bool located = false;             // at least one global locator of that name (in the district, when there is one)
    bool unique = false;              // exactly one
    std::string model;                // livingworld_models collection name (dan_drehobl, joey_brezinksi, skate_ambassador_marquee)
    std::string recipe;               // the character recipe to build him from (marquee.big); "" when the model names none
    std::optional<bool> regular;      // characters_marquee natural stance of that recipe, when a record has it
    int package = -1;                 // DLC package index of the challenge (RetailCatalogStats::ChallengeSpot), -1 base game
};

// One row of signup-indicators.tsv.
struct SignupIndicator {
    std::string challenge, indicator, spline, style; // collection names (signup, follow ...; followarrow; smallarrow)
    std::uint64_t spline_guid{}, indicator_key{}, style_key{};
    std::array<float, 3> offset{};
    bool billboard = false;
    std::array<float, 4> graph{};     // PointNegGraphData4 words 4..7
    std::string district, locator;    // the challenge's world stream and Location locator
    std::array<float, 16> matrix{};
};

// One placed prop of a mission group (a row of mission-dmos.tsv).
struct MissionDmo {
    std::string group;                // the mission group folder, lower case
    std::string instance;             // "<sort>_DMO_<...>_<100N>"
    std::string name;                 // the authored name in full
    std::uint64_t model_id{}, guid{};
    std::uint64_t script_guid{};      // the entry's id at +0x60: the GUID the challenge scripts name the prop by (DMOs.AddDMOVolumeTester)
    std::array<float, 3> origin{};
    std::array<std::array<float, 3>, 3> axes{}; // local x, y, z axes in world space
    std::array<float, 3> aabb_min{}, aabb_max{};
};

// ==== career story ==== one entry of a challenge's Competitors list (contests, races, 1-Ups, the pro films): the
// `ai_characters` record it names and that record's character. RECOVERED (session notes contest-opponents-report.md): the
// record's inherited field 4B60FF565334CCD6 refers to a characters_marquee record, whose `recipe` is the marquee.big
// recipe; the `_contests` / `_race` suffix of the ai record only selects its skill profile.
struct Competitor {
    std::string challenge;        // the challenge id
    std::string list;             // "Competitors", or "regular team" / "goofy team" / "online" (see RetailNpcs)
    std::uint32_t index{};        // position in the list
    std::string ai_record;        // puig_contests, reynolds_race ...
    std::string name;             // the text id of the name the game shows, ID_COMMON_LUCAS_PUIG
    bool in_retail = false;       // an ai_characters record has that name; false: TU3 loads no character for it (find: ai_characters)
    std::string recipe;           // lucas_puig ...; "" when it does not resolve
    std::optional<bool> regular;  // the recipe's natural stance
    std::string district;         // the challenge's world stream
};

// ==== mission characters ==== the lists a challenge takes its AI skaters from besides Competitors (RECOVERED, TU3 8256D4F0 /
// 8256D970): with the Bool IsGVR (Goofy vs Regular: street_indu_03) both teams come from two lists of their own, the player's
// team from the one of his stance; an online game uses a third list.
inline constexpr std::uint64_t kIsGoofyVsRegular = 0x16FD5744C575EB3Full;
inline constexpr std::uint64_t kRegularTeam = 0x28A62C38AF3D1420ull;
inline constexpr std::uint64_t kGoofyTeam = 0x59256683F52EC31Eull;
inline constexpr std::uint64_t kOnlineCompetitors = 0x598056F37D38D27Aull;
// The names of such a list (or of Competitors), in list order; empty when the record has none.
std::vector<std::string> competitor_names(const assets::ChallengeDb& db, const assets::ChallengeDb::Ref& global_data, std::uint64_t list);
bool goofy_vs_regular(const assets::ChallengeDb& db, const assets::ChallengeDb::Ref& global_data);

// Every ai_characters record by its `name` field. RECOVERED (TU3 82566DF0): a list entry is compared with that field of every
// record, not with the collection's key; the last match wins and a name without a record is key 0, for which 82567B28 loads no
// character (`alex_chalmers` in the dominations' list).
std::unordered_map<std::string, assets::ChallengeDb::Ref> ai_characters(const assets::ChallengeDb& db);
// The string id of the name the HUD shows for one (RECOVERED, TU3 824FF158: ID_COMMON_LUCAS_PUIG ...); "" when it has none.
std::string ai_character_name_id(const assets::ChallengeDb::Ref& ai_character);

struct RetailNpcs {
    std::vector<Competitor> competitors;     // every challenge's Competitors (its two teams for Goofy vs Regular), challenge order
    std::vector<Competitor> online_competitors; // the lists only an online game uses
    std::vector<SpawnCharacter> characters;  // every spawn record of every challenge (located or not), challenge order
    std::vector<SpawnCharacter> leaders;     // the records of the follow_the_leaders challenges, sorted (challenge, index)
    std::vector<SignupIndicator> indicators; // challenges with an indicator spline and a sign-up locator
    std::set<std::string> keep_others;       // challenges during which the other challenges' characters stay
    std::vector<std::string> skipped_indicators; // "id: indicator (reason)" as the exporter lists them
    std::vector<std::string> warnings;       // records that did not resolve (entity, model, indicator)

    // The follow-the-leader rider of `challenge` (index 0 of its records, export_mission_leaders.py), nullptr when the
    // challenge authors none. Case-insensitive.
    const SpawnCharacter* leader(std::string_view challenge) const;
};

// `spatial`: the stats of the build_retail_catalog call made over the same `db` (its locators and challenge spots).
RetailNpcs build_retail_npcs(const assets::ChallengeDb& db, const RetailCatalogStats& spatial);

// The mission groups that have a Sim stream: content/missions.big data/content/missions/<group>, then the packs' own
// (lower case, each once, archive order).
std::vector<std::string> mission_dmo_groups(const std::filesystem::path& content_dir, const std::vector<std::filesystem::path>& dlc_bigs);
// Every tDMOData entry of one mission group's Sim stream, each unique arena once, in the stream's asset order: from
// content/missions.big, else the first DLC pack that holds the group. Empty when no archive holds it or it places nothing.
std::vector<MissionDmo> load_mission_dmos(const std::filesystem::path& content_dir, const std::vector<std::filesystem::path>& dlc_bigs,
                                          std::string_view group);

} // namespace skate3::challenge
