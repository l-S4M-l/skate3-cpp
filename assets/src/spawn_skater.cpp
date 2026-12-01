// SPDX-License-Identifier: GPL-3.0-only
// Original spawnskater APT script API (Free Play skater picker).
#include "skate3/assets/spawn_skater.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/pause_submenus.hpp" // ChoicePopup (Call Skater's limit popup)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
namespace skate3::assets {
namespace {
AptValue array(std::vector<AptValue> v){return AptValue::of(AptScript::make_array(std::move(v)));}
}
SpawnSkaterScreen::SpawnSkaterScreen(std::shared_ptr<const AptMovieContext> movie, SpawnSkaterModel& model)
    : movie_(std::move(movie)), model_(model) {
    if (!movie_) throw std::runtime_error("Original spawnskater movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original spawnskater controller missing");
    player_->flush_actions();
}
SpawnSkaterScreen::~SpawnSkaterScreen() = default;
void SpawnSkaterScreen::open() {
    open_ = true; closing_ = false; intro_complete_ = false; outro_done_ = false;
    model_.chosen = -1;
    player_->call_method(screen_, "OnLoaded", {});
    player_->root().goto_label("intro", true);
    player_->flush_actions();
    for (int state : {1, 2}) { // State_UpdateList, State_UpdateButtonHelp (native SetScreenState after OnLoaded)
        const AptValue args[] = {AptValue::of(state)};
        player_->call_method(screen_, "SetState", args);
        player_->flush_actions();
    }
    if (auto* picker = player_->root().find("mSpawnSkater.mContent.mMenuPicker")) { // the picker highlights its row only while enabled
        const AptValue on[] = {AptValue::of(true)};
        player_->call_method(AptValue::of(picker), "Enable", on);
        player_->flush_actions();
    }
}
void SpawnSkaterScreen::set_state(int state) {
    const AptValue args[] = {AptValue::of(state)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void SpawnSkaterScreen::close() {
    if (!open_ || closing_) return;
    closing_ = true;
    player_->root().goto_label("outro", true);
    player_->flush_actions();
}
bool SpawnSkaterScreen::input(FeInput in) {
    if (!ready()) return false;
    switch (in) {
    case FeInput::back: model_.chosen = -1; close(); return true;
    case FeInput::select:
        if (model_.rows.empty() || model_.highlight < 0 || static_cast<std::size_t>(model_.highlight) >= model_.rows.size() || model_.rows[static_cast<std::size_t>(model_.highlight)].header || !model_.rows[static_cast<std::size_t>(model_.highlight)].enabled) return false;
        model_.chosen = model_.highlight; close(); return true;
    case FeInput::up: case FeInput::down: {
        const int count = static_cast<int>(model_.rows.size());
        if (count == 0) return false;
        const int previous = model_.highlight;
        int next = model_.highlight;
        for (int n = 0; n < count; ++n) { // headers are skipped like the menu_picker does
            next = (next + (in == FeInput::down ? 1 : count - 1)) % count;
            if (!model_.rows[static_cast<std::size_t>(next)].header&&model_.rows[static_cast<std::size_t>(next)].enabled) break;
        }
        model_.highlight = next;
        // ScreenManager.UpdateInput -> spawnskater.UpdateInput(keycode, controller); the menu_picker moves its own highlight.
        // Keycodes are the Apt key table's AptUp / AptDown; the control reads them as 0x?? - supplied by the host through key_codes.
        const AptValue args[2] = {AptValue::of(static_cast<double>(in == FeInput::down ? key_down : key_up)), AptValue::of(0)};
        player_->call_method(screen_, "UpdateInput", args);
        player_->flush_actions();
        if (auto* picker = player_->root().find("mSpawnSkater.mContent.mMenuPicker")) { // the control owns the real highlight (it skips headers itself)
            const auto value = player_->call_method(AptValue::of(picker), "GetValue", {});
            if (value.kind == AptValue::Kind::number) {
                const int idx = static_cast<int>(value.to_number());
                // Trust the control only when it landed on a selectable row; otherwise keep the tracked row (before its intro has run it may not have moved).
                if (idx >= 0 && idx < count && !model_.rows[static_cast<std::size_t>(idx)].header && model_.rows[static_cast<std::size_t>(idx)].enabled && idx != previous) model_.highlight = idx;
            }
            // If the native key bridge did not move the control, apply the tracked
            // selection through its original SetValue API so preview and highlight agree.
            const AptValue selected[]{AptValue::of(model_.highlight)};
            player_->call_method(AptValue::of(picker),"SetValue",selected);
            player_->call_method(AptValue::of(picker),"Update",{});
            player_->flush_actions();
        }
        return false;
    }
    default: return false;
    }
}
void SpawnSkaterScreen::update(double seconds) {
    if (!open_) return;
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    if (closing_ && outro_done_) { open_ = false; closing_ = false; }
}
void SpawnSkaterScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (open_) player_->render(v, b); }
SkateWithScreen::SkateWithScreen(std::shared_ptr<const AptMovieContext> movie, SpawnSkaterModel& model)
    : model_(model), screen_(std::move(movie), (model.mode = SpawnSkaterModel::kModeSkateWith, model)) {} // the movie reads GetScreenMode while it is built
void SkateWithScreen::open() {
    model_.chosen = model_.dismissed = -1;
    left_ = false;
    if (refresh) refresh(model_);
    screen_.open();
}
void SkateWithScreen::update(double seconds) {
    screen_.update(seconds);
    if (popup && popup->is_open()) popup->update(seconds);
}
void SkateWithScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    screen_.render(v, b);
    if (popup && popup->is_open()) popup->render(v, b); // StateManagerFrontEndBase::OpenPopup: over the screen
}
bool SkateWithScreen::input(FeInput in) {
    if (popup && popup->is_open()) { // the popup takes the input until A closes it (no select callback)
        if (popup->input(in)) popup->close();
        return false;
    }
    if (!screen_.ready()) return false;
    const auto row = model_.highlight;
    const bool valid = row >= 0 && static_cast<std::size_t>(row) < model_.rows.size() && !model_.rows[static_cast<std::size_t>(row)].header;
    if (in == FeInput::option) { // X (8264DF18 key 5, mode 100): dismiss a called skater (group vt+20 spawned, vt+24 82559928)
        if (!valid || !model_.rows[static_cast<std::size_t>(row)].spawned) return false;
        model_.dismissed = row;
        events.push_back("SkateWith dismiss " + model_.rows[static_cast<std::size_t>(row)].recipe);
        screen_.close();
        left_ = true;
        return true;
    }
    if (in == FeInput::select) { // OnMenuSelect 8264DB30, mode 100
        if (!valid || !model_.rows[static_cast<std::size_t>(row)].enabled) return false;
        int in_use = called;
        if (in_use < 0) { in_use = 0; for (const auto& r : model_.rows) in_use += r.spawned ? 1 : 0; }
        if (in_use >= kMaxCalled) { // the three LivingMan SkateWith slots are taken: the popup, the screen stays
            events.push_back("SkateWith limit reached (ID_CALL_SKATER_LIMIT_REACHED)");
            if (popup) {
                popup->title_id = "ID_CROSSBAR_SKATE_WITH";
                popup->description_id = "ID_CALL_SKATER_LIMIT_REACHED";
                popup->options = {"ID_COMMON_CONTINUE"};
                popup->default_option = 0;
                popup->cancelable = false;
                popup->chosen = nullptr;
                popup->cancelled = nullptr;
                popup->open();
            }
            return false;
        }
        events.push_back("SkateWith call " + model_.rows[static_cast<std::size_t>(row)].recipe +
                         (model_.rows[static_cast<std::size_t>(row)].spawned ? " (already called: 827C5C50 keeps the slots)" : ""));
    }
    const bool leave = screen_.input(in);
    if (leave) left_ = true;
    if (!leave && (in == FeInput::up || in == FeInput::down)) screen_.set_state(2); // OnMenuHilight 8264DD68: SetScreenState(2), the X hint
    return leave;
}

AptValue SpawnSkaterScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "SkaterSpawner", "Game", "Audio", "LetterBox", "FELanguage"}) // menu_picker asks _global.Game.OnMenuGetItemEnabled / OnMenuHilight / OnMenuSelect
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_screen_edge_offset());
    return {};
}
AptValue SpawnSkaterScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager") {
        if (method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
        if (method == "IntroComplete") { intro_complete_ = true; return {}; }
        if (method == "OutroComplete") { outro_done_ = true; return {}; }
    }
    if (object.text == "_global.SkaterSpawner") {
        if (method == "GetScreenMode") return AptValue::of(model_.mode);
        if (method == "GetLastMenuHighlightIndex") return AptValue::of(model_.highlight);
        if (method == "GetSkatersData") {
            std::vector<AptValue> names, headers, spawned;
            for (const auto& r : model_.rows) {
                std::string ascii;
                for (char16_t c : r.name) ascii.push_back(c < 128 ? static_cast<char>(c) : '?');
                names.push_back(AptValue::of(ascii));
                headers.push_back(AptValue::of(r.header));
                spawned.push_back(AptValue::of(r.spawned));
            }
            return array({AptValue::of(static_cast<double>(model_.rows.size())), array(std::move(names)), array(std::move(headers)), array(std::move(spawned))});
        }
    }
    if (object.text == "_global.Game" && (method == "OnMenuHilight" || method == "OnMenuSelect")) return {};
    if (method == "OnMenuGetItemEnabled") {
        const auto index=args.empty()?-1:static_cast<int>(args.back().to_number());
        return AptValue::of(index>=0&&static_cast<std::size_t>(index)<model_.rows.size()&&model_.rows[static_cast<std::size_t>(index)].enabled);
    }
    if (object.text == "_global.Audio" || object.text == "_global.LetterBox") return {};
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
