// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {
// The original hud2/hudcountdown movie: the 3-2-1-GO before a challenge turn (HUD2.StartCountdown, the "countdown" HUD).
// RECOVERED (movie bytecode, private/hud-data/actions/*_hudcountdown.txt): SetState 1 HideCountdown, 2 ShowCountdown, which
// reads HUDComponents.Countdown_GetCountdownTime ("#3" / "#2" / "#1" -> mcNumber.gotoAndStop(n), "#0" -> the GO frame by
// FELanguage.GetLanguage), plays "intro" and FE_SOUND_CHALLENGE_COUNT_3 / _2 / _1 / _GO (STAD_* when
// Countdown_IsInStadium). Countdown_GetCountdownTime 0x8265D910 formats "#%d" of the countdown HUD instance's +56.
// RECOVERED (CountdownHUD::StartCountdown 82664AB0, Update 82664990): that value is the whole seconds left of the ChallengeTimer,
// rounded up; each new one calls ShowCountdown, 0 ends it, and a countdown that starts at 0 shows nothing.
class HudCountdownScreen final : public AptHost {
public:
    explicit HudCountdownScreen(std::shared_ptr<const AptMovieContext>);
    ~HudCountdownScreen() override;
    void show(int count);  // ShowCountdown with this number (0 = GO)
    // The countdown on this ChallengeTimer (none: nothing new is shown) and its seconds left (none: the timer is gone). True: a new number.
    bool follow(std::optional<int> timer, std::optional<float> left);
    void hide();           // HideCountdown
    bool showing() const { return shown_; }
    AptPlayer* player() const { return player_.get(); }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    std::vector<std::string> sounds; // Audio.PlaySound cues for the host
    const std::set<std::string>& missing() const { return missing_; }
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    int count_ = 0, left_ = 0;
    std::optional<int> timer_;
    bool shown_{};
    double clock_{};
    std::set<std::string> missing_;
};
}
