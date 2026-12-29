// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <string>
#include <vector>

namespace skate3::assets {
// The original hud2/hudabd movie: S.K.A.T.E.'s left-edge column, "Already been done:" with up to five tricks, then "Set the trick" /
// "Copy the trick" and the set and copy rows (gesture glyph + trick name; the movie plays their success / failed animations and the
// FE_SOUND_GESTURE_COPY_SUCCESS / _FAIL cues itself). research/PARTY_PLAY.md section 14. RECOVERED (the movie's script, the ABD
// component vtable 0x82305CD8 and HUDComponentsCmdTranslator): OnShow 0x82667450 SetScreenState 1 (show + update all), OnHide
// 0x82666FF0 state 2; Update 0x826675E0 while ABDHUDData is dirty: list 4, set trick 5, copy trick 6, list visible 7 / hidden 8.
// The movie pulls its data through HUDComponents.ABD_GetNumTricksInList, ABD_GetTrickHalNames (the names, then the spins),
// ABD_GetTrickSetData / ABD_GetTricCopyData ([HAL name, gesture, spin]) and ABD_GetMoveToUpperPosition (the trick display's +140 byte
// is off, HUD2.ShowTrickDisplayContext; only read by state 101, which S.K.A.T.E. never sends). A film that wants different tricks
// shows the list alone, higher up: its graph hides the rest (SetABDGestureVisible, state 101) and turns that byte off with it.
class HudAbdScreen final : public RetailScreen {
public:
    struct Trick {
        std::string hal = "#", gesture = "none"; // HAL name ("#" empty; "##text" a literal), gFETrickGuideGestures name ("none")
        int spin = 0;                            // degrees (180 x |completed air 180s|)
        bool operator==(const Trick&) const = default;
    };
    explicit HudAbdScreen(std::shared_ptr<const AptMovieContext>);
    void show(bool on);                       // the ABDHUD component's visibility (HUD2.Show group ABDHUD)
    bool showing() const { return shown_; }
    void set_list(std::vector<Trick> rows);   // ABDHUDRefreshTrickList -> state 4
    void set_set_trick(Trick t);              // ABDHUDRefreshSetTrick -> state 5
    void set_copy_trick(Trick t);             // ABDHUDRefreshCopyTrick -> state 6
    void set_list_visible(bool on);           // ABDHUDSetListVisible -> state 7 / 8
    void set_gestures_visible(bool on);       // SetABDGestureVisible -> state 100 / 101
protected:
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    void send(int state);                     // only while shown: OnShow's state 1 reads everything again
    std::vector<Trick> list_;
    Trick set_, copy_;
    bool list_visible_ = true, gestures_ = true, shown_ = false;
};
}
