// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/retail_screen.hpp"
#include "skate3/assets/challenge_map.hpp"
#include <functional>
#include <set>

namespace skate3::assets {
// What the native SkaterSpawner service (_global.SkaterSpawner) hands source/screens/cas/spawnskater: GetScreenMode and
// GetSkatersData [count, names, isHeader, isSpawned] plus GetLastMenuHighlightIndex. HOST: the rows come from
// private/menu/freeplay-roster.txt (export_freeplay_roster.py: original native new-profile seeds + valid S3 recipes).
// Later genuine save/reward unlocks are admitted explicitly; content inspection is an opt-in host flag.
struct SpawnSkaterModel {
    static constexpr int kModeSkateWith = 100, kModeFreeskate = 200, kModeDemoPublic = 300; // spawnskater.eScreenMode_*
    struct Row { std::string recipe; std::u16string name; bool header = false, spawned = false; bool enabled = true; bool regular_stance = true; };
    int mode = kModeFreeskate;
    std::vector<Row> rows;
    int highlight = 0;
    int chosen = -1;    // consumed by the host: the row A selected
    int dismissed = -1; // SkateWith: the spawned row X dismissed (consumed by the host)
};

// Runs the original spawnskater movie (menu_picker, panel, scrollbar controls).
class SpawnSkaterScreen final : public AptHost {
public:
    SpawnSkaterScreen(std::shared_ptr<const AptMovieContext>, SpawnSkaterModel&);
    ~SpawnSkaterScreen() override;
    void open();
    void close();
    bool is_open() const { return open_; }
    bool ready() const { return intro_complete_ && !closing_; }
    // up/down move the highlight, A selects (returns true), B returns true with chosen < 0.
    bool input(FeInput);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    AptPlayer* player() const { return player_.get(); }
    std::uint32_t key_up{}, key_down{}; // Apt key table AptUp / AptDown (CrossbarTables::apt_keys), set by the host
    const std::set<std::string>& missing() const { return missing_; }
    AptValue global(std::string_view) override;
    // FE image slots (fe\source\images\... -> UI texture), set by the host like the other screens' texture lookup.
    std::function<const AptTextureBinding*(std::string_view)> textures;
    const AptTextureBinding* image_texture(std::string_view name) const override { return textures ? textures(name) : nullptr; }
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
    void set_state(int state); // spawnskater.SetState: 1 UpdateList, 2 button help (X Dismiss on spawned rows in SkateWith mode)
private:
    std::shared_ptr<const AptMovieContext> movie_;
    SpawnSkaterModel& model_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    double clock_{};
    bool open_{}, closing_{}, intro_complete_{}, outro_done_{};
    std::set<std::string> missing_;
};

// Call Skater (crossbar row SkateWith): the same movie in eScreenMode_SkateWith (100), research/CALL_SKATER.md. The row (StartHub
// OnMenuSelect 8261BC30 kind 37) sends Flow message 82, as the Free Play row does: StateCAC's picker sub-state (82706138 ->
// 827061D8) pauses the game and loads the DIST_CreateSakter set, and each highlight (OnMenuHilight 8264DD68, message 0x8D)
// loads that skater's preview there (82705E88 -> 82706370). TU3 SpawnSkater FE state 62: A (OnMenuSelect 8264DB30) calls the
// highlighted skater (827C5C50: nothing for one already called) unless the 3 living-world SkateWith slots are taken (then the
// ID_CALL_SKATER_LIMIT_REACHED popup, and the screen stays); X (ReceiveInput 8264DF18 key 5) dismisses a called one; A, X and B
// (key 3) all end in Flow message 140 (8264E3A8): 827064D8 pops state 62, unloads the set and the crossbar re-enters.
class ChoicePopup;
class SkateWithScreen final : public FeScreen {
public:
    static constexpr int kMaxCalled = 3;
    SkateWithScreen(std::shared_ptr<const AptMovieContext>, SpawnSkaterModel&);
    void open() override;
    void close() override { screen_.close(); }
    bool input(FeInput) override;
    void update(double seconds) override;
    void render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const override;
    bool is_open() const override { return screen_.is_open(); }
    SpawnSkaterScreen& screen() { return screen_; }
    std::vector<std::string> events;
    // The popup movie (popup/sk8popup) for ID_CALL_SKATER_LIMIT_REACHED (sPopupInfo: title ID_CROSSBAR_SKATE_WITH, one option
    // ID_COMMON_CONTINUE, no select callback); without one the limit only logs.
    ChoicePopup* popup = nullptr;
    // The living world's SkateWith slots in use (LivingMan SkateWith slots, 3), set by the host; -1 counts the spawned rows.
    int called = -1;
    // Run on every open before the movie reads GetSkatersData (the host refreshes the rows: unlocks, teammates).
    std::function<void(SpawnSkaterModel&)> refresh;
    bool left() const { return left_; } // the last close was A / X / B (Flow message 140), not the host's
private:
    SpawnSkaterModel& model_;
    SpawnSkaterScreen screen_;
    bool left_ = false;
};
}
