// SPDX-License-Identifier: GPL-3.0-only
// A retail FE screen movie run as the ScreenManager runs it (screenmanager.apt), for the pause submenus.
#include "skate3/assets/retail_screen.hpp"
#include "skate3/assets/apt_script.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
namespace skate3::assets {

RetailScreen::RetailScreen(std::shared_ptr<const AptMovieContext> movie, std::string name, std::vector<std::string> native_objects)
    : movie_(std::move(movie)), name_(std::move(name)), natives_(std::move(native_objects)) {
    if (!movie_) throw std::runtime_error("Original " + name_ + " movie missing");
}
// The movie starts on its first open, once the subclass exists: frame 0's `new <class>(this)` already calls natives.
void RetailScreen::start() {
    if (player_) return;
    player_ = std::make_unique<AptPlayer>(movie_, this);
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    player_->flush_actions();
}
RetailScreen::~RetailScreen() = default;

AptValue RetailScreen::array(std::vector<AptValue> v) { return AptValue::of(AptScript::make_array(std::move(v))); }
AptValue RetailScreen::text(std::u16string_view s) {
    std::string out; // the renderer's strings are UTF-8
    for (char16_t c : s) {
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c < 0x800) { out.push_back(static_cast<char>(0xC0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else { out.push_back(static_cast<char>(0xE0 | (c >> 12))); out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
    }
    return AptValue::of(out);
}

const AptTextureBinding* RetailScreen::image_texture(std::string_view name) const {
    if (const auto it = images_.find(name); it != images_.end()) return it->second;
    return textures ? textures(name) : nullptr;
}

void RetailScreen::open() {
    on_prepare();
    if (rebuild_each_open_ && player_ && (!open_ || closing_)) { player_.reset(); screen_ = AptValue{}; }
    start();
    open_ = true; closing_ = false; intro_complete_ = false; outro_done_ = false; outro_frames_left_ = -1;
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    call("OnLoaded");
    player_->root().goto_label("intro", true);
    player_->flush_actions();
    on_open();
    flush_states();
    events.push_back(name_ + " open");
}
void RetailScreen::close() {
    if (!open_ || closing_) return;
    closing_ = true;
    player_->root().goto_label("outro", true);
    player_->flush_actions();
    // Fallback when the outro never calls OutroComplete: the root's remaining frames.
    const auto at = player_->root().current_frame(), count = player_->root().frame_count();
    outro_frames_left_ = count > at ? static_cast<int>(count - at) + 2 : 2;
    events.push_back(name_ + " close");
}
void RetailScreen::flush_states() {
    for (int guard = 0; !pending_states_.empty() && guard < 32; ++guard) {
        const int state = pending_states_.front();
        pending_states_.erase(pending_states_.begin());
        set_state(state);
    }
}
void RetailScreen::set_state(int state) {
    const AptValue args[] = {AptValue::of(state)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void RetailScreen::update_input(std::uint32_t key) {
    if (!key) return;
    const AptValue args[] = {AptValue::of(static_cast<double>(key)), AptValue::of(0)};
    player_->call_method(screen_, "UpdateInput", args);
    player_->flush_actions();
}
AptValue RetailScreen::call(std::string_view method, std::span<const AptValue> args) {
    auto r = player_->call_method(screen_, method, args);
    player_->flush_actions();
    return r;
}
std::vector<std::string> RetailScreen::tree() const {
    std::vector<std::string> out;
    if (!player_) return out;
    auto walk = [&](auto& self, const AptInstance& inst, const std::string& path) -> void {
        char line[256];
        std::snprintf(line, sizeof line, " d%d c%u f%u/%u %s a%.0f x%.1f y%.1f sx%.0f", inst.depth(), inst.character_id(), inst.current_frame(), inst.frame_count(),
                      inst.visible() ? "on" : "off", inst.alpha(), inst.x(), inst.y(), inst.xscale());
        std::string geometry;
        if (const auto* c = inst.character(); c && c->kind == AptCharacter::Kind::shape && inst.movie().geometry) {
            const auto* shape = inst.movie().geometry->shape(static_cast<std::int32_t>(inst.character_id()));
            geometry = shape ? " shape" : " shape-missing";
            if (shape) for (const auto& e : shape->elements) {
                geometry += " " + std::to_string(static_cast<int>(e.kind));
                if (e.kind == AptGeometryElement::Kind::texture_clamped || e.kind == AptGeometryElement::Kind::texture_wrapped)
                    geometry += "t" + std::to_string(e.texture_id) + (inst.movie().texture_slots.count(e.texture_id) ? "" : "!");
            }
        }
        out.push_back(path + line + geometry);
        inst.for_each_child([&](const AptInstance& child) { self(self, child, path + "." + (child.name().empty() ? "?" : child.name())); });
    };
    walk(walk, player_->root(), "root");
    return out;
}
AptValue RetailScreen::call_on(std::string_view path, std::string_view method, std::span<const AptValue> args) {
    auto* instance = player_->root().find(path);
    if (!instance) return {};
    auto r = player_->call_method(AptValue::of(instance), method, args);
    player_->flush_actions();
    return r;
}
std::uint32_t RetailScreen::key_of(FeInput in) const {
    switch (in) {
    case FeInput::up: return keys("AptUp");
    case FeInput::down: return keys("AptDown");
    case FeInput::left: return keys("AptLeft");
    case FeInput::right: return keys("AptRight");
    case FeInput::select: return keys("AptNext");
    case FeInput::back: return keys("AptPrevious");
    case FeInput::option: return keys("AptOption");
    case FeInput::legend: return keys("AptMisc");
    case FeInput::tab_previous: return keys("AptLShift1");
    case FeInput::tab_next: return keys("AptRShift1");
    }
    return 0;
}
bool RetailScreen::on_input(FeInput in) {
    if (in == FeInput::back) return true;
    update_input(key_of(in));
    return false;
}
bool RetailScreen::input(FeInput in) {
    if (!ready()) return false;
    const bool leave = on_input(in);
    flush_states();
    return leave;
}
void RetailScreen::update(double seconds) {
    if (!open_) return;
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) {
        clock_ -= step;
        player_->advance();
        if (closing_ && outro_frames_left_ > 0) --outro_frames_left_;
    }
    flush_states();
    if (closing_ && (outro_done_ || outro_frames_left_ == 0)) { open_ = false; closing_ = false; }
}
void RetailScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (open_) player_->render(v, b);
}
AptValue RetailScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "Game", "Audio", "LetterBox", "FELanguage", "HUDComponents"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    for (const auto& object : natives_)
        if (name == object) return AptValue::path("_global." + object);
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_screen_edge_offset());
    // main.apt's globals (0xD34..0xD6D): Platform_XBOX360 0, Platform_PS3 1, PlatformCurrent = Platform_XBOX360,
    // Screen_Width 1280, Screen_Height 720, LeaderboardHUD_Height 0, DPO_Height 0, PS3_UseCircleEnter false.
    if (name == "Platform_XBOX360" || name == "PlatformCurrent" || name == "LeaderboardHUD_Height" || name == "DPO_Height") return AptValue::of(0);
    if (name == "Platform_PS3") return AptValue::of(1);
    if (name == "GetPlatform") return AptValue::path("_global.GetPlatform"); // main.apt 0xB3F: returns PlatformCurrent (invoke)
    if (name == "Screen_Width") return AptValue::of(1280);
    if (name == "Screen_Height") return AptValue::of(720);
    if (name == "PS3_UseCircleEnter" || name == "DEMOMode") return AptValue::of(false);
    // ==== startup sequence ==== main.swf's UpdatePALMode("true") (FrontEndManager init sub_825D9450) when LanguageManager.mRegion != 0,
    // which is XGetGameRegion() != 0xFF (NTSC-U only): the retail default.xex's region field is 0xFFFFFFFF, so PAL: bootflow/esrb plays
    // its "pal" frame (the skate 3 logo and the (c) line, no ESRB rating), as the user's retail capture shows.
    if (name == "PALMode") return AptValue::of(true);
    if (const auto key = keys.codes.find(name); key != keys.codes.end()) return AptValue::of(static_cast<double>(key->second)); // _global.AptUp ...
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name)); // INFERRED (as the challenge map): the cue Audio.PlaySound receives
    if (!name.empty() && name[0] >= 'A' && name[0] <= 'Z') missing_.insert("global " + std::string(name)); // a native object nothing provides
    return {};
}
std::optional<AptValue> RetailScreen::native(std::string_view, std::string_view, std::span<const AptValue>) { return std::nullopt; }
AptValue RetailScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    constexpr std::string_view prefix = "_global.";
    const std::string_view name = object.text.starts_with(prefix) ? std::string_view(object.text).substr(prefix.size()) : std::string_view(object.text);
    if (name == "ScreenManager") {
        if (method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
        if (method == "IntroComplete") { intro_complete_ = true; return {}; }
        if (method == "OutroComplete") { outro_done_ = true; return {}; }
        if (method == "Destroy" || method == "ActivateDimmer") return {};
        if (method == "EnableDimmer") return {}; // not defined in TU3 either (options.apt frame 1 calls it): a no-op
    }
    if (auto handled = native(name, method, args)) return *handled;
    if (method == "GetPlatform") return AptValue::of(0); // Platform_XBOX360: the pages show its loading wheel
    if (name == "Game") { // image_renderer.apt 0x4cf: ImageRenderer_Load(assetName, ImageIndex), the FE image by name
        auto arg = [&](std::size_t i) { return i < args.size() ? args[i] : AptValue{}; };
        if (method == "ImageRenderer_ReserveNextFreeIndex" || method == "SwatchRenderer_ReserveIndex") return AptValue::of(next_image_index_++);
        if (method == "ImageRenderer_Load" || method == "ImageRenderer_LoadAssetByName") {
            const auto asset = arg(0).to_string();
            const auto index = AptScript::number_to_string(arg(1).to_number());
            if (const auto* texture = textures ? textures(asset) : nullptr) images_[index] = texture;
            else events.push_back("image not available: " + asset);
            return {};
        }
        if (method == "ImageRenderer_LoadAsset") { // (asset id, ImageIndex): a team logo by its id, or a picture of the host's ("portrait:1"); "0": there is none
            const auto asset = arg(0).to_string();
            if (asset.empty() || asset == "0") return {};
            return invoke(object, "ImageRenderer_Load", std::array{AptValue::of(asset.find(':') == std::string::npos ? "teamlogo:" + asset : asset), arg(1)});
        }
        if (method == "ImageRenderer_Unload" || method == "ImageRenderer_FreeImageIndex") { images_.erase(AptScript::number_to_string(arg(0).to_number())); return {}; }
        // swatch_renderer.apt -> Game.SwatchRenderer_SetColour(ImageIndex, red, green, blue), TU3 825A6038 (RECOVERED): the index is
        // toInteger(param 0); GetParamType(1) == 0 (an integer) -> each lane toInteger x 0.003921569 (1 / 255); == 1 (a float) ->
        // toFloat as it is; any other type -> 0. The park editor passes SkatePark.GetColour's 0..255 integers, Create-A-Skater
        // CAC_GetColours' 0..1 floats. Here: a one-colour texture bound to the index, drawn by AptRenderer's
        // SwatchRenderComponent; without the host's solid_texture nothing is bound (no swatch). INFERRED: a number the script
        // computed counts as a float (AptValue::integer is set only by natives' integer results and kept by copies).
        if (method == "SwatchRenderer_SetColour") {
            if (args.size() >= 4) {
                const bool number = args[1].kind == AptValue::Kind::number, integers = number && args[1].integer;
                const auto lane = [&](std::size_t i) {
                    if (!number) return 0.0;
                    return integers ? static_cast<double>(static_cast<float>(static_cast<int>(args[i].to_number())) * 0.003921569f) : args[i].to_number();
                };
                const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(std::clamp(lane(i), 0.0, 1.0) * 255.0 + .5); };
                const std::uint32_t rgba = byte(1) << 24 | byte(2) << 16 | byte(3) << 8 | 0xFFu;
                if (solid_texture)
                    if (const auto* t = solid_texture(rgba)) images_[AptScript::number_to_string(arg(0).to_number())] = t;
                if (trace_log)
                    events.push_back("swatch " + AptScript::number_to_string(arg(0).to_number()) + (integers ? " integers " : number ? " floats " : " (not numbers) ") +
                                     AptScript::number_to_string(arg(1).to_number()) + " " + AptScript::number_to_string(arg(2).to_number()) + " " +
                                     AptScript::number_to_string(arg(3).to_number()));
            }
            return {};
        }
        if (method == "SwatchRenderer_FreeIndex") { images_.erase(AptScript::number_to_string(arg(0).to_number())); return {}; }
        if (method == "ImageRenderer_LockAspectRatio") return {};
    }
    if (name == "Audio") { // Sk8::FE::AudioCmdTranslator::sMethod_PlaySound 825A2BC8 -> GlobalFEPlaySound: the host's dispatch
        if (method == "PlaySound" && !args.empty()) play_sound(args[0].to_string());
        if (method == "HasSubtitles") return AptValue::of(has_subtitles && has_subtitles());
        return {};
    }
    if (name == "LetterBox") return {}; // letterbox bars are not routed here
    if (name == "FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    if (name == "HUDComponents" && method == "PlayerStance_IsRegular") return AptValue::of(regular_stance);
    if (name == "FELanguage" && method == "GetLocalizedFormatString" && !args.empty()) { // 0x825AA8B8: (key, count, values...)
        std::vector<std::u16string> values;
        for (std::size_t i = 2; i < args.size(); ++i) { const auto v = AptScript::number_to_string(args[i].to_number()); values.emplace_back(v.begin(), v.end()); }
        const auto key = args[0].to_string();
        return text(u"#" + format_custom(localize ? localize(key) : std::u16string(key.begin(), key.end()), values));
    }
    if (method == "OnMenuGetItemEnabled") return AptValue::of(true); // menu_picker asks its owner per row
    if (name == "Game" && (method == "OnMenuHilight" || method == "OnMenuSelect")) return {};
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
