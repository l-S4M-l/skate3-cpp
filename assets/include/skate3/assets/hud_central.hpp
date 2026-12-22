// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include <functional>
#include <optional>
#include <set>
#include <vector>

namespace skate3::assets {
// The original hud2/hudcentral movie (central messages: challenge complete / failed, celebratory banners). The host
// publishes a message; this class answers the movie's HUDComponents.Central_* calls and drives SetState. States and
// the message data layout are read from the movie bytecode (private/hud-data/actions/..._hudcentral.txt, research/FTL_LEADER.md):
// SetState(4) ShowMessage(mcMessageText, Central_GetMessageData(), "center", true, Central_GetAudioHook());
// SetState(17) ShowCelebratory(Central_GetMessageData(), Central_GetAudioHook()); SetState(5) hides both.
// Message data: [0] text (an ID_ key or "#" literal), [1] colour (0 off-white, 1 red, 2 = celebratory banner).
struct HudCentralMessage {
    std::string text;            // localisation key, or "#literal"
    int colour = 0;
    std::string audio_hook = "kAUDIOHOOK_NONE"; // a hudcentral.kAUDIOHOOK_* name; the movie plays the matching FE sound
};
class HudCentralScreen final : public AptHost {
public:
    explicit HudCentralScreen(std::shared_ptr<const AptMovieContext>);
    ~HudCentralScreen() override;
    void show(HudCentralMessage, bool celebratory); // SetState(17) when celebratory, else SetState(4)
    void hide();                                     // SetState(5)
    bool showing() const { return showing_; }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    AptPlayer* player() const { return player_.get(); }
    const std::set<std::string>& missing() const { return missing_; }
    std::vector<std::string> sounds;                 // Audio.PlaySound names the movie asked for, drained by the host
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    HudCentralMessage message_;
    bool showing_{};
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
    std::string activity_title, activity_type;
    std::vector<std::string> objectives;
    std::vector<bool> completed;
    std::vector<bool> active_rows;
    std::vector<bool> checkbox_rows;
    std::vector<std::pair<int, int>> fractions; // n and N of an "n/N" row; N 0: none
    std::vector<int> states;      // ==== career chain ==== per row: the APT kObjective_* value (SUCCESS 1, INACTIVE 2, ACTIVE 3, DISABLED 4, FAIL 0); empty = derive
    bool skatepark_tutorial{};    // Mission.IsInSkateParkTutorial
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
    std::vector<std::string> sounds;                 // Audio.PlaySound names (objective ticks), drained by the host
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    HudObjectiveModel model_;
    bool initialized_{};
    double clock_{};
    std::set<std::string> missing_;
};

// Original hud2/huddistance movie. The movie renders the text; the host only supplies
// DistanceMeter_GetData [formatted value, native red-state flag] and lifecycle states.
// `countdown`: whole seconds shown in the readout's place, in red, instead of a distance (the follow challenge's end
// countdown once the leader is in the end volume: retail shows a plain "10", "9" ... where the distance was; seen in the
// user's retail clip of Shingo's Turn, 2026-11-16. Which native feeds it was not traced: INFERRED the same movie).
struct HudDistanceModel { bool visible{}; std::optional<float> meters, max_meters; std::optional<int> countdown; };
class HudDistanceScreen final : public AptHost {
public:
    explicit HudDistanceScreen(std::shared_ptr<const AptMovieContext>);
    ~HudDistanceScreen() override;
    void set_model(HudDistanceModel);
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
    double since_refresh_{}; // PROVISIONAL: seconds since the last DistanceMeter text refresh
};

// ==== career chain ==== the original hud2/hudtutorial movie: the tutorial callout box a challenge's ShowTutorialCalloutHUD presentation
// event (type 20, arg2 = HAL text id) opens and HideTutorialCalloutHUD (21) closes. RECOVERED from the movie bytecode
// (private/hud-data/actions/data_fe_source_screens_hud2_hudtutorial.txt; PushByte is signed): SetState -10 AdjustHeight + visible, -20 hidden, -1 ClearTricks,
// 11 text only (HUDComponents.GetTutorialHalText -> label.text, SizePanel, "intro"), 10 text + gesture rows (FillTrickData from
// GetTutorialGesturesButtons), 13 hidden + ClearTricks. The gesture / button rows (events 54 / 56 / 57) are not decoded: text only.
class HudTutorialScreen final : public AptHost {
public:
    explicit HudTutorialScreen(std::shared_ptr<const AptMovieContext>);
    ~HudTutorialScreen() override;
    void set_text(std::optional<std::string> hal_id); // nullopt hides
    // The callout's button row (state 10: FillTrickData over GetTutorialGesturesButtons = [count, gesture, button, connector, ...]):
    // glyph names of buttons.rx2 ("A", "X", "L_Bumper", "R_Trigger", "Stick_Left", "DPad_UpDown" ...). Empty = text only (state 11).
    void set_buttons(std::vector<std::string> buttons);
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
    std::vector<std::string> buttons_;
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
    void show();
    void hide();
    bool showing() const { return showing_; }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    const std::set<std::string>& missing() const { return missing_; }
    std::string describe() const;                    // diagnostics: the root's frame / playing and its first children
    bool outro_complete() const { return outro_complete_; } // ScreenManager.OutroComplete since the last show (map_tutorial's end)
    std::uint32_t root_frame() const;
    std::vector<std::string> sounds;                 // Audio.PlaySound names, drained by the host
    std::vector<std::string> requests;               // Render.* / Mission.SetKilledItShakeActivation calls (not ported), drained by the host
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
