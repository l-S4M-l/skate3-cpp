// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {
// The original hud2/hudtimer movie (the challenge countdown / count-up timer, Sk8::HUD::TimerHUD).
// RECOVERED (movie bytecode, private/hud-data/actions/*_hudtimer.txt): SetState 1 Show(true) (hudintro), 2 Show(false)
// (hudoutro), 3 UpdateTimerHUD (HUDComponents.Timer_GetData(): [0] the time text, [1] == 0 -> red text), 4 flash + big,
// 5 normal. RECOVERED (TimerHUD::UpdateTime 82663940): under 10.0 s (0x821963E4) the red flag is set and state 4 is
// sent on every whole-second change; going back above sends state 5.
class HudTimerScreen final : public AptHost {
public:
    explicit HudTimerScreen(std::shared_ptr<const AptMovieContext>);
    ~HudTimerScreen() override;
    // Seconds left (or elapsed); nullopt hides the timer.
    void set_time(std::optional<float> seconds);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    std::vector<std::string> sounds; // cues for the host
    const std::set<std::string>& missing() const { return missing_; }
    AptPlayer* player() const { return player_.get(); }
    std::string describe() const; // diagnostics: root visibility / frame / child count, missing natives
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    std::optional<float> time_;
    float last_ = -1.f;
    bool shown_{};
    double clock_{};
    std::set<std::string> missing_;
};
// RECOVERED: GetTimeFromFloat 82663BC0 takes ceil(max(t, 0)) whole seconds and splits them into hours / minutes / seconds; its
// hundredths output is always 0. EA::Localizer BuildTimeFormatString 8290EB38 prints the hours / minutes fields only when non-zero
// or after a printed field; a field's digits are max(the TimeFormatInfo width, the value's digits), and the seconds field is 2
// wide: 20 s reads "20" (the retail Party Play capture), 2 s "02" (the user's retail play), 80 s "1:20". INFERRED: the separator
// ':' (formatter template 0x82FDE25E) and the minutes' width 1; "00" at zero (the graphs hide the timer there).
std::string timer_hud_text(float seconds);
int timer_hud_seconds(float seconds); // the whole seconds a HUD clock shows
}
