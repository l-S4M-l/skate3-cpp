// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== Profile load hooks (skate3/assets/save_hooks.hpp). Empty bodies are deliberate: the system that consumes the
// data does not exist in the port yet; see each declaration's comment and the component's research file before filling one in.
#include "skate3/assets/save_hooks.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <cstdio>
#include <iostream>

namespace skate3::assets::save_hooks {
namespace {
bool g_log = false;
void log(std::string_view hook, std::string_view detail) {
    if (g_log) std::cout << "SAVE_HOOK " << hook << ' ' << detail << '\n';
}
std::string hex32(std::uint32_t v) { char b[12]; std::snprintf(b, sizeof b, "%08X", v); return b; }
template <class F> void with_leaf(const ProfileSave& save, std::uint32_t group, std::uint32_t tag, std::string_view name, F f) {
    const auto* leaf = save.leaf(group, tag);
    if (!leaf) return;
    try { f(*leaf); } catch (const std::exception& e) { log(name, std::string("unreadable: ") + e.what()); }
}
} // namespace

void set_save_hook_log(bool on) { g_log = on; }

void on_unlocks(const NativeUnlockChunk& c) { log("unlocks", std::to_string(c.active_count) + " granted (applied by main.cpp)"); }

void on_skaters(const CacBackEndData& d) {
    std::string slots;
    for (std::size_t s = 0; s < d.records.size(); ++s)
        if (d.records[s]) slots += ' ' + std::to_string(s) + (d.records[s]->unparsed.empty() ? "" : "(kept raw)");
    int graphics = 0;
    for (const auto& g : d.graphics) graphics += g.length ? 1 : 0;
    log("skaters", "slots" + (slots.empty() ? std::string(" none") : slots) + ", " + std::to_string(graphics) +
                       " cached online graphics (slot 0 applied by Edit Skater; slots 1..4 and the graphics: no port system)");
}

void on_settings(const SaveSettings& s, GameSettings* into) {
    log("settings", "difficulty " + std::to_string(s.difficulty) + ", camera " + std::to_string(s.camera_height) +
                        (into ? " (applied; difficulty stays the physics mode in use)" : " (no settings target)"));
    if (!into) return;
    auto& g = *into;
    g.sfx_volume = s.sfx_volume;
    g.dialog_volume = s.dialogue_volume;
    g.music_volume = s.music_volume;
    g.subtitles = s.subtitles;
    g.minimap = s.mini_map;
    g.trick_analyzer = s.trick_analyzer;
    g.manual_meter = s.manual_meter;
    g.vibration = s.vibration;
    g.hud = s.hud;
    g.cameraman = s.cam_man;
    g.units = s.units;
    g.hom_mode = s.hom_mode;
    g.camera_angle = s.camera_height;
    g.invert_y = s.invert_y;
    g.invert_x = s.invert_x;
    g.auto_sign_in = s.auto_sign_in;
    g.grind_transparency = s.grind_transparency;
    g.skatefeed = {s.feed_bootflow, s.feed_chyron, s.feed_incoming, s.feed_outgoing, s.feed_status};
}
void on_profile_data(const SaveProfileData& p) { log("profile_data", "name \"" + p.name.text() + "\" (no port system: not applied)"); }
void on_music_player(const SaveMusicPlayer& m, GameSettings* into) {
    std::vector<std::uint32_t> ids;
    for (const auto id : m.songs) if (id) ids.push_back(id);
    log("music_player", "mode " + std::to_string(m.mode) + ", " + std::to_string(m.count) + " of " + std::to_string(ids.size()) +
                        " songs enabled, song index " + std::to_string(m.song_index) + " (applied: mode and playlist)");
    if (!into) return;
    if (m.mode >= 0 && m.mode <= 2) into->music_mode = m.mode;
    if (!ids.empty()) { // the music system checks it against the soundtrack and falls back to the default when it differs
        into->music_playlist = std::move(ids);
        into->music_count = std::clamp(m.count, 1, static_cast<int>(into->music_playlist.size()));
        into->music_song_index = std::clamp(m.song_index, 0, static_cast<int>(into->music_playlist.size()) - 1);
    }
}
void on_god_hand(const SaveGodHand&) { log("god_hand", "8 bytes (consumer NF: not applied)"); }
void on_online(const SaveOnline& o) { log("online", "flags " + std::to_string(o.flags) + " (inert offline)"); }
void on_stats(const SaveStats& s) {
    log("stats", std::to_string(s.statistics.size()) + " statistics, " + std::to_string(s.personal_bests.size()) + " personal bests, " +
                     std::to_string(s.tricks.size()) + " trick counters (ProfileSave stats backend)");
}
void on_dynamic_objects(const SaveDynamicObjects& d) {
    log("dynamic_objects", std::to_string(d.locators.size()) + " moved objects (no living-world persistence: not applied)");
}
void on_challenge_hulls(const SaveChallengeHulls& h) {
    log("challenge_hulls", std::to_string(h.states().size()) + " hull states (no port system: not applied)");
}
void on_challenge_discovery(const SaveChallengeDiscovery& d) {
    std::size_t found = 0;
    for (const auto& e : d.entries) found += e.first ? 1 : 0;
    log("challenge_discovery", std::to_string(found) + " discovered challenges (no port system: not applied)");
}
void on_challenge_status(const NativeChallengeStatusChunk& c) {
    std::size_t scores = 0;
    for (const auto& s : c.scores) scores += s.challenge_id ? 1 : 0;
    log("challenge_status", std::to_string(scores) + " challenge scores (lists applied by career_save.hpp; scores: no port system)");
}

void on_observatory_actions(const SaveObservatoryActions& a) {
    const auto count = [](const auto& ids) { return std::count_if(ids.begin(), ids.end(), [](std::uint64_t id) { return id != 0; }); };
    log("observatory_actions", std::to_string(count(a.pending)) + " pending, " + std::to_string(count(a.fired)) + " fired (applied by career_save.hpp)");
}
void on_career_rewards(const SaveRewardData& r) {
    log("career_rewards", std::to_string(r.total_board_sales()) + " board sales, cash " + std::to_string(r.cash) + " (no career economy: not applied)");
}
void on_shared_vars(const SaveSharedVars& v) {
    std::size_t set = 0;
    const auto flags = v.flags();
    for (const auto& f : flags) set += f.second ? 1 : 0;
    log("shared_vars", std::to_string(set) + " of " + std::to_string(flags.size()) + " progression flags set (no stategraphs: not applied)");
}
void on_team_data(const SaveTeamData& t) {
    int active = 0;
    for (const auto& m : t.members) active += m.active ? 1 : 0;
    log("team_data", "\"" + SaveTeamData::text(t.name) + "\", " + std::to_string(active) + " active members (name / logo / player applied by the team screen)");
}
void on_team_brand(const SaveTeamBrand& b) {
    int bits = 0;
    for (unsigned n = 0; n < 512; ++n) bits += b.test(n) ? 1 : 0;
    log("team_brand", std::to_string(bits) + " brand assets unlocked (not applied)");
}
void on_reward_tracker(const SaveRewardTracker&) { log("reward_tracker", "(not applied)"); }
void on_player_time(const SavePlayerTime& p) {
    log("player_time", std::to_string(p.pairs.empty() ? 0u : p.pairs[0].seconds) + " s played (not applied)");
}
void on_progression_location(const SaveProgressionLocation& l) { log("progression_location", "\"" + l.text() + "\" (not applied)"); }

void on_saved_parks(const ContentContainer&, const std::vector<SavedParkInfo>& infos, const std::vector<SavedPark>& parks) {
    std::string names;
    for (const auto& i : infos) names += (names.empty() ? "" : ", ") + ('"' + i.name + '"');
    log("saved_parks", std::to_string(parks.size()) + " parks (" + names + ") (the port's My Parks has its own files: not applied)");
}
void on_saved_replays(const ContentContainer&, const std::vector<ReplayInfo>& infos) {
    log("saved_replays", std::to_string(infos.size()) + " replays (no TU3 replay playback: not applied)");
}
void on_saved_photos(const ContentContainer& c) {
    log(c.kind == ContentKind::career_photo ? "saved_career_photos" : "saved_photos", std::to_string(c.ids.size()) + " photos (not applied)");
}
void apply_content_saves(const std::filesystem::path& dir) {
    std::error_code ec;
    for (skate3::io::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const auto u8 = it->path().filename().u8string(); // string() throws on names outside the code page
        const std::string name(reinterpret_cast<const char*>(u8.data()), u8.size());
        const auto kind = content_kind_of(name);
        if (!kind) continue;
        try {
            const auto c = ContentContainer::open(dir / it->path().filename(), *kind);
            if (*kind == ContentKind::park) {
                std::vector<SavedParkInfo> infos;
                std::vector<SavedPark> parks;
                for (std::size_t i = 0; i < c.ids.size(); ++i) try {
                    auto park = parse_saved_park(c.read(c.ids[i], 'B'));
                    infos.push_back(read_saved_park_info(c.record(i)));
                    parks.push_back(std::move(park));
                } catch (const std::exception& e) { log("saved_parks", "park " + std::to_string(c.ids[i]) + " unreadable: " + e.what()); }
                on_saved_parks(c, infos, parks);
            } else if (*kind == ContentKind::replay) {
                std::vector<ReplayInfo> infos;
                for (std::size_t i = 0; i < c.ids.size(); ++i) infos.push_back(read_replay_info(c.record(i)));
                on_saved_replays(c, infos);
            } else on_saved_photos(c);
        } catch (const std::exception& e) { log("content", name + " unreadable: " + e.what()); }
    }
}

StartupProfile read_startup_profile(const ProfileSave& save) {
    StartupProfile p;
    if (const auto* settings = save.leaf(save_tag::profile_group, kSaveSettingsTag)) {
        const auto s = decode_save_settings(*settings);
        p.difficulty = s.difficulty;
        p.camera_height = s.camera_height;
    }
    if (const auto* data = save.leaf(save_tag::profile_group, kSaveProfileDataTag)) {
        const auto d = decode_save_profile_data(*data);
        p.new_profile = d.new_profile != 0;
        p.player_name = d.name.text();
    }
    if (const auto team = read_team(save)) {
        p.team_name = team->team_name;
        p.team_logo = team->logo;
        if (p.player_name.empty()) p.player_name = team->player_name;
    }
    return p;
}
void write_startup_profile(const StartupProfile& p, ProfileSave& save) {
    bool changed = false;
    {
        auto& leaf = save.ensure_component(save_tag::profile_group, kSaveSettingsTag, 13);
        const auto before = leaf.tuples;
        SaveSettings s = before.empty() ? SaveSettings{} : decode_save_settings(leaf);
        s.difficulty = p.difficulty;
        s.camera_height = p.camera_height;
        encode_save_settings(s, leaf);
        changed = leaf.tuples != before;
    }
    {
        auto& leaf = save.ensure_component(save_tag::profile_group, kSaveProfileDataTag, 5);
        const auto before = leaf.tuples;
        SaveProfileData d = before.empty() ? SaveProfileData{} : decode_save_profile_data(leaf);
        if (before.empty()) d.name.set("PLAYER 1"); // Reset 825009F0's name, replaced below when the player typed one
        d.new_profile = p.new_profile ? 1 : 0;
        if (!p.player_name.empty()) d.name.set(p.player_name);
        encode_save_profile_data(d, leaf);
        changed = changed || leaf.tuples != before;
    }
    if (changed) save.mark_dirty();
    if (!p.team_name.empty() || p.team_logo) {
        auto team = read_team(save).value_or(TeamProfile{});
        if (!p.team_name.empty()) team.team_name = p.team_name;
        if (p.team_logo) team.logo = p.team_logo;
        if (!p.player_name.empty()) team.player_name = p.player_name;
        collect_team(team, save);
    }
}

std::optional<TeamProfile> read_team(const ProfileSave& save) {
    const auto* team = save.leaf(save_tag::career_group, kSaveTeamDataTag);
    if (!team) return std::nullopt;
    const auto t = decode_save_team_data(*team);
    // The player's name is ProfileData's only: TeamData member record m holds TEAMMATE m+1's name (TU3 GetSelectedTeammateData
    // 825C38F0: index 0 = the profile name, index t = record t-1; 146 of 148 real saves: records 0..3 = the four teammates,
    // research/CALL_SKATER.md), so record 0 is not read as the player's.
    TeamProfile p{SaveTeamData::text(t.name), std::string(), t.logo};
    if (const auto* data = save.leaf(save_tag::profile_group, kSaveProfileDataTag))
        if (const auto name = decode_save_profile_data(*data).name.text(); !name.empty()) p.player_name = name;
    return p;
}
std::optional<SaveTeamData::Slot> read_team_slot(const ProfileSave& save, unsigned slot) {
    const auto* team = save.leaf(save_tag::career_group, kSaveTeamDataTag);
    if (!team || slot >= SaveTeamData{}.slots.size()) return std::nullopt;
    return decode_save_team_data(*team).slots[slot];
}
void collect_team_slot(unsigned slot, const SaveTeamData::Slot& value, ProfileSave& save) {
    if (slot >= SaveTeamData{}.slots.size()) return;
    auto& team = save.ensure_component(save_tag::career_group, kSaveTeamDataTag, 8);
    const auto before = team.tuples;
    SaveTeamData t;
    if (!before.empty()) t = decode_save_team_data(team);
    else { // ctor 827CB248 + the new-career reset 827CACF8 (as collect_team)
        for (auto& m : t.members) SaveTeamData::set_text(m.name, "Teammate");
        t.members[0].active = 1;
    }
    t.slots[slot] = value;
    encode_save_team_data(t, team);
    if (team.tuples != before) save.mark_dirty();
}
void collect_team(const TeamProfile& p, ProfileSave& save) {
    bool changed = false;
    auto& team = save.ensure_component(save_tag::career_group, kSaveTeamDataTag, 8);
    {
        const auto before = team.tuples;
        SaveTeamData t;
        if (!before.empty()) t = decode_save_team_data(team);
        else { // ctor 827CB248 + the new-career reset 827CACF8: members "Teammate", only the player active
            for (auto& m : t.members) SaveTeamData::set_text(m.name, "Teammate");
            t.members[0].active = 1;
        }
        SaveTeamData::set_text(t.name, p.team_name);
        if (p.logo) t.logo = p.logo;
        // (the player's name goes to ProfileData below, never to member record 0: that is teammate 1's name)
        encode_save_team_data(t, team);
        changed = team.tuples != before;
    }
    if (!p.player_name.empty()) {
        auto& data = save.ensure_component(save_tag::profile_group, kSaveProfileDataTag, 5);
        const auto before = data.tuples;
        SaveProfileData d;
        if (!before.empty()) d = decode_save_profile_data(data);
        d.name.set(p.player_name);
        encode_save_profile_data(d, data);
        changed = changed || data.tuples != before;
    }
    if (changed) save.mark_dirty();
}

void apply_profile_save(const ProfileSave& save, const PortTargets& targets) {
    using namespace save_tag;
    try { if (const auto u = save.unlocks()) on_unlocks(*u); } catch (const std::exception& e) { log("unlocks", std::string("unreadable: ") + e.what()); }
    try { if (const auto c = save.skaters()) on_skaters(*c); } catch (const std::exception& e) { log("skaters", std::string("unreadable: ") + e.what()); }
    with_leaf(save, profile_group, kSaveSettingsTag, "settings", [&](const MemcardChunk& l) { on_settings(decode_save_settings(l), targets.settings); });
    with_leaf(save, profile_group, kSaveProfileDataTag, "profile_data", [&](const MemcardChunk& l) { on_profile_data(decode_save_profile_data(l)); });
    with_leaf(save, profile_group, kSaveMusicPlayerTag, "music_player", [&](const MemcardChunk& l) { on_music_player(decode_save_music_player(l), targets.settings); });
    with_leaf(save, profile_group, kSaveGodHandTag, "god_hand", [&](const MemcardChunk& l) { on_god_hand(decode_save_god_hand(l)); });
    with_leaf(save, online_group, kSaveOnlineTag, "online", [&](const MemcardChunk& l) { on_online(decode_save_online(l)); });
    with_leaf(save, stats_group, kSaveStatsTag, "stats", [&](const MemcardChunk& l) { on_stats(decode_save_stats(l)); });
    with_leaf(save, dynamic_objects_group, kSaveDynamicObjectsTag, "dynamic_objects", [&](const MemcardChunk& l) { on_dynamic_objects(decode_save_dynamic_objects(l)); });
    with_leaf(save, challenge_group, kSaveChallengeHullsTag, "challenge_hulls", [&](const MemcardChunk& l) { on_challenge_hulls(decode_save_challenge_hulls(l)); });
    with_leaf(save, challenge_group, kSaveChallengeDiscoveryTag, "challenge_discovery", [&](const MemcardChunk& l) { on_challenge_discovery(decode_save_challenge_discovery(l)); });
    with_leaf(save, career_group, kSaveObservatoryActionsTag, "observatory_actions", [&](const MemcardChunk& l) { on_observatory_actions(decode_save_observatory_actions(l)); });
    try { if (const auto c = save.challenge_status()) on_challenge_status(*c); } catch (const std::exception& e) { log("challenge_status", std::string("unreadable: ") + e.what()); }
    with_leaf(save, career_group, kSaveRewardDataTag, "career_rewards", [&](const MemcardChunk& l) { on_career_rewards(decode_save_reward_data(l)); });
    with_leaf(save, career_group, kSaveSharedVarsTag, "shared_vars", [&](const MemcardChunk& l) { on_shared_vars(decode_save_shared_vars(l)); });
    with_leaf(save, career_group, kSaveTeamDataTag, "team_data", [&](const MemcardChunk& l) { on_team_data(decode_save_team_data(l)); });
    with_leaf(save, career_group, kSaveTeamBrandTag, "team_brand", [&](const MemcardChunk& l) { on_team_brand(decode_save_team_brand(l)); });
    with_leaf(save, career_group, kSaveRewardTrackerTag, "reward_tracker", [&](const MemcardChunk& l) { on_reward_tracker(decode_save_reward_tracker(l)); });
    with_leaf(save, career_group, kSavePlayerTimeTag, "player_time", [&](const MemcardChunk& l) { on_player_time(decode_save_player_time(l)); });
    with_leaf(save, career_group, kSaveProgressionLocationTag, "progression_location", [&](const MemcardChunk& l) { on_progression_location(decode_save_progression_location(l)); });
    // every component without a typed codec yet: kept byte for byte, listed so the gaps are visible
    for (const auto& group : save.save().root.children)
        for (const auto& leaf : group.children)
            if (const auto* info = save_component_info(leaf.tag); !info || info->status == SaveComponentInfo::Status::raw)
                log("raw", std::to_string(leaf.tuples.size()) + " fields, tag " + hex32(leaf.tag) + (info ? " " + std::string(info->name) : std::string()));
}

void collect_settings(const GameSettings& g, ProfileSave& save) {
    auto& leaf = save.ensure_component(save_tag::profile_group, kSaveSettingsTag, 13);
    const auto before = leaf.tuples;
    SaveSettings s;
    if (!before.empty()) try {
        s = decode_save_settings(leaf);
    } catch (const std::exception& e) { // another build's layout (save_hooks.hpp): leave the game's bytes alone
        log("settings", std::string("not written (") + e.what() + ")");
        return;
    }
    s.sfx_volume = g.sfx_volume;
    s.dialogue_volume = g.dialog_volume;
    s.music_volume = g.music_volume;
    s.subtitles = g.subtitles;
    s.mini_map = g.minimap;
    s.trick_analyzer = g.trick_analyzer;
    s.manual_meter = g.manual_meter;
    s.vibration = g.vibration;
    s.hud = g.hud;
    s.cam_man = g.cameraman;
    s.units = g.units;
    s.difficulty = g.difficulty;
    s.hom_mode = g.hom_mode;
    s.camera_height = g.camera_angle;
    s.invert_y = g.invert_y;
    s.invert_x = g.invert_x;
    s.auto_sign_in = g.auto_sign_in;
    s.grind_transparency = g.grind_transparency;
    s.feed_bootflow = g.skatefeed[0];
    s.feed_chyron = g.skatefeed[1];
    s.feed_incoming = g.skatefeed[2];
    s.feed_outgoing = g.skatefeed[3];
    s.feed_status = g.skatefeed[4];
    encode_save_settings(s, leaf);
    bool changed = leaf.tuples != before;
    // MusicPlayer: the mode and the playlist, in a leaf the game wrote
    if (auto* music = const_cast<MemcardChunk*>(save.leaf(save_tag::profile_group, kSaveMusicPlayerTag))) {
        auto m = decode_save_music_player(*music);
        auto next = m;
        next.mode = g.music_mode;
        if (!g.music_playlist.empty() && g.music_playlist.size() <= next.songs.size()) { // the playlist the Music Player edits
            next.songs.fill(0);
            std::copy(g.music_playlist.begin(), g.music_playlist.end(), next.songs.begin());
            next.count = g.music_count;
            next.song_index = g.music_song_index;
        }
        if (next.mode != m.mode || next.songs != m.songs || next.count != m.count || next.song_index != m.song_index) {
            encode_save_music_player(next, *music);
            changed = true;
        }
    }
    if (changed) save.mark_dirty();
}

} // namespace skate3::assets::save_hooks
