#pragma once

#include "skate3/assets/apt_renderer.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace skate3::assets {

// ---------------------------------------------------------------- retail tables
// The front-end crossbar tables, located in an unpacked executable image by content
// (C++ port of skate-data's menu_tables.rs locators; no fixed addresses).
struct CrossbarItem {
    std::string name, label, icon, help;
    std::int32_t sub_option_kind{-1};
};
struct CrossbarCategory { std::string name, label, icon; };
struct CrossbarTab { std::string category; std::vector<std::string> items; };
struct CrossbarScreenTemplate { std::string name, movie; };
// Options (Game Settings) tables: rows {id, widget}, screens {title, row indices} (TU3 0x83026EC8 / 0x83026FE8 / 0x83026E90).
struct SettingsRow { std::string id, widget; };
struct SettingsScreen { std::string title; std::vector<int> rows; };
struct CrossbarMode {
    std::string key, title; // key: Career, CareerPark, FreePlay, FreePlayPark, FreeSkateRestricted, ...
    std::uint32_t slots{};
    std::vector<CrossbarTab> tabs;
    std::uint32_t vtable{};
};
struct CrossbarTables {
    std::vector<CrossbarCategory> categories;
    std::vector<CrossbarItem> items;
    std::vector<CrossbarMode> modes;
    // Retail FrontEnd screen registry: 16-byte {flags, -1, template, movie} records.
    std::vector<CrossbarScreenTemplate> screen_templates;
    // Apt key table (20-byte {action, name, key, released, kind} records found through
    // "AptStart"): the key codes the movies compare against (_global.AptUp == 0xe ...).
    std::map<std::string, std::uint32_t, std::less<>> apt_keys;
    // Sub-option labels and helper texts per item sub_option_kind (6 pointers per kind; TU3 0x83027958 / 0x83027A00),
    // found through the pointers to "ID_CROSSBAR_NEW_PARK" and "ID_CROSSBAR_MY_PARKS_HELPER_TEXT" (kind 0, slot 0).
    std::vector<std::array<std::string, 6>> sub_option_labels, sub_option_helpers;
    std::vector<SettingsRow> settings_rows;       // found through {"ID_GAMESETTINGS_SFXVOLUME", "slider"} (row 7)
    std::vector<SettingsScreen> settings_screens; // 16-word row lists after the rows; titles before them (then a -1)
    std::uint32_t items_address{}, categories_address{}, apt_keys_address{}, screen_templates_address{};
    std::uint32_t sub_option_labels_address{}, sub_option_helpers_address{}, settings_rows_address{};
    // `image` is the executable mapped at `base` (for example the TU3 memory image at 0x82000000).
    static CrossbarTables extract(std::span<const std::uint8_t> image, std::uint32_t base);
    const CrossbarMode* mode(std::string_view key) const;
    const CrossbarItem* item(std::string_view name) const;
    const CrossbarCategory* category(std::string_view name) const;
    const CrossbarScreenTemplate* screen_template(std::string_view name) const;
};

// ---------------------------------------------------------------- native coremenu
// What core_menu.apt calls on `_global.coremenu` (native FE crossbar object).
struct CrossbarProgression {
    // GetProgressionData()[0..4], read by core_menu's constructor (core_menu.apt 0xc0c6):
    // [0] milestone (<0 welcome, <6 progress, else finish), [1] milestone count,
    // [2] start, [3] goal, [4] board sales.
    std::array<std::int32_t, 5> values{-1, 0, 0, 0, 0};
};

struct CrossbarFacts {
    bool project10_unlocked = false; // retail row getter skips Project10 until unlocked
    bool dlc_enabled = false;        // IsDLCEnabled: shows the DLC banner panel
    bool demo = false;               // GetIsDemo: hides the DLC panel
    // On Screen Help labels (GetSubOptionName 0x8261DE88 swaps ON -> OFF): settings +0x9F / +0xA1.
    bool trick_analyzer = false, manual_meter = false;
    bool challenge_active = false; // a career challenge runs: the pause menu is the challenge's own (the hub's selector 8261B1F0)
    bool skate_park_locked = false; // the story has not given the player skate.Park yet: its row is off (8261F850, 827CE400)
};

class CrossbarMenuModel {
public:
    CrossbarMenuModel(const CrossbarTables&, const AptLocalization*, std::string mode_key);
    const CrossbarMode& mode() const { return *mode_; }
    // Another crossbar mode's tabs (Career <-> FreePlay); false when the tables have no such mode.
    bool set_mode(std::string_view key);
    // restart: false in an Own the Spot (ChallengeType 9); objectives: Mission::lists_objectives.
    void set_challenge_active(bool active, bool restart = true, bool objectives = true);

    // GetNumMenus .. GetCurrentMenuLevel, as core_menu.apt uses them.
    int num_menus() const;
    std::string menu_icon_name(int menu) const;
    std::u16string menu_name(int menu) const;
    int num_options(int menu) const;
    std::u16string option_name(int option, int menu) const;
    std::string option_icon_name(int option, int menu) const;
    bool item_enabled(int option, int menu) const;
    std::u16string option_helper_description() const;
    std::u16string mode_title() const;
    int current_menu_index() const { return menu_; }
    int current_option_index() const { return option_; }
    const CrossbarItem* current_item() const;

    // Native navigation (StartHub ReceiveInput 8261B560, not core_menu's): greyed rows are passed by, a section opens on its first row
    // that can be chosen. True when it is heard.
    bool move_menu(int delta);
    bool move_option(int delta);
    bool settle_option(int step = 1); // 8261F0E8: from a greyed row on to the next that can be chosen, the same way round; false: there is none

    // Sub-options (StartHub +384 menu level, +376 sub-option; GetNumSubOptions 0x8261DB48, GetSubOptionName 0x8261DE88).
    int menu_level() const { return level_; }
    int sub_option() const { return sub_option_; }
    int sub_option_kind() const;   // the current item's kind, -1 without sub-options
    int num_sub_options() const;
    std::u16string sub_option_name(int index) const;
    void open_sub_options() { level_ = 2; sub_option_ = 0; }  // 0x8261DA58
    void close_sub_options() { level_ = 1; }
    bool move_sub_option(int delta);                            // StartHub ReceiveInput level 2: up/down wrap

    CrossbarProgression progression;
    CrossbarFacts facts;

    std::u16string localize(std::string_view id) const;

private:
    std::vector<const CrossbarItem*> rows(int menu) const;
    const CrossbarMode& shown() const; // mode(), or the running challenge's menu in its place
    const CrossbarTables* tables_;
    const AptLocalization* localization_;
    const CrossbarMode* mode_;
    bool restart_ = true, objectives_ = true;
    int menu_ = 0, option_ = 0, level_ = 1, sub_option_ = 0;
};

// EA localizer formatting used by core_menu: FELanguage.GetLocalizedFormatNumberString and
// GetLocalizedFormatStringCustom ("{0:d}/{1:d}").
std::u16string format_number(std::int64_t value);
std::u16string format_custom(const std::u16string& pattern, std::span<const std::u16string> arguments);

// ---------------------------------------------------------------- FE background blur
// The FE manager's blur ramp (update sub_825C08B0, request sub_825C6C28): while requested,
// each update adds 0.8 to the radius (max 8) and takes 15 off the tint (floors 90/85/81, or
// 30 with the darker global flag); released, it runs back to radius 0 / tint 255. The render
// manager blurs with i_BlurRadius = radius and i_TintColour = (tint/255, 0).
// TU3's update (sub_825D8E68, research/BUGFIX_NOV20B.md 6) has a second request, flag B (FE manager +462): the radius ramps the
// same way and the tint is held at 255, a blur with no darkening (Progression.LockForPresentation behind a challenge's result).
// Flag A (the request above) wins when both are set.
struct FeBlur {
    bool requested = false, enabled = false, dark = false, lit = false;
    float radius[2]{};
    int tint[3]{255, 255, 255};
    void request(bool on, bool reset);
    void update();
};

// ---------------------------------------------------------------- screen manager
// Native ports of screenmanager.apt, core_menu.apt (__Packages.core_menu),
// menu_part_text_hilite (HighlightText) and menu_part_glow (glow), driving the retail
// movies through AptPlayer. Movies tick on their own milliseconds_per_frame.
class CrossbarScreen final : public AptHost {
public:
    struct Movies {
        std::shared_ptr<const AptMovieContext> core_menu;
        std::shared_ptr<const AptMovieContext> dimmer; // optional
    };
    CrossbarScreen(Movies, CrossbarMenuModel&);
    ~CrossbarScreen() override;

    // FE state 7 entered/left: OpenScreen + ActivateDimmer(true) / CloseScreen + ActivateDimmer(false), with fe crossbar_in / crossbar_out.
    // `pause_blur` requests or releases the FE blur with it (the pause stack owns it, so a
    // pushed state such as the challenge map leaves it up).
    void open(bool pause_blur = true);
    void close(bool pause_blur = true);
    void release_blur() { blur_.request(false, false); }
    // the pause blur for an already open crossbar (==== trick guide ==== return; also Party Play's ready screen, normal floors);
    // `dark`: FeBlur's tint floor 30 (the dark global flag)
    void hold_blur(bool dark = false) { blur_.dark = dark; blur_.request(true, false); }
    void hold_lit_blur(bool on) { blur_.lit = on; } // flag B: the blur without the darkening
    void play_native_sound(std::string sound) { sounds_.push_back(std::move(sound)); }
    bool is_open() const { return static_cast<bool>(screen_); }
    bool closing() const { return closing_; }
    AptPlayer* player() const { return screen_.get(); }
    bool ready() const; // InitialiseMenu done and not closing: input is accepted
    const CrossbarItem* selected_item() const { return model_.current_item(); }
    CrossbarMenuModel& model() { return model_; }
    bool selected_item_enabled() const { return model_.item_enabled(model_.current_option_index(),model_.current_menu_index()); }
    // Native crossbar input: menu (left/right) and option (up/down) changes.
    void navigate_menu(int delta);
    void navigate_option(int delta);
    // Sub-option list (core_menu InitializeSubOption / mSubColumn): open on A, move, close on B.
    void open_sub_options();
    void navigate_sub_option(int delta);
    void close_sub_options();

    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    // Background blur state for the renderer (render manager +0xDE0 radius, +0xDF0 tint).
    const FeBlur& blur() const { return blur_; }
    // Plays ScreenManager.ActivateDimmer with open/close. Off by default: the pause crossbar
    // darkens through the blur tint, and the reference has no dimmer vignette.
    bool use_dimmer = false;

    // Sound cues (FE_SOUND_*) requested since the last call; diagnostics.
    std::vector<std::string> take_sounds();
    std::vector<std::string> warnings() const;
    const std::vector<std::string>& events() const { return events_; }

    // AptHost
    bool construct(AptInstance&, std::string_view export_name) override;
    AptValue global(std::string_view name) override;
    AptValue new_object(AptInstance&, std::string_view class_name, std::span<const AptValue>) override;
    AptValue get(const AptValue& object, std::string_view member) override;
    void call(const AptValue& object, std::string_view method, std::span<const AptValue>) override;

    struct CoreMenu; // core_menu.apt class port
private:
    struct Clock { double carry = 0.0; };
    void set_screen_state(int state);
    void tick(AptPlayer&, Clock&, double seconds);

    Movies movies_;
    CrossbarMenuModel& model_;
    std::unique_ptr<AptPlayer> screen_;
    std::unique_ptr<AptPlayer> dimmer_;
    std::shared_ptr<CoreMenu> core_;
    Clock screen_clock_, dimmer_clock_, blur_clock_;
    FeBlur blur_;
    bool closing_ = false, destroy_pending_ = false, dimmer_enabled_ = false;
    std::vector<std::string> sounds_, events_;
};

} // namespace skate3::assets
