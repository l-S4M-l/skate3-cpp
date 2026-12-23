// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "skate3/assets/apt_renderer.hpp"

#include <functional>
#include <optional>
#include <set>
#include <string>

namespace skate3::assets {

// The original hud2/dpo movie (HUD2 component 15, screen 52: a title and "a / b" numbers; demos, best-line contests, 1-Ups).
// RECOVERED (movie bytecode + TU3 natives, session notes tu3-contest-hud-results.md 2.1 / 3.2):
//  * SetState 1 SetupDPO + Show(true), 2 Show(false), 3 Update (numerator "#" + text 1, denominator text 2, title), 10 idle,
//    12 losing, 13 winning, 14 primary hidden: the game sends 10 + status after DPOSetStatus and 3 after a value change.
//  * HUDComponents.DPO_GetParams() -> [text 1, text 2, title, icon, colour state] (10 values with a second DPO);
//    DPO_IsUsingTwoDPOs(). The movie stacks itself above the Leaderboard HUD (_global.LeaderboardHUD_Height).
//    0x8265D420: the second DPO (the component's +840, HUD2.DPOUseSecondDPO) adds the same five values of the second record.
//  * DPOSetParams formats by eDPOFormat: Ints 0, Points 1 ("{0:points} pts"), Time 2, Distance 3, Players 4 ("{0:d} Finished").
//  * Two slots of 412 bytes (8265D420); byte +840 (DPOUseSecondDPO 828530B8) shows the second: Own the Spot has the target in
//    slot 0 and the personal best in slot 1. The colour of slot 1 is INFERRED (the constructor's, as slot 0).
// INFERRED: the number grouping; the distance text uses the port's distance format (mission_host.hpp format_objective).
struct DpoBox {
    std::string title;      // as DPOSetTitle gave it (a string id or a '#' literal)
    int format = 0;         // eDPOFormat
    int status = 0;         // eDPOStatus: None 0, Close 1, Failed 2, Success 3, Off 4
    int colour = 1;
    float first = -1.f, second = -1.f; // DPOSetParams (-1: not set)
    bool operator==(const DpoBox&) const = default;
};
struct DpoHudModel : DpoBox {
    std::optional<DpoBox> other; // the second DPO (team races: the place beside the Killed It time; Own the Spot: the personal best)
    bool operator==(const DpoHudModel&) const = default;
};

// The two texts DPOSetParams builds (sub_8266AF68): [0] the numerator (no '#'), [1] the denominator.
std::pair<std::string, std::string> dpo_hud_texts(const DpoBox&);

class DpoHudScreen final : public AptHost {
public:
    explicit DpoHudScreen(std::shared_ptr<const AptMovieContext>);
    ~DpoHudScreen() override;
    void set(std::optional<DpoHudModel>); // nullopt hides it
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    const std::set<std::string>& missing() const { return missing_; }
    AptPlayer* player() const { return player_.get(); }
    std::function<float()> leaderboard_height; // _global.LeaderboardHUD_Height of the standings movie (0 when hidden)
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;

private:
    void state(int);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    DpoHudModel model_;
    float stacked_on_ = -1.f;
    bool shown_ = false;
    double clock_ = 0.;
    std::set<std::string> missing_;
};

} // namespace skate3::assets
