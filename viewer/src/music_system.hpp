#pragma once
// Sk8::Audio::MusicSystem / MusicCore port: what music plays, when, and how loud (TU3; full notes in
// research/SOUND_PROGRESS.md "Music" and the research note it links).
//
// RECOVERED (TU3, partial-symbol IDB):
//  * Three PathFinder projects (path_mpf.hpp); this file runs the ipod one (track 0x14000001, the 46 licensed songs).
//    Song k (1-based static IPOD list order, the PATH named value `ipod`) = the k-th start marker of section 1
//    (event 0x16D750: `ipodsection` = 1 + BRANCHTO); its 30 sample nodes play back to back to the end marker.
//  * The static lists come from the exe: IPOD ids 8302E108 / names 8302E048 (47 entries, index 0 IPOD_INVALID),
//    read from the TU3 image (private/menu/tu3-mapped.bin, tools/prepare_tu3.py).
//  * Default mode from the profile mode (MusicPlayerManager::SwitchMusicMode 825E4A60): 0 Off -> NONE + ALL_PAUSE,
//    1 World -> ENVIRONMENT (state 4, default free-skate playlist aud_playlists `ipod_playlist`), 2 MusicPlayer ->
//    the player state 7 (the player's playlist, song by song).
//  * ChooseSong 82499B68: one history per playlist (64 played bits); songs not in the Music Player's enabled
//    playlist count as played (never chosen); SHUFFLE = uniform among unplayed, ORDERED = (current + 1) % N,
//    SHUFFLESTART = random first pick then sequential; all played -> history reset.
//  * Song end: the track stops at the end marker; the state handler chooses the next song (state 4) or asks the
//    player for the next id (state 7, UpdateIPodState 8249C6D8).
//  * FE triggers (FrontEndTrigger 82499468): Replay / Loading -> ALL_PAUSE, Off -> ALL_RETURN, CAC / PauseMenu /
//    InGame -> resume. PAUSE = pitch multiplier to 0 over GetPitchRampTime (aud_music 0.6 s, linear; "tape stop"),
//    RESUME = back to 1.0 over the same time. The pause menu does not pause or duck the music.
//  * Gain (CalcVolume 824A0118): SFXObj_Music volume output for GetMusicVolType 824A02E0 / 32767 x the song's
//    playlist volume. ipod_playlist (channel map 0) -> type FrontEnd (5); the player state -> MusicPlayer (6).
//    The user's music volume reaches it through MixMap Master input 1 (the host writes it, set_music_inputs).
//  * The DJ songs (world.mpf, DJ zones) follow the score multiplier: UpdateInteractiveMusic 8249D578's aud_interactive tables
//    take them to their second mix, x3 plays the song's stinger first (event 0x162EA22); set_combo / update_interactive / update_x3.
//  * Song info (MusicCore::GetSongInfo 82D147F8): localized "IPOD_<NAME>_ARTIST|_TITLE|_ALBUM", fallbacks
//    "#Unknown Artist" / "#Unknown Title" / "#Unknown Album".
// HOST / PROVISIONAL: the stream is decoded at install time and played by MusicStream; the RNG is std::mt19937, not
// TU3's RandomImpl; the PATH latency (3 s) is modelled as one queued segment ahead; Music Player next / previous wrap
// at the ends of the enabled list (TU3's rule is not recovered); chase music (game.mpf) and replay excerpts are not wired yet.
#include "skate3/io/long_path.hpp"
#include "music_stream.hpp"
#include "path_mpf.hpp"

#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/game_data.hpp"

#include <array>
#include <bit>
#include <cctype>
#include <unordered_map>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::audio {

enum class FeMusicState { main_menu = 0, cac = 1, backpack = 2, pause_menu = 3, in_game = 4, replay = 5, loading = 6,
                          leaderboard = 7, jacked_overlay = 8, ignore = 9, off = 10, options = 11, music_player = 12 };

struct MusicSongInfo { std::u16string artist, title, album; };

class MusicSystem {
public:
    struct Song { std::uint32_t id{}; std::string name; };
    struct PlaylistEntry { std::uint32_t id{}; float volume{1.f}; std::int32_t third{}; };
    struct Playlist { std::string name; int mode{1}; int channel_map{}; bool dj{}; std::vector<PlaylistEntry> songs; };
    // The Music Player's profile data (FE data +208 index, +212 mode, +248 ids, +648 count; ProfileBackEnd::MusicPlayer).
    struct Player { std::vector<std::uint32_t> playlist; int count{}; int current_index{}; bool shuffle{}; int mode{1}; };

    using Localize = std::function<std::optional<std::u16string>(std::string_view)>;

    MusicSystem(const std::filesystem::path& decoded_root, const std::filesystem::path& music_dir,
                const std::filesystem::path& db_big, std::span<const std::uint8_t> tu3_image, Localize localize)
        : library_(decoded_root), localize_(std::move(localize)), rng_(static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count())) {
        ipod_ = MpfProject::parse(read(music_dir / "ipod.mpf"));
        // ==== retail direct ==== a set without its converted WAVs plays from the player's own <Set>_Stream.mus (music_stream.hpp
        // MusicSegmentLibrary::add_retail_set; research/AUDIO_CORE_PORT.md "Retail files only")
        const auto retail_set = [&](const char* set, const char* mus, const std::filesystem::path& mpf) {
            if (library_.has_set(set) || !skate3::io::is_regular_file(music_dir / mus) || !skate3::io::is_regular_file(mpf)) return;
            try {
                const auto project = MpfProject::parse(read(mpf));
                std::vector<std::uint32_t> offsets;
                for (const auto& s : project.samples()) offsets.push_back(s.sns_offset);
                if (library_.add_retail_set(set, music_dir / mus, offsets))
                    std::cout << "MUSIC " << set << " from the retail " << mus << " (" << offsets.size() << " segments, decoded as they play)\n";
            } catch (const std::exception& e) { std::cout << "MUSIC " << set << " not from " << mus << ": " << e.what() << '\n'; }
        };
        retail_set("ipod", "Ipod_Stream.mus", music_dir / "ipod.mpf");
        retail_set("world", "World_Stream.mus", music_dir / "world.mpf");
        retail_set("game", "Game_Stream.mus", music_dir / "game.mpf");
        if (skate3::io::is_regular_file(music_dir / "world.mpf") && library_.has_set("world")) {
            try { world_ = MpfProject::parse(read(music_dir / "world.mpf")); }
            catch (const std::exception& e) { std::cout << "MUSIC world.mpf unavailable (no DJ zones): " << e.what() << '\n'; world_ = {}; }
        }
        // ==== career story ==== the game project (race songs, sections 5..12; chase 1..4): race music
        if (skate3::io::is_regular_file(music_dir / "game.mpf") && library_.has_set("game")) {
            try { game_ = MpfProject::parse(read(music_dir / "game.mpf")); }
            catch (const std::exception& e) { std::cout << "MUSIC game.mpf unavailable (no race music): " << e.what() << '\n'; game_ = {}; }
        }
        load_static_lists(tu3_image);
        const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
        ipod_playlist_ = load_playlist(db, "ipod_playlist");
        if (ipod_playlist_.songs.empty()) throw std::runtime_error("aud_playlists ipod_playlist is empty");
        challenge_playlist_ = load_playlist(db, "challenge_playlist");
        contest_playlist_ = load_playlist(db, "contest_playlists"); // (what every contest's record names)
        load_interactive(db); // the DJ controller's multiplier tables
        overlays_ = music_dir / "overlays.big";
        load_race(db);
        if (const auto* music = db.find_collection("aud_music", "default")) // the cutscenes whose sound track has music of its own
            if (const auto tracks = db.resolve_field(*music, 0xDAAD323592F6A45Dull); tracks && tracks->value && tracks->value->array)
                for (const auto& item : tracks->value->array->items)
                    if (item.size() >= 4) scene_tracks_.push_back(item[0] << 24 | item[1] << 16 | item[2] << 8 | item[3]);
        // Music-zone playlists (aud_emitter 442A158E27F2B5AD -> aud_playlists): the iPod-type ones (IPodSongInfo songs).
        const auto playlists = assets::attrib_hash64("aud_playlists");
        for (const auto& c : db.collections()) {
            if (c.class_key != playlists) continue;
            auto p = load_playlist_from(db, c);
            p.name = db.name(c.key);
            if (!p.songs.empty()) zone_playlists_.emplace(c.key, std::move(p));
        }
        player_.playlist.clear();
        for (std::size_t i = 1; i < ipod_songs_.size(); ++i) player_.playlist.push_back(ipod_songs_[i].id); // profile init 825009F0
        player_.count = static_cast<int>(player_.playlist.size());
        if (ipod_.starts(1) + 1 != ipod_songs_.size()) throw std::runtime_error("ipod.mpf section 1 does not have one start marker per IPOD song");
        if (!library_.has_set("ipod")) throw std::runtime_error("decoded music missing: run tools/prepare_audio.py --only music");
        stream_ = std::make_unique<MusicStream>(44100);
        std::cout << "MUSIC ready: " << ipod_songs_.size() - 1 << " IPOD songs, ipod.mpf " << ipod_.nodes().size() << " nodes / "
                  << ipod_.samples().size() << " samples, ipod_playlist " << ipod_playlist_.songs.size() << " entries mode "
                  << ipod_playlist_.mode << " channel map " << ipod_playlist_.channel_map << '\n';
        std::cout << "MUSIC zone playlists:";
        for (const auto& [key, p] : zone_playlists_) std::cout << ' ' << p.name << '(' << p.songs.size() << (p.dj ? " DJ" : "") << ')';
        std::cout << (world_.nodes().empty() ? " | world.mpf off" : " | world.mpf on") << (game_.nodes().empty() ? " | game.mpf off" : " | game.mpf on") << '\n';
    }

    // ---- the static IPOD list (index 1..46; 0 = invalid) and song info
    const std::vector<Song>& songs() const { return ipod_songs_; }
    int song_index(std::uint32_t id) const {
        for (std::size_t i = 1; i < ipod_songs_.size(); ++i) if (ipod_songs_[i].id == id) return static_cast<int>(i);
        return 0;
    }
    MusicSongInfo song_info(std::uint32_t id) const {
        MusicSongInfo info{u"Unknown Artist", u"Unknown Title", u"Unknown Album"}; // TU3 "#Unknown ..." (# = literal text)
        const int k = song_index(id);
        if (!k || !localize_) return info;
        std::string base = "IPOD_" + ipod_songs_[static_cast<std::size_t>(k)].name;
        for (auto& c : base) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (auto s = localize_(base + "_ARTIST")) info.artist = *s;
        if (auto s = localize_(base + "_TITLE")) info.title = *s;
        if (auto s = localize_(base + "_ALBUM")) info.album = *s; else info.album = u" "; // TU3 "# "
        return info;
    }

    // ---- the Music Player (profile) state
    Player& player() { return player_; }
    const Player& player() const { return player_; }
    bool in_player_playlist(std::uint32_t id) const {
        for (int i = 0; i < player_.count && i < static_cast<int>(player_.playlist.size()); ++i) if (player_.playlist[static_cast<std::size_t>(i)] == id) return true;
        return false;
    }
    // The Music Player data lives in the profile settings (GameSettings music_*, edited by the Music Player screen and
    // saved in ProfileBackEnd::MusicPlayer); call once per frame before update(). An empty or foreign playlist becomes
    // the default (every song, static order: profile init 825009F0). The current index flows both ways: a change made
    // by the screen (Play) wins, otherwise the song the player state moved to is written back.
    void sync_player(assets::GameSettings& gs) {
        std::vector<std::uint32_t> ids;
        for (std::size_t i = 1; i < ipod_songs_.size(); ++i) ids.push_back(ipod_songs_[i].id);
        auto sorted = gs.music_playlist; std::sort(sorted.begin(), sorted.end());
        auto all = ids; std::sort(all.begin(), all.end());
        if (sorted != all) { gs.music_playlist = ids; gs.music_count = static_cast<int>(ids.size()); gs.music_song_index = 0; }
        gs.music_count = std::clamp(gs.music_count, 1, static_cast<int>(gs.music_playlist.size()));
        player_.playlist = gs.music_playlist;
        player_.count = gs.music_count;
        player_.shuffle = gs.music_shuffle;
        if (gs.music_song_index != synced_index_) player_.current_index = gs.music_song_index;
        else gs.music_song_index = player_.current_index;
        synced_index_ = gs.music_song_index;
        set_profile_mode(gs.music_mode);
    }
    // MusicPlayerManager::SwitchMusicMode: 0 Off, 1 World, 2 MusicPlayer.
    void set_profile_mode(int mode) {
        mode = std::clamp(mode, 0, 2);
        if (mode == player_.mode && default_state_ == state_for(mode)) return;
        player_.mode = mode;
        default_state_ = state_for(mode);
        std::cout << "MUSIC mode " << mode << " (state " << default_state_ << ")\n";
        if (default_state_ == kNone) { pause(false); return; }
        reset_stream();
        state_ = default_state_;
        if (state_ == kPlayer) play_player_song(current_player_song());
    }
    int profile_mode() const { return player_.mode; }
    // cMsgStartMusicPlayerSong: the player state plays this id.
    void play_player_song(std::uint32_t id) {
        if (!song_index(id)) return;
        for (std::size_t i = 0; i < player_.playlist.size(); ++i) if (player_.playlist[i] == id) player_.current_index = static_cast<int>(i);
        if (default_state_ != kPlayer) return;
        state_ = kPlayer;
        start_song(id, player_volume(id));
    }
    void play_next() { step_player(+1); }
    void play_prev() { step_player(-1); }

    // ==== LB quick menu ==== HUDComponents.GetPhoneListCanShowMusicOption (826611A8 -> sub_8249C078, RECOVERED): the
    // Restart Song / Next Track rows show when music is on and the music volume setting is not 0; with World music
    // (default state 4) also not while a contest (8) or race (6) song plays, nor when no world song is really playing.
    // The Music Player mode (7) takes the volume test only.
    bool quick_menu_music_available(float music_volume) const {
        if (default_state_ == kNone || (state_ == kChallenge && challenge_waiting_)) return false; // GameMusicDisabled
        if (!(music_volume > 0.f)) return false;
        if (default_state_ == kEnvironment)
            return (state_ == kEnvironment || state_ == kMission) && song_id_ != 0 && !paused_;
        return true;
    }
    // D-pad Left with the quick menu open (PhonelistHUD::ReceiveInput 826682B0 sets MusicSystem +0x685; the deferred
    // trigger sub_8249C168): the same song from its beginning, in the Music Player (sub_8249C558 RESTART) and with World music
    // (it clears the song that plays, +1152, and keeps the one that is meant to, +1112).
    void restart_song() {
        if (default_state_ == kPlayer) { if (state_ == kPlayer) play_player_song(current_player_song()); return; }
        if (state_ == kEnvironment && on_world_) start_dj_song(song_id_);
        else if (state_ == kEnvironment || state_ == kMission) start_song(song_id_, 0.f);
    }
    // D-pad Right (+0x686): the Music Player starts a random song of its playlist not played yet (sub_825E46B0: a played
    // byte per song, all cleared once every song played); World music re-triggers the environment playlist (a new song).
    void next_song() {
        if (default_state_ == kPlayer) {
            if (state_ != kPlayer) return;
            const int n = std::clamp(player_.count, 0, static_cast<int>(player_.playlist.size()));
            if (n == 0) return;
            if (static_cast<int>(player_played_.size()) != n) player_played_.assign(static_cast<std::size_t>(n), false);
            player_played_[static_cast<std::size_t>(std::clamp(player_.current_index, 0, n - 1))] = true;
            std::vector<int> open;
            for (int i = 0; i < n; ++i) if (!player_played_[static_cast<std::size_t>(i)]) open.push_back(i);
            if (open.empty()) { // every song played: the history starts again (the one playing stays marked)
                player_played_.assign(static_cast<std::size_t>(n), false);
                player_played_[static_cast<std::size_t>(std::clamp(player_.current_index, 0, n - 1))] = true;
                for (int i = 0; i < n; ++i) if (!player_played_[static_cast<std::size_t>(i)]) open.push_back(i);
            }
            if (open.empty()) { play_player_song(current_player_song()); return; } // (a one-song playlist)
            player_.current_index = open[std::uniform_int_distribution<std::size_t>(0, open.size() - 1)(rng_)];
            player_played_[static_cast<std::size_t>(player_.current_index)] = true;
            play_player_song(current_player_song());
            return;
        }
        if (state_ == kEnvironment) { reset_stream(); start_world_song(); }
        else if (state_ == kMission) start_mission_song();
    }
    std::uint32_t current_player_song() const {
        if (player_.playlist.empty()) return 0;
        return player_.playlist[static_cast<std::size_t>(std::clamp(player_.current_index, 0, static_cast<int>(player_.playlist.size()) - 1))];
    }
    // GetCurrentSongId: the id playing in the player state, else 0.
    std::uint32_t current_song_id() const { return state_ == kPlayer ? song_id_ : 0; }
    std::uint32_t playing_song_id() const { return song_id_; }

    // ---- FrontEndTrigger
    void fe_state(FeMusicState s) {
        if (s == fe_) return;
        const auto previous = fe_;
        fe_ = s;
        // Leaving Create-A-Character (82498BA0, flag +0x684): the ipod track volume to 0 over 250 ms (hard-coded,
        // equal-power in TU3; HOST: linear stream ramp). The next scene's first frame restores it (FE_BEGIN after CAC
        // restores the Music Player's song in player mode).
        if (previous == FeMusicState::cac && s != FeMusicState::cac) { track_fade_ = 0.f; stream_->set_gain(0.f, 0.25f); last_gain_ = 0.f; }
        switch (s) {
        case FeMusicState::replay: case FeMusicState::loading: pause(false); break;
        case FeMusicState::off: pause(false); break; // ALL_RETURN: back to the state before (resumed on InGame)
        case FeMusicState::cac: case FeMusicState::pause_menu: case FeMusicState::in_game:
            if (previous == FeMusicState::replay || previous == FeMusicState::loading || previous == FeMusicState::off || previous == FeMusicState::cac) resume();
            if (previous == FeMusicState::loading && track_fade_ == 0.f) {
                track_fade_ = 1.f; last_gain_ = -1.f;
                if (state_ == kPlayer) play_player_song(current_player_song());
            }
            break;
        default: break;
        }
        std::cout << "MUSIC fe_state " << static_cast<int>(s) << '\n';
    }

    // ---- MusicSystem::ChallengeTrigger 8249E1E8 (Lua TriggerMissionMusic 8248B198 maps Countdown / Start / AlmostOver /
    // Over / Abort ... to these) for the contests (Demo, BestTrick, Jam, MegaRamp, StreetSkating). This and the race's do nothing
    // unless World music is on: the Music Player's songs go on in a contest, and Off stays silent.
    enum class Challenge { countdown = 1, start = 2, abort = 9, end_round = 10, over = 11, exit = 12, replay_start = 13, replay_end = 14 };
    void challenge_trigger(Challenge t) {
        if (default_state_ != kEnvironment) return;
        std::cout << "MUSIC challenge " << static_cast<int>(t) << '\n';
        switch (t) {
        case Challenge::countdown: reset_stream(); state_ = kChallenge; challenge_waiting_ = true; break; // music off until START
        case Challenge::start: // active state 8 with a song from contest_playlists (volume type Contest)
            challenge_waiting_ = loading_ = false; state_ = kChallenge; track_fade_ = 1.f; paused_ = false; stream_->set_pitch(1.f);
            start_song(choose_song(contest_playlist_, contest_history_), 0.f);
            break;
        case Challenge::end_round: track_fade_ = 0.f; stream_->set_gain(0.f, 3.f); last_gain_ = 0.f; break; // AlmostOver: 3000 ms
        case Challenge::abort: case Challenge::over: pause(false); break;                                  // ALL_PAUSE
        case Challenge::exit: // ALL_RESET: back to the default mode (a new world song)
            reset_stream(); track_fade_ = 1.f; challenge_waiting_ = loading_ = false; state_ = default_state_;
            if (state_ == kPlayer) play_player_song(current_player_song());
            break;
        case Challenge::replay_start: // the last part of the round's own song
            track_fade_ = 1.f; paused_ = false; stream_->set_pitch(1.f);
            start_song(song_id_, 0.f, 2);
            break;
        case Challenge::replay_end: pause(false); loading_ = true; break;
        }
    }
    bool in_challenge() const { return state_ == kChallenge || state_ == kRace; }
    // CheckForContestReplay 8249FA08, once per frame: `showing` = a contest's highlight reel runs.
    void contest_replay(bool showing) {
        if (state_ != kChallenge) reel_ = false;
        else if (std::exchange(reel_, showing) != showing) challenge_trigger(showing ? Challenge::replay_start : Challenge::replay_end);
    }
    // SFXObj_Music in8 (+1621): the mixer fades a contest's song out, from a Restart or the end of a reel to the next round's start.
    bool loading() const { return loading_; }

    // ==== career story ==== MusicSystem::RaceTrigger 8249E498 (Point2PointRace / DeathRace / SpotRace; the race graph's
    // ChallengeMusic.PlayMusic), active state 6 on the game project (track 0x12000001), research notes
    // sounds-music-modes-tu3.md 1.2 and sounds-pathfinder-events.md (RECOVERED):
    //  * COUNTDOWN, or START with no node playing -> 8249E8E8: the initial controller (aud_race layout +4, 77), event
    //    0x23BE42D = one of the 8 race songs (racesection 5 + RANDOMSHORT % 8), BRANCHTO its 1st start marker (the intro;
    //    its end marker leads to the 2nd start, the body, which loops through an end marker with repeat 31);
    //  * WIN -> event 0x2C17631 = BRANCHTO the 3rd start (the win ending); LOSE / ABORT -> 0x288B48E = the 4th (lose ending);
    //    soft: after the playing sample and the next one (TU3's stream holds no more, 8295DC58); the ending's own end marker stops
    //    the track; with it, on the next beat of what still plays, a cymbal (8249F130: the song's `raceoverlay` number, set as its intro begins, names a sound of overlays.big);
    //  * ENDROUND / OVER -> PATH_stop (a hard stop); EXIT (the host's, as for the song challenges) -> the default music.
    //  * the controller every update: CalculateRaceIntensity 8249E9B8 (speed mode, aud_race `default`): held at the initial
    //    value for 5 s, then 127 x graph(clamp(speed km/h / 75, 0, 1)), slew-limited (1.0 up, 1.7 down per update); 0 at once
    //    while bailed. The body's nodes take the mix A chain at <= 70, mix B above.
    // HOST: the RNG is std::mt19937.
    enum class Race { countdown = 1, start = 2, win = 6, lose = 7, abort = 9, end_round = 10, over = 11, exit = 12 };
    bool race_music_available() const { return !game_.nodes().empty(); }
    void race_trigger(Race t) {
        if (default_state_ != kEnvironment) return;
        std::cout << "MUSIC race " << static_cast<int>(t) << '\n';
        if (game_.nodes().empty()) return;
        switch (t) {
        case Race::countdown: case Race::start:
            if (t == Race::start && state_ == kRace && song_id_ && node_ >= 0 && !race_finished_) break; // (already playing: START does not restart; a retry after an ending does)
            start_race_song();
            break;
        case Race::win: case Race::lose: case Race::abort: {
            if (state_ != kRace || !song_id_) break;
            race_finished_ = true; race_after_ = 0;
            const auto start = game_.nth_start(static_cast<std::uint8_t>(race_section_), t == Race::win ? 3u : 4u);
            if (start) { stream_->keep(2); node_ = game_.next(*start, controller_).value_or(0xFFFF); repeat_node_ = -1; pump(); }
            if (auto cymbal = overlay_.valid() ? overlay_.get() : nullptr) stream_->overlay(std::move(cymbal), 4, stream_->target_gain() * race_overlay_volume_); // (every node of a race song is a bar of four beats)
            std::cout << "MUSIC race " << (t == Race::win ? "win" : "lose") << " ending, section " << race_section_ << '\n';
            break;
        }
        case Race::end_round: case Race::over: // PATH_stop(0x12000001)
            if (state_ == kRace) { stream_->clear(); node_ = -1; song_id_ = 0; }
            break;
        case Race::exit:
            reset_stream(); track_fade_ = 1.f; state_ = default_state_; race_finished_ = false;
            if (state_ == kPlayer) play_player_song(current_player_song());
            break;
        }
    }
    int race_controller() const { return controller_; }

    // ==== career story ==== A challenge's own songs: active state 9 on the ipod project with aud_playlists `challenge_playlist` (RECOVERED: 8249B9A0 every
    // update, 8249FB70, 8249FCF0, 8249BB00, 8249B668; research/CAREER_STORY.md 69). `kind` = the running challenge's music type: 3 songs of its own, 1 a
    // contest and 2 a race (theirs come with the triggers above), 0 the world's or no challenge. With World music on, the world's song fades out when the
    // challenge begins and goes on unheard; the challenge's own begins with its run and fades out when it is over; then the world has a new one.
    // Once per frame, before the frame's triggers.
    void mission_music(int kind, bool photo) {
        if (kind < 1 || kind > 3) kind = 0;
        if (kind == mission_kind_) return;
        stop_mission_music(); // (unless the end page's Continue has done it)
        mission_kind_ = kind;
        if (kind == 0) return;
        mission_photo_ = photo;
        mission_over_ = mission_on_ = false;
        mission_out_ = 0.f;
        drop_mission_song();
    }
    // Trigger 11, whenever the run begins: a Retry keeps the song.
    void mission_running() { mission_on_ = mission_kind_ == 3 && !mission_over_; }
    // The pause menu's Restart in a Skate School lesson (+1666), and the Retry of a photo that is no magazine cover, whose song has been stopped (+1667): another song with
    // the next run. A contest's song fades out and a race's stops (8248B7D0), whatever the graph does next.
    void mission_restarted() {
        if (mission_kind_ == 1) { loading_ = true; return; }
        if (mission_kind_ == 2) { race_trigger(Race::over); return; }
        mission_on_ = mission_over_ = false; mission_out_ = 0.f; drop_mission_song();
    }
    // Trigger 12 (the end page's Continue or Quit), or the challenge is over.
    void stop_mission_music() {
        if (mission_kind_ != 3 || mission_over_) return;
        mission_over_ = true; mission_on_ = false;
        if (default_state_ == kEnvironment) mission_out_ = mission_fade() + 2.5f;
    }
    // A cutscene's own sound track begins (8249C2D8): two of them (the lots' ambassador, the contest series) have music in them, and the world's song makes room: it fades
    // out, and when the fade's 2.5 s are over the next one begins.
    void scene_track(int id) {
        if (default_state_ == kEnvironment && std::find(scene_tracks_.begin(), scene_tracks_.end(), id) != scene_tracks_.end()) mission_out_ = 2.5f;
    }
    bool mission_song() const { return state_ == kMission; }
    // The world's song under a challenge that brings its own music, and either one while it fades out.
    bool quiet() const { return default_state_ == kEnvironment && (mission_out_ > 0.f || (state_ == kEnvironment && mission_kind_ != 0 && !mission_over_)); }

    // Per frame. `music_mix_level` = the SFXObj_Music output for vol_type() (0..32767, the MixMap carries Master Music
    // and the user's music volume).
    // The emitter system's music-zone winner (TU3 sub_8249C9E8 / UpdateEnvironmentState 8249D070): inside the zone's core
    // (d' == 0) an iPod-type zone playlist starts a song from it at once; a DJ-type playlist (DJSongInfo: world.mpf, e.g.
    // all_outdoor) only once the skater holds 30 km/h (aud_interactive 6AAE7EF9) for 5 updates (B3FCF82E); with no zone the
    // default ipod_playlist comes back (EnvironmentTrigger INVALID). A DJ song: PATH_setnamedvalue "dj" = its 1-based index
    // in the DJINTERACTIVE list, event 0x15EEFA7 = the dj-th start marker of world.mpf section 1 (sounds-pathfinder-events.md).
    // The DJ controller (UpdateInteractiveMusic 8249D578): the combo multiplier's aud_interactive table (set_combo, update_interactive)
    // picks it; above 75 every world.mpf node branches to the song's second mix, so any multiplier plays that mix. x3 also fires
    // the "big moment" (update_x3): the song's x3 stinger, then its second mix.
    void set_zone(std::optional<std::pair<std::uint64_t, float>> zone, float speed_kmh = 0.f, bool bailed = false, float dt = 1.f / 60.f) {
        zone_inside_ = zone && zone->second <= 0.f;
        if (!zone) zone_latched_ = false; else if (zone_inside_) zone_latched_ = true;
        race_speed_kmh_ = speed_kmh; race_bailed_ = bailed; // (the race intensity reads them in update)
        update_interactive(bailed, dt);
        if (on_world_ && state_ != kRace) controller_ = dj_controller_;
        update_x3(dt);
        const Playlist* want = zone_;
        if (!zone) want = nullptr;
        else if (zone_inside_) if (const auto it = zone_playlists_.find(zone->first); it != zone_playlists_.end()) want = &it->second;
        if (want && want->dj) {
            if (world_.nodes().empty()) want = zone_;
            else if (want != zone_) {
                dj_gate_ = speed_kmh >= 30.f ? dj_gate_ + 1 : 0;
                if (dj_gate_ < 5) want = zone_;
            }
        } else dj_gate_ = 0;
        if (want == zone_) return;
        zone_ = want;
        std::cout << "MUSIC zone " << (zone_ ? zone_->name : std::string("none (ipod_playlist)")) << (zone_ && zone_->dj ? " (DJ, world.mpf)" : "") << '\n';
        if (state_ == kEnvironment && !paused_) { reset_stream(); start_world_song(); }
    }
    void start_race_song() {
        stream_->clear();
        state_ = kRace; on_game_ = true; on_world_ = false; paused_ = false; track_fade_ = 1.f; stream_->set_pitch(1.f);
        race_section_ = 5 + static_cast<int>((rng_() / 23u & 0xFFFFu) % 8u); // RANDOMSHORT % 8 (the event's `% -8`)
        race_hold_ = 0.f; race_target_ = race_intensity_.first; controller_ = static_cast<int>(race_target_); race_finished_ = false; race_after_ = 0; repeat_node_ = -1;
        const auto start = game_.nth_start(static_cast<std::uint8_t>(race_section_), 1);
        if (!start) { song_id_ = 0; return; }
        song_id_ = 0x52414345u; // (a tag: the race track plays; no song id)
        song_volume_ = 1.f;     // songFactor 1.0 in state 6
        node_ = game_.next(*start, controller_).value_or(0xFFFF);
        last_gain_ = -1.f;
        if (const auto k = static_cast<std::size_t>(race_section_ - 5); k < race_overlays_.size()) overlay_ = std::async(std::launch::async, load_overlay, overlays_, race_overlays_[k]).share();
        std::cout << "MUSIC race song: game.mpf section " << race_section_ << " controller " << controller_ << '\n';
        pump();
    }
    // CalculateRaceIntensity 8249E9B8 in speed mode, with aud_race `default` (every race's record names it). TU3 counts each call as a sixtieth of a second.
    void update_race_intensity(float dt) {
        const auto& r = race_intensity_;
        if (race_hold_ < r.hold) race_hold_ += dt; // (the controller stays at the initial value)
        else {
            const float x = std::clamp(race_speed_kmh_ / r.top_speed, 0.f, 1.f);
            float y = r.y.back();
            for (std::size_t i = 1; i < r.x.size(); ++i)
                if (x <= r.x[i]) { const float f = r.x[i] > r.x[i - 1] ? (x - r.x[i - 1]) / (r.x[i] - r.x[i - 1]) : 1.f; y = r.y[i - 1] + (r.y[i] - r.y[i - 1]) * f; break; }
            race_target_ = std::clamp(y * 127.f, race_target_ - r.fall * dt * 60.f, race_target_ + r.rise * dt * 60.f);
        }
        if (race_bailed_) race_target_ = 0.f;
        const int was = controller_;
        controller_ = std::clamp(static_cast<int>(race_target_), 0, 127);
        if ((was <= 70) != (controller_ <= 70)) std::cout << "MUSIC race controller " << controller_ << " (" << race_speed_kmh_ << " km/h): mix " << (controller_ <= 70 ? 'A' : 'B') << '\n';
    }
    // A song from the environment's playlist: the zone's (DJ on world.mpf, or IPOD) or ipod_playlist.
    void start_world_song() {
        if (zone_ && zone_->dj) start_dj_song(choose_song(*zone_, zone_history_));
        else start_song(choose_song(zone_ ? *zone_ : ipod_playlist_, zone_ ? zone_history_ : ipod_history_), 0.f);
    }
    void start_dj_song(std::uint32_t id) {
        int k = 0;
        for (std::size_t i = 1; i < dj_songs_.size(); ++i) if (dj_songs_[i].id == id) { k = static_cast<int>(i); break; }
        const auto start = k ? world_.nth_start(1, static_cast<std::uint32_t>(k)) : std::nullopt;
        if (!start) { song_id_ = 0; return; }
        stream_->clear();
        on_world_ = true; on_game_ = false;
        controller_ = dj_controller_;
        song_id_ = id; dj_index_ = k; last_world_node_ = -1;
        node_ = world_.next(*start, controller_).value_or(0xFFFF);
        last_gain_ = -1.f;
        std::cout << "MUSIC DJ song " << k << ' ' << dj_songs_[static_cast<std::size_t>(k)].name << " (" << std::hex << id << std::dec
                  << ") controller " << controller_ << " volume " << song_volume_ << '\n';
        pump();
    }
    // ---- the combo multiplier (user 2026-12-05: "Freeroam music should switch to the song's remix when entering 3x score mode, as
    // it does in Skate 3"). `flags` = the word TU3's audio reads at game + 0x2F0D0 (0x8000 x1.5, 0x4000 x2, 0x2000 x3), `score` =
    // the line's score (the boost thresholds; INFERRED: TU3 remembers +0xA4 of its player record). Once per frame, before set_zone.
    void set_combo(std::uint32_t flags, int score) { combo_flags_ = flags; combo_score_ = score; }
    // UpdateInteractiveMusic 8249D578 (RECOVERED, sounds-music-modes-tu3.md 3.1): the aud_interactive collection the multiplier
    // picks (x3 times3, else x2 times2, else x1.5 times15, else nomultiplier); a drop back to nomultiplier waits until the hold and
    // boost timers have run out. On a change: the hold timer, the score remembered, the controller a random pick in the base range.
    // Then, with a boost threshold, a line score that many points past the remembered one takes a boost controller, held while it
    // stays past and the boost time after. Bailed with no multiplier: the calm controller (21) after 3 s. NOT ported: TU3's
    // `P+0x94 & 0x20` case (also 21; the flag's meaning is unknown).
    void update_interactive(bool bailed, float dt) {
        int want = combo_flags_ & 0x2000u ? 3 : combo_flags_ & 0x4000u ? 2 : combo_flags_ & 0x8000u ? 1 : 0;
        hold_timer_ -= dt; boost_timer_ -= dt;
        if (want == 0 && interactive_index_ != 0 && (hold_timer_ > 0.f || boost_timer_ > 0.f)) want = interactive_index_;
        const int was = dj_controller_;
        if (bailed && want == 0) { bail_timer_ += dt; if (bail_timer_ >= calm_after_) dj_controller_ = calm_controller_; }
        else {
            bail_timer_ = 0.f;
            const auto& t = interactive_[static_cast<std::size_t>(want)];
            if (want != interactive_index_) {
                interactive_index_ = want; hold_timer_ = t.hold; boost_timer_ = 0.f; boosted_ = false; combo_base_score_ = combo_score_;
                base_controller_ = pick(t.base_min, t.base_max); dj_controller_ = base_controller_;
            } else if (t.boost_delta >= 0 && combo_score_ - combo_base_score_ >= t.boost_delta) {
                if (!boosted_) { boosted_ = true; dj_controller_ = pick(t.boost_min, t.boost_max); }
                boost_timer_ = t.boost_hold;
            } else if (boost_timer_ <= 0.f) { boosted_ = false; dj_controller_ = base_controller_; }
        }
        if (dj_controller_ != was && on_world_)
            std::cout << "MUSIC DJ controller " << dj_controller_ << " (" << kInteractiveNames[static_cast<std::size_t>(interactive_index_)]
                      << (boosted_ ? ", boost" : "") << "): " << (dj_controller_ > 75 ? "second mix" : "first mix") << '\n';
    }
    // The x3 "big moment" (8249C9E8, RECOVERED): W2 bit 0x2000 while a DJ song plays, latched, again only after the aud_interactive
    // timer (10 s) -> world.mpf event 0x62EA22 (sounds-pathfinder-events.md): BRANCHTO STOP-FIRST (a hard cut), the song's
    // section-2 stinger (its one sample), then the IF block of that stinger's start marker queues node D_k in the song's second-mix
    // half, and the controller's branching goes on from there. The port runs no PATH events: the 25 D_k are the event's (decoded).
    // INFERRED: the latch clears when x3 ends.
    void update_x3(float dt) {
        x3_timer_ -= dt;
        if (!(combo_flags_ & 0x2000u)) { x3_latched_ = false; return; }
        if (x3_latched_ || x3_timer_ > 0.f || !on_world_ || state_ != kEnvironment || !song_id_ || node_ < 0 || paused_) return;
        x3_latched_ = true; x3_timer_ = x3_rearm_;
        static constexpr std::array<std::uint16_t, 25> resume{183, 393, 693, 897, 1082, 1328, 1556, 1680, 1808, 2223, 2362, 2746, 2943,
                                                              3175, 3371, 3579, 3777, 3920, 4065, 4326, 4604, 4905, 5018, 5481, 5744};
        if (dj_index_ < 1 || dj_index_ > static_cast<int>(resume.size())) return;
        const auto stinger_start = world_.nth_start(2, static_cast<std::uint32_t>(dj_index_));
        const auto stinger = stinger_start ? world_.next(*stinger_start, controller_) : std::nullopt;
        const auto to = resume[static_cast<std::size_t>(dj_index_ - 1)];
        if (!stinger || *stinger >= world_.nodes().size() || to >= world_.nodes().size()) return;
        const auto& node = world_.nodes()[*stinger];
        if (node.start() || node.end() || node.index >= 0xFFFC) return;
        auto pcm = library_.segment("world", node.index);
        if (!pcm) return;
        stream_->clear();
        stream_->queue({std::move(pcm), ++queued_tag_});
        node_ = to; repeat_node_ = -1; last_world_node_ = -1;
        std::cout << "MUSIC x3 big moment: DJ song " << dj_index_ << " stinger (world.mpf node " << *stinger << "), then node " << to
                  << " (second mix), controller " << controller_ << '\n';
        pump();
    }
    bool zone_inside() const { return zone_inside_; }
    bool zone_latched() const { return zone_latched_; }
    void update(float dt, std::int32_t music_mix_level) {
        if (mission_out_ > 0.f && !paused_ && (mission_out_ -= dt) <= 0.f && default_state_ == kEnvironment) { reset_stream(); state_ = kEnvironment; }
        if (mission_on_ && state_ == kEnvironment && default_state_ == kEnvironment && !paused_) start_mission_song();
        if (state_ == kEnvironment && !song_id_ && !paused_) start_world_song();
        if (state_ == kRace && !paused_) {
            if (!race_finished_) update_race_intensity(dt);
            // after WIN / LOSE: a counter per update; past aud_music 0x112AAC36 (250) with no node -> controller 0, state NONE
            else if (++race_after_ > 250 && node_ < 0) { controller_ = 0; }
        }
        pump();
        if (song_over() && !paused_) {
            if (state_ == kEnvironment) start_world_song();
            else if (state_ == kPlayer) step_player(+1);
            else if (state_ == kChallenge && !challenge_waiting_) start_song(choose_song(contest_playlist_, contest_history_), 0.f);
            else if (state_ == kMission) start_song(choose_song(challenge_playlist_, challenge_history_), 0.f);
            else if (state_ == kRace) song_id_ = 0; // (the ending ran out: silence until EXIT)
            else song_id_ = 0;
        }
        const float level = static_cast<float>(std::clamp(music_mix_level, 0, 32767)) / 32767.f;
        const float gain = quiet() ? 0.f : level * song_volume_ * track_fade_;
        if (std::abs(gain - last_gain_) > 0.001f || dt <= 0.f) { stream_->set_gain(gain, quiet() ? mission_fade() : 0.05f); last_gain_ = gain; }
    }
    int vol_type() const { return state_ == kPlayer ? 6 : state_ == kChallenge ? 2 : state_ == kRace ? 1 : state_ == kMission ? 7 : on_world_ ? 3 : zone_ && zone_->channel_map == 4 ? 4 : 5; } // GetMusicVolType: player -> MusicPlayer, 8 -> Contest, 6 -> Race, 9 -> 7, DJ 3, a skate park's list 4
    // SFXObj_Music in5: music really playing (mEnableMusic and a PATH node).
    bool playing() const { return song_id_ && !paused_ && node_ >= 0; }
    // The song that started since the last call (the chyron / Music Player refresh).
    std::optional<std::uint32_t> take_song_started() { return std::exchange(started_, std::nullopt); }
    bool player_state() const { return state_ == kPlayer; }
    MusicStream::Stats stats() const { return stream_->stats(); }
    float vu() const { return stream_ ? stream_->vu() : 0.f; } // the Music Master VU (SFXObj_VU input 0)

private:
    static constexpr int kNone = 2, kEnvironment = 4, kRace = 6, kPlayer = 7, kChallenge = 8, kMission = 9;
    static constexpr float kPitchRamp = 0.6f; // aud_music field 0x3265D5585CC4B8E5, GetPitchRampTime 8249A058

    MusicSegmentLibrary library_;
    Localize localize_;
    MpfProject ipod_;
    std::vector<Song> ipod_songs_, dj_songs_;
    Playlist ipod_playlist_;
    std::vector<int> scene_tracks_;
    Player player_;
    std::unique_ptr<MusicStream> stream_;
    std::mt19937 rng_;
    struct History { std::uint64_t played{}; int current{-1}; bool first{true}; };
    History ipod_history_, challenge_history_, contest_history_, zone_history_;
    MpfProject world_;
    bool on_world_{};          // the current song plays from world.mpf (DJ)
    MpfProject game_;          // ==== career story ==== game.mpf (race songs)
    bool on_game_{};           // the current track plays from game.mpf (a race)
    int race_section_{5}, race_after_{}, repeat_node_{-1}, repeat_count_{};
    float race_hold_{}, race_target_{}, race_speed_kmh_{};
    struct RaceIntensity { float hold{5.f}, first{77.f}, top_speed{75.f}, rise{1.f}, fall{1.7f}; std::array<float, 8> x{}, y{}; } race_intensity_;
    std::filesystem::path overlays_;
    std::vector<std::string> race_overlays_; // the cymbal of each of the eight songs (all the same one)
    float race_overlay_volume_{1.f};
    std::shared_future<std::shared_ptr<const MusicPcm>> overlay_;
    bool race_finished_{}, race_bailed_{};
    int controller_{}, dj_controller_{15}, dj_gate_{};
    float bail_timer_{};
    // ---- the combo multiplier's DJ controller (update_interactive / update_x3): aud_interactive nomultiplier / times15 / times2 /
    // times3, read from db.big (load_interactive); these defaults are the shipped values (sounds-music-modes-tu3.md 3.1)
    struct Interactive { float hold{}; int base_min{}, base_max{}, boost_delta{-1}, boost_min{}, boost_max{}; float boost_hold{}; };
    static constexpr std::array<std::string_view, 4> kInteractiveNames{"nomultiplier", "times15", "times2", "times3"};
    std::array<Interactive, 4> interactive_{{{3.f, 15, 15, -1, 0, 0, 0.f}, {10.f, 77, 77, 1500, 76, 76, 20.f},
                                             {10.f, 112, 112, 1000, 115, 115, 5.f}, {5.f, 111, 127, -1, 0, 0, 0.f}}};
    std::uint32_t combo_flags_{};
    int combo_score_{}, combo_base_score_{}, interactive_index_{}, base_controller_{15}, calm_controller_{21}, dj_index_{}, last_world_node_{-1};
    float hold_timer_{}, boost_timer_{}, calm_after_{3.f}, x3_rearm_{10.f}, x3_timer_{};
    bool boosted_{}, x3_latched_{};
    int pick(int lo, int hi) { return hi > lo ? std::uniform_int_distribution<int>(lo, hi)(rng_) : lo; }
    // aud_interactive's fields by the low 32 bits of their keys (the names are not known): the class's schema gives the full key
    void load_interactive(const assets::AttribDatabase& db) {
        const auto* cls = db.find_class(assets::attrib_hash64("aud_interactive"));
        if (!cls) { std::cout << "MUSIC aud_interactive not in db.big: the shipped DJ controller values\n"; return; }
        const auto key = [&](std::uint32_t low) -> std::uint64_t {
            for (const auto& f : cls->fields) if (static_cast<std::uint32_t>(f.key) == low) return f.key;
            return 0; };
        const auto value = [&](const assets::AttribCollection& c, std::uint32_t low) -> const assets::AttribValue* {
            const auto k = key(low); if (!k) return nullptr;
            const auto r = db.resolve_field(c, k);
            return r && r->value && r->value->raw.size() >= 4 ? r->value : nullptr; };
        const auto as_float = [&](const assets::AttribCollection& c, std::uint32_t low, float& out) { if (const auto* v = value(c, low)) out = v->as_float(); };
        const auto as_int = [&](const assets::AttribCollection& c, std::uint32_t low, int& out) { if (const auto* v = value(c, low)) out = v->as_int32(); };
        for (std::size_t i = 0; i < interactive_.size(); ++i) {
            const auto* c = db.find_collection("aud_interactive", kInteractiveNames[i]);
            if (!c) continue;
            auto& t = interactive_[i];
            as_float(*c, 0x1736FF76u, t.hold); as_int(*c, 0x91AAD6E0u, t.base_min); as_int(*c, 0xB071CF70u, t.base_max);
            as_int(*c, 0xEB6442E6u, t.boost_delta); as_int(*c, 0xBA83BFC9u, t.boost_min); as_int(*c, 0x40C6EC88u, t.boost_max);
            as_float(*c, 0xE9712589u, t.boost_hold);
            if (i == 0) { as_int(*c, 0x5F983C4Cu, calm_controller_); as_float(*c, 0x3719859Fu, calm_after_); as_float(*c, 0xCDF8A8BDu, x3_rearm_); }
        }
        base_controller_ = dj_controller_ = interactive_[0].base_min;
        std::cout << "MUSIC aud_interactive:";
        for (std::size_t i = 0; i < interactive_.size(); ++i) {
            const auto& t = interactive_[i];
            std::cout << ' ' << kInteractiveNames[i] << " base " << t.base_min << '-' << t.base_max << " hold " << t.hold << " s";
            if (t.boost_delta >= 0) std::cout << " boost +" << t.boost_delta << " -> " << t.boost_min << '-' << t.boost_max << " for " << t.boost_hold << " s";
            std::cout << ';';
        }
        std::cout << " calm " << calm_controller_ << " after " << calm_after_ << " s bailed, x3 again after " << x3_rearm_ << " s\n";
    }
    // aud_race `default` (CalculateRaceIntensity's layout) and aud_music `overlays` (8249EEA0's names, 8249F130's loudness).
    void load_race(const assets::AttribDatabase& db) {
        if (const auto* race = db.find_collection("aud_race", "default")) {
            const auto number = [&](std::uint64_t key, float& out) { if (const auto f = db.resolve_field(*race, key); f && f->value) out = f->value->as_float(); };
            number(0x1B241A8EEA6E0CD7ull, race_intensity_.hold); number(0x46C9C4F614F8ABE9ull, race_intensity_.first); number(0xE12D64B75EDD6E53ull, race_intensity_.top_speed);
            number(0x93B2EC5047F559F4ull, race_intensity_.rise); number(0x48EC1CC5DE9B871Aull, race_intensity_.fall);
            if (const auto f = db.resolve_field(*race, 0xEAD4643494A5FF26ull); f && f->value && f->value->raw.size() >= 64)
                for (std::size_t i = 0; i < 16; ++i) {
                    const auto* b = f->value->raw.data() + i * 4;
                    (i < 8 ? race_intensity_.x[i] : race_intensity_.y[i - 8]) = std::bit_cast<float>(std::uint32_t(b[0]) << 24 | std::uint32_t(b[1]) << 16 | std::uint32_t(b[2]) << 8 | b[3]);
                }
        }
        if (const auto* overlays = db.find_collection("aud_music", "overlays")) {
            if (const auto f = db.resolve_field(*overlays, 0x2834CACED3DB5A4Eull); f && f->value) race_overlays_ = f->value->text_array();
            if (const auto f = db.resolve_field(*overlays, 0xBD415D2388E07070ull); f && f->value) race_overlay_volume_ = f->value->as_float();
        }
    }
    // A sound of overlays.big, a BIG4 archive: the count at 8, from 16 on each one's {offset, size, name, 0}, big-endian.
    static std::shared_ptr<const MusicPcm> load_overlay(const std::filesystem::path& archive, const std::string& name) {
        std::string why = "not found";
        try {
            const auto big = read(archive);
            const auto word = [&](std::size_t at) { return std::uint32_t(big.at(at)) << 24 | std::uint32_t(big.at(at + 1)) << 16 | std::uint32_t(big.at(at + 2)) << 8 | big.at(at + 3); };
            std::size_t at = 16;
            for (auto left = word(8); left > 0; --left) {
                const std::size_t offset = word(at), size = word(at + 4);
                std::string entry;
                for (at += 8; big.at(at) != 0; ++at) entry.push_back(static_cast<char>(big[at]));
                ++at;
                if (entry != name + ".snr") continue;
                if (size < 8 || offset > big.size() || size > big.size() - offset) break;
                const auto sample = std::span(big).subspan(offset, size);
                if (auto pcm = decode_music(sample.first(8), std::make_shared<const std::vector<std::uint8_t>>(sample.begin() + 8, sample.end()), why)) return pcm;
                break;
            }
        } catch (const std::exception& e) { why = e.what(); }
        std::cout << "MUSIC overlay " << name << ": " << why << '\n';
        return nullptr;
    }
    std::unordered_map<std::uint64_t, Playlist> zone_playlists_;
    const Playlist* zone_{};
    bool zone_inside_{}, zone_latched_{};
    Playlist challenge_playlist_, contest_playlist_;
    bool challenge_waiting_{}, loading_{}, reel_{};
    int mission_kind_{};                                      // ==== career story ==== (mission_music)
    bool mission_photo_{}, mission_on_{}, mission_over_{};
    float mission_out_{};                                     // seconds until the world's music is back
    float mission_fade() const { return state_ == kMission && mission_photo_ ? 0.35f : 0.875f; } // until nothing is heard: aud_music's delayed fades (F916CF25, ACABBA8A, E3CE9B5D)
    void start_mission_song() {
        reset_stream();
        state_ = kMission; track_fade_ = 1.f;
        start_song(choose_song(challenge_playlist_, challenge_history_), 0.f);
    }
    void drop_mission_song() { // at once; the world's goes on unheard
        if (state_ != kMission) return;
        reset_stream();
        state_ = kEnvironment;
        stream_->set_gain(0.f);
    }
    int default_state_{kEnvironment}, state_{kEnvironment};
    FeMusicState fe_{FeMusicState::in_game};
    bool paused_{};
    std::uint32_t song_id_{};
    float song_volume_{1.f}, last_gain_{-1.f};
    int node_{-1};
    std::uint64_t queued_tag_{};
    std::optional<std::uint32_t> started_;
    int synced_index_{-1};
    std::vector<bool> player_played_; // ==== LB quick menu ==== Next Track's played history (sub_825E46B0)
    float track_fade_{1.f}; // PATH track volume (the leave-CAC fade)

    static int state_for(int mode) { return mode == 0 ? kNone : mode == 2 ? kPlayer : kEnvironment; }
    static std::vector<std::uint8_t> read(const std::filesystem::path& p) {
        skate3::io::ifstream f(p, std::ios::binary);
        if (!f) throw std::runtime_error("missing " + p.string());
        return skate3::io::read_rest(f);
    }
    // The iPod / DJ song id and name tables in the TU3 image (the game maps default.xex + TU3 at run time).
    void load_static_lists(std::span<const std::uint8_t> image) {
        constexpr std::uint32_t base = 0x82000000u;
        const auto u32 = [&](std::uint32_t va) {
            const auto o = static_cast<std::size_t>(va - base);
            if (va < base || o + 4 > image.size()) throw std::runtime_error("TU3 image: address out of range");
            return (std::uint32_t(image[o]) << 24) | (std::uint32_t(image[o + 1]) << 16) | (std::uint32_t(image[o + 2]) << 8) | image[o + 3];
        };
        const auto text = [&](std::uint32_t va) {
            std::string s; for (auto o = static_cast<std::size_t>(va - base); o < image.size() && image[o] && s.size() < 96; ++o) s.push_back(static_cast<char>(image[o]));
            return s;
        };
        for (std::uint32_t i = 0; i < 47; ++i) ipod_songs_.push_back({u32(0x8302E108u + 4 * i), text(u32(0x8302E048u + 4 * i))});
        for (std::uint32_t i = 0; i < 26; ++i) dj_songs_.push_back({u32(0x8302E230u + 4 * i), text(u32(0x8302E1C8u + 4 * i))});
        if (ipod_songs_[0].name != "IPOD_INVALID" || ipod_songs_[0].id != 0) throw std::runtime_error("TU3 image: IPOD song list not found");
    }
    static Playlist load_playlist(const assets::AttribDatabase& db, std::string_view name) {
        const auto* c = db.find_collection("aud_playlists", name);
        if (!c) { Playlist p; p.name = std::string(name); return p; }
        auto p = load_playlist_from(db, *c);
        p.name = std::string(name);
        return p;
    }
    static Playlist load_playlist_from(const assets::AttribDatabase& db, const assets::AttribCollection& collection) {
        Playlist p;
        for (const auto& f : db.resolve_all(collection)) {
            if (!f.value) continue;
            const auto type = db.name(f.value->type);
            if (type == "Sk8::Audio::ePlayListMode") p.mode = f.value->as_int32();
            else if (type == "Sk8::Audio::eChannelMapPreset") p.channel_map = f.value->as_int32();
            else if (type == "Sk8::Audio::DJSongInfo" && f.value->array) { // {id, f32 volume, f32 duration s, i32}
                p.dj = true;
                for (const auto& item : f.value->array->items) {
                    if (item.size() < 16) continue;
                    const auto be = [&](std::size_t o) { return (std::uint32_t(item[o]) << 24) | (std::uint32_t(item[o + 1]) << 16) | (std::uint32_t(item[o + 2]) << 8) | item[o + 3]; };
                    PlaylistEntry e; e.id = be(0); e.volume = std::bit_cast<float>(be(4)); e.third = static_cast<std::int32_t>(be(12));
                    p.songs.push_back(e);
                }
            }
            else if (type == "Sk8::Audio::IPodSongInfo" && f.value->array) {
                for (const auto& item : f.value->array->items) {
                    if (item.size() < 12) continue;
                    const auto be = [&](std::size_t o) { return (std::uint32_t(item[o]) << 24) | (std::uint32_t(item[o + 1]) << 16) | (std::uint32_t(item[o + 2]) << 8) | item[o + 3]; };
                    PlaylistEntry e; e.id = be(0); e.volume = std::bit_cast<float>(be(4)); e.third = static_cast<std::int32_t>(be(8));
                    p.songs.push_back(e);
                }
            }
        }
        return p;
    }
    float player_volume(std::uint32_t id) const {
        for (const auto& e : ipod_playlist_.songs) if (e.id == id) return e.volume; // state 7: the song's ipod_playlist volume
        return 1.f;
    }
    // ChooseSong 82499B68 for a non-DJ playlist; returns the song id.
    std::uint32_t choose_song(const Playlist& p, History& h) {
        const auto n = static_cast<int>(std::min<std::size_t>(p.songs.size(), 64));
        if (n == 0) return 0;
        const auto blocked = [&]() {
            std::uint64_t mask = 0;
            if (p.dj) return mask; // the Music Player's choices apply to the IPOD lists only
            for (int i = 0; i < n; ++i) if (!in_player_playlist(p.songs[static_cast<std::size_t>(i)].id)) mask |= 1ull << i;
            return mask;
        };
        const std::uint64_t all = n == 64 ? ~0ull : ((1ull << n) - 1);
        h.played |= blocked();
        if ((h.played & all) == all) h.played = blocked();
        if ((h.played & all) == all) return 0; // nothing enabled
        int pick = -1;
        if (p.mode == 0 || (p.mode == 2 && !h.first)) { // ORDERED / SHUFFLESTART after the first pick
            pick = h.current;
            for (int k = 0; k < n; ++k) { pick = (pick + 1) % n; if (!(h.played & (1ull << pick))) break; }
        } else {
            std::vector<int> open;
            for (int i = 0; i < n; ++i) if (!(h.played & (1ull << i))) open.push_back(i);
            pick = open[std::uniform_int_distribution<std::size_t>(0, open.size() - 1)(rng_)];
        }
        h.first = false; h.current = pick; h.played |= 1ull << pick;
        song_volume_ = p.songs[static_cast<std::size_t>(pick)].volume;
        return p.songs[static_cast<std::size_t>(pick)].id;
    }
    void step_player(int delta) {
        const int n = std::max(1, player_.count);
        if (player_.shuffle && delta > 0 && player_.count > 1) {
            int k = player_.current_index;
            while (k == player_.current_index) k = std::uniform_int_distribution<int>(0, n - 1)(rng_);
            player_.current_index = k;
        } else player_.current_index = ((player_.current_index % n) + delta + n) % n;
        play_player_song(current_player_song());
    }
    // event 0x16D750 with `ipod` = the song's static index; section 2 (event 0x37F4CB with `replay`) = its last part, 36 to 148 s.
    void start_song(std::uint32_t id, float volume, std::uint8_t section = 1) {
        const int k = song_index(id);
        if (!k) { song_id_ = 0; return; }
        const auto start = ipod_.nth_start(section, static_cast<std::uint32_t>(k));
        if (!start) { song_id_ = 0; return; }
        stream_->clear();
        on_game_ = false;
        song_id_ = id;
        if (volume > 0.f) song_volume_ = volume;
        node_ = ipod_.next(*start, 0).value_or(0xFFFF);
        last_gain_ = -1.f;
        started_ = id;
        std::cout << "MUSIC song " << k << ' ' << ipod_songs_[static_cast<std::size_t>(k)].name << " (" << std::hex << id << std::dec
                  << ") state " << state_ << " volume " << song_volume_ << (section == 2 ? ", its last part" : "") << '\n';
        pump();
    }
    // The PATH track: keep one sample queued beyond the one playing.
    void pump() {
        const MpfProject& project = on_game_ ? game_ : on_world_ ? world_ : ipod_;
        const char* set = on_game_ ? "game" : on_world_ ? "world" : "ipod";
        int guard = 0;
        // ==== career story ==== TU3 queues the next sample when less than the track latency is left (PATHI_seeknextnode
        // 829582A0, latency 3.0 s from musicTweaks; stream buffer 3.5 s): by time, not count. Two pieces were 10-20 s of an
        // ipod song but only 2.5-3 s of a race song (1.2-1.6 s samples), which ran dry on frame hitches (~8 % of a race).
        const auto enough = [&] { return stream_->queued() >= 2 && stream_->frames_ahead() >= 44100u * 7u / 2u; };
        while (song_id_ && node_ >= 0 && !enough() && ++guard < 64) {
            const auto& n = project.nodes()[static_cast<std::size_t>(node_)];
            // ==== career story ==== a race song's end markers branch on (the intro's to the body; the body's loops back with
            // repeat 31). PATHI_enternode / nextnode (RECOVERED): a node with repeat R loads the track counter with R and its
            // branch is decided by the counter (31 .. 1 loop, 0 the end). INFERRED: loaded once per stay on that marker (a
            // reload on every pass would never end). The other projects keep the earlier stop at an end marker.
            if (n.end() && on_game_ && !n.branches.empty()) {
                int decision = controller_;
                if (n.repeat > 0) {
                    if (repeat_node_ != node_) { repeat_node_ = node_; repeat_count_ = n.repeat; }
                    decision = repeat_count_;
                    repeat_count_ = std::max(0, repeat_count_ - 1);
                }
                const auto next = project.next(static_cast<std::uint16_t>(node_), decision);
                node_ = next && *next < project.nodes().size() ? *next : -1;
                continue;
            }
            if (n.end()) { node_ = -1; break; }
            // index 0xFFFE: a random decision controller for this node's branch (PATHI_nextnode); 0xFFFD: names a race song's overlay (start_race_song)
            const bool control = n.index == 0xFFFE || n.index == 0xFFFD || n.index == 0xFFFC; // (0xFFFC: game.mpf's sample-less hop)
            if (!n.start() && !control) {
                auto pcm = library_.segment(set, n.index);
                if (!pcm) { std::cout << "MUSIC missing segment " << set << '/' << n.index << '\n'; node_ = -1; break; }
                stream_->queue({std::move(pcm), ++queued_tag_});
                // a DJ song's sample chain jumps to the other mix's chain (the controller crossed 75): the log says so
                if (on_world_ && last_world_node_ >= 0 && node_ != last_world_node_ + 1)
                    std::cout << "MUSIC DJ mix switch: world.mpf node " << last_world_node_ << " -> " << node_ << " (controller " << controller_ << ")\n";
                if (on_world_) last_world_node_ = node_;
            }
            const int decision = n.index == 0xFFFE ? static_cast<int>(rng_() & 0x7Fu) : controller_;
            const auto next = project.next(static_cast<std::uint16_t>(node_), decision);
            node_ = next && *next < project.nodes().size() ? *next : -1;
        }
    }
    bool song_over() const { return song_id_ && node_ < 0 && stream_->queued() == 0; }
    void pause(bool hard) {
        if (paused_) return;
        paused_ = true;
        stream_->set_pitch(0.f, hard ? 0.f : kPitchRamp);
    }
    void resume() {
        if (!paused_ || default_state_ == kNone) return; // (Off stays silent after a film, a loading screen or a replay)
        paused_ = false;
        stream_->set_pitch(1.f, kPitchRamp);
    }
    // MusicCore::ResetStream: pitch back to 1.0 over the ramp time, queued events cleared.
    void reset_stream() {
        stream_->clear();
        song_id_ = 0; node_ = -1; on_world_ = false; on_game_ = false; controller_ = 0; repeat_node_ = -1;
        if (default_state_ == kNone) return;
        paused_ = false;
        stream_->set_pitch(1.f, kPitchRamp);
    }
};

} // namespace skate3::viewer::audio
