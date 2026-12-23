// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <array>

namespace skate3::assets {
// What a cutscene's camera take puts on screen (CameraTrack::overlays), RECOVERED (research/CAREER_STORY.md section 53): when the id of
// the take's overlay channel changes, FrontEndState_NIS::SetState 825EFFD8 closes the screen that is up and opens the id's one, from the
// table its constructor 825EF748 fills.
struct NisOverlay {
    std::string_view movie; // source/screens/<movie>
    int state = 1;          // its SetState when it opens (-1 when it closes)
};
// The screens of NisOverlayScreen. Not among them: 2-5 (challenge/spotfound, HudSpotFoundScreen), 17 (the results screen,
// FrontEndState_EndChallengeOptions), 11 / 47 (the photo treatment) and 12 / 14-16 (the Killed It screen).
std::optional<NisOverlay> nis_overlay(int id);
inline constexpr std::array<std::string_view, 11> kNisOverlayMovies{"nis/filmoverlay", "nis/gvrreg",     "nis/gvrgoofy",   "nis/teamred",
                                                                    "nis/teamblue",    "nis/billboard1", "nis/billboard2", "nis/billboard3",
                                                                    "nis/billboard4",  "nis/billboard5", "nis/pros_titling"};
constexpr bool nis_overlay_spot_found(int id) { return id >= 2 && id <= 5; }
inline constexpr int kNisOverlayResults = 17;

// One of these movies: a pro's name card, the two teams before a contest, the film frame, a billboard's neon.
class NisOverlayScreen final : public RetailScreen {
public:
    explicit NisOverlayScreen(std::shared_ptr<const AptMovieContext>, std::string name);
    void close() override; // the movie's closing animation, then it is gone
    int state = 1;
    bool subtitles = false;           // Audio.HasSubtitles: the name card makes room for them
    std::array<std::string, 2> teams; // Mission.GetTeamInfo: the player's team and the other one
    std::function<std::string(int team, const std::string& name)> team_logo; // the picture of a team's logo, for `textures`

protected:
    void on_open() override { set_state(state); }
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
};
} // namespace skate3::assets
