// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/challenge_map.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {
// A front-end screen pushed over the pause crossbar (PauseFrontEnd::add_screen). `input` returns true when the
// screen asks to be popped (back out to the crossbar).
class FeScreen {
public:
    virtual ~FeScreen() = default;
    virtual void open() = 0;
    virtual void close() = 0;
    virtual bool input(FeInput) = 0;
    virtual void update(double seconds) = 0;
    virtual void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const = 0;
    virtual bool is_open() const = 0;
};

// The Apt key table codes the movies compare UpdateInput's key against (CrossbarTables::apt_keys; TU3 image:
// AptUp 0xE, AptDown 0xF, AptLeft 1, AptRight 2, AptSelect 0x12C, AptStart 0x12D, AptNext 0x12E, AptPrevious 0x12F,
// AptMisc 0x130, AptOption 0x131, AptLShift1 0x134, AptRShift1 0x135, AptLShift3 0x136, AptRShift3 0x137).
struct AptKeys {
    std::map<std::string, std::uint32_t, std::less<>> codes;
    std::uint32_t operator()(std::string_view name) const { const auto i = codes.find(name); return i == codes.end() ? 0u : i->second; }
};

// Runs one original screen movie the way the FE ScreenManager does (screenmanager.apt): `screen = new <class>(this)` in
// the root's first frame, RegisterScreen -> ScreenManager.OnLoaded(screen, root), the "intro" label, IntroComplete,
// SetState(n) from the native state, UpdateInput(key, controller), the "outro" label, OutroComplete. The movie's own
// ActionScript and the controls it imports run in AptPlayer; a subclass answers the native objects it calls (`native`).
class RetailScreen : public FeScreen, public AptHost {
public:
    RetailScreen(std::shared_ptr<const AptMovieContext>, std::string name, std::vector<std::string> native_objects);
    ~RetailScreen() override;
    void open() override;
    void close() override;
    bool input(FeInput) override;
    void update(double seconds) override;
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const override;
    bool is_open() const override { return open_; }
    bool ready() const { return open_ && !closing_ && (intro_complete_ || !waits_for_intro_); }
    bool closing() const { return open_ && closing_; }

    AptValue global(std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
    const AptTextureBinding* image_texture(std::string_view name) const override;
    void trace(std::string_view text) override { if (trace_log) events.push_back("trace " + std::string(text)); }

    AptPlayer* player() const { return player_.get(); }
    const std::set<std::string>& missing() const { return missing_; }
    const std::string& name() const { return name_; }
    std::vector<std::string> tree() const; // the live instance tree (name, depth, character, frame, visibility, position), for --menu-trace
    std::function<const AptTextureBinding*(std::string_view)> textures; // FE images and button glyphs (host lookup)
    // swatch_renderer.apt (SwatchRenderComponent): Game.SwatchRenderer_SetColour(ImageIndex, red, green, blue) asks the host for
    // a UI texture of that one colour (RGBA8, 0xRRGGBBAA; the host's pooled slots) and binds it to the index; AptRenderer draws
    // it in the component's bounds. Unset = no swatch is drawn. Used by Create-A-Skater's colour rows and the park editor's
    // Properties box (objectdropper.apt mAppearance.mSwatch).
    std::function<const AptTextureBinding*(std::uint32_t)> solid_texture;
    AptKeys keys;
    std::function<std::u16string(std::string_view)> localize; // ID_... -> text (the host's localization table)
    std::filesystem::path data_dir = "private/menu";          // tools/menus/export_menu_data.py output
    std::vector<std::string> events; // what the screen did, for diagnostics
    std::vector<std::string> audio_cues; // Audio.PlaySound names (FE_SOUND_*) the movie asked for, when no sound_sink is set
    std::function<void(const std::string&)> sound_sink; // the host's FE sound queue (set by PauseMenuHost::configure_screen)
    void play_sound(const std::string& cue) { if (sound_sink) sound_sink(cue); else audio_cues.push_back(cue); }
    std::function<bool()> has_subtitles; // Audio.HasSubtitles 825A2D78: the option is on, what stands at the bottom of the screen makes room
    bool trace_log = false;          // record the movie's trace() output in events (--menu-trace)
    // HUDComponents.PlayerStance_IsRegular (controller-profile byte +120). gesture_item mirrors the gesture art (_xscale -100)
    // when it is true; the kickflip art points to the goofy heelside, so a regular player needs true.
    bool regular_stance = true;

protected:
    // Each open, before the movie is built or OnLoaded runs: load the data the natives answer from.
    virtual void on_prepare() {}
    // After OnLoaded + intro: the SetState sequence the native FE state sends on enter.
    virtual void on_open() {}
    // A pad input while ready. Default: forward as UpdateInput(Apt key); back pops.
    virtual bool on_input(FeInput);
    // Answer `_global.<object>.<method>`; nullopt = not handled (recorded in missing()).
    virtual std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args);
    void start();                                     // build the movie (first open)
    void set_state(int state);                        // screen.SetState(state)
    // SetScreenState from inside a native call: run once the current ActionScript call has returned.
    void queue_state(int state) { pending_states_.push_back(state); }
    void flush_states();
    void update_input(std::uint32_t key);             // screen.UpdateInput(key, 0)
    AptValue call(std::string_view method, std::span<const AptValue> args = {});
    AptValue call_on(std::string_view path, std::string_view method, std::span<const AptValue> args = {}); // a child instance by dotted path
    std::uint32_t key_of(FeInput) const;
    static AptValue array(std::vector<AptValue>);
    static AptValue text(std::u16string_view);
    bool intro_complete() const { return intro_complete_; } // the movie has called ScreenManager.IntroComplete since it opened
    bool waits_for_intro_ = true; // movies that never call IntroComplete set this false
    // Load the movie afresh on every open (ScreenManager.OpenScreen loadClip / DestroyScreen unloadClip) instead of keeping
    // the first one: for movies whose constructor reads native state once (replay_help's mMode = GetHelpMode()).
    bool rebuild_each_open_ = false;
    std::map<std::string, const AptTextureBinding*, std::less<>> images_; // image_renderer slots (Game.ImageRenderer_*)
    int next_image_index_ = 0;
    AptValue screen_;

private:
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    std::string name_;
    std::vector<std::string> natives_;
    double clock_{};
    bool open_{}, closing_{}, intro_complete_{}, outro_done_{};
    int outro_frames_left_ = -1;
    std::set<std::string> missing_;
    std::vector<int> pending_states_;
};
}
