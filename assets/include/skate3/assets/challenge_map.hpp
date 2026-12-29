#pragma once

#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/crossbar_menu.hpp"
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {

// ---------------------------------------------------------------- native FEChallengeMap
// What FrontEndState_ChallengeMap (vtable 0x8230040C) and its MapListingManager hand to
// challengemap.apt through `_global.FEChallengeMap` (bindings registered by sub_8262D9C0).
// The listings themselves come from the MapListing Lua script over the attribute database
// and the career save. The host can supply source-backed local mission rows;
// native filtering/save gating is still absent. An empty model means no provider.
struct ChallengeMapModel {
    struct Item {
        std::u16string text;     // GetStuffMenuItems()[2][i]: localized "%s (%d)" (sub_8262DE10)
        bool header = false;     // [3][i]
        std::string icon, second_icon; // [4][i], [5][i]: menu_picker icon frame labels
        std::u16string helper;   // GetMapHelperInfoString
        bool selectable = true;  // IsSelectAvailable
        bool can_sign_up=false,can_travel=true;           // the details' rows: the challenge starts from here; "Teleport"
        std::string sign_up_label="ID_COMMON_SIGNUP";     // (an Own the Spot: ID_CIC_PLAY_OTS)
        std::vector<Item> children;
        std::string mission_id; // local source-backed mission provider; no career save gating
        std::u16string description;
        std::vector<std::u16string> objectives;
        // ==== career story ==== the Kill It list and the standing (FEChallengeMap.GetChallengeNumObjectives(killed) /
        // GetChallengeObjectiveTitle(index, killed), Mission.IsChallengeKillable / Owned / Killed(isMap))
        std::vector<std::u16string> killed_objectives;
        bool killable=false,owned=false,killed=false;
        bool rewards_shown=false;std::uint32_t owned_reward=0,killed_reward=0; // Mission.AreRewardsShownForChallenge / GetBoardSalesReward
        int teammate_slots=0; // ==== career story ==== a team challenge: the teammates it needs (1 or 2; 0 = not a team challenge)
        bool pick_teammates=false; // and the player may choose them ("Pick Teammates")
        std::vector<std::string> side; // Goofy vs Regular: the pros who ride along (text ids), named in place of the team's
        // The row's map icon (sub_8264A2A0 AddIcon): its locator through the row world's tMapInfo / Vector2 (sub_8268DB68),
        // as a stage offset from the MapRenderComponent clip; map_icon: a fe_map_icons record's picture ("mini_teleport"), empty = cursor only.
        std::optional<std::array<float, 2>> map_offset;
        std::string map_icon;
        // What the map shows while the row is highlighted (82649FF8, 82649CD8): its world's picture (fe\source\images\map\<name>; empty = the
        // city's), without icons for a skate park; and the icons of the rows with the same group, of the same DLC world (empty = no DLC).
        std::string map_texture, map_group, map_world;
        bool map_park = false;
        // CIC.GetImage (RefreshData 82640380 -> listing node vt+0xC 82D0D4D8 -> item handler 82648108): an fe_locations row's
        // image field 786A2D24F475342B, e.g. "fe\source\images\locations\campus_entrance"; empty = none (IsImageEnabled false,
        // as for challenges and skate.Park world rows). When empty, ChallengeMapScreen::location_image is asked for the row.
        std::string image;
    };
    struct Listing { std::vector<Item> items; int selected=0; };
    std::vector<Listing> listings; // local providers, one per authored tab label
    // ==== career story ==== the profile's teammates and team name (the info panel's Teammates block; mission_entry.hpp has
    // the natives' contract)
    std::vector<std::string> teammates;std::string team_name;
    std::vector<int> team_picks;std::string team_pick_id; // the teammates chosen here (places in `teammates`), and for which challenge
    std::vector<std::u16string> super_categories; // GetSuperCategories (sub_8262F328)
    int super_category = 0;                       // GetCurrentSuperCategoryIndex (manager +408)
    std::vector<Item> items;                      // the top listing's rows
    int selected = 0;                             // manager +58856
    std::u16string stuff_title;                   // GetStuffTitleText
    bool sub_listing = false;                     // a listing is pushed (ShowStuffTitle / back pops it)
    std::set<std::string> map_textures;           // every picture a world of the game has, so that the host keeps room for them
    std::string map_texture;                      // state +236; empty = IsUsingDefaultMap
    bool map_is_rx2 = true, map_is_skatepark = false; // GetMapTexture()[1], [2] (state +240, +241)
    bool cursor_visible = false;                  // state +242
    float cursor[2]{};                            // state +256, +260
    bool signup_request=false;
    int replay=-1; // with signup_request, a finished challenge: 0 to own it again, 1 to kill it, -1 not asked
    std::string teleport_request; // consumed once by the host
    std::string default_map = "map1024";         // GetDefaultMapTexture (sub_8262E5C8)
};

// An fe_locations record's image (field 786A2D24F475342B, inherited: the `default` record gives
// "fe\source\images\locations\locked"), read by TU3's item handler 82648108 for CIC.GetImage. `record` is the collection name
// (a Challenge Map row id "fe:<name>" without its prefix). "" when the record or the field is missing.
class AttribDatabase;
std::string challenge_map_location_image(const AttribDatabase&, std::string_view record);

// FE input events the front-end states receive (crossbar sub_825FFDE0, challenge map sub_82629CD8).
enum class FeInput { select = 2, back = 3, legend = 4, option = 5, tab_next = 7, tab_previous = 10, up = 12, down = 13, left = 14, right = 15,
    // The rest of TU3's FE key codes (the Apt* actions of input.cfg in file order), used by the skate.Park editor (FE state 53):
    start = 0, quick_menu = 1, rb = 6, rt = 7, rclick = 8, lb = 9, lt = 10, lclick = 11,
    a_released = 46, b_released = 47, y_released = 48, x_released = 49, rb_released = 50, rt_released = 51, lb_released = 53, lt_released = 54 };

// ---------------------------------------------------------------- challenge map screen
// FrontEndState_ChallengeMap plus native ports of screenmanager.apt for the ChallengeMap
// template (map/challengemap.swf). challengemap.apt and every control it uses (menu_picker,
// tabs, panel, button_menu, scrollbar, image_renderer, challenge_info, pick_teammate) run as
// ActionScript in AptPlayer.
class ChallengeMapScreen final : public AptHost {
public:
    using TextureLookup = std::function<const AptTextureBinding*(std::string_view path)>;
    ChallengeMapScreen(std::shared_ptr<const AptMovieContext> movie, ChallengeMapModel&, const CrossbarTables*, TextureLookup);
    ~ChallengeMapScreen() override;

    void open();  // OnEnter sub_82628B28: OpenScreen(ChallengeMap)
    void close(); // OnExit sub_82629AF0: SetScreenState(70), CloseScreen
    bool is_open() const { return static_cast<bool>(screen_); }
    bool closing() const { return closing_; }
    bool ready() const { return intro_complete_ && !closing_; }
    // Input handling (sub_82629CD8 and the list's UpdateInput). Returns true when the state
    // pops back to the crossbar (B with no pushed listing, sub_8262A4B8).
    bool input(FeInput);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;

    std::vector<std::string> take_sounds();
    std::vector<std::string> warnings() const;
    const std::vector<std::string>& events() const { return events_; }
    AptPlayer* player() const { return screen_.get(); }
    bool showing_details() const { return details_; }
    // The image name of a row (by Item::mission_id) when Item::image is empty: the host reads the fe_locations record's image
    // field from db.big at run time (challenge_map_location_image). Unset or "" = no image.
    std::function<std::string(std::string_view mission_id)> location_image;

    // AptHost
    AptValue global(std::string_view name) override;
    AptValue invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) override;
    const AptTextureBinding* image_texture(std::string_view name) const override;
    std::vector<MapIcon> map_icons(float anchor_x, float anchor_y) const override;
    void trace(std::string_view) override;

private:
    void set_screen_state(int state);
    // RefreshMapIcons 0x82649CD8: the cursor at the highlighted row's icon (state +242 / +256 / +260), from the map
    // component's stage origin (known once it has rendered; anchor_moved_ re-fires UpdateCursor then).
    void refresh_map_cursor();
    void refresh_map_picture(); // 82649FF8: the highlighted row's world has a picture of its own
    mutable std::optional<std::array<float, 2>> map_anchor_;
    mutable bool anchor_moved_ = false;
    AptValue fe_challenge_map(std::string_view method, std::span<const AptValue> args);
    AptValue game(std::string_view method, std::span<const AptValue> args);

    std::shared_ptr<const AptMovieContext> movie_;
    ChallengeMapModel& model_;
    const CrossbarTables* tables_;
    TextureLookup textures_;
    std::unique_ptr<AptPlayer> screen_;
    AptValue screen_class_, screen_clip_;
    double clock_ = 0.0;
    bool closing_ = false, destroy_pending_ = false, intro_complete_ = false, legend_ = false;
    bool details_ = false, provider_ready_=false;
    bool picking_ = false; std::vector<int> picks_; // the teammate chooser over the details (map state +72, +288 ..)
    void update_input(const char* key); // the movie's UpdateInput with an Apt key ("AptUp" ..)
    std::vector<ChallengeMapModel::Listing> parent_listings_;
    void initialize_listing();
    int next_image_index_ = 0;
    std::map<std::string, const AptTextureBinding*, std::less<>> images_; // by render clip name
    // CIC.RefreshData's globals (82640380): byte_830B88B0 image enabled, byte_830B88B1 image name (256), byte_830B89B1
    // description enabled, byte_830B89B2 description (400).
    bool cic_image_ = false, cic_description_ = false;
    std::string cic_image_name_, cic_description_text_;
    void refresh_cic();
    std::vector<std::string> sounds_, events_, traces_;
};

// ---------------------------------------------------------------- pause front end
// The FE state stack behind the pause menu: the crossbar (FE state 7) and the challenge map
// (FE state 17) pushed over it when its row is chosen (sub_826004A8 case 1 -> sub_825FF7B0(17, push)).
class FreeSkateOptionsScreen;
class SpawnSkaterScreen;
class FeScreen; // retail_screen.hpp
class PauseFrontEnd {
public:
    // A screen pushed over the crossbar when the row `row` (CrossbarItem::name) is selected; back pops it.
    void add_screen(std::string row, FeScreen* screen) { screens_[std::move(row)] = screen; }
    // The row's screen shown directly (diagnostics / captures: --menu-screen ROW).
    bool open_screen(std::string_view row);
    // The row's screen as its own FE state, with no crossbar under it (Edit Skater: FrontEndState_CaC, not a pause screen).
    bool open_screen_alone(std::string_view row);
    // ==== Call Skater ==== the row's screen over the character-creator set (the set is its own scene here): when it closes the
    // front end closes too, and the host returns to the world with the crossbar (TU3 827064D8 pops state 62 to the crossbar).
    bool open_screen_over_set(std::string_view row);
    // ==== skate.Park editor ==== The row's screen pushed OVER the current screen, which stays open under it and is the current
    // screen again when the overlay closes: no crossbar opens in between. TU3 pushes the editor's quick menu (FE state 54) over
    // the editor (state 53: 825C9F88 -> 82D0AEF0, PopState back) and shows its popups over the state (StateManagerFrontEnd's
    // popup list). The same overlay pushed again while it is current only reopens it (a popup replaced by the next one). False
    // when no screen is current (the caller opens it the usual way).
    bool push_overlay(std::string_view row);
    // ==== Party Play ==== A popup over the crossbar (StateManagerFrontEndBase::OpenPopup from a StartHub row, e.g. 0x8261C5AC Exit
    // Party Play) or over the Challenge Map (82648C28): TU3 keeps the state under its popup list, so it stays drawn while the popup takes
    // the input, and is the current state again when it closes. Start is ignored meanwhile (the popup list, as over the editor). False
    // when neither is the current state.
    bool push_crossbar_popup(std::string_view row);
    bool crossbar_popup_open() const { return crossbar_popup_ != nullptr; }
    // The screen at the bottom of the overlay pile (the one the overlays were pushed over); nullptr without an overlay.
    const FeScreen* overlay_base() const { return state_ == State::screen && !under_.empty() ? under_.front() : nullptr; }
    // The current screen's next close leaves the front end with no crossbar: a screen that was pushed over the game itself and
    // pops back to it (TU3: FE state 53's B, 825CB440 -> Flow message 119). Asked while the screen handles the input that closes it.
    void pop_to_world() { pop_to_world_ = true; }
    const FeScreen* current_screen() const { return state_ == State::screen ? current_ : crossbar_popup_; }
    // The Free Play skater picker (cas/spawnskater.apt, eScreenMode_Freeskate) shown between the Free Play row and the options screen.
    // INFERRED order: the user reports the picker sits between the pause menu and the traffic / pedestrian screen.
    void set_spawn_skater(SpawnSkaterScreen* screen) { picker_ = screen; }
    bool in_spawn_skater() const { return state_ == State::spawn_skater; }
    bool in_crossbar() const { return state_ == State::crossbar; }
    // Opens the picker directly (the character-creator scene viewer starts with it open, no crossbar).
    // TU3: the Free Play row (StartHub row dispatch 8261BC30, row kinds 27 / 28) sends Flow message 82 (StateCAC sub-state over the
    // paused world: 82706138 loads the DIST_CreateSakter set) and pushes FE state 62 (the picker, mode 200) over the crossbar (state 7).
    // B there (8264DF18 key 3) sends Flow message 140: 827064D8 pops state 62, so the crossbar re-enters (UpdateOnEnter 82D09998 ->
    // OnEnter 8261ACA8, which keeps its tab and row) over the same paused world once the set is unloaded. Here the set is its own
    // scene, so B in it closes the picker without reopening the crossbar; the host returns to the world with the crossbar open.
    void open_spawn_picker();
    // The Free Play options screen (freeskate_options.apt): pushed over the crossbar by the SoloFreeskateOptions row.
    // INFERRED: the row names (Career: SoloFreeskate, Free Play mode: SoloFreeskateOptions) are the only evidence for this route
    // (the sub_826004A8 case that handles them is not traced; the native Career row may also switch the game mode).
    void set_free_skate_options(FreeSkateOptionsScreen* screen) { options_ = screen; }
    bool in_free_skate_options() const { return state_ == State::free_skate_options; }
    PauseFrontEnd(CrossbarScreen&, ChallengeMapScreen*);
    void toggle();                     // Start: open the crossbar / leave the pause menu
    void input(FeInput);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    bool active() const;               // any pause screen open (the game is paused)
    bool closed() const { return state_ == State::closed; } // no FE state pushed (a screen may still be playing its outro)
    bool in_challenge_map() const { return state_ == State::challenge_map; }
    const FeBlur& blur() const { return crossbar_.blur(); }
    void hold_pause_blur(bool dark = false) { crossbar_.hold_blur(dark); } // ==== trick guide ==== the crossbar a Trick Guide return keeps, blurred again
    void release_pause_blur() { crossbar_.release_blur(); } // ==== Party Play ==== the ready screen's dark blur ends
    void hold_lit_blur(bool on) { crossbar_.hold_lit_blur(on); } // ==== challenge result ==== FeBlur flag B (LockForPresentation)
    bool take_resume_career_request(){const bool value=resume_career_;resume_career_=false;return value;}
    void request_resume_career(){resume_career_=true;} // test hook (SKATE3_SCENE_INPUT resume_career): as the ResumeCareer row
    // ==== career chain ==== a running challenge's crossbar row the player chose, to be asked about first (RestartChallenge / QuitChallenge / ExitPartyPlay).
    std::string take_challenge_action(){return std::exchange(challenge_action_,{});}
    std::vector<std::string> events;   // FE state transitions, for diagnostics
    // A on a sub-option row (StartHub OnMenuSelect 0x8261E4A0, by the item's sub_option_kind); true closes the pause stack
    // (PopToState(0)), as On Screen Help does.
    std::function<bool(const CrossbarItem&, int sub_option)> sub_option_selected;

private:
    enum class State { closed, crossbar, challenge_map, spawn_skater, free_skate_options, screen };
    std::map<std::string, FeScreen*, std::less<>> screens_;
    FeScreen* current_ = nullptr;
    CrossbarScreen& crossbar_;
    ChallengeMapScreen* map_;
    FreeSkateOptionsScreen* options_ = nullptr;
    SpawnSkaterScreen* picker_ = nullptr;
    bool options_from_picker_ = false, resume_career_ = false;
    bool picker_in_set_ = false; // the picker was opened by open_spawn_picker (the character-creator set scene)
    std::string challenge_action_;
    bool screen_over_set_ = false; // current_ was opened by open_screen_over_set
    std::vector<FeScreen*> under_; // push_overlay: the screens under current_, bottom first (they stay open)
    FeScreen* crossbar_popup_ = nullptr; // push_crossbar_popup: the popup over the crossbar or the Challenge Map
    bool pop_to_world_ = false;    // pop_to_world: current_'s close ends in State::closed
    State state_ = State::closed;
};

} // namespace skate3::assets
