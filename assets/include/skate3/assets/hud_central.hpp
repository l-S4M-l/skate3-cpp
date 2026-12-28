// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace skate3::assets {
// The original hud2/hudcentral movie (central messages: a script's lines, the celebratory banner, the team banners). The host
// publishes a message; this class answers the movie's HUDComponents.Central_* calls and drives SetState. States and the message
// data layout are read from the movie bytecode (private/hud-data/actions/..._hudcentral.txt, research/FTL_LEADER.md), who sends
// them and for how long from TU3's component (82663F38..826643C0, update 82664550; research/CAREER_STORY.md section 54):
// SetState(4) ShowMessage(mcMessageText, Central_GetMessageData(), "center", true, Central_GetAudioHook()), 5 hides it.
// SetState(10) ShowMessage(mcModifiedMessage, Central_GetModifiedMessageData(), ..., kAUDIOHOOK_NONE), 11 and 88 hide it.
// SetState(13 / 15 / 16) ShowTeamMessage / ShowTeamCelebratory(Central_GetTeamMessageData(), ..., kAUDIOHOOK_NONE): silent; 14 hides 13's.
// SetState(12) ShowDistrictMessage: _global.districtzone, the name of a place, at the bottom; the clip goes by itself after 3.2 s.
// Message data: [0] text (an ID_ key or "#" literal), [1] colour (0 off-white, 1 red, 2 = the celebratory banner; a team message:
// 0 the red team, 1 the blue one), [2] / [3] the banner's offset right and down.
struct HudCentralMessage {
    std::string text;            // localisation key, or "#literal"
    int colour = 0;
    std::string audio_hook = "kAUDIOHOOK_NONE"; // a hudcentral.kAUDIOHOOK_* name; the movie plays the matching FE sound
    float drop = 0.f;            // the celebratory banner: so much further down
};
class HudCentralScreen final : public AptHost {
public:
    explicit HudCentralScreen(std::shared_ptr<const AptMovieContext>);
    ~HudCentralScreen() override;
    void show(HudCentralMessage, bool celebratory); // SetState(17) when celebratory, else SetState(4)
    void hide();                                     // SetState(5)
    bool showing() const { return showing_; }
    // HUD2.ShowModifiedCentralMessage: a second line in its own place, gone after 3 s, or when it is cleared if it is to `stay`
    void show_modified(HudCentralMessage, bool stay);
    void clear_modified();
    // HUD2.ShowTeamCentralMessage: a banner in the team's colour with its logo, for 2 s; `kind` HUD2.eTeamMessageType
    void show_team(HudCentralMessage, int kind, std::string team_name);
    void show_place(std::string text);               // SetState(12): the player rode into a named place
    void hide_all();                                 // a front-end screen comes up over the HUD
    std::function<std::string(int team, const std::string& name)> team_logo; // the picture of a team's logo, for `textures`
    std::function<const AptTextureBinding*(std::string_view)> textures;
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    AptPlayer* player() const { return player_.get(); }
    const std::set<std::string>& missing() const { return missing_; }
    std::vector<std::string> sounds;                 // Audio.PlaySound names the movie asked for, drained by the host
    const AptTextureBinding* image_texture(std::string_view) const override;
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    void age(double seconds);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    HudCentralMessage message_, modified_, team_;
    std::string team_name_, place_;
    double modified_left_{}, team_left_{};           // seconds; 0: not shown
    bool showing_{}, stay_{};
    int next_image_{};
    std::map<std::string, const AptTextureBinding*, std::less<>> images_; // the logo in each of the movie's image slots
    double clock_{};
    std::set<std::string> missing_;
};

// The "now playing" popup: the original main/chyron movie (Sk8::FE::Chyron, FrontEndManager +0x14D8). RECOVERED
// (research/SOUND_PROGRESS.md "Music"): Chyron::Display 825E4380 calls _global.Chyron_Display(title, artist, album) and
// enters Intro unless already Showing (the timer restarts); the movie calls Audio.ChyronIntroDone -> Showing;
// FrontEndManager::Update 825D8B50 counts frame time while Showing and at 5000 ms calls _global.Chyron_PlayOutro;
// Audio.ChyronOutroDone -> Hidden. Chyron_SetVisible follows the FE dimmer.
class ChyronScreen final : public AptHost {
public:
    explicit ChyronScreen(std::shared_ptr<const AptMovieContext>);
    ~ChyronScreen() override;
    void display(const std::u16string& title, const std::u16string& artist, const std::u16string& album);
    void set_visible(bool);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    enum class State { hidden, intro, showing, outro };
    State state() const { return state_; }
    std::vector<std::string> sounds;                 // Audio.PlaySound names, drained by the host
    const std::set<std::string>& missing() const { return missing_; }
    AptPlayer* player() const { return player_.get(); }
    AptValue global(std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    State state_{State::hidden};
    bool visible_{true};
    double shown_ms_{}, clock_{};
    std::set<std::string> missing_;
};

// Model and host for the original hud2/hudobjective2 movie (the compact
// bottom-right challenge card shown during gameplay).
struct HudObjectiveModel {
    bool visible{};
    unsigned set_ups{}; // how often the rows were set up anew (ObjectiveRuntime::card_set_ups)
    std::string activity_title;
    std::vector<std::string> objectives; // four at the most
    std::vector<bool> checkbox_rows;
    std::vector<std::pair<int, int>> fractions; // n and N of an "n/N" row; N 0: none
    std::vector<int> states;      // ==== career chain ==== per row: the APT kObjective_* value (SUCCESS 1, INACTIVE 2, ACTIVE 3, DISABLED 4, FAIL 0)
    bool skatepark_tutorial{};    // Mission.IsInSkateParkTutorial
    bool operator==(const HudObjectiveModel&) const = default;
};
class HudObjectiveScreen final : public AptHost {
public:
    explicit HudObjectiveScreen(std::shared_ptr<const AptMovieContext>);
    ~HudObjectiveScreen() override;
    void set_model(HudObjectiveModel);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptPlayer* player() const { return player_.get(); }
    std::vector<std::string> sounds;                 // Audio.PlaySound names (objective ticks), drained by the host
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    HudObjectiveModel model_;
    std::array<int, 4> sent_{};  // per row: the state its movie has shown last
    bool up_{}, loaded_{};
    double clock_{};
    std::set<std::string> missing_;
};

// Original hud2/huddistance movie. The movie renders the text; the host only supplies
// DistanceMeter_GetData [formatted value, native red-state flag] and lifecycle states.
struct HudDistanceModel { bool visible{}; std::optional<float> meters, max_meters; int units{1}; }; // units: 0 metres, else feet
class HudDistanceScreen final : public AptHost {
public:
    explicit HudDistanceScreen(std::shared_ptr<const AptMovieContext>);
    ~HudDistanceScreen() override;
    void set_model(HudDistanceModel);
    AptPlayer* player() const { return player_.get(); }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    HudDistanceModel model_;
    std::string text_;
    bool red_{}, initialized_{};
    double clock_{};
    double since_refresh_{}; // seconds since the last DistanceMeter text refresh
};

// ==== career chain ==== the original hud2/hudtutorial movie: the tutorial callout box a challenge's ShowTutorialCalloutHUD presentation
// event (type 20, arg2 = HAL text id) opens and HideTutorialCalloutHUD (21) closes. RECOVERED from the movie bytecode
// (private/hud-data/actions/data_fe_source_screens_hud2_hudtutorial.txt; PushByte is signed): SetState -10 AdjustHeight + visible, -20 hidden, -1 ClearTricks,
// 10 the text (HUDComponents.GetTutorialHalText -> label.text) under a row of stick and button pictures (FillTrickData from
// GetTutorialGesturesButtons; none: the text alone, as 11), SizePanel, "intro"; 13 hidden + ClearTricks.
class HudTutorialScreen final : public AptHost {
public:
    explicit HudTutorialScreen(std::shared_ptr<const AptMovieContext>);
    ~HudTutorialScreen() override;
    void set(std::optional<std::string> hal_id, const TrickInputs& picture); // nullopt hides
    std::function<float()> dpo_height, leaderboard_height; // _global.DPO_Height and LeaderboardHUD_Height (0 when hidden): the box comes up above them
    AptPlayer* player() const { return player_.get(); }
    bool regular_stance = true; // the player's (a goofy player sees the stick pictures mirrored)
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    const std::set<std::string>& missing() const { return missing_; }
    // The front end's controller glyphs ("button_<name>.Texture" from source/images/buttons/xbox360/buttons.rx2): the button item's
    // CustomButton render component draws them (apt_renderer.cpp). Set by the host (pause_menu_host.hpp fe_images).
    std::function<const AptTextureBinding*(std::string_view)> textures;
    const AptTextureBinding* image_texture(std::string_view name) const override { return textures ? textures(name) : nullptr; }
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    std::optional<std::string> text_;
    TrickInputs picture_{};
    double clock_{};
    std::set<std::string> missing_;
};
// Host for the original screens/challenge/killedit movie: the "KILLED IT" celebration stamp (KilledItHUD). RECOVERED from the movie's
// constants: SetState(kIntro_TopLeft / TopRight / BottomLeft / BottomRight) plays the intro (Show plays FE_SOUND_KILLEDIT_INTRO and asks
// Render.SetEffect / EnableRenderEffect for the screen effect), SetState(kOutro) leaves. The state values are read from the movie's class.
class KilledItScreen final : public AptHost {
public:
    // The challenge celebration crest: screens/challenge/killedit (HUD2 component 25 KilledItHUD, "KILLED") or
    // screens/challenge/ownthespot (component 24 OwnedItHUD, "OWNED"). Both movies run under one native class (vtable
    // 82305F38): Show 8266A520 sends SetState(0) then SetState(1) (the movie's "Start": visible, gotoAndPlay), Hide 8266A588
    // SetState(0). RECOVERED: session notes owned-emblem-report.md. `name`: the movie, for messages.
    explicit KilledItScreen(std::shared_ptr<const AptMovieContext>, std::string name = "killedit");
    ~KilledItScreen() override;
    void show(int state = 1);                        // phototreatment's 2: the sound of a sequence photo's flash
    void hide();
    bool showing() const { return showing_; }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    const std::set<std::string>& missing() const { return missing_; }
    std::string describe() const;                    // diagnostics: the root's frame / playing and its first children
    bool outro_complete() const { return outro_complete_; } // ScreenManager.OutroComplete since the last show (map_tutorial's end)
    std::uint32_t root_frame() const;
    std::vector<std::string> sounds;                 // Audio.PlaySound names, drained by the host
    std::vector<std::string> requests;               // Render.* calls (not ported), drained by the host
    bool shake = false;                              // Mission.SetKilledItShakeActivation: the stamp hits (killedit's frames 73 to 86), the camera shakes
    AptValue global(std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int value);
    std::string name_;
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    bool showing_{};
    bool outro_complete_{};
    double clock_{};
    std::set<std::string> missing_;
};
}
