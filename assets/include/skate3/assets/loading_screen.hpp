// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include "skate3/assets/stats_backend.hpp"
#include <string>
#include <vector>

namespace skate3::assets {

class AttribDatabase;

// ==== loading tips ==== the TipsLoader texts (db.big Attrib class tips_loader, collection default; sub_82605800 / 82605FA8 /
// 82606C98): the Coach Frank lines (Text array 0x4D69B97002FE67B1, ID_TIPS_COACHFRANK_1..20) and the hints (Sk8::FE::
// TipsLoaderHint array 0x3636A2D5841CBCA0: title ID, text ID). Localization IDs; the movie's text fields localize them.
struct LoadingTips {
    std::vector<std::string> coach_frank;
    std::vector<std::pair<std::string, std::string>> hints;
};
LoadingTips read_loading_tips(const AttribDatabase&);

// ==== loading tips ==== which TipsLoader module the loading screen shows (TU3's loading-tips FE state, FE state table slot 52,
// ctor 82605860; selector sub_82608598): exactly one Is*Enabled native is true per pick, the movie draws every module at the
// same place. Modules: 0 Coach Frank, 1 Stats, 2 Hint, 3 Leaderboard, 4 Feed, 5 Reel. The state lives for the whole boot.
struct LoadingModulePicker {
    static constexpr int kModules = 6;
    std::array<bool, kModules> picked{};            // +196..+201: the module picked now (one-hot; kept across loads)
    std::array<bool, kModules> picked_this_enter{}; // +202..+207: picked since OnEnter (82605AA0 clears them)
    std::array<std::uint32_t, kModules> count{};    // +208..+228: times shown this boot (never reset)
    void enter() { picked_this_enter = {}; }
    // Of the available modules: those never shown more than the least-shown module (A), then the rest (B), both without the
    // current pick; else one picked since OnEnter (C); else the current pick (D). The first non-empty list gives list[random % n].
    // Returns the module, or -1 when none is available (every native false).
    int pick(const std::array<bool, kModules>& available, std::uint32_t random);
};

// Plays the original loading screen movie (screens/main/tiploader.apt) shown while a district loads.
// The movie's own script runs: background, "Loading" label, spotlight and the intro/outro timelines.
// The retail stats module reads a snapshot of the profile during each load.
class LoadingScreen final : public AptHost {
public:
    // `wheel` is the original autosave/loading indicator control (controls/autosave.apt), played on top (bottom-right wheel).
    LoadingScreen(std::shared_ptr<const AptMovieContext> movie, std::shared_ptr<const AptMovieContext> wheel = {});
    ~LoadingScreen() override;
    void restart();                     // OpenScreen(tiploader): intro, then SetState(Populate)
    // TipsLoader.GetStats rows (retail title ID, formatted value).
    void set_stats(StatsRows rows) { stats_ = std::move(rows); }
    // ==== loading tips ==== the Coach Frank lines and hints (GetCoachFrankText / GetHint). One module shows at a time
    // (LoadingModulePicker, process-wide like TU3's FE state): Coach Frank and Hint when their texts exist, Stats when there are
    // stats rows; Leaderboard / Feed / Reel need TU3's online data. `seed` stands for the state's RNG (+244, Sk8::Random).
    void set_tips(LoadingTips tips) { tips_ = std::move(tips); }
    void seed_tips(std::uint32_t seed) { tip_rng_.seed(seed); }
    static LoadingModulePicker& module_picker();
    // Diagnostics: the module picks of this load ("coach_frank", "stats", "hint", ...) and the text ids shown.
    const std::vector<std::string>& shown_modules() const { return shown_modules_; }
    const std::string& last_coach_frank() const { return last_coach_; }
    const std::string& last_hint() const { return last_hint_; }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    void render_black_transition(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    bool intro_complete() const { return ready_; }
    // Plays the movie forward without drawing until its intro is done and the stats are populated (the steady loading picture).
    void settle();
    // CloseScreen: SetState(kState_Outro = 2), then the movie's outro timeline; outro_complete() once ScreenManager.OutroComplete fired.
    void begin_outro();
    bool outro_complete() const { return outro_done_; }
    // The loading wheel off while the save icon is up (the console shows the centred save icon alone, then the wheel again).
    void set_wheel_visible(bool v) { wheel_visible_ = v; }
    std::vector<std::string> warnings() const;
    std::vector<std::string> missing() const { return {missing_.begin(), missing_.end()}; }

    AptValue global(std::string_view name) override;
    AptValue invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) override;
    void trace(std::string_view) override {}

private:
    std::shared_ptr<const AptMovieContext> context_;
    std::shared_ptr<const AptMovieContext> wheel_context_;
    bool wheel_visible_ = true;
    std::unique_ptr<AptPlayer> player_, wheel_player_;
    AptValue screen_;
    bool ready_ = false, populated_ = false, outro_done_ = false;
    double clock_ = 0;
    std::vector<std::string> missing_;
    std::vector<std::pair<std::string, std::string>> stats_;
    LoadingTips tips_;
    std::mt19937 tip_rng_{0x5EED7195u};
    std::string last_coach_, last_hint_;
    std::vector<std::string> shown_modules_;
    // 82605CC0: after the first pick the module shows 9.0 s, is hidden (SetState 2) 0.5 s, then the next pick.
    int module_phase_ = 0; // 0 not populated, 1 showing, 2 hidden
    double module_clock_ = 0;
    bool outro_started_ = false;
    void pick_module();
};

} // namespace skate3::assets
