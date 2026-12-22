// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace skate3::assets {
// Party Play's other in-play HUD movies (research/PARTY_PLAY.md section 15; side notes party-play-hud-more.md). Each one is the original
// movie; the host sends the component's screen states and answers its HUDComponents natives.

// hud2/hudthrowmes, ThrowDownMessageHUD (eHUDComponent 19, vtable 0x82305E04). RECOVERED: the movie reads no natives; the component's
// Update 0x82669468 -> 0x826692F8 sends, for each HUD2.ShowSkateMessage(group, n, skate = true, local = false) 0x82850F18, SetState(n)
// for S.K.A.T.E. (the n-th letter) or SetState(n + 5) for 1-Up, and plays one native FE sound with it. Update ignores the component's
// visibility and no graph shows it: the movie shows itself on any state but -2 (OnHide's).
class HudThrowMesScreen final : public RetailScreen {
public:
    explicit HudThrowMesScreen(std::shared_ptr<const AptMovieContext>);
    // The message; returns the native sound's key half (GlobalFEPlaySound; 0 = none): S.K.A.T.E. 0x4490DB56 (letters 1..4) /
    // 0x5221C726 (5); 1-Up by letter 1 / 2 / 3, the local player's 0xCB9624A4 / 0x59708C04 / 0xBB725A63, else 0x806E8F25 /
    // 0xA64002B7 / 0x29E6ED21.
    std::uint32_t message(int letters, bool skate_mode, bool local_player);
    void reset();  // SetState(-2): no message left over from another scene
};

// hud2/dpo, DPOHUD (eHUDComponent 15, vtable 0x82305D14): a "numerator / denominator" bar with a title and an icon. RECOVERED: OnShow
// 0x82667758 SetState 1 (SetupDPO + show) then 3; OnHide 0x82666FF0 state 2; Update 0x82667880 only while shown: state 3 when the
// data is dirty (10 + status after DPOSetStatus, which no party graph calls). DPO_GetParams (sub_8265D420) = [text A, text B, title,
// icon, highlight] (one DPO offline), DPO_IsUsingTwoDPOs = false. SetupDPO reads _global.LeaderboardHUD_Height (the leaderboard
// movie's own height in TU3's shared _global): taller than 163 moves the bar to 684 - height.
class HudDpoScreen final : public RetailScreen {
public:
    struct Data {
        std::string text_a, text_b;     // d+44 / d+172 (built by 0x8266AF68 from the params and the format)
        std::string title = "#";        // d+300 (DPOSetTitle, as given: an id or "#text")
        int icon = 0, highlight = 1;    // d+24 / d+28 (ctor 0x8266ADA8: 0 / 1)
        bool operator==(const Data&) const = default;
    };
    explicit HudDpoScreen(std::shared_ptr<const AptMovieContext>);
    void show(bool on);
    bool showing() const { return shown_; }
    void set(Data d);                   // state 3 while shown when it changed
    std::function<double()> leaderboard_height; // the leaderboard movie's _global.LeaderboardHUD_Height (0 without one)
    AptValue global(std::string_view) override;
protected:
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    Data data_;
    bool shown_ = false;
};

// hud2/homscoring, HOMScoringHUD (eHUDComponent 13, vtable 0x82305C9C): Hall of Meat's bail score. RECOVERED: in the "main" group,
// driven by PhysOutModule_Hud, not by the graphs: StartWipeout 0x82774E88 shows it on a bail start while the HoM visuals are on (the
// physics external-input word's 0x200: ChallengeHOMManager +0x2C), UpdateHoM 0x82774828 writes the data every tick of the bail,
// ReactivateScoring 0x82774648 hides it when the skater recovers. OnShow 0x82667450 state 1, OnHide 0x82666FF0 state 2, Update
// 0x82667500: state 3 while shown and dirty; 999 / 1000 when ChallengeHOMManager's completed challenges become non-empty / empty.
// The movie shows a metric or bonus row only above its threshold (mSpeedThreshold 1 ...) or with its flag: zeros show the score alone.
class HudHomScoringScreen final : public RetailScreen {
public:
    struct Data {
        int score = 0;                          // d+12: BailScoringOutData word 299 (HOM_GetScore)
        std::vector<int> bonus_scores = std::vector<int>(5, 0);      // HOM_GetBonusScores [d+28, d+32, d+36, d+40, d+24]
        std::vector<double> bonus_data = std::vector<double>(5, 0.); // HOM_GetBonusData floats [d+44, d+48, d+52, d+56, d+20]
        bool bail_time = false;                                      // d+63: the bail's time shows however short (ForceBailTimeDisplay)
        bool operator==(const Data&) const = default;
    };
    // What the bail brought since the last update: the movie adds it to its own bonus rows, so each hit is handed over once.
    struct News {
        std::vector<int> cars, props, people; // d+68 / +76 / +72: the points of each one hit (d+88 / +168 / +128)
        std::optional<int> tweak;             // d+84: the points of the body tweaks (d+248)
        bool empty() const { return cars.empty() && props.empty() && people.empty() && !tweak; }
    };
    explicit HudHomScoringScreen(std::shared_ptr<const AptMovieContext>);
    void show(bool on);
    bool showing() const { return shown_; }
    void set(Data d, News news = {});   // state 3 while shown when it changed
    int units = 0;                      // Game Settings' units (ProfileBackEnd +0xA8): 0 metric, else imperial (the metric rows' text)
    // FELanguage.GetLocalizedTime (LanguageCmdTranslator 0x825AAC08 -> BuildTimeFormatString 0x8290EB38), for the metric rows
    static std::string time_text(double seconds);
protected:
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    Data data_;
    News news_;
    bool shown_ = false;
};
}
