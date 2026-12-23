// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/hudcentral APT script API (see hud_central.hpp). No host-drawn art: the movie draws everything.
#include "skate3/assets/hud_central.hpp"
#include "skate3/assets/apt_script.hpp"
#include <functional>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace skate3::assets {
HudCentralScreen::HudCentralScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original hudcentral movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original hudcentral controller missing");
}
HudCentralScreen::~HudCentralScreen() = default;
void HudCentralScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudCentralScreen::show(HudCentralMessage message, bool celebratory) {
    message_ = std::move(message);
    state(1); // Show(true)
    state(celebratory ? 17 : 4);
    showing_ = true;
}
void HudCentralScreen::hide() {
    if (!showing_) return;
    state(5);
    showing_ = false;
}
void HudCentralScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
}
void HudCentralScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { player_->render(v, b); }
AptValue HudCentralScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "Audio", "Mission", "FELanguage"}) if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name)); // the cue name, as challenge_map.cpp (INFERRED)
    return {};
}
// ScreenManager colour constants, RECOVERED from screenmanager.apt's init (PushInt before each SetMember).
AptValue HudCentralScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") {
        if (member == "mColour_OffWhite") return AptValue::of(0xFFFEEC);
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}
AptValue HudCentralScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    if (object.text == "_global.HUDComponents") {
        if (method == "Central_GetMessageData" || method == "Central_GetModifiedMessageData")
            return AptValue::of(AptScript::make_array({AptValue::of(message_.text), AptValue::of(message_.colour)}));
        if (method == "Central_GetAudioHook") { // the movie's own constant, so the comparison in ShowMessage matches
            const auto cls = player_->global_member("hudcentral");
            if (cls.object) if (const auto i = cls.object->props.find(message_.audio_hook); i != cls.object->props.end()) return i->second;
            return {};
        }
    }
    if (object.text == "_global.Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return {}; }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}

ChyronScreen::ChyronScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original chyron movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
}
ChyronScreen::~ChyronScreen() = default;
namespace {
// The chyron class's long-string shortening (RECOVERED, main/chyron.apt: Display 15C8 passes the artist line through
// FixUpString 1640 and the title and album lines through FixUpSmallString 16F6). Each puts the string in a hidden measuring
// field of mcChyron (testlength / testlengthsmall) with autoSize "left", and while that field is at least as wide as the line
// (mcChyron.artist / mcChyron.song _width) drops the last character and adds "...". The strings are "#" literals: the "#" stays
// in front (the retail loop would eat it only if even "#..." did not fit; here the loop stops when the words run out).
std::u16string fix_up_string(AptInstance& mc, std::string_view measure, std::string_view line, const std::u16string& value) {
    auto* test = mc.child(measure);
    const auto* target = mc.child(line);
    if (!test || !target) return value;
    const bool literal = !value.empty() && value.front() == u'#';
    std::u16string words = literal ? value.substr(1) : value, shown = words;
    const auto measure_now = [&] { test->set_text(u"#" + shown); test->set_auto_size("left"); return test->width(); };
    while (!words.empty() && measure_now() >= target->width()) {
        words.pop_back();
        shown = words + u"...";
    }
    test->set_text(u""); // the measuring field is never seen in the game
    test->set_visible(false);
    return literal ? u"#" + shown : shown;
}
} // namespace
// HOST glue: in the port's player the movie's chyron class never gets its instance (mThis / mScreen stay undefined), so
// _global.Chyron_Display reaches nothing. The host does what that class does on the movie's own timeline and art:
// texts into mcChyron.song / artist / album (shortened as the class's FixUpString / FixUpSmallString do), the root shown and
// sent to "intro" (unless already showing), "shown" held for 5000 ms, then "outro".
void ChyronScreen::display(const std::u16string& title, const std::u16string& artist, const std::u16string& album) {
    auto& root = player_->root();
    if (auto* mc = root.find("mcChyron")) {
        if (auto* t = mc->child("song")) t->set_text(fix_up_string(*mc, "testlengthsmall", "song", title));
        if (auto* t = mc->child("artist")) t->set_text(fix_up_string(*mc, "testlength", "artist", artist));
        if (auto* t = mc->child("album")) t->set_text(fix_up_string(*mc, "testlengthsmall", "song", album));
    }
    root.set_visible(visible_);
    if (state_ != State::showing) { root.goto_label("intro", true); state_ = State::intro; }
    shown_ms_ = 0.0;
}
void ChyronScreen::set_visible(bool visible) { visible_ = visible; player_->root().set_visible(visible); }
void ChyronScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    auto& root = player_->root();
    const auto shown = root.frame_of_label("shown"), outro = root.frame_of_label("outro");
    for (int n = 0; clock_ >= step && n < 16; ++n) {
        clock_ -= step;
        player_->advance();
        // The intro ends on "shown" (the movie's IntroDone); the outro ends on the last frame (OutroDone).
        if (state_ == State::intro && shown && root.current_frame() >= *shown) { root.goto_label("shown", false); state_ = State::showing; shown_ms_ = 0.0; }
        if (state_ == State::outro && (!root.playing() || root.current_frame() + 1 >= root.frame_count())) { state_ = State::hidden; root.goto_label("intro", false); }
        if (state_ == State::showing && (shown_ms_ += step * 1000.0) >= 5000.0) { // FrontEndManager::Update 825D8B50
            state_ = State::outro;
            if (outro) root.goto_label("outro", true); else state_ = State::hidden;
        }
    }
}
void ChyronScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (state_ != State::hidden) player_->render(v, b);
}
AptValue ChyronScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "Audio", "FELanguage"}) if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    return {};
}
AptValue ChyronScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.Audio") {
        if (method == "ChyronIntroDone") { state_ = State::showing; shown_ms_ = 0.0; std::cout << "CHYRON intro done\n"; return {}; }
        if (method == "ChyronOutroDone") { state_ = State::hidden; std::cout << "CHYRON outro done\n"; return {}; }
        if (method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return {}; }
    }
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    missing_.insert(object.text + "." + std::string(method));
    return {};
}

HudObjectiveScreen::HudObjectiveScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original hudobjective2 movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original hudobjective2 controller missing");
}
HudObjectiveScreen::~HudObjectiveScreen() = default;
void HudObjectiveScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudObjectiveScreen::set_model(HudObjectiveModel model) {
    const bool changed = model.visible != model_.visible || model.activity_title != model_.activity_title ||
        model.activity_type != model_.activity_type || model.objectives != model_.objectives ||
        model.completed != model_.completed || model.active_rows != model_.active_rows ||
        model.checkbox_rows != model_.checkbox_rows || model.states != model_.states || model.skatepark_tutorial != model_.skatepark_tutorial;
    model_ = std::move(model);
    if (!changed) return;
    if (!model_.visible) {
        if (initialized_) state(2); // movie-owned outro
        initialized_ = false;
    } else {
        if (!initialized_) state(1); // retail introCycle: the screen manager sends this on entry.
        state(100); // original movie: Show + SetupObjectives
        if (!model_.objectives.empty()) state(4); // original movie: populate objective row zero
        initialized_ = true;
    }
}
void HudObjectiveScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
}
void HudObjectiveScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (initialized_) player_->render(v,b);
}
AptValue HudObjectiveScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "FELanguage", "Mission", "Audio"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name));
    return {};
}
AptValue HudObjectiveScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") {
        if (member == "mColour_OffWhite") return AptValue::of(0xFFFEEC);
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}
AptValue HudObjectiveScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    const auto arg = [&](std::size_t i) -> AptValue { return i < args.size() ? args[i] : AptValue{}; };
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.FELanguage") {
        if (method == "GetLanguage") return AptValue::of(apt_language());
        if (method == "GetLocalizedFormatStringCustom" && !args.empty())
            return AptValue::of(args.size()>1 && args[0].to_string()==" " ? args[1].to_string() : args[0].to_string());
    }
    if (object.text == "_global.Mission" && method == "IsInSkateParkTutorial") return AptValue::of(model_.skatepark_tutorial);
    if (object.text == "_global.Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return {}; } // objective ticks
    if (object.text == "_global.HUDComponents") {
        if (method == "Objective_GetMaxNumObjectives") return AptValue::of(4);
        if (method == "Objective_GetNumObjectives") return AptValue::of(static_cast<double>(model_.objectives.size()));
        if (method == "Objective_GetActivityTitle") return AptValue::of(model_.activity_title);
        if (method == "Objective_GetActivityNameVisibility") return AptValue::of(!model_.activity_title.empty());
        if (method == "Objective_GetActivityType") return AptValue::of(model_.activity_type);
        if (method == "Objective_GetActivityTypeVisibility") return AptValue::of(false);
        const auto index = static_cast<int>(arg(0).to_number());
        if (method == "Objective_GetObjectiveState") {
            if (index >= 0 && static_cast<std::size_t>(index) < model_.states.size()) return AptValue::of(model_.states[static_cast<std::size_t>(index)]);
            const auto hud = player_->global_member("hudobjective2");
            if (hud.object) {
                const auto row = static_cast<std::size_t>((std::max)(index, 0));
                const auto key = index >= 0 && row < model_.completed.size() && model_.completed[row]
                    ? "kObjective_SUCCESS"
                    : index >= 0 && row < model_.active_rows.size() && !model_.active_rows[row]
                        ? "kObjective_INACTIVE" : "kObjective_ACTIVE";
                if (const auto it = hud.object->props.find(key); it != hud.object->props.end()) return it->second;
            }
            if (index >= 0 && static_cast<std::size_t>(index) < model_.active_rows.size() && !model_.active_rows[static_cast<std::size_t>(index)])
                return AptValue::of(2); // RECOVERED hudobjective2 action constants: kObjective_INACTIVE = 2.
            return AptValue::of(3); // RECOVERED hudobjective2 action constants: kObjective_ACTIVE = 3.
        }
        if (method == "Objective_GetObjectiveTitle")
            return AptValue::of(index >= 0 && static_cast<std::size_t>(index) < model_.objectives.size()
                ? model_.objectives[static_cast<std::size_t>(index)] : std::string{});
        if (method == "Objective_GetObjectiveValue") return AptValue::of("");
        // The retail movie selects its checkbox timeline for a truthy type.
        if (method == "Objective_GetObjectiveType")
            return AptValue::of(index >= 0 && static_cast<std::size_t>(index) < model_.checkbox_rows.size() &&
                                model_.checkbox_rows[static_cast<std::size_t>(index)]);
    }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}

HudDistanceScreen::HudDistanceScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original huddistance movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original huddistance controller missing");
}
HudDistanceScreen::~HudDistanceScreen() = default;
void HudDistanceScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudDistanceScreen::set_model(HudDistanceModel model) {
    const bool was_visible = model_.visible;
    model_ = std::move(model);
    const bool visible = model_.visible && (model_.meters.has_value() || model_.countdown.has_value());
    if (!visible) {
        if (initialized_) state(2);
        initialized_ = false;
        return;
    }
    if (model_.countdown) { // the end countdown: the number itself, red, refreshed whenever it changes
        const auto number = std::to_string(*model_.countdown);
        if (!initialized_) { text_ = number; red_ = true; state(1); state(3); initialized_ = true; return; }
        if (text_ != number || !red_) { since_refresh_ = 0.; text_ = number; red_ = true; state(3); }
        return;
    }
    const float feet = *model_.meters * 3.0f; // INFERRED from retail 100 m -> 300.0 ft objective display.
    std::ostringstream formatted;
    formatted << std::fixed << std::setprecision(1) << feet << " ft";
    const auto next_text = formatted.str();
    // TU3 8266481C–82664840 compares the single-precision ratio against
    // 0x3F19999A at 821EE79C. The host requires a valid positive authored limit.
    constexpr float red_distance_ratio = 0.6f;
    const bool next_red = model_.max_meters && *model_.max_meters > 0.f &&
                          *model_.meters / *model_.max_meters > red_distance_ratio;
    if (!initialized_) {
        text_ = next_text;
        red_ = next_red;
        state(1); // original movie's hudintro.
        state(3); // DistanceMeter_GetData refreshes text and colour immediately on show.
        initialized_ = true;
        return;
    }
    // PROVISIONAL refresh rate: retail pushes the distance from a native update timer
    // (FollowTheLeader.StartDistanceUpdates / FollowTheLeaderDistanceUpdateTimer) whose interval is not recovered.
    // Refreshing on every 0.1 ft change ran far faster than retail (user playtest 2026-11-03).
    constexpr double refresh_seconds = 0.5;
    if (was_visible && since_refresh_ >= refresh_seconds && (text_ != next_text || red_ != next_red)) {
        since_refresh_ = 0.;
        text_ = next_text;
        red_ = next_red;
        state(3); // original movie's UpdateTimerHUD.
    }
}
void HudDistanceScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    since_refresh_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
}
void HudDistanceScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (initialized_) player_->render(v, b);
}
AptValue HudDistanceScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    return {};
}
AptValue HudDistanceScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") {
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}
AptValue HudDistanceScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue>) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") return {};
    if (object.text == "_global.HUDComponents" && method == "DistanceMeter_GetData")
        return AptValue::of(AptScript::make_array({AptValue::of(text_), AptValue::of(red_ ? 0 : 1)}));
    return {};
}

HudTutorialScreen::HudTutorialScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original hudtutorial movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original hudtutorial controller missing");
    state(-20); // hidden until a callout (PushByte 236 is the signed byte -20)
}
HudTutorialScreen::~HudTutorialScreen() = default;
void HudTutorialScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudTutorialScreen::set_buttons(std::vector<std::string> buttons) {
    if (buttons == buttons_) return;
    buttons_ = std::move(buttons);
    if (text_) { state(-10); state(buttons_.empty() ? 11 : 10); }
}
void HudTutorialScreen::set_text(std::optional<std::string> hal_id) {
    if (hal_id == text_) return;
    text_ = std::move(hal_id);
    if (!text_) { state(-20); return; }
    state(-10); // AdjustHeight + visible (PushByte 246 = -10)
    state(buttons_.empty() ? 11 : 10); // 11: GetTutorialHalText -> the label, SizePanel, "intro"; 10: + the button row (FillTrickData)
    static bool logged = false;
    if (!logged) { logged = true; std::cout << "HUD_TUTORIAL shown " << *text_ << "; unanswered natives:"; for (const auto& m : missing_) std::cout << ' ' << m; std::cout << std::endl; }
}
void HudTutorialScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
}
void HudTutorialScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (text_) player_->render(v, b); }
AptValue HudTutorialScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "FELanguage", "Mission", "Audio"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name == "DPO_Height" || name == "LeaderboardHUD_Height") return AptValue::of(0); // no DPO / leaderboard HUD stacked under it
    return {};
}
AptValue HudTutorialScreen::get(const AptValue& object, std::string_view member) { return AptHost::get(object, member); }
AptValue HudTutorialScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    if (object.text == "_global.HUDComponents") {
        if (method == "GetTutorialHalText") return AptValue::of(text_.value_or(std::string{})); // an ID_ key: label.text localizes it
        if (method == "GetTutorialGesturesButtons") { // [count, gesture, button, connector] per item (FillTrickData 0x2765 reads them in that order)
            std::vector<AptValue> items{AptValue::of(static_cast<double>(buttons_.size()))};
            for (const auto& b : buttons_) { items.push_back(AptValue::of("")); items.push_back(AptValue::of(b)); items.push_back(AptValue::of("")); }
            return AptValue::of(AptScript::make_array(std::move(items)));
        }
        if (method == "PlayerStance_IsRegular") return AptValue::of(true);
    }
    if (object.text == "_global.Audio" && method == "PlaySound") return {};
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
KilledItScreen::KilledItScreen(std::shared_ptr<const AptMovieContext> movie, std::string name) : name_(std::move(name)), movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original " + name_ + " movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original " + name_ + " controller missing");
}
KilledItScreen::~KilledItScreen() = default;
void KilledItScreen::state(int value) {
    const AptValue args[] = {AptValue::of(value)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
// Show 8266A520: SetState(0), SetState(1) (1 = the movie's "Start"; the kIntro_* / kOutro constants are only numbers the movie
// compares with 1: any other value hides it). Hide 8266A588: SetState(0).
void KilledItScreen::show() { outro_complete_ = false; state(0); state(1); showing_ = true; }
void KilledItScreen::hide() { if (!showing_) return; state(0); showing_ = false; }
void KilledItScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
}
void KilledItScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { player_->render(v, b); }
std::uint32_t KilledItScreen::root_frame() const { return player_->root().current_frame(); }
std::string KilledItScreen::describe() const {
    auto& root = player_->root();
    std::string out = name_ + " root frame " + std::to_string(root.current_frame()) + (root.playing() ? " playing" : " stopped") + " visible " +
                      (root.visible() ? "1" : "0") + " alpha " + std::to_string(root.alpha());
    root.for_each_child([&](const AptInstance& c) {
        out += " | " + (c.name().empty() ? std::string("#") + std::to_string(c.character_id()) : c.name()) + " frame " + std::to_string(c.current_frame()) +
               " alpha " + std::to_string(c.alpha()) + (c.visible() ? "" : " hidden");
    });
    const auto& warnings = player_->warnings();
    if (!warnings.empty()) out += " | warnings " + std::to_string(warnings.size()) + ": " + warnings.front();
    return out;
}
AptValue KilledItScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "Audio", "Mission", "Render", "FELanguage", "Progression"}) if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name));
    return {};
}
AptValue KilledItScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.ScreenManager" && method == "OutroComplete") { outro_complete_ = true; return {}; } // (map_tutorial: its end)
    if (object.text == "_global.ScreenManager") return {};
    // ==== career story ==== map_tutorial's constructor: Progression.TriggerMapTutorialSpeech (the narration; body not traced)
    if (object.text == "_global.Progression") { requests.push_back("Progression." + std::string(method)); return {}; }
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    if (object.text == "_global.Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return {}; }
    if (object.text.starts_with("_global.Render") || (object.text == "_global.Mission" && method == "SetKilledItShakeActivation")) {
        std::string line = object.text.substr(8) + "." + std::string(method);
        for (const auto& a : args) line += " " + a.to_string();
        requests.push_back(std::move(line));
        return {};
    }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
