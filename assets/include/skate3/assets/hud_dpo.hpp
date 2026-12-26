// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "skate3/assets/apt_renderer.hpp"

#include <array>
#include <functional>
#include <optional>
#include <set>
#include <string>

namespace skate3::assets {

// The original hud2/dpo movie (HUD2 component 15, screen 52: a title and "a / b" numbers; Own the Spot, races, demos, best-line
// contests, 1-Ups). Two boxes: with DPOUseSecondDPO the second one takes the first one's place and that moves up.
// RECOVERED (movie bytecode + TU3 natives, session notes tu3-contest-hud-results.md 2.1 / 3.2):
//  * SetState 1 SetupDPO + Show(true), 2 Show(false), 3 Update (numerator "#" + text 1, denominator text 2, title), 10 idle,
//    12 losing, 13 winning, 14 primary hidden: the game sends 10 + status after DPOSetStatus, then 3 (also after a value change).
//  * HUDComponents.DPO_GetParams() -> [text 1, text 2, title, icon (never read), highlight] (10 values with a second DPO);
//    DPO_IsUsingTwoDPOs(). The movie stacks itself above the Leaderboard HUD (_global.LeaderboardHUD_Height).
//    0x8265D420: the second DPO (the component's +840, HUD2.DPOUseSecondDPO) adds the same five values of the second record.
//  * DPOSetParams formats by eDPOFormat: Ints 0, Points 1 ("{0:points} pts"), Time 2, Distance 3, Players 4 ("{0:d} Finished").
// shortcut: a distance is always in feet here, hand in the units when a challenge of the game shows one (none of the story does).
struct DpoHudBox {
    std::string title = "#"; // as DPOSetTitle gave it (a string id or a '#' literal)
    int format = 0;          // eDPOFormat
    int team = 2;            // DPOSetTeamColour: 0 red, 1 blue, 2 none
    int highlight = 1;       // the movie's SetHighlight: 0 losing, 1 idle, 2 winning, 3 lost, 4 red, 5 blue, 6 red winning, 7 blue winning
    float first = -1.f, second = -1.f; // DPOSetParams (-1: not set)
    bool operator==(const DpoHudBox&) const = default;
};
struct DpoHudModel {
    std::array<DpoHudBox, 2> boxes;
    bool two = false;        // DPOUseSecondDPO
    int status = 0;          // the first box's eDPOStatus: None 0, Close 1, Failed 2, Success 3, Off 4 (nothing reads the second one's)
    bool operator==(const DpoHudModel&) const = default;
};

// The two texts DPOSetParams builds (sub_8266AF68): [0] the numerator (no '#'), [1] the denominator; none before the first call.
std::pair<std::string, std::string> dpo_hud_texts(const DpoHudBox&);

class DpoHudScreen final : public AptHost {
public:
    explicit DpoHudScreen(std::shared_ptr<const AptMovieContext>);
    ~DpoHudScreen() override;
    void set(std::optional<DpoHudModel>); // nullopt hides it
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    const std::set<std::string>& missing() const { return missing_; }
    AptPlayer* player() const { return player_.get(); }
    float height() const { return shown_ ? static_cast<float>(player_->global_member("DPO_Height").to_number()) : 0.f; } // the boxes and what they stand on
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
