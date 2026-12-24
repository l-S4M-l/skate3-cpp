// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== career story ==== A new career's first start: the pages between Press Start and play, in the order of TU3's new-career state
// (message filter 82704A40, research/NEW_CAREER_PROFILE_SETUP.md): Welcome (difficulty, camera), film intro_movie, the new team page,
// the team's name, its logo, the first team member, film coach_frank_intro, Coach Frank's question. main.cpp plays the films, makes
// the trip to Create-A-Skater and writes the answers once the last page is gone.
#include "skate3/assets/apt_renderer.hpp" // apt_language
#include "skate3/assets/attrib_vlt.hpp"   // attrib_hash64
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/save_hooks.hpp"
#include "skate3/assets/welcome_setup.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer::host {

// One per process: the trip to Create-A-Skater is another scene with another PauseMenuHost.
struct NewCareer {
    enum class Step { off, welcome, intro_film, team_page, team_name, team_logo, first_member, presets, coach_film, coach_frank, done };
    Step step = Step::off;
    assets::save_hooks::StartupProfile answers;
    std::optional<int> preset; // the preset skater picked, 0..9 (SavedRecipe<n>.bin)
    bool name_given = false;   // the player's name was asked (ProfileBackEnd +108 & 4)
    bool school = false;       // "Yes" to Coach Frank
    bool started = false;      // the boot's own screens are over
    bool active() const { return step != Step::off; }
    bool running() const { return started && active(); }
};
inline NewCareer& new_career() { static NewCareer state; return state; }

// bootflow/coachfrank (FE state 11): the row A chose, 0 Yes (Skate School), 1 No (TU3 OnMenuSelect 8260A288). No way back.
class CoachFrankScreen final : public assets::RetailScreen {
public:
    explicit CoachFrankScreen(std::shared_ptr<const assets::AptMovieContext> movie) : RetailScreen(std::move(movie), "CoachFrank", {}) {}
    std::optional<int> row;
protected:
    void on_prepare() override { row.reset(); }
    void on_open() override { // the authored autoSize center grows past the text's box here (as WelcomeSetupScreen::fit_description)
        if (auto* text = player()->root().find("mContainer.mContent.mDescription.bodyTitle")) { text->set_auto_size("none"); text->set_x(2.f); }
    }
    bool on_input(assets::FeInput in) override { update_input(key_of(in)); return false; }
    std::optional<assets::AptValue> native(std::string_view object, std::string_view method, std::span<const assets::AptValue> args) override {
        if (object != "Game" || method != "OnMenuSelect" || args.size() < 2) return std::nullopt;
        row = static_cast<int>(args[1].to_number());
        return assets::AptValue{};
    }
};

// TeamSkater_Selection/team_management_boot (FE state 67): the player's own skater. Rows 0 Customize, 1 Presets, 2 Play Skate 3.
class FirstMemberScreen final : public assets::RetailScreen {
public:
    explicit FirstMemberScreen(std::shared_ptr<const assets::AptMovieContext> movie) : RetailScreen(std::move(movie), "FirstTeamMember", {"TeamManagement"}) {
        rebuild_each_open_ = true; // its constructor reads the player's name
    }
    std::string player_name, team_name, logo_asset;
    std::optional<int> row;
protected:
    void on_prepare() override { row.reset(); }
    void on_open() override { queue_state(0); } // State_FirstTeamMember: loads the logo and shows the movie
    bool on_input(assets::FeInput in) override { update_input(key_of(in)); return false; }
    std::optional<assets::AptValue> native(std::string_view object, std::string_view method, std::span<const assets::AptValue> args) override {
        using assets::AptValue;
        if (object == "TeamManagement" && method == "GetTeamData") // 825C36B0: members, team name, logo asset, a photo per member
            return array({AptValue::of(1), AptValue::of(team_name), AptValue::of(logo_asset.empty() ? std::string("0") : logo_asset), AptValue::of(std::string("0"))});
        if (object != "Game") return std::nullopt;
        if (method == "GetProfileName") return AptValue::of("#" + player_name);
        if (method == "ImageRenderer_LoadAsset" && args.size() > 1) { // a picture by its asset id ("0": there is none yet)
            if (args[0].to_string() == "0") return AptValue{};
            return invoke(AptValue::of(std::string("Game")), "ImageRenderer_Load", std::array{AptValue::of("teamlogo:" + args[0].to_string()), args[1]});
        }
        if (method == "OnMenuSelect" && args.size() > 1) { row = static_cast<int>(args[1].to_number()); return AptValue{}; }
        return std::nullopt;
    }
};

// main/fmv_popup: "A Skip / B Cancel" over a film. Its own hiding ends on a visible frame in this player: drawn only while `shown`.
class FilmSkipPrompt final : public assets::RetailScreen {
public:
    explicit FilmSkipPrompt(std::shared_ptr<const assets::AptMovieContext> movie) : RetailScreen(std::move(movie), "fmv_popup", {}) { waits_for_intro_ = false; }
    bool shown = false;
    // A button over a film that has run `seconds` (the film player's ReceiveInput 8260B240): true = skip it. 5 s: the threshold ea_intro left behind.
    bool press(assets::FeInput in, double seconds) {
        if (in == assets::FeInput::back) shown = false;
        if ((in != assets::FeInput::select && in != assets::FeInput::start) || seconds <= 5.) return false;
        if (shown) return in == assets::FeInput::select;
        open();
        call("ShowMovieSkip");
        shown = true;
        return false;
    }
};

class NewCareerFlow {
public:
    using Step = NewCareer::Step;
    using Movie = std::shared_ptr<const assets::AptMovieContext>;
    struct Movies { Movie welcome, team, member, presets, popup, coach, skip; };
    struct Host {
        std::function<void(assets::RetailScreen&)> configure;   // textures, key codes, texts and sounds of a page
        std::vector<std::pair<std::string, std::string>> logos; // challenge_team_logos: name, asset id
        std::function<const assets::AptTextureBinding*(std::string_view)> textures;
        std::function<void(const std::string&)> cue;            // Audio.PlaySound
        std::function<void(std::uint32_t)> sound;               // GlobalFEPlaySound
        int key_up = 0, key_down = 0;
    };

    NewCareerFlow(const Movies& m, Host host)
        : host_(std::move(host)), welcome_(m.welcome, welcome_model_), logo_(m.team), member_(m.member), presets_(m.presets), coach_(m.coach),
          keyboard_(m.popup), question_(m.popup), prompt_(m.skip) {
        welcome_.textures = host_.textures;
        welcome_.sound_sink = host_.cue;
        welcome_.key_up = host_.key_up;
        welcome_.key_down = host_.key_down;
        for (auto* page : pages_) host_.configure(*page);
        host_.configure(prompt_);
        logo_.set_logos(host_.logos);
        presets_.preset_mode = true;
        presets_.preset_chosen = [this](int row) { picked_ = row; };
        question_.description_id = "ID_CONFIRM_USE_PRESET"; // popup 293 (HOST: its title and answers)
        question_.options = {"ID_COMMON_YES", "ID_COMMON_NO"};
        question_.cancelable = true;
        question_.chosen = [this](int option) { if (option == 0) new_career().preset = picked_ - 1; };
    }
    NewCareerFlow(const NewCareerFlow&) = delete;
    NewCareerFlow& operator=(const NewCareerFlow&) = delete;

    // Runs the pages on screen and opens the step's own once the one before it is gone.
    void update(double seconds) {
        if (welcome_.is_open()) welcome_.update(seconds);
        for (auto* page : pages_) if (page->is_open()) page->update(seconds);
        if (prompt_.shown) prompt_.update(seconds);
        auto& career = new_career();
        if (page_open() || opened_ == career.step) return;
        opened_ = career.step;
        switch (opened_) {
        case Step::welcome: case Step::team_page:
            welcome_model_.welcome_complete = opened_ == Step::team_page;
            welcome_.open();
            break;
        case Step::team_name:
            career.answers.team_name = default_name("ID_WELCOME_NEW_TEAM_NAME", "Nouv. Equipe");
            type_name("ID_WELCOME_NEW_TEAM_HEADER", career.answers.team_name, 16,
                      [](const std::string& name) { if (!name.empty()) new_career().answers.team_name = name; });
            break;
        case Step::team_logo:
            logo_.choose_first_logo(career.answers.team_name, [this](const std::string& name) { logo_name_ = name; });
            logo_.open();
            break;
        case Step::first_member:
            member_.player_name = career.answers.player_name;
            member_.team_name = career.answers.team_name;
            for (const auto& [name, asset] : host_.logos) if (assets::attrib_hash64(name) == career.answers.team_logo) member_.logo_asset = asset;
            member_.open();
            break;
        case Step::presets:
            picked_ = 0;
            presets_.open();
            break;
        case Step::coach_frank: coach_.open(); break;
        default: break; // a film, or the end
        }
    }

    void input(assets::FeInput in) {
        using assets::FeInput;
        auto& career = new_career();
        if (keyboard_.is_open()) {
            if (!keyboard_.input(in)) return;
            if (career.step == Step::first_member && in == FeInput::select && !career.name_given) return keyboard_.open(); // 82639710: no name, asked again
            keyboard_.close();
            if (career.step == Step::team_name) go(Step::team_logo); // (B keeps the default name, 82705528)
            else if (career.name_given) member_chosen();             // HOST: B goes back to the page (TU3 goes on without a skater)
            return;
        }
        if (question_.is_open()) {
            if (question_.input(in)) question_.close();
            if (career.preset) go(Step::coach_film);
            return;
        }
        switch (career.step) {
        case Step::welcome: case Step::team_page: {
            const bool camera = choosing_camera();
            if (!welcome_.input(in)) return;
            if (in == FeInput::select) host_.sound(kAccept);
            else if (camera) host_.sound(kToggle); // (the difficulty menu plays its own)
            if (welcome_.state() == 3) {
                welcome_.preview_released(0);
                welcome_.preview_released(1); // (main.cpp stops drawing the two films with the answer)
                career.answers.difficulty = welcome_model_.difficulty;
                career.answers.camera_height = welcome_model_.camera_height;
                go(Step::intro_film);
            } else if (welcome_.leaving()) go(Step::team_name);
            return;
        }
        case Step::intro_film: case Step::coach_film:
            if (film() && prompt_.press(in, film_seconds_)) { host_.sound(kAccept); skip_ = true; }
            return;
        case Step::team_logo:
            logo_.input(in);
            if (!logo_name_.empty()) {
                career.answers.team_logo = assets::attrib_hash64(std::exchange(logo_name_, {}));
                go(Step::first_member);
            }
            return;
        case Step::first_member:
            member_.input(in);
            if (!member_.row) return;
            row_ = *std::exchange(member_.row, std::nullopt);
            if (career.name_given) member_chosen();
            else type_name("ID_KEYBOARD_PROFILE_NAME_HEADER", default_name("ID_DEFAULT_PLAYER_NAME", "La Legende"), 16, [](const std::string& name) {
                new_career().answers.player_name = name;
                new_career().name_given = !name.empty();
            });
            return;
        case Step::presets:
            if (presets_.input(in)) { host_.sound(kBack); go(Step::first_member); } // HOST: back to the page, as above
            else if (in == FeInput::select && picked_ > 0) question_.open();
            return;
        case Step::coach_frank:
            coach_.input(in);
            if (coach_.row) { career.school = *coach_.row == 0; go(Step::done); }
            return;
        default: return;
        }
    }

    void render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
        welcome_.render(v, b);
        for (const auto* page : pages_) if (page->is_open()) page->render(v, b);
    }
    void render_prompt(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (prompt_.shown) prompt_.render(v, b); }

    bool choosing_camera() const { return welcome_.is_open() && (welcome_.state() == 1 || welcome_.state() == 2); }
    assets::TextEntryPopup& keyboard() { return keyboard_; }
    // The film to play now (an fe_movie record), null while a page is up. main.cpp tells its time and when it is over.
    const char* film() const {
        const auto step = new_career().step;
        if (page_open() || customize_) return nullptr;
        return step == Step::intro_film ? "intro_movie" : step == Step::coach_film ? "coach_frank_intro" : nullptr;
    }
    void film_time(double seconds) { film_seconds_ = seconds; }
    bool take_film_skip() { return std::exchange(skip_, false); }
    void film_over() {
        film_seconds_ = 0.;
        skip_ = false;
        go(new_career().step == Step::intro_film ? Step::team_page : Step::coach_frank);
    }
    bool take_customize() { return !page_open() && std::exchange(customize_, false); } // the trip to Create-A-Skater, now that the page is gone
    bool finished() const { return new_career().step == Step::done && !page_open(); }
    bool prompt_shown() const { return prompt_.shown; }
    const assets::WelcomeSetupScreen& welcome() const { return welcome_; }
    std::vector<const assets::RetailScreen*> screens() const {
        std::vector<const assets::RetailScreen*> all(pages_.begin(), pages_.end());
        all.push_back(&prompt_);
        return all;
    }

private:
    static constexpr std::uint32_t kAccept = 0xEA167A71u, kToggle = 0xB4997B49u, kBack = 0x4CC8B818u; // fe records: A, the camera question's move, B

    bool page_open() const {
        if (welcome_.is_open()) return true;
        for (const auto* page : pages_) if (page->is_open()) return true;
        return false;
    }
    void go(Step next) {
        new_career().step = next;
        for (auto* page : pages_) page->close();
        prompt_.shown = false;
        std::cout << "NEW_CAREER step " << static_cast<int>(next) << std::endl;
    }
    void member_chosen() { // 826513E8; Coach Frank's film follows the trip to Create-A-Skater
        if (row_ == 1) return go(Step::presets);
        customize_ = row_ == 0;
        go(Step::coach_film);
    }
    std::string text(std::string_view id) const { return assets::fe_utf8(keyboard_.localize(id)); }
    // French has its own without accents (82704DD8, 82650EC0).
    std::string default_name(std::string_view id, const char* french) const { return assets::apt_language() == "french" ? french : text(id); }
    void type_name(const char* title, const std::string& initial, std::size_t most, std::function<void(const std::string&)> accepted) {
        keyboard_.title_id = title;
        keyboard_.initial_text = [initial] { return initial; };
        keyboard_.max_length = most;
        keyboard_.valid_characters = assets::keyboard_characters(keyboard_.localize);
        keyboard_.accepted = std::move(accepted);
        keyboard_.open();
    }

    Host host_;
    assets::WelcomeSetupModel welcome_model_;
    assets::WelcomeSetupScreen welcome_;
    assets::TeamManagementScreen logo_;
    FirstMemberScreen member_;
    assets::ImportSkaterScreen presets_;
    CoachFrankScreen coach_;
    assets::TextEntryPopup keyboard_;
    assets::ChoicePopup question_;
    FilmSkipPrompt prompt_;
    std::array<assets::RetailScreen*, 6> pages_{&logo_, &member_, &presets_, &coach_, &keyboard_, &question_}; // the popups are drawn last
    Step opened_ = Step::off;
    std::string logo_name_;
    int row_ = 0, picked_ = 0;
    double film_seconds_ = 0.;
    bool skip_ = false, customize_ = false;
};

} // namespace skate3::viewer::host
