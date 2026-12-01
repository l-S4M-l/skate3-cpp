// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {
// The original challenge/spotfound movie: the event banner a spot intro NIS raises (research/PARTY_PLAY.md 8). RECOVERED: the take's
// overlay channel (ICE channel 7, element 109) posts cMsgNISFEEvent 0x4EB59F71 with the eSk8HUDNISState id when it changes
// (ICEUserChannelOverlays::UpdateFrameBegin 0x82675B68); FrontEndManager::ReceiveNISFEEventMsg 0x825DDA88 -> FrontEndState_NIS::SetState
// 0x825EFFD8 / 0x825F0028 maps id 2 SpotFound_BottomLeft (and 6) to the screen's state 4. The movie asks Mission.GetIsPartyPlayMission /
// GetIsOnlineMission / GetTitle ("Spot Battle" over the challenge's title) and plays FE_SOUND_SPOT_FOUND. INFERRED: state 5 is its
// BottomLeft outro (labels introBottomLeft / holdBottomLeft / outroBottomLeft), sent when the NIS FE state leaves (FrontEndManager::PopNIS
// 0x825DDEA0) under the fade to black; that it is this movie the NIS state table opens for id 2 (the table did not decompile).
class HudSpotFoundScreen final : public AptHost {
public:
    explicit HudSpotFoundScreen(std::shared_ptr<const AptMovieContext>);
    ~HudSpotFoundScreen() override;
    void show(std::string title, bool party_play); // SetState 4 (intro, then hold)
    void hide();                                    // SetState 5 (outro)
    bool showing() const { return shown_; }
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
    std::string title_;
    bool party_play_ = true, shown_ = false, visible_ = false;
    double clock_{}, outro_seconds_{};
    std::set<std::string> missing_;
};
}
