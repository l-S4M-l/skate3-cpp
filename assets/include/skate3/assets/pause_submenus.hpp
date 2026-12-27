// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The pause crossbar's offline submenus, each the retail movie run by RetailScreen with the native side TU3's FE state
// gives it (research/PAUSE_SUBMENUS.md has the evidence: FE states, natives, return shapes).
#include "skate3/assets/retail_screen.hpp"
#include "skate3/assets/text_edit.hpp"
#include "skate3/assets/trick_analyzer.hpp"
#include "skate3/assets/stats_backend.hpp"
#include "skate3/assets/profile_progression.hpp"
#include "skate3/assets/native_challenge_status_save.hpp"
#include <array>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace skate3::assets {

class AttribDatabase;
struct AttribCollection;
class ProfileSave;

// A trick's or a tutorial's controller input (TrickButtonInputs Hash_03ACC9F200807B87): up to four {eSk8ControllerGesture, button,
// connector}, 0 = none.
using TrickInputs = std::array<int, 12>;
TrickInputs trick_inputs(const AttribDatabase&, const AttribCollection&);
TrickInputs trick_inputs(const AttribDatabase&, std::string_view name); // a scoring_trick, else a scoring_tutorial (0x82661238)
AptValue trick_input_row(const TrickInputs&); // as the movies read it: [count, then a gesture, a button and a connector name per slot]

// The profile's game settings block (TU3 ProfileBackEnd, dword_8306707C + 0x80; defaults sub_824FFAB0; saved as chunk
// "ProfileBackEnd::Settings" v13). Game Settings, the Music Player and On Screen Help edit it; the host applies it.
struct GameSettings {
    float sfx_volume = 1.f, dialog_volume = 1.f, music_volume = 1.f; // +0x80 / +0x84 / +0x88
    bool subtitles = false;      // +0x9D (on by default only for IT / ES / NL / other UI languages)
    bool minimap = true;         // +0x9E
    bool trick_analyzer = false; // +0x9F On Screen Help
    bool manual_meter = false;   // +0xA1 On Screen Help
    bool vibration = true;       // +0xA3
    bool hud = true;             // +0xA4
    bool cameraman = false;      // +0xA5
    int units = 1;               // +0xA8 0 metric, 1 imperial
    int difficulty = 1;          // +0xB4 Play Mode: 0 Easy, 1 Normal (the factory default), 2 Hardcore
    int hom_mode = 0;            // +0xB8 Hall of Meat mode
    int camera_angle = 0;        // +0xBC 0 low, 1 high
    bool invert_y = false, invert_x = false; // +0xC0 / +0xC1 offboard axes
    bool auto_sign_in = true;    // +0xC2
    bool grind_transparency = false;         // +0xC3
    std::array<bool, 5> skatefeed{true, true, true, true, true}; // +0xC4..+0xC8 boot flow, chyron, incoming, outgoing, status
    int music_mode = 1;          // settings+212: 0 Off, 1 World (interactive), 2 Music Player (ProfileBackEnd::eMusicMode)
    // The Music Player playlist (FE data +248 ids / +648 count / +208 index; ProfileBackEnd::MusicPlayer v3): every song
    // id once, slots [0, music_count) the enabled songs in play order, the rest the disabled ones. Empty = not set yet
    // (the music system fills in the default: all 46 songs in the static order, profile init 825009F0).
    std::vector<std::uint32_t> music_playlist;
    int music_count = 0, music_song_index = 0;
    bool music_shuffle = false;  // GetIsShuffle / SetIsShuffle (FE data; not in the save chunk as far as recovered)
    bool operator==(const GameSettings&) const = default;
};

// Learn > Trick Guide: tricks/trickguide.swf, FrontEndState_TrickGuide (FE state 14). Three levels (categories,
// sub-categories, tricks) from scoring_trickcategory / scoring_tricksubcategory / scoring_trick (private/menu/trickguide.txt).
class TrickGuideScreen final : public RetailScreen {
public:
    explicit TrickGuideScreen(std::shared_ptr<const AptMovieContext>);
    // anim: the demonstration clip (Hash_3B71EA27D53D7C4F, "trickguide_<x>_01"); camera: its trickbook_camera_tracks number
    // (Hash_3D3A79F16DCB54BB -> Hash_FB37E863C5C1700D), -1 none (SetNewTrickName 0x82619D38).
    struct Item { std::string title, desc; bool has_tricks = false; TrickInputs slots{}; std::vector<Item> children; std::string anim; int camera = -1; };
    const std::vector<Item>& categories() const { return categories_; }
    // ==== trick guide ==== the game's db.big (set by the host): the menu, clips and camera tracks are read from it at run time
    // (scoring_trickcategory / scoring_tricksubcategory / scoring_trick); private/menu/trickguide.txt is the HOST fallback without it.
    std::filesystem::path db_big;
    // The demonstration the scene plays (NISManager::SetTrickGuideAnim 0x8285F628): OnEnter (0x82618A40) starts
    // trickguide_fs_noseblunt_01 on camera track 1; a highlighted trick (or a sub-category without tricks) is sent once 60 ms
    // (OnUpdate_CC 0x82619A20, 16 ms FE ticks) have passed since the previous send. `serial` counts the sends.
    struct Demo { std::string anim; int camera = 1; std::uint64_t serial = 0; };
    const Demo& demo() const { return demo_; }
    void update(double seconds) override;
protected:
    void on_prepare() override { if (categories_.empty()) load(); }
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    const std::vector<Item>* rows() const;           // the current level's entries
    const Item* highlighted() const;
    bool has_sub_menu() const;                        // CurrItemHasSubMenu 0x826192A0
    void select(int index);                           // OnMenuSelect 0x82618D98
    void load();                                      // data_dir is set by the host after construction
    std::vector<Item> categories_;
    int level_ = 0, selection_ = 0;
    std::array<int, 2> history_{};
    bool skipped_level1_ = false;                     // a category with one sub-category lists its tricks directly
    TrickInputs slots_{};                             // SetNewTrickName 0x82619D38
    bool load_db();                                   // the db.big path of load()
    std::string shown(const std::string& key) const;  // a menu Text as the movie shows it (non-ID_ keys localized here)
    Demo demo_, selected_;                            // mLastSelectedTrickName / mSelectedTrickName (+ camera track +8)
    double send_delay_ms_ = 60.0;                     // this + 332
};

// Options > Extras: main/extras.swf, FrontEndState_Extras (18). Enter Cheat Code pushes the keyboard state 46 in TU3 (the
// console's keyboard); the port's stand-in is the host's TextEntryPopup on popup/sk8popup, drawn over this screen. Credits
// pushes CreditsScreen (state 25); videos lists the fe_movie entries.
class CreditsScreen;
class TextEntryPopup;
class ExtrasScreen final : public RetailScreen {
public:
    explicit ExtrasScreen(std::shared_ptr<const AptMovieContext>);
    void set_credits(CreditsScreen* credits) { credits_ = credits; }
    void close() override;
    bool input(FeInput) override;
    void update(double seconds) override;
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const override;
    bool is_open() const override;
    // Cheat code entry (option 0, OnMenuSelect 0x826558E8): Keyboard::SetData 0x826397D8 with the title Localizer(GetOptionTitle(0))
    // = ID_EXTRA_CHEAT_CODE, the default text "" (0x820627D7), KeyboardAcceptCallback, no cancel callback, mask 0, length 0x200 and
    // "an empty text is accepted" (+0x64D), then PushState(46). The host's sk8popup entry (as CreateSkaterScreen::popup_screen): the
    // code is typed there, A accepts, B cancels (TU3: the keyboard pops, nothing else). Null: the row reports that it cannot open.
    TextEntryPopup* code_popup = nullptr;
    // The accepted text (KeyboardAcceptCallback 0x82655F98 keeps at most 32 bytes) goes to the host once the entry popup has closed
    // (TU3: the callback posts FE event 0x416E18F6, handled after the keyboard state popped). The host runs the compare and the
    // effect handler (cheat_codes.hpp: they need the game mode, the profile and the world) and shows TU3's popup. Unset (screen-only
    // use): the compare runs here with free skate assumed and the popup text goes to the header.
    std::function<void(const std::string& code)> on_code;
    std::string last_result; // the popup text id of the last code (cheats::Outcome::text when the host leaves on_code unset)
protected:
    void on_open() override { videos_ = false; accepted_code_.reset(); }
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    void open_code_entry();
    void run_code(const std::string& code);
    CreditsScreen* credits_ = nullptr;
    bool videos_ = false;
    std::optional<std::string> accepted_code_; // waits for the entry popup's outro
};

// Extras > Credits: extras/credits.swf (FE state 25) rolling the port's own credits (FECredits natives; CreditsScreen::load).
class CreditsScreen final : public RetailScreen {
public:
    explicit CreditsScreen(std::shared_ptr<const AptMovieContext>);
    void update(double seconds) override; // the roll stops with the port's credits centred (HOST)
protected:
    void on_prepare() override { load(); }
    void on_open() override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    struct Line { std::string text; int size = 18; float spacing = 2.f; };
    void load();
    std::vector<Line> lines_;
};

// SinglePlayer > Profile: Career: profile/offline_skateProfile.swf (FE state 61): progression, stats, personal bests.
// Statistics and personal bests use the local profile backend.
class ProfileScreen final : public RetailScreen {
public:
    ProfileScreen(std::shared_ptr<const AptMovieContext>, ProfileSave&, ProfileProgression);
    std::function<StatsRows(bool)> statistics;
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    ProfileSave& profile_;
    ProfileProgression progression_;
    std::optional<NativeChallengeStatusChunk> status_;
    std::vector<const ProfileProgression::Row*> milestones_, groups_;
    std::uint64_t board_sales_ = 0;
    int tab_ = 0;
};

// Options > Music Player: musicplayer/musicplayertest.swf (FE state 26): volume, Interactive / Playlist mode, the song
// list with on/off and the playing song. No audio plays yet: it edits the settings the music system reads.
// The music system's side of the Music Player (MusicPlayerCmdTranslator natives that reach Sk8::Audio::MusicSystem),
// supplied by the host. Any member may be empty (no music system): the screen then only edits GameSettings.
struct MusicPlayerBackend {
    std::function<std::vector<std::uint32_t>()> default_songs;           // GetDefaultSongList: the static IPOD order
    std::function<std::array<std::u16string, 3>(std::uint32_t)> song_info; // GetSongInfo: [artist, title, album]
    std::function<void(std::uint32_t)> play;                            // Play: cMsgStartMusicPlayerSong
    std::function<void(int)> step;                                      // PlayNextSong (+1) / PlayPrevSong (-1)
    std::function<std::uint32_t()> current_song;                        // GetCurrentSongId (0 outside the player state)
};
class MusicPlayerScreen final : public RetailScreen {
public:
    // `backend` is the host's (it may be filled in after the screen exists; null = settings only).
    MusicPlayerScreen(std::shared_ptr<const AptMovieContext>, GameSettings&, const MusicPlayerBackend* backend = nullptr);
    std::vector<std::uint32_t> songs; // GetDefaultSongList order (the static IPOD list)
    bool enabled(std::size_t song) const;  // IsSongInPlayList: in the first music_count playlist slots
protected:
    void on_prepare() override { load(); } // every open: the song list comes from the music system once it exists
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    void load();
    void toggle(std::size_t song);   // ToggleSongInPlayList 0x8260B5D0: across the enabled boundary (the last stays on)
    void restore();                  // RestorePlaylist 0x825AD160: every song, default order
    GameSettings& settings_; // music_volume (settings+136 = +0x88), music_mode, the playlist
    const MusicPlayerBackend* backend_;
    bool loaded_ = false;
    int tab_ = 0, highlighted_ = 0;
    bool edit_ = false;
};

// Options > Game Settings: options/options.swf (FE state 45, template 90). Screens and rows are the TU3 tables
// (CrossbarTables::settings_rows / settings_screens); values live in GameSettings.
class VideoCalibrationScreen;
class OptionsScreen final : public RetailScreen {
public:
    OptionsScreen(std::shared_ptr<const AptMovieContext>, const CrossbarTables&, GameSettings&);
    void set_video_calibration(VideoCalibrationScreen* screen) { calibration_ = screen; }
    bool free_play = false;      // Video Settings picks screen 6 (free skate) instead of 4 (career)
    bool play_mode_only = false; // the next opening shows the Play Mode page alone and B leaves it (the end options' Change Difficulty, 825F13F8: +68 = 2, +79 = 1)
    bool input(FeInput) override;
    void update(double seconds) override;
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const override;
    bool is_open() const override;
    std::function<void(int row)> changed; // a value row changed (row index): the host applies live settings (HUD)
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    int row_at(int index) const;  // screens[+68][index] (-1 outside the list)
    void change(int row, int direction);
    const CrossbarTables& tables_;
    GameSettings& settings_;
    VideoCalibrationScreen* calibration_ = nullptr;
    int screen_ = 0, selection_ = -1; // Options +68 / +72
    bool alone_ = false;              // Options +79
};

// Game Settings > Video Calibration: options/videocal.swf (FE state 51, template 91): three static pages stepped by A / B.
class VideoCalibrationScreen final : public RetailScreen {
public:
    explicit VideoCalibrationScreen(std::shared_ptr<const AptMovieContext>);
protected:
    void on_open() override;
    bool on_input(FeInput) override;
private:
    int step_ = 0; // +60
};

// Create > Replay Editor: replay_editor.hpp (ReplayEditorScreen, FE state 12).

// SinglePlayer > Edit Skaters: TeamSkater_Selection/team_management (TeamManagement natives 825C3498), FE state 63 (vtable
// 0x82305898, OnEnter 0x82651900 opens screen 108, ReceiveInput 0x82651EE0, OnMenuHilight 0x82651E50, OnMenuSelect 0x82651C70).
// A card for the player and one per signed teammate; the menu works on the lit one. X / Change Name push the keyboard state 46
// (team name / the lit skater's name); Y shows the logo grid (SetState 20); Import Skater pushes state 68. HOST: the keyboard's
// stand-in is the host's TextEntryPopup on popup/sk8popup, drawn over this screen (name_popup, as ExtrasScreen::code_popup); the
// team name, logo and player name are also kept in `save_path`.
class ImportSkaterScreen;
class TextEntryPopup;
// The characters TU3's name keyboards take (masks 0 / 1); empty: letters, digits and space.
std::string keyboard_characters(const std::function<std::u16string(std::string_view)>& localize);
class TeamManagementScreen final : public RetailScreen {
public:
    explicit TeamManagementScreen(std::shared_ptr<const AptMovieContext>);
    // The cards are Create-A-Skater's slots: 0 the player, 1..4 the teammates.
    std::function<std::vector<std::string>()> teammate_names;                 // the signed ones' names, asked at every opening
    std::function<void(int slot)> edit_skater, import_skater;                 // the host pushes Create-A-Skater / the preset skaters
    std::function<void(int teammate, const std::string& name)> name_teammate; // a teammate's new name
    std::function<void()> nameless;                                           // the page opened for a team without a name (popup 302)
    void set_import(const ImportSkaterScreen* screen) { import_ = screen; }   // the list over this page, which is not drawn under it
    void close() override;
    bool is_open() const override;
    bool input(FeInput) override;
    void update(double seconds) override;
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const override;
    std::string player_name = "The Legend"; // the profile name (ProfileData +40); the skater picker's player row text (the movie adds '#')
    std::filesystem::path save_path = "private/cas/team.txt";
    // ==== saves ==== The profile save: when set, the team name / logo come from its Progression::TeamData and the player name
    // from its ProfileData (save_hooks::read_team), and every change is written back there too (save_path stays a mirror).
    ProfileSave* profile = nullptr;
    // Name entry (RECOVERED: X 0x82652118 / Change Name 0x82651D80.. call Keyboard::SetData 0x826397D8 with the title
    // ID_TEAM_MANAGEMENT_ENTER_NEW_TEAM_NAME / ..._TEAMMATE_NAME, the current name as the text, callbacks 0x826521E0 / 0x826522A0,
    // mask 0, length 0x10 and "an empty text is accepted", then PushState(46)). The host's sk8popup entry: the name is typed
    // there, A accepts (HOST: an empty name keeps the old one), B cancels. Null: the name cannot be changed.
    TextEntryPopup* name_popup = nullptr;
    void open_name_entry(bool team);
    static constexpr std::size_t kMaxName = 16; // the 17-byte name buffers (0x827C7418); the keyboard's length 0x10
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
public:
    // ==== career story ==== the "New Teammate!" screen's keyboard (TU3 state 66, OnMenuSelect 8264FB90: Keyboard::SetData titled
    // ID_TEAM_MANAGEMENT_ENTER_NEW_TEAMMATE_NAME with an empty text; an empty accepted name is accepted). The same entry popup
    // as this screen's names; the host draws it over the teammate screen. False: no popup movie.
    bool open_new_teammate_name_entry(std::function<void(const std::string&)> accepted);
    // ==== career story ==== the logo choices read from the game (db.big challenge_team_logos/predefined: name, asset id)
    // instead of the converted list; set before the screen first opens.
    void set_logos(const std::vector<std::pair<std::string, std::string>>& named_assets) {
        logos_.clear();
        for (const auto& [name, asset] : named_assets) logos_.push_back({name, asset});
    }
    // ==== career story ==== a new career's "choose your team's logo" page (TU3 82704F30: FE state 63 with the movie's state 30): the
    // team's name over the logo grid, A gives the logo's name to `chosen`. Nothing is saved from here.
    void choose_first_logo(std::string team_name, std::function<void(const std::string& logo)> chosen) { team_name_ = std::move(team_name); first_logo_ = std::move(chosen); }
    void read_save(); // the team's name and logo and the player's name, from the save
private:
    struct Logo { std::string name, asset; };
    void save() const;
    std::string& selected_name() { return selected_ ? mates_[static_cast<std::size_t>(selected_ - 1)] : player_name; }
    std::vector<Logo> logos_;   // private/menu/teamlogos.txt
    std::string team_name_, logo_asset_;
    std::function<void(const std::string&)> first_logo_;
public:
    const std::string& team_name() const { return team_name_; }   // ==== career story ==== for the teammate unlock screen
    const std::string& logo_asset() const { return logo_asset_; }
private:
    inline static int selected_ = 0; // dword_83083A04: the lit card, kept from visit to visit
    std::vector<std::string> mates_; // the teammates' names
    int mode_ = 0;              // +68: 0 teammates, 1 logos
    const ImportSkaterScreen* import_ = nullptr;
};

// The preset skaters: TeamSkater_Selection/import_skater (FE state 68, vtable 0x82305678, OnEnter 0x82653460 opens screen 114,
// ReceiveInput 0x82654270), over Edit Skaters (Import Skater, mode 0) and the New Teammate page (Preset Skaters, mode 1). Offline both
// list the same (GetSkaters 825C3E20): the header ID_PRESET_LISTING_TITLE and ID_TEAMMATE_PRESET_01..10, the
// data/cacrecipes/SavedRecipe<n>.bin records. B pops. HOST: no picture of the lit skater (TU3's photo service renders it).
class ImportSkaterScreen final : public RetailScreen {
public:
    explicit ImportSkaterScreen(std::shared_ptr<const AptMovieContext>);
    std::function<void(int preset)> chosen; // A on preset 0..9 (OnMenuSelect 826536D0); its owner asks first (popups 291 / 293)
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
};

// Create > skate.Park > New Park: skatepark/parksetup (FE state 58, vtable 0x82301BD0, SkatePark natives 825B3CE0). Lots and
// templates are `world` collections (private/menu/parks.txt); A starts the chosen template's park world.
class ParkSetupScreen final : public RetailScreen {
public:
    explicit ParkSetupScreen(std::shared_ptr<const AptMovieContext>);
    struct Template { std::string name, title, thumbnail, park_file; };
    struct Lot { std::string name, title, world_stream; std::vector<Template> templates; std::uint32_t unlock = 0; };
    // A on an unlocked park: the host travels there (TU3 0x825D26C8 posts the world travel for the template).
    std::function<void(const Lot&, const Template&)> start_park;
    // Whether the lot's `Unlock` (a WORLDS unlockable) has been given (825D2B18; unset: all of them), and A on one that has not.
    std::function<bool(const Lot&)> unlocked;
    std::function<void()> locked_chosen;
    // lot / template records ("lot", name, title, stream, unlock) / ("template", lot, name, title, thumbnail, park file), as the game's world
    // collections give them (OnEnter 0x825D1BF8); unset: the exported private/menu/parks.txt.
    std::function<std::vector<std::vector<std::string>>()> records;
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    std::vector<Lot> lots_;
    int bar_ = 0, lot_ = 0, template_ = 0; // +92 selected bar, +84 lot, +88 template
};

// SinglePlayer > Party Play: partyplay/partyplay (DLC movie; FE state 31, vtable 0x82303710, FEPartyPlay natives 825BA9A8). Four
// pages: player count (2..4), each player's skater (the marquee pros), the event (Spot Battle / S.K.A.T.E. / Hall of Meat / 1-Up)
// and its location (ChallengeAIManager's challenges of that type). Data: private/menu/partyplay.txt.
class PartyPlayScreen final : public RetailScreen {
public:
    explicit PartyPlayScreen(std::shared_ptr<const AptMovieContext>);
    struct Location { std::string challenge, title, world, start; }; // start: "x,y,z" of its start locator
    // A on a location: TU3 0x8260F838 sets GM_PartyPlay and starts that challenge in its world (the rounds are challenges).
    std::function<void(const Location&, int players)> start;
    // The lists, read from the game data at run time by the host (db.big characters_marquee, the challenges and missions.big
    // locators). Unset or empty: the old converted private/menu/partyplay.txt (only when the game data is missing).
    struct Skater { std::string recipe, name_id; };
    std::function<std::vector<Skater>()> load_skaters;
    std::function<std::array<std::vector<Location>, 4>()> load_locations;
    // The players' skaters (marquee recipe names, e.g. "mike_carroll"), in player order: what vt[4] 0x8260ED48 loads.
    std::vector<std::string> player_recipes() const;
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    const std::vector<Location>& locations() const { return locations_[static_cast<std::size_t>(event_)]; }
    std::vector<std::string> skaters_;          // name ids, the marquee list 0x830C1220 (usable entries)
    std::vector<std::string> recipes_;          // the same rows' recipe names
    std::array<std::vector<Location>, 4> locations_;
    int page_ = 0, players_ = 2, player_ = 0;  // +96 page, +100 player count, +120 player being edited
    std::array<int, 4> skater_{};               // +64.. each player's marquee index
    int event_ = 0, location_ = 0;              // PartyPlayBackEnd +12 event, +20 location
    bool started_ = false;                      // +124: input ignored once the challenge is starting
};

// ==== Party Play ==== the "ready" screen between turns: partyplay/partyplay_start (DLC movie; FE state 32, screen 68 PartyPlayPress_Start).
// RECOVERED: FrontEnd.OpenPressADialog 0x828545D0 stores (player, round) at state 32 +60 / +64 and pushes it unless it is up; the
// movie's OnLoaded shows FEPartyPlay.GetRoundText 0x825BACB0 (ID_PARTY_PLAY_ROUND with the round) and GetPlayerReadyText 0x825BAD18
// (ID_PARTY_PLAY_PLAYER_READY with the player). INFERRED (the graphs wait for it in round_setup / prepare_follower / countdown):
// A closes it and the challenge gets hudcomplete.
class PartyPlayStartScreen final : public RetailScreen {
public:
    explicit PartyPlayStartScreen(std::shared_ptr<const AptMovieContext>);
    void setup(int player, int round) { player_ = player; round_ = round; accepted_ = false; }
    bool take_accepted() { return std::exchange(accepted_, false); }
    std::function<std::string(std::string_view key, int value)> format; // the host's localizer (FormatString with one value)
protected:
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    int player_ = 1, round_ = 1;
    bool accepted_ = false;
};

// The local browsers on browser/browser (CommonBrowser, screen 1; FE state 59, vtable 0x82304260; natives 825B75C0), one row of
// 8 thumbnails: Create > skate.Park > My Parks (content type 2, mode LocalSkateParkDataReady) and skate.Reel > My Replays (type
// 1, LocalVideoDataReady) / My Photos (type 0, LocalPhotoDataReady). HOST items: the parks you have placed objects in or saved
// (private/parks/<park>.layout / .name, the port's park save), A loads one; no replays or photos (the Replay Editor's saving and
// photos are not ported), so those two lists are empty.
class CommonBrowserScreen final : public RetailScreen {
public:
    explicit CommonBrowserScreen(std::shared_ptr<const AptMovieContext>);
    enum class Content { photos = 0, videos = 1, parks = 2 }; // GetCurrentContentType
    void set_content(Content content) { content_ = content; } // before open()
    struct Park { std::string lot, title, world_stream, date, name; std::uint32_t id = 0; std::string author; }; // id: the SPARK item
    std::function<void(const Park&)> load_park;   // OnMediaThumbSelected 0x825B8268
    std::function<std::vector<Park>()> list_parks; // the saved parks (SPARK_SKATER DDATA); unset: the port's old private/parks layouts
    std::function<void(const Park&)> delete_park; // OnMediaThumbDelete (0x82626C18 / 0x826281D0 / 0x8262ABA0 -> RequestDelete)
    void refresh();                               // the list again (after a delete), selection kept in range
    std::function<std::string(std::uint32_t id)> memcard_texture; // a saved item's thumbnail as an FE image name ("" = none)
    std::filesystem::path parks_dir = "private/parks";
    AptValue global(std::string_view) override; // _global.FECommonBrowserMode_* (table 0x8302792C, value = index)
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    int data_ready_mode() const; // LocalPhotoDataReady 2 / LocalVideoDataReady 3 / LocalSkateParkDataReady 4
    Content content_ = Content::parks;
    std::vector<Park> parks_;
    int index_ = 0, window_ = 0; // +80 selected item, +96 window of 8
};

// A typed text over popup/sk8popup (the Popup natives: GetDescription, GetNumOptions, GetOption, IsPopupCancelable): the port's
// stand-in for TU3's keyboard state 46, which shows the console's keyboard. The description is the title and the text typed so
// far; A accepts, B cancels. EVERY typed entry of the front end is one of these (a new one included: recover the title id TU3
// gives Keyboard::SetData 0x826397D8 and open this popup over the screen that asked, never type on the screen itself): Save
// Park (0x8270A278: ID_SKATEPARK_NAME_PARK, the park's current name), Extras' cheat code (ExtrasScreen::code_popup) and Edit
// Skaters' team / teammate names (TeamManagementScreen::name_popup). The editing is TextEdit (text_edit.hpp): a caret, a
// selection and the clipboard, fed by the host's key queue (HOST: the console keyboard does its own editing).
// How a TU3 popup ends besides its options (sPopupInfo, StateManagerFrontEndBase::OpenPopup 82D0A8D0): B when mIsCancellable
// (the select callback with -1, e.g. StateOnlineSignIn::CancelPopupCallback 826EF678), or its owner closing it after an event
// (ClosePopup 82D0A628 from the owner's update; the host runs `elapsed` after `after_ms` of frames while it is shown).
struct PopupWait {
    bool cancelable = false;
    std::function<void()> cancelled;
    double after_ms = -1.0;
    std::function<void()> elapsed;
};
// A TU3 option popup over popup/sk8popup (FE popup templates: a title, a description and 0..n option ids, e.g.
// ID_SKATEPARK_ALREADY_EXISTS with [ID_COMMON_YES, ID_COMMON_NO]). The movie's menu picker moves the highlight (sk8popup's
// UpdateInput hands every key but a cancelling B to mcPanel.mMenuPicker.UpdateInput, R) and reports the row with
// Game.OnMenuHilight(menu, row); the host keeps that index (stepped and clamped first, INFERRED, for a picker that reports
// nothing) and reports A as chosen(index), B (when cancelable) as cancelled(). A popup
// without options (0x26 ID_ONLINE_SIGNING_IN) has nothing for A to choose (INFERRED: the movie offers no button).
// HOST (user rule, 2026-12-01): a question takes its answer from the frame it opens, so the movie's intro is over at once.
class ChoicePopup final : public RetailScreen {
public:
    explicit ChoicePopup(std::shared_ptr<const AptMovieContext>);
    std::string title_id = "ID_COMMON_WARNING_TITLE", description_id;
    std::vector<std::string> options;              // localisation ids
    bool cancelable = false;
    int default_option = 0;
    std::function<void(int)> chosen;
    std::function<void()> cancelled;
    void update(double seconds) override;
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    int index_ = 0;
    int pending_moves_ = 0; // up / down taken before the movie's picker is up, replayed to it then
    bool shown_ = false;    // the first update ran the intro
};

// Coach Frank's note after a Skate School lesson (Notifications101.Show101 827D0040 -> FE state 30 FrontEndState_Challenge101, OnEnter 825EC698,
// ReceiveInput 825EC6E8; screen 37 tutorials/skate101): Frank beside the lesson's text, without its title; A goes on, B does nothing.
class Challenge101Screen final : public RetailScreen {
public:
    explicit Challenge101Screen(std::shared_ptr<const AptMovieContext>);
    std::string description_id;
    std::function<void()> closed;
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
};

class TextEntryPopup final : public RetailScreen {
public:
    explicit TextEntryPopup(std::shared_ptr<const AptMovieContext>);
    std::string title_id;                          // the localized prompt
    std::function<std::string()> initial_text;     // asked on every open
    std::function<void(const std::string&)> accepted;
    std::size_t max_length = 16;
    // The characters type() takes; empty = letters, digits and space (Save Park). TU3's keyboard state checks an accepted text of
    // mask 0 / 1 against the localized ALL_VALID_ALPHANUMERIC_CHARACTERS (0x82639590; a miss opens popup 0x107 and the keyboard
    // again): an owner that sets that string here gets the same texts through, checked per key (HOST) instead of after accept.
    std::string valid_characters;
    bool entering() const { return RetailScreen::is_open() && !done_; } // false once A / B has been taken (the outro)
    void type(char c) { key(TextKey{TextKey::Kind::character, c}); }
    // One typed key (a character, an editing key, a clipboard key): ignored unless entering().
    void key(const TextKey&, const TextClipboard& = {});
    const TextEdit& edit() const { return edit_; }
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    TextEdit edit_;
    bool done_ = false;
};

// Edit Skaters > Edit Skater (Create-A-Skater, FE state 15): assets/create_skater.hpp.

// skate.Park editor (LB + B "Edit Park" in a park): objectdropper/objectdropper (FE state 53, SkatePark natives 825B3CE0).
// The catalogue is the game's (private/menu/park_catalog.txt: fe_park_categories + the parkassets recipes); the host places
// the chosen object (HOST: in front of the skater, previewed as its bounds until the park reloads with it).
struct ParkEditModel {
    struct Item { std::string name, asset, unlock; }; // unlock: the recipe cap.Unlock tag ("" = none)
    struct Sub { std::string name, label, icon; std::vector<Item> items; };
    struct Super { std::string name, label, icon; std::vector<Sub> subs; };
    std::vector<Super> supers;          // the catalogue as the movie lists it (filtered by visual type and size, below)
    int super_index = 0, sub_index = 0, item_index = 0;
    // ---- variants (research/park_editor/remaining.md 1) ----
    // Visual types: the collections of class 0x0BF4B510 (ECF326130BF4B510) with attribute E110094B3121CE36 (the style string), vault
    // order (INFERRED): university / industrial / plaza ("downtown"). A model's style = the suffix after its LAST '_' (0x8287E980),
    // its size class = the third token when the first '_' is at index 2: sm/sml 1, md/med 2, lg/lrg 3, else 0 (0x8287EBA8).
    struct VisualType { std::uint64_t key = 0; std::string style, label; };
    std::vector<VisualType> visual_types;
    std::vector<Super> catalog;          // every item (the host's); supers = catalog filtered by refilter()
    // The Feng Shui bars (0x8288F1B8, set by the host each tick): terrain = (bar4C, bar50), smackables = (bar54, bar58), G+0x174C.
    std::array<float, 2> terrain_bar{}, smackable_bar{};
    bool feng_shui_warning = false;
    int style_index = 0;                 // Cm+248: the catalogue's visual type (ctor: the first type)
    int size_filter = 1;                 // Cm+256: the catalogue's size (ctor 1; RefreshSize cycles 1 -> 2 -> 3 -> 1, 0 / 4 stay)
    int style_of(std::string_view model_name) const;           // visual type index of a model name, -1 none
    static int size_of(std::string_view model_name);           // 0x8287EBA8
    void refilter();                     // 0x8287FE88 + 0x82880708: rows kept iff style matches (or either is none) and size matches
                                         // (or either is 0); empty sub-categories / super-categories are dropped; indexes clamped
    bool selecting_sub = true;
    enum class Mode { free_cam, catalog, manipulate } mode = Mode::free_cam;
    float yaw = 0.f, distance = 4.f;   // the held object's turn and distance ahead (manipulate)
    // The live cursor (world x y z) the host moves with the left stick, and the editor camera's heading it follows; unset when the
    // editor opens (the host starts it `distance` ahead of the skater). `distance_seen` turns up / down into a nudge.
    std::optional<std::array<float, 3>> cursor;
    float camera_yaw = 0.f, distance_seen = 4.f;
    std::string held;                  // asset being placed ("" = none)
    int placed = 0, deleted = 0;       // what the host did this session (the park reloads when either is non-zero)
    bool place_request = false, delete_request = false;
    // Object dropper outside a park (the open world): the movie's world-spawner mode (SkatePark.IsWorldSpawner true,
    // AreWeInSkatePark false), props only. With `sim` set this is TU3's FE state 55 (spawner_tu3_input); placed objects are the
    // host's live props, saved in SKATER.P (DynamicObjectsBackEnd::Data).
    bool world_spawner = false;
    // Move an existing prop: the host sets pick_available while the cursor is on one; A then asks it to pick that prop up
    // (pick_request) and the screen goes straight to manipulate, where A places it again.
    bool pick_available = false, pick_request = false;
    const Item* current_item() const;

    // ---- the catalogue preview and the locked items (research/park_editor/remaining.md 1.4 Port; the catalogue object E+80 / S+64) ----
    std::string preview_asset;      // cat+96: the item whose held preview was requested ("" = none)
    std::string stream_asset;       // Cm+32: the last item 825D1480 queued for streaming (never cleared; the bars' item, G+5965)
    bool preview_pending = false;   // cat+108: requested by 825D1480; 825D15C8 creates it on the next update
    bool preview_kept = false;      // cat+16 (E+96): A made the preview the manipulated item (825D10A8 keeps it)
    bool info_pending = false;      // E+700: RefreshInfo (27) once the preview exists (825C84A8; state 53 only)
    void refresh_item();            // 825D1480: a new item drops the held preview (8288D330) and requests the new one
    void leave_catalogue();         // 825D10A8: an uncommitted preview is dropped
    void preview_tick();            // OnUpdate 825C84A8 / 825C6058 in catalogue mode: 825D15C8, then (53) RefreshInfo
    bool find_in_catalogue(std::string_view name); // 82881C00: the filters follow the model, then its (super, sub, item)
    // An item's unlock tag (recipe cap.Unlock) as the catalogue's lock tests read it.
    struct UnlockState {
        bool unlocked = true;  // 82882060: no tag, or UnlockablesBackEndCore::IsUnlocked(7 SKATEPARK_SET, FNV-1(tag), fromDLC 1)
        bool drpepper = false; // 82881F40: FNV-1(tag) == FNV-1 of the promo unlock's name (82510B18)
        bool withheld = false; // 82881D90 -> 825041F8: a dlc_mapping lists it in C90D657030918FDB (state 53: a sound, no popup)
        bool dlc = false;      // 82881E68 -> 82503E10(7, id, 0): a dlc_mapping's `unlocks` sells it (its offer text pointer)
        bool newly = false;    // 82882140 -> 82503B60(7, id): the unlock record's mIsNew (profile set first, then the DLC set; +36 off)
    };
    UnlockState unlock_state(const Item&) const; // through Sim::unlock_state; every item open without it
    // Popup templates 0x83028050 + id * 0x38 (FrontEndManager::OpenPopup 825DECD8): 0xBC..0xC2 (entry_exit.md 4.4) and the EA
    // Nation sign-in templates the store flow behind YES on 0xC0 / 0xC1 reaches (0x26, 0x2A, 0x4A, 0x50, 0x55, 0x7E, 0x83;
    // remaining.md 1.6).
    struct PopupTemplate { std::string_view title, text; std::array<std::string_view, 2> options; int count = 1; };
    static const PopupTemplate* popup_template(int id);
    // The popup the store flow (flow message 95, StateMainGameFlow::FilterImpl 8270B3D0 -> 82700940 -> StateOnlineSignIn) ends in
    // on a console that cannot reach the network: the Blaze ConnectionManager leaves state 6 (NetConn connecting) for 3 with
    // 0x40060000 (82A0B7B8), its Sk8 listener 82739288 throws (6, 156, 0x40060000), and 82505868 (type 6, reason 156) opens:
    // signed in to Xbox LIVE ? (Ethernet link ? 0x7E : 0x50) : 0x83 ID_ONLINE_INVALID_GAMERTAG. RECOVERED (remaining.md 1.6).
    static int store_flow_offline_popup(bool signed_in_to_live, bool ethernet_link);
    // 82505868's answer to (6, 100), the error the 30 s timeout of popup 0x26 throws unless the user is on LIVE with a link
    // (826EF690; Plasma not logged in): signed in to LIVE ? (link ? 0x4A : 0x50) : 0x55. RECOVERED; not reached in the port (its
    // connect fails after 2 s, before the timeout).
    static int store_flow_timeout_popup(bool signed_in_to_live, bool ethernet_link);
    // The locked-item popups' callbacks (state 53: 825CAC08 0xC2 / 825CAA38 0xC1 / 825CAB28 0xC0; state 55: 825CAC08 / 825C6280 /
    // 825C6378): option 0 of 0xC0 / 0xC1 = input_on = false (E+708 / S+90 = 0), fe_paused kept; anything else fe_paused = false.
    void locked_popup_choice(int id, int option);
    // The two input gates of FE states 53 / 55 (remaining.md 1.6, R). fe_paused = FrontEndStateBase+52 (E+52 / S+52): set when the
    // editor opens a locked-item popup (825CAC18 / 825C6C68); while set the FE input dispatcher 825EC0E8 calls neither the state's
    // ReceiveInput (slot 10) nor SetScreenInput for its movie. Cleared by UpdateOnEnter 82D09998, SetActive(1) 82D09480 (a state
    // above it popped), the screen-loaded callbacks 825C8CA8 / 825C6168 and the popups' other options. input_on = E+708 / S+90:
    // ReceiveInput 825C8D38 / 825C61F8 handles no key while clear; set by OnEnter 825C79E0 / 825C5AF8, slot 8 825C79D0 (state 53
    // only), the screen-loaded callbacks and the quick menu's leave 825CE510; cleared by 825C9F88 (quick menu push) and YES.
    bool fe_paused = false;
    bool input_on = true;

    // ---- the TU3 editor (park worlds): FE state 53 (vtable 0x82301AE8) over the GodHand simulation ----
    // Hooks the host sets (each forwards to the GodHand / park; research notes park-editor-fe.md section 8). Unset = the HOST
    // open-world spawner above.
    struct Sim {
        std::function<void(int)> set_mode;                 // G.SetMode 0x8288B4E0 (0 off, 1 free, 2 rotate, 3 stepped)
        std::function<void(int)> set_tuning;               // G.SetTuning 0x8288B6A0: 0 default, 1 free_cam, 2 manipulate
        std::function<bool()> holding, has_hover;          // G.held != 0 / G.highlight != 0
        std::function<bool()> pick_up;                     // 0x8288D418 (+ auto-zoom 0x8288D488)
        std::function<bool()> place;                       // 0x8288D280
        std::function<void()> cancel;                      // 0x8288D330
        std::function<bool()> delete_held;                 // 0x8288D398
        std::function<bool()> delete_hover;                // 0x8288D798
        // the catalogue preview (replaces the old spawn-on-A hook: A in the catalogue keeps the previewed item): 825D15C8's tail (no leash: cursor to eye + forward * distance) + 0x82888FE8, G+6049 = unlocked
        std::function<bool(const std::string& asset, bool unlocked)> preview;
        std::function<bool(const std::string& asset)> preview_budget; // 0x8288EE08: CanPlace (Feng Shui) of the catalogue item
        std::function<void()> auto_zoom;                    // 0x8288D488 (after A made the preview the held item, state 53)
        std::function<void(bool)> set_fixed_camera;         // state 53 SetMode 2 in / out: G+5864 (camera+136) and the deltas
        std::function<void(bool)> set_catalogue_budget;     // SetMode 2 in / out (53: 825CC4F8, 55: 825C7480): G+5965 (0x8288F048)
        std::function<std::string()> held_name;             // 82881C00's input: the recipe name when exactly one record is held
        std::function<UnlockState(const std::string& unlock)> unlock_state; // 82882060 / 82881F40 / 82881D90 / 82881E68
        std::function<void(int id)> locked_popup;           // OpenPopup 0xC0 / 0xC1 / 0xC2 (E+52 / S+52 = 1 until the choice)
        std::function<bool()> clone_hover;                 // free cam LB + A: 825C9780(.., 1, 1) -> 8288D1F0 / 8288D488
        std::function<void()> begin_group, end_group;      // 82889EA8 / 82889DA0 + 82889E38
        std::function<int(bool add)> group_edit;           // group select A / Y held: 82887D50 result (3 = full -> 825C8F10), -1 none
        std::function<bool()> group_pick_up;               // group select X: pick up the group
        std::function<bool()> spawner_selected;            // IsSpawnerPresent 0x8288DCC8: the selection holds the start marker
        std::function<bool()> cursor_visible;              // IsCursorVisible 0x825B5870: GodHand mailbox +112 (nothing held)
        std::function<std::array<float, 3>()> held_size;   // GetCurrentItemSizeInfo: the held sub-object's extents (vt+20), 0 when none
        std::function<bool()> feng_shui_warning;           // IsFengShuiShowingWarning: G+0x174C (0x8288F1B8)
        std::function<bool()> style_allowed;               // IsStyleChangeAllowed 0x825D0BA8: a selected piece has a style suffix
        std::function<int()> selection_style;              // 0x82877B30 of the selected piece's style (-1 none)
        std::function<bool(int type, bool all)> apply_style; // 828772A8: the selection's pieces become their siblings of that type (all: the whole park's)
        std::function<void()> reset_held;                  // manipulate L-stick click: 82888DA8
        std::function<void()> snapshot, restore_snapshot;  // undo history P1+600: 82516F10 / 82517260
        std::function<void()> object_limit_popup;          // 825C8E20 (ID_SKATEPARK_OBJECTLIMIT_WARNING)
        std::function<void()> open_quick_menu;             // 825C9F88 (push state 54)
        std::function<void(bool to_pause)> leave;          // 825CB440 (flow message 119)
        std::function<void(std::uint64_t sound)> sound;    // GlobalFEPlaySound (hash << 32)
        // the quick menu (state 54)
        std::function<void(std::uint8_t options, float cursor_speed)> set_options; // G+6060 / +6064
        std::function<std::optional<std::array<float, 3>>()> selection_tint;      // the selected tintable piece's colour (E+80)
        std::function<void(std::array<float, 3>, bool all)> apply_tint;           // 825CF1A0 (preview / apply, all = every piece of the park)
        std::function<void()> keep_looks, restore_looks;                          // 825CEFA8 / 825CFE88: every piece's style and colour, and back to it
        std::function<void(bool colour, std::function<void(bool yes)>)> confirm_all; // WARNING, ID_SKATEPARK_APPLY_ALL_COLOUR / _STYLE, Yes / No
        std::function<bool()> has_selection, copy, paste, has_clipboard;          // 82886168 / 82886238 (clipboard E+400)
        std::function<bool()> undo, redo, can_undo, can_redo;                     // 82517260 / 82517528 (P1+600, 6 snapshots)
        std::function<int()> brand;                                               // P1+2780 (the park's graphic source)
        std::function<void(int)> set_brand;                                       // 82515708
        std::vector<std::array<float, 4>> palette;                                // skatepark_presentation tint (64)
        // FE state 55, the open-world spawner (research/park_editor/entry_exit.md 5; viewer/examples/world_spawner_host.hpp)
        std::function<void(bool colouring, bool check_always)> set_validity;      // G 0x8288DBC8 (cursor+12 / +13)
        std::function<void(bool)> set_preview;                                    // G 0x8288DB00 (the catalogue preview flag)
        std::function<bool()> held_within_budget;                                 // 0x8288EF58 over the held list (825C9780(.., 0, 0))
        std::function<void()> reset_all_popup;                                    // 825C6548 (ID_DMO_RESET_CONFIRMATION -> 825C6638)
    };
    std::optional<Sim> sim;
    int fe_mode = 1;            // E+68: 1 free cam, 2 catalog, 3 manipulate, 4 group select
    int resume_mode = 1;        // E+528: the mode a popup / the quick menu interrupted (5 / 6)
    int control = 2;            // E+516: 2 move, 1 lock axis (G mode 3), 0 rotate (G mode 2)
    int hint = 0;               // E+688: 1 RB hint (lock axis), 2 RT hint (rotate)
    bool duplicate = false;     // E+716 (LB held)
    bool fine_tune = false;     // E+717 (LT held in manipulate)
    bool lb_held = false;       // E+554 = cInput::GetState(UI, 29) = TopLeftShoulderHeld (LB held, input.cfg); the clone modifier
    bool a_armed = false;       // E+524 (A down in free cam: held 200 ms = group select)
    float a_held_ms = 0.f;      // E+520
    bool picked_from_park = false; // E+532 (cancel restores the undo snapshot)
    int group_hold = 0;         // E+732: 1 adding (A held), 2 removing (Y held)
    bool y_deleting = false;    // E+555
    int y_repeat_ticks = 60, y_ticks = 0; // E+696 / E+692
    float lockout_ms = 0.f;     // E+712 (B ignored for 300 ms after the catalog / a popup)
    // ==== career story ==== E+536: the input filter (a set bit = that action is disabled; research/park_editor/fe.md 6.2 bit order:
    // 0 General_Back, 1 General_QuickMenu, 2 General_Delete, 3 General_NewObject, 4 Manipulate_Place, 5 Manipulate_Rotate,
    // 6 / 7 Manipulate_LockAxesLR / UD, 8 Manipulate_Reset, 9 Manipulate_PlaceAndClone, 10 Catalog_Browse, 11 Catalog_Select,
    // 12 FreeCam_PickUp, 13 FreeCam_GroupSelect, 14 FreeCam_Clone, 15-18 GroupSelect_*, 19 General_Pan, 20 General_Elevate,
    // 21-29 QuickMenu_Color / Options / Copy / Paste / Undo / Redo / Back / Style / Branding, 30-33 ColorMenu_Select / Apply / Back /
    // ApplyAll, 34 General_AdvancedModifier).
    // Entering the dropper in a challenge sets it to -1 (FE state 53 OnEnter, entry_exit.md 2.6); the challenge's presentation
    // events 55 / 56 / 57 clear / set all / clear one (diy-park-report.md). `in_challenge`: Start does not leave but asks in every mode
    // (825C8D38 -> 825C91F8): `challenge_question` = the host's to open Restart / Quit Challenge.
    std::uint64_t input_filter = 0;
    bool in_challenge = false, challenge_question = false;
    bool ui_enabled = true, cursor_shown = true; // a challenge's 53 / 54 Show / HideObjectDropperUI, 69 HideObjectDropperCursor
    bool filtered(int bit) const { return (input_filter >> bit) & 1u; }
    std::uint32_t hand_locks() const; // 825C9580: what the filter leaves of the sticks, up / down and LT, as GodHand::set_lock_flags (G+6000) takes it
    std::uint8_t options = 0xC0; float cursor_speed = 1.f; // G+6060 / +6064 (GetCurrentSnapState ...)
    bool dirty = false;         // P1+661 set by the edit actions
    bool trace_keys = false;    // diagnostics (the host's controls tests): log each TU3 key code, the mode / control / hint / duplicate
                                // fields after it and the movie states it sent
    void set_fe_mode(int);      // SetMode 825CC4F8 (sends the movie's mode and the sim calls)
    // FE state 55 (world_spawner && sim, vtable 0x82301A58): the fields above stand for S: fe_mode = S+60 (1 free cam, 2 catalogue,
    // 3 manipulate), control = S+68 (2 move, 0 rotate), hint = S+76 (2 rotate hint), duplicate = S+88, selecting_sub = S+89, lb_held = S+72.
    void set_spawner_mode(int); // S.SetMode 825C7480
    // One TU3 key code into ReceiveInput (53: 825C8D38, 55: 825C61F8) without the screen: what ObjectDropperScreen::on_input runs
    // once the FE pause / input gates pass (the input model tests). Needs sim.
    bool tu3_key(int key, const std::function<void(int)>& send = {});
    bool spawner_resume = false; // S+52: a popup interrupted the spawner; reopening its movie resumes S+60 instead of OnEnter (HOST)
    std::function<void(int)> send_state; // the screen's SetState (set by ObjectDropperScreen)
};
// The skate.Park editor's quick menu (FE state 54, vtable 0x82301C58, objectdropper/objectquickmenu, screen 104): rows Color,
// Branding, Style, Options, Copy, Paste, Undo, Redo (ReceiveInput 825CFEE8, submenus 825CF360 / 825CE7E0 / 825CEAF8).
class ObjectQuickMenuScreen final : public RetailScreen {
public:
    ObjectQuickMenuScreen(std::shared_ptr<const AptMovieContext>, ParkEditModel&);
    AptValue global(std::string_view) override; // _global.FEObjectQuickMenuScreenMode_* (table 0x8302C4B8, value = index)
    std::function<void()> closed;                // after PopState: the editor's SetMode(E+528)
    int submenu() const { return sub_; }         // ==== career chain ==== Q+112 (ObjectDropper.IsInVisualCustomization)
    bool strict_field_text() const override { return true; } // ==== FE text ==== its natives return ids / '#' literals as TU3's
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    ParkEditModel& model_;
    int sub_ = 0;          // Q+112: 0 main, 1 options, 2 colour, 3 branding, 4 style
    int row_ = 0;          // Q+60
    int option_ = 0;       // Q+64
    int colour_ = 0, colour_saved_ = 0; // Q+116 / Q+120
    int brand_ = 0, brand_saved_ = 0;   // Q+148 / Q+152
    int style_ = 0, style_saved_ = 0;   // Q+136 / Q+140
    bool row_enabled(int) const;        // 825D02C0
    void send_row();                    // 825CE5E0
    void send_option();                 // 825CE718
    // The Branding / Style lists are the movie's menu_picker (mbAllowMenuPickerInput): it moves the highlight itself and
    // reports through Game.OnMenuHilight / OnMenuSelect (state vtable 82301C58 slots 17 / 16).
    void apply_style(int type);           // 825D0B20: the catalogue's type (825CCA18) or the selection's (825D0A98)
    void confirm_all();                   // X in the Colour / Style list
    void menu_hilight(int row);           // 825D0288
    void menu_select(int row);            // 825D0120
    // HOST guard: the picker's reports count once the player has pressed a key in the list. menu_picker.Update() reports its
    // current row every time it runs, also while the list is being filled (before the movie's SetValue(current) call), and
    // that first report must not restyle the piece (whether TU3's handler sees it before SetValue is not read).
    bool picker_armed_ = false;
};

class ObjectDropperScreen final : public RetailScreen {
public:
    ObjectDropperScreen(std::shared_ptr<const AptMovieContext>, ParkEditModel&);
    AptValue global(std::string_view) override; // _global.FEObjectDropperScreenMode_* (registered natively)
    std::optional<std::array<float, 2>> feng_shui_bar(bool dynamic) const override;
    // ==== FE text ==== TU3's text rule for everything the editor's movie shows (AptHost::strict_field_text): its natives return
    // what TU3's return, GetCurrentItemSizeInfo's unmarked text included, which is therefore not drawn, as in retail.
    bool strict_field_text() const override { return true; }
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    ParkEditModel& model_;
};

// Learn > On Screen Help overlays (HUDManager2 components; Game Settings +0x9F / +0xA1 gate them, IsEnabled 0x8266A2F8 /
// 0x82669938). The movies never call IntroComplete; the host keeps them open and calls set_enabled every frame.
// hud2/manualmeter.swf (screen 43): the producer 0x8255E080 and Tick 0x8266A310.
class ManualMeterHud final : public RetailScreen {
public:
    explicit ManualMeterHud(std::shared_ptr<const AptMovieContext>);
    void set_enabled(bool on);   // OnShow 0x8266A220 SetScreenState(43, 7) / OnHide 0x8266A278 SetScreenState(43, 6)
    // One game tick: `balance` = -right stick Y (-1..1, positive = tail side), whether the skater is in a manual and on the ground.
    void feed(float balance, bool in_manual, bool on_ground, double dt);
    bool enabled() const { return enabled_; }
private:
    bool enabled_ = false;
    int state_ = 0, sent_ = -1;  // ManualMeterHUDData +16; the last SetScreenState
    double timer_ = 0.0;
};
// hud2/trickanalyser.swf (screen 42): TrickAnalyzerHUD (component 82669700, vtable 82305E7C) + TrickAnalyzerHUDData (hud_data
// 0x1C bytes, vtable 823060F4). The component draws the stick trail in the movie's `trickanalyzer` custom control (mTrickAnalyzer),
// one more quad every second render frame; once the whole trail is drawn the movie shows the gesture of the trick's first
// input (SetScreenState 3 -> UpdateGesture -> TrickAnalyzer_GetTrickData). research/TRICK_ANALYZER.md.
class TrickAnalyzerHud final : public RetailScreen {
public:
    explicit TrickAnalyzerHud(std::shared_ptr<const AptMovieContext>);
    void set_enabled(bool on);   // OnShow 0x82669878 SetScreenState(42, 1) / OnHide 0x826698D8 SetScreenState(42, 2); both restart the reveal
    // TrickAnalyzerHUDData::SetTrick 0x8266B560: isRegular (+24); the gesture art of the trick's first input (nullopt: the trick
    // has no scoring_trick record, the art stays); the trail's quad list when it has 2 samples or more (else the old one stays);
    // then MakeDirty.
    void set_trick(std::span<const std::array<float, 2>> samples_newest_first, std::optional<std::string> gesture, bool regular);
    void reset_data();           // 0x8266B4D8 (no quads, no gesture, isRegular false) then MakeDirty: GameInputManager reset 82694A30
    // One game tick: the component Tick 0x82669950 (new data restarts the reveal and, when the previous trail had been drawn
    // completely, shows the new gesture at once), then one TU3 render frame of 0x82669A08: TU3 presents every vblank
    // (PresentationInterval 1, 60 Hz) and runs one 1/60 sim tick per presented frame, so a frame per tick and one more quad
    // every second tick.
    void game_tick();
    // player_tool_colours.trick_analyzer_user_gesture Hash_5CCF6D6EB3511F3D (0..255; the component divides by 255).
    void set_colour(const std::array<float, 3>& rgb255);
    static std::string gesture_name(int input); // gFETrickGuideGestures (TU3 0x830273C8): 58 / 59 -> ""
    bool enabled() const { return enabled_; }
    std::size_t trail_vertices() const { return quads_.size(); }  // data + 12
    std::size_t drawn_vertices() const { return drawn_; }
    bool trail_complete() const { return done_; }                // component + 60
    const std::string& gesture() const { return gesture_; }
    bool regular() const { return regular_; }
protected:
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
    bool custom_control(std::string_view type, const CustomControlDraw&) const override;
private:
    void render_frame();         // 0x82669A08's counters (the drawing itself is custom_control)
    // TrickAnalyzerHUDData
    bool dirty_ = false;                       // + 4 (IsDirty 0x8281DE48, Reset 0x82659410, MakeDirty 0x82510C00)
    std::vector<std::array<float, 4>> quads_;  // + 12 count, + 16 vertices
    std::string gesture_;                      // + 20
    bool regular_ = false;                     // + 24
    // TrickAnalyzerHUD
    bool enabled_ = false;                     // + 16
    int revealed_ = 1, phase_ = 0;             // + 52 quads to draw, + 56 frame toggle
    bool done_ = false;                        // + 60
    std::size_t drawn_ = 0;                    // vertices the last render frame drew
    std::optional<std::array<float, 4>> colour_; // + 64..+ 72 and alpha 1.0
};

} // namespace skate3::assets
