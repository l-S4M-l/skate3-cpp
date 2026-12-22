// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== saves ==== Where a loaded save's data goes, one documented function per profile component (research/SAVE_FORMAT.md).
//
// How it works:
//   * ProfileSave reads SKATER.P; apply_profile_save() decodes every component it has a typed codec for and calls that
//     component's on_* hook below with the parsed struct.
//   * A hook the port already has a system for applies the data there (the targets in PortTargets), or names who applies it.
//   * A hook for a system the port does NOT run yet is an empty function on purpose: the data arrives parsed and documented,
//     so whoever implements the system fills the body in, and adds the matching collect_* that writes the system's state back
//     (the pattern: collect_settings). Until then the component is written back unchanged (ProfileSave keeps every byte it
//     does not rewrite), so a save from the game loses nothing by passing through the port.
//   * Each hook's comment says what the component is, what TU3 does with it on load (with addresses) and where its full field
//     table is. Keep it that way when filling one in.
//
// The hooks run on the main thread once per profile load, before the first scene uses the data; set_save_hook_log(true) prints
// one line per hook (SAVE_HOOK ...), the default for diagnostics runs. A component that does not decode is reported
// (SAVE_HOOK <name> unreadable: ...) and skipped; its bytes are still written back as read.
#include "skate3/assets/content_save.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/save_cac.hpp"
#include "skate3/assets/save_components.hpp"

namespace skate3::assets::save_hooks {

void set_save_hook_log(bool);

// The port systems a loaded profile is applied to (nullptr: not running here, the hook only logs).
struct PortTargets {
    GameSettings* settings = nullptr; // the pause menu's settings block (main.cpp: menu_options.settings)
};
// Decodes every typed component of `save` and calls its hook. Components without a codec yet are listed (SAVE_HOOK raw ...).
void apply_profile_save(const ProfileSave& save, const PortTargets& targets = {});

// ------------------------------------------------------------------ unlocks (group 0xA87DCAF2, after the version group)
// UnlockablesBackEnd::Data (0xDC90B828 v1; SaveData 0x82505150, LoadData 0x82505000): granted unlockables as {category,
// FNV-1 name hash, flag}. Applied by main.cpp (session.saved_unlocks -> Free Play roster), so this hook only logs.
void on_unlocks(const NativeUnlockChunk&);

// ------------------------------------------------------------------ skaters (group 0x00009946, SAVE_SKATER_TEAM_GRAPHICS.md 2)
// CACBackEnd::Data (0x631BF1BC v8; LoadData 0x82519878): the five Create-A-Skater records and four cached online graphics.
// Slot 0 is the player's skater: CasSession (create_skater.hpp) loads it into Edit Skater and writes it back on Finish, so this
// hook only logs. Slots 1..4 (the other team members, I) and the cached graphics have no port system yet: a team screen would
// show their thumbnails (CacRecordData::thumbnail, JPEG) and the gameplay loader could take any slot (PlayerLoaderImpl takes a
// record index); the graphics are RW4 DXT5 256 x 256 textures for stamps whose path is their URL (section 2.10).
void on_skaters(const CacBackEndData&);

// ------------------------------------------------------------------ profile (group 0xE9F3BBB9, SAVE_PROFILE_AND_CONTAINER.md 4.2)
// ProfileBackEnd::Settings (0xB769659D v13; LoadSettings 0x824FFD10): the Options block. Applied to targets.settings (the
// pause menu's Game Settings / On Screen Help / Music Player block) except difficulty, which the port takes from the physics
// mode it was started with (--physics-mode; main.cpp writes that mode back through collect_settings). TU3 also posts the
// vibration flag (message 0xB40F549C) and the video calibration (0x1AC27549) after load: no port consumer yet.
void on_settings(const SaveSettings&, GameSettings* into);
// ProfileBackEnd::ProfileData (0x900625F7 v5; LoadProfileData 0x82500108): profile name and nickname, the new-profile flag,
// first-run flags, online user id. TU3: SetProfileName 0x82500BC8 (name -> PlayersBackEnd::UpdatePlayerName, front-end text
// GetProfileName 0x825A5528). The port has no profile name, sign-in or new-profile flow yet: empty.
void on_profile_data(const SaveProfileData&);
// ProfileBackEnd::MusicPlayer (0x942814DA v3; LoadMusicPlayer 0x82500310): music mode (applied to targets.settings->music_mode)
// and the playlist (song ids in order, count, song index; MusicPlayerCmdTranslator::GetPlaylist 0x825ACC80), applied to
// targets.settings->music_playlist / music_count / music_song_index (the Music Player screen and the music system).
void on_music_player(const SaveMusicPlayer&, GameSettings* into);
// ProfileBackEnd::GodHandSettings (0xB3332152 v2): 8 bytes from the front-end camera routine sub_825CB440; consumer NF. Empty.
void on_god_hand(const SaveGodHand&);
// online (0xBDF5EEA4 v1; LoadData 0x82506B38): the online back end's flag word (bits NF). Inert offline: empty.
void on_online(const SaveOnline&);

// ------------------------------------------------------------------ statistics (group 0xF20E404A, SAVE_SKATER_TEAM_GRAPHICS.md 4)
// StatsBackEnd::Data (0x128302A4 v21; Load 0x8250ED50): 65 career counters, 13 DMO accumulators, 35 personal bests, 52 object
// move times, bail totals, ten Hall of Meat records, 332 trick counter triples. TU3 shows them on the pause menu's Statistics
// pages and raises personal bests in UpdatePersonalBests 0x8250EB78. ProfileSave owns the live stats backend and collects
// the dirty fields before saving. This hook reports the loaded component.
void on_stats(const SaveStats&);

// ------------------------------------------------------------------ world (group 0x1CF68BAE, same doc section 5)
// DynamicObjectsBackEnd::Data (0x42159EA4 v4; Load 0x82510520): up to 512 moved / knocked world objects (locator id, model id,
// current and initial transform; read_dynamic_locator). TU3 calls LWDynamicObjectLocatorMan::AddLocatorToPersistence per
// record, then RecreateStreamedLocators, so objects stay where the player left them. The port's living world has no locator
// persistence yet, so this hook only logs; the open-world spawner's props (FE state 55) are the records whose model is a skate.Park
// DMO: viewer/examples/world_spawner_host.hpp reads them per map at load and rewrites them on every change (the other records are
// written back as read).
void on_dynamic_objects(const SaveDynamicObjects&);

// ------------------------------------------------------------------ challenge system (group 0x34DD3DFD, same doc section 6)
// cChallengeDynamicHullManager::Data (0xAD4FAB48 v3; LoadData 0x82D51F80 -> UnpackHullStates 0x82D52238): hull-name hash ->
// state, the challenge trigger volumes' overrides. The port's challenge map has no hull states: empty.
void on_challenge_hulls(const SaveChallengeHulls&);
// cChallengeDiscoveryManager (0x5F4CAD58 v1; Load sub_8255C580): challenge id -> state (I: 2 discovered, 1 seen), what the map
// shows as found. The port's challenge map shows every challenge: empty.
void on_challenge_discovery(const SaveChallengeDiscovery&);

// ------------------------------------------------------------------ career (group 0x710A6B95 = ProgressionManager, SAVE_CAREER.md)
// Every id below is a 64-bit Attrib collection key = attrib_hash64(collection name) (attrib_vlt.hpp), so the port maps an id to
// its mission / action / logo by hashing the names it already has. Section 6.2 of SAVE_CAREER.md says, per hook, what TU3 does
// with the data and how the port's systems should take it; ids the port cannot resolve (DLC) must be carried through unchanged.
//
// Observatory::ActionData (0x3EBBFCEB v0; load 82C1BDF8): progression_action ids, pending (triggers not met) and fired
// (persistent actions that ran). TU3 restores both in file order; on SetFlags(4) 827CCFA0 it re-activates every persistent
// action not fired (827CEA60) and re-evaluates the pending ones (trigger kinds 0..5, SAVE_CAREER.md 3.1). Applied, with the
// challenge status below, by viewer/examples/career_save.hpp (main.cpp: missions::CareerProgression Snapshot::actions <- pending,
// Snapshot::fired <- fired, written back whenever the port's career changes), so this hook only logs.
void on_observatory_actions(const SaveObservatoryActions&);
// Observatory::ChallengeStatusData (0xCF5EA754 v3; Save 0x82C1CF98, Load 0x82C1D260): active, tier 0 / tier 1 completed, online
// bonus paid, best scores (f32: seconds or points), unseen ("NEW"). The loader front-inserts, so each load reverses every list.
// Applied by career_save.hpp (available <- active, completed <- tier 0 + tier 1; port completions written into tier 0). The
// scores, online-bonus and NEW lists have no port system and stay as read. This hook only logs.
void on_challenge_status(const NativeChallengeStatusChunk&);
// Observatory::RewardData (0xCFA69F92 v1): four board-sales buckets (their sum unlocks six achievements at 15k .. 1M and drives
// trigger kind 0) and the cash balance / lifetime cash (shop, trigger kinds 4 / 5). The port has no career economy: empty.
void on_career_rewards(const SaveRewardData&);
// cObservatoryStategraphEvaluator::Data (0x51B2EBB6 v1): the Lua SharedVars table of the progression stategraphs, booleans such
// as CompletedFirstFTL / CompletedBasicSchool (SAVE_CAREER.md 3.6 maps each flag to the challenge it stands for). The
// career host loads and saves them (career_story_load_flags in the deck viewer): log only.
void on_shared_vars(const SaveSharedVars&);
// Progression::TeamData (0xA3BDD9CF v8; load 827CB0E0): team name, logo key, five members, photo / poster textures. The team
// name, logo and the player's name are applied by the Edit Skaters team screen (read_team / collect_team below), so this hook
// only logs; the teammates and textures have no port system (the slots are DXT1 / A8R8G8B8 128 x 256 images).
void on_team_data(const SaveTeamData&);
// Progression::TeamBrandManagerData (0x8862C6F1 v0): 512 bits of unlocked team-brand assets (challenge_team_brand BitIndex;
// drawn when the bit or the asset's always-visible flag is set). The port shows every logo: empty.
void on_team_brand(const SaveTeamBrand&);
// Progression::RewardTracker (0x7D79549F v0): pending reward-speech popups (zero in every sample). Empty.
void on_reward_tracker(const SaveRewardTracker&);
// Progression::PlayerTimeManager (0x039F1665 v1): play-time telemetry; TU3 counts one more session per load. Empty.
void on_player_time(const SavePlayerTime&);
// Progression::Data (0x40DD4CE8 v2): the current world location (district key + locator name) TU3 starts the career at
// (sGameInfo +0x30 / +0x40, world-load state 8271BF50). The port starts where its launcher says: empty.
void on_progression_location(const SaveProgressionLocation&);

// The Edit Skaters team screen's saved state (TeamManagementScreen): the team name and logo (TeamData) and the player's name
// (ProfileData's profile name; TeamData member record 0 is teammate 1's name, not the player's).
struct TeamProfile {
    std::string team_name, player_name;
    std::uint64_t logo = 0;                          // challenge_team_logos key (attrib_hash64(logo name))
};
std::optional<TeamProfile> read_team(const ProfileSave&); // nullopt: the save has no TeamData
// Writes them into TeamData / ProfileData (creating the leaves with TU3's defaults when missing); dirty only on a change.
void collect_team(const TeamProfile&, ProfileSave&);
// ==== skater photo ==== TeamData texture slot `slot` (2 x member + 1 = that teammate's A8R8G8B8 photo, research/CAS_SKATER_PHOTO.md):
// read (nullopt without TeamData) and written as TU3's TeamManager 827CB700 / 827CBC80 copies a finished photo into it (the leaf is
// created with TU3's defaults when missing; dirty only on a change).
std::optional<SaveTeamData::Slot> read_team_slot(const ProfileSave&, unsigned slot);
void collect_team_slot(unsigned slot, const SaveTeamData::Slot&, ProfileSave&);

// ------------------------------------------------------------------ startup / new career (research/NEW_CAREER_PROFILE_SETUP.md)
// What the first-run flow asks, and the SKATER.P field TU3 keeps each answer in, so the startup screens (welcome_setup.hpp, the
// team screens) read and write the real save:
//   new_profile    ProfileData mNewProfile (+104): 1 on a new profile, cleared once the game root flow starts
//                  (StateGameRootFlow::EnterImpl 8270ACD0); a save without ProfileData (the port's skeleton) counts as new
//   difficulty     Settings +180 (0 Easy, 1 Normal, 2 Hardcore): the welcome difficulty handler 82609D38
//   camera_height  Settings +188 (0 low, 1 high): the welcome camera handler 82609BA0
//   player_name    ProfileData name (+40): keyboard callback 82710760 -> Reset 825009F0 -> SetProfileName 82500BC8 (at most 31
//                  characters; also written as team member 0's name)
//   team_name, team_logo   Progression::TeamData name (16 characters) and challenge_team_logos key (attrib_hash64(logo name));
//                  SelectLogo 825C3C48 -> 826524B8
// The skater itself is Edit Skater's (CasSession), the career progress career_save.hpp's. Note: main.cpp writes the physics mode in
// use as the difficulty whenever the settings change (collect_settings), so a startup that picks a difficulty also switches the
// physics mode (Play Mode), or the next settings write puts the running mode back.
struct StartupProfile {
    bool new_profile = true;
    int difficulty = 1, camera_height = 0;
    std::string player_name, team_name;
    std::uint64_t team_logo = 0;   // 0 = keep the save's logo
};
StartupProfile read_startup_profile(const ProfileSave&); // TU3's defaults for a missing leaf
// Writes those fields (creating the leaves with TU3's defaults when missing; every other field stays); dirty only on a change.
// The caller then calls ProfileSave::write().
void write_startup_profile(const StartupProfile&, ProfileSave&);

// ------------------------------------------------------------------ content saves (research/SAVE_PHOTOS_REPLAYS_PARKS.md)
// Opens every content container in a profile folder (Xbox package files or folders whose name contains PHOTO_SKATER,
// CFOTO_SKATER, REPLY_SKATER or SPARK_SKATER, PS3 BLUS30464-* folders included; content_save.hpp) and calls the hooks below.
// Read only: the port writes none of these yet.
void apply_content_saves(const std::filesystem::path& profile_dir);
// skate.Parks (SPARK): one SavedParkInfo (DDATA) and SavedPark (.B body) per saved park, in INDEX order; container.read(id, 'H')
// + content_thumbnail gives the 160 x 90 browser JPEG. TU3: My Parks lists them (CommonBrowser), A loads the body (0x82520698),
// re-hashes the block, travels to the template world and instantiates the terrain / DMOs (sub_82514318). The port's My Parks lists
// its own private/parks/<map>.name / .layout. To use these: pick the map from template_id, then each terrain piece is
// private/parks/objects/<arena_from_saved(asset) as hex>.skate at position + rotation (the port's layout keeps yaw only), merged
// with assets::merge_skate_object; objects are DMOs. Empty.
void on_saved_parks(const ContentContainer&, const std::vector<SavedParkInfo>&, const std::vector<SavedPark>&);
// Replays (REPLY): one ReplayInfo (DDATA: id, length, district key) per replay. The 15 MB bodies are read on demand
// (container.read(id, 'B'), parse_replay_header): the preamble (park, position, world, trim, recipes, ICE tracks) is parsed; the
// frame stream is TU3's DataMan tracker dump (records NF), which the port's replay recorder does not use. Empty.
void on_saved_replays(const ContentContainer&, const std::vector<ReplayInfo>&);
// Photos (PHOTO from the replay editor, CFOTO career photos): container.ids; bodies on demand (parse_photo_body: the JPEG, and for
// CFOTO the 512 x 256 DXT1 texture). The port's My Photos shows nothing yet. Empty.
void on_saved_photos(const ContentContainer&);

// ------------------------------------------------------------------ write direction
// The port's settings into the profile: Settings (every field GameSettings has; unknown bytes, SFX pack, video calibration
// kept) and MusicPlayer's mode. Creates the leaves (v13 / v3 defaults) in a profile that has none. Marks the save dirty only
// when a stored value changes.
void collect_settings(const GameSettings&, ProfileSave&);

} // namespace skate3::assets::save_hooks
