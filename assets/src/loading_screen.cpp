// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/loading_screen.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <stdexcept>

namespace skate3::assets {

namespace {
// ==== loading tips ==== sub_82605FA8 / sub_82606C98: r = rng % (n - 1), then r + 1 when r >= the previous pick, so a load never
// repeats the last tip; the previous picks are statics (dword_830CEBDC / dword_830CEBE0, 0 at boot) that outlive every load.
std::size_t g_last_coach_frank = 0, g_last_hint = 0;
std::size_t pick_tip(std::size_t count, std::size_t& last, std::mt19937& rng) {
    if (count <= 1) return 0;
    std::size_t r = static_cast<std::size_t>(rng() % static_cast<std::uint32_t>(count - 1));
    if (r >= last) ++r;
    last = r;
    return r;
}
constexpr std::array<const char*, LoadingModulePicker::kModules> kModuleNames{"coach_frank", "stats", "hint", "leaderboard", "feed", "reel"};
} // namespace

int LoadingModulePicker::pick(const std::array<bool, kModules>& available, std::uint32_t random) {
    // sub_82608598 (RECOVERED, research/BUGFIX_NOV20.md section 8)
    std::uint32_t least = count[0];
    for (const auto c : count) least = std::min(least, c);
    std::array<std::vector<int>, 4> lists; // A, B, C, D
    for (int i = 0; i < kModules; ++i) {
        if (!available[static_cast<std::size_t>(i)]) continue;
        const auto k = static_cast<std::size_t>(i);
        if (picked[k]) lists[3].push_back(i);
        else if (picked_this_enter[k]) lists[2].push_back(i);
        else if (count[k] <= least) lists[0].push_back(i);
        else lists[1].push_back(i);
    }
    picked = {};
    for (const auto& list : lists) {
        if (list.empty()) continue;
        const int i = list[random % static_cast<std::uint32_t>(list.size())];
        const auto k = static_cast<std::size_t>(i);
        picked[k] = true;
        picked_this_enter[k] = true;
        ++count[k];
        return i;
    }
    return -1;
}

LoadingModulePicker& LoadingScreen::module_picker() {
    static LoadingModulePicker picker; // TU3: the FE state built once in StateManagerFrontEnd::Initialize
    return picker;
}

void LoadingScreen::pick_module() {
    const std::array<bool, LoadingModulePicker::kModules> available{!tips_.coach_frank.empty(), !stats_.empty(), !tips_.hints.empty(), false, false, false};
    const int i = module_picker().pick(available, static_cast<std::uint32_t>(tip_rng_()));
    shown_modules_.push_back(i < 0 ? "none" : kModuleNames[static_cast<std::size_t>(i)]);
}

LoadingTips read_loading_tips(const AttribDatabase& db) {
    LoadingTips tips;
    const auto* c = db.find_collection("tips_loader", "default");
    if (!c) return tips;
    constexpr std::uint64_t kCoachFrank = 0x4D69B97002FE67B1ull, kHints = 0x3636A2D5841CBCA0ull;
    if (const auto f = db.resolve_field(*c, kCoachFrank); f && f->value->array)
        for (auto& id : f->value->text_array()) if (!id.empty()) tips.coach_frank.push_back(std::move(id));
    if (const auto f = db.resolve_field(*c, kHints); f && f->value->array && f->value->array->stride >= 8)
        for (const auto& item : f->value->array->items) {
            if (item.size() < 8) continue;
            const auto be32 = [&](std::size_t o) { return static_cast<std::uint32_t>(item[o] << 24 | item[o + 1] << 16 | item[o + 2] << 8 | item[o + 3]); };
            auto title = f->value->heap_string(be32(0)), text = f->value->heap_string(be32(4));
            if (!title.empty() && !text.empty()) tips.hints.emplace_back(std::move(title), std::move(text));
        }
    return tips;
}

LoadingScreen::LoadingScreen(std::shared_ptr<const AptMovieContext> movie, std::shared_ptr<const AptMovieContext> wheel) : context_(std::move(movie)), wheel_context_(std::move(wheel)) {
    if (!context_) throw std::runtime_error("Original loading screen movie missing");
    restart();
}
LoadingScreen::~LoadingScreen() = default;

void LoadingScreen::restart() {
    screen_ = {};
    player_.reset();
    ready_ = populated_ = outro_done_ = false;
    last_coach_.clear(); last_hint_.clear(); shown_modules_.clear();
    module_phase_ = 0; module_clock_ = 0; outro_started_ = false;
    module_picker().enter(); // OnEnter 82605AA0
    clock_ = 0;
    player_ = std::make_unique<AptPlayer>(context_, this);
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    player_->root().goto_label("intro", true); // ScreenManager.OnLoaded -> gotoAndPlay("intro")
    player_->flush_actions();
    wheel_player_.reset();
    if (wheel_context_) { // ScreenManager shows the loading tag: autosave.Load_EnableTag(true)
        wheel_player_ = std::make_unique<AptPlayer>(wheel_context_, this);
        const AptValue tag = wheel_player_->variable(wheel_player_->root(), "loadtag");
        const AptValue args[] = {AptValue::of(true)};
        // The control publishes Load_EnableTag(true) as a _global function; its body is autosave.mThis.SetLoadingVisible(true), called here on the instance.
        wheel_player_->call_method(tag, "SetLoadingVisible", args);
        wheel_player_->flush_actions();
    }
}

AptValue LoadingScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "TipsLoader", "Game", "Audio", "FELanguage"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_screen_edge_offset());
    return {};
}

AptValue LoadingScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    const auto arg = [&](std::size_t i) { return i < args.size() ? args[i] : AptValue{}; };
    if (object.text == "_global.ScreenManager") {
        if (method == "OnLoaded") { screen_ = arg(1); if (screen_.object) screen_.object->props["Id"] = AptValue::of(1); return {}; }
        if (method == "IntroComplete") { ready_ = true; return {}; }
        if (method == "OutroComplete") { outro_done_ = true; return {}; }
    }
    if (object.text == "_global.Audio") return {};
    if (method == "GetPlatform") return AptValue::path("_global.Platform_XBOX360"); // autosave.apt shows its Xbox 360 wheel
    if (object.text == "_global.TipsLoader" && method.starts_with("Is") && method.ends_with("Enabled")) {
        // ==== loading tips ==== 825B9E40 .. 825B9F80: the picked-now flag of the module (one of the six is true)
        const std::string_view name = method.substr(2, method.size() - 2 - 7);
        constexpr std::array<std::string_view, LoadingModulePicker::kModules> kNatives{"CoachFrank", "Stats", "Hint", "Leaderboard", "Feed", "Reel"};
        for (std::size_t i = 0; i < kNatives.size(); ++i)
            if (name == kNatives[i]) return AptValue::of(module_picker().picked[i]);
        return AptValue::of(false);
    }
    if (object.text == "_global.TipsLoader" && method == "GetStats") {
        std::vector<AptValue> rows;
        const double request = arg(0).to_number();
        const auto count = static_cast<unsigned>(std::isfinite(request) ? std::clamp(request, 1.0, 65.0) : 1.0);
        for (unsigned i = 0; i < count; ++i) {
            const auto [name, value] = i < stats_.size() ? stats_[i] : StatsRows::value_type{};
            rows.push_back(AptValue::of(AptScript::make_array({AptValue::of(name), AptValue::of(value)})));
        }
        return AptValue::of(AptScript::make_array(std::move(rows)));
    }
    // ==== loading tips ==== the Coach Frank and hint texts (GetCoachFrankText 825B9FC0, GetHint 825BA2F8); the movie localizes the IDs.
    if (object.text == "_global.TipsLoader" && method == "GetCoachFrankText") {
        if (tips_.coach_frank.empty()) return AptValue::of(std::string());
        last_coach_ = tips_.coach_frank[pick_tip(tips_.coach_frank.size(), g_last_coach_frank, tip_rng_)];
        return AptValue::of(last_coach_);
    }
    if (object.text == "_global.TipsLoader" && method == "GetHint") {
        if (tips_.hints.empty()) return AptValue::of(AptScript::make_array({AptValue::of(std::string()), AptValue::of(std::string())}));
        const auto& [title, text] = tips_.hints[pick_tip(tips_.hints.size(), g_last_hint, tip_rng_)];
        last_hint_ = title;
        return AptValue::of(AptScript::make_array({AptValue::of(title), AptValue::of(text)}));
    }
    missing_.push_back(object.text + "." + std::string(method));
    return {};
}

void LoadingScreen::update(double seconds) {
    const double step = std::max(1u, player_->milliseconds_per_frame()) / 1000.0;
    clock_ += seconds;
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); if (wheel_player_) wheel_player_->advance(); }
    const auto set_state = [&](int state) {
        const AptValue args[] = {AptValue::of(state)};
        player_->call_method(screen_, "SetState", args);
        player_->flush_actions();
    };
    if (ready_ && !populated_) { // the first pick, then tiploader::SetState(kState_Populate = 1) (82605CC0 -> 82605F30)
        pick_module();
        set_state(1);
        populated_ = true;
        module_phase_ = 1; module_clock_ = 0;
    } else if (populated_ && !outro_started_) { // ==== loading tips ==== 82605CC0: 9.0 s shown, 0.5 s hidden (SetState 2), the next pick
        module_clock_ += seconds;
        if (module_phase_ == 1 && module_clock_ >= 9.0) { set_state(2); module_phase_ = 2; module_clock_ = 0; }
        else if (module_phase_ == 2 && module_clock_ >= 0.5) { pick_module(); set_state(1); module_phase_ = 1; module_clock_ = 0; }
    }
}

void LoadingScreen::settle() {
    for (int n = 0; n < 400 && !(ready_ && populated_); ++n) update(1.0 / 60.0);
    for (int n = 0; n < 40; ++n) update(1.0 / 60.0);
}

void LoadingScreen::begin_outro() {
    outro_started_ = true;
    const AptValue args[] = {AptValue::of(2)};
    player_->call_method(screen_, "SetState", args);
    player_->root().goto_label("outro", true);
    player_->flush_actions();
    outro_done_ = false;
}

void LoadingScreen::render(std::vector<render::UiVertex>& vertices, std::vector<render::UiBatch>& batches) const {
    player_->render(vertices, batches);
    if (wheel_player_ && wheel_visible_) wheel_player_->render(vertices, batches);
}
void LoadingScreen::render_black_transition(std::vector<render::UiVertex>& vertices,std::vector<render::UiBatch>& batches) const {
    batches.push_back({static_cast<std::uint32_t>(vertices.size()),6,false});
    for(const auto xy:std::array<std::array<float,2>,6>{{{-1,-1},{1,-1},{1,1},{-1,-1},{1,1},{-1,1}}}){
        render::UiVertex v;v.position[0]=xy[0];v.position[1]=xy[1];v.colour[0]=v.colour[1]=v.colour[2]=0;v.texture=0xffffffffu;vertices.push_back(v);
    }
    if(wheel_player_&&wheel_visible_)wheel_player_->render(vertices,batches);
}
std::vector<std::string> LoadingScreen::warnings() const {
    auto out = player_->warnings();
    if (wheel_player_) for (const auto& w : wheel_player_->warnings()) out.push_back("wheel: " + w);
    return out;
}

} // namespace skate3::assets
