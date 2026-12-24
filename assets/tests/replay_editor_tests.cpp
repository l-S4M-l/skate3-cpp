// SPDX-License-Identifier: GPL-3.0-only
// The Replay Editor's D-pad left / right (user 2026-12-24: "they meant to send you to the start and end of the clip"): TU3 jumps from the
// instant replay the editor opens on (0x82613988 cases 18 / 19) as from the edit timeline (0x82612C28 cases 34 / 35): to the next clip
// marker that way, else the clip's end. An empty movie, no game data.
#include "skate3/assets/replay_editor.hpp"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace skate3::assets;

namespace {
int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}
std::shared_ptr<const AptMovieContext> empty_movie() {
    auto asset = std::make_shared<AptAsset>();
    asset->width = 1280;
    asset->height = 720;
    asset->milliseconds_per_frame = 33;
    auto& root = asset->characters.emplace_back().emplace();
    root.kind = AptCharacter::Kind::sprite;
    root.frames.emplace_back();
    auto movie = std::make_shared<AptMovieContext>();
    movie->asset = asset;
    return movie;
}
// (user 2026-12-24: "Add them all") the sounds TU3's replay editor plays on its buttons (GlobalFEPlaySound in 0x826127B8, 0x82612C28,
// 0x82613988, 0x82613650, 0x82612038 / 0x82612328, 0x82613ED8, 0x82508930): what each press plays, with Skate.Create and without.
struct HelpStub final : RetailScreen {
    explicit HelpStub(std::shared_ptr<const AptMovieContext> m) : RetailScreen(std::move(m), "Help", {}) {}
};
void check_sounds(bool create) {
    const auto movie = empty_movie();
    ReplayModel model;
    model.seconds = 10.0;
    HelpStub help(movie);
    ReplayEditorScreen editor(movie, model, create); // (no popup movie: a question answers itself with Yes)
    editor.help_screen = &help;
    editor.open();
    using Cues = std::vector<std::string>;
    const std::string transport = "FE sound 0x966C1795", beginning = "FE sound 0x2278DF32", l3 = "FE sound 0xF61571A2", help_cue = "FE sound 0xD713694E";
    const std::string editor_a = "FE sound 0xDFFAA0FE", edit_clip = "FE sound 0xEA314C92", edit_commit = "FE sound 0x4D7CCC1F";
    const std::string down_marker = "FE sound 0x0CEBD1E8", up_marker = "FE sound 0xEF922B96", error = "FE sound 0x2F2CAED4";
    const std::string core_a = "FE sound 0xEA167A71", core_b = "FE sound 0x4CC8B818", core_x = "FE sound 0x55E36C95", core_y = "FE sound 0xC23E714F";
    const std::string nav_up = "FE sound 0xFE21DBE9", nav_down = "FE sound 0x64259AC2", nav_left = "FE sound 0xB4997B49", nav_right = "FE sound 0x1C45EA28";
    constexpr std::uint16_t up = 0x0001, down = 0x0002, left = 0x0004, right = 0x0008, start = 0x0010, l3_button = 0x0040, rb = 0x0200, a = 0x1000, b = 0x2000,
                            x = 0x4000, y = 0x8000;
    const auto heard = [&](std::string what, std::uint16_t button, const Cues& wanted) {
        editor.audio_cues.clear();
        editor.pad({.buttons = button}, 0.1);
        if (help.is_open()) { help.close(); help.update(1.0); }
        editor.pad({}, 0.1);
        if (editor.audio_cues != wanted) for (const auto& cue : editor.audio_cues) what += ", heard " + cue;
        check(editor.audio_cues == wanted, ((create ? "Skate.Create: " : "stock: ") + what).c_str());
    };
    for (int i = 0; i < 10; ++i) editor.pad({}, 0.1);
    heard("RB at the clip's end: play from the start", rb, {transport, beginning});
    heard("L3 while it plays: hide", l3_button, {l3});
    heard("L3 while it plays: show", l3_button, {l3});
    heard("RB: pause", rb, {transport});
    heard("L3 while nothing plays is silent, as in the game", l3_button, {});
    heard("L3 again", l3_button, {});
    heard("Start: the help", start, {help_cue});
    heard("A: the edit timeline", a, {editor_a});
    heard("D-pad up away from a marker", up, {error});
    heard("D-pad down: a marker", down, {down_marker});
    heard("D-pad up on the marker: delete it", up, {up_marker});
    heard("RB: play", rb, {transport});
    editor.audio_cues.clear();
    for (int i = 0; i < 120; ++i) editor.pad({}, 0.1);
    check(editor.audio_cues == Cues{transport}, "the clip's end stops the replay with its sound");
    for (int i = 0; i < 15; ++i) editor.pad({.left_trigger = 255}, 0.1);
    for (int i = 0; i < 5; ++i) editor.pad({}, 0.1);
    if (create) {
        heard("Y: the Speed tab", y, {core_y});
        heard("A: the Speed panel", a, {edit_clip});
        heard("D-pad left: slower", left, {nav_left});
        heard("D-pad right: faster", right, {nav_right});
        heard("D-pad down", down, {nav_down});
        heard("D-pad up", up, {nav_up});
        heard("X: Create Key", x, {core_x});
        for (int tab = 0; tab < 6; ++tab) heard("Y: on to the Camera tab", y, {core_y});
    } else heard("Y without Skate.Create does nothing", y, {});
    heard("A: the panel", a, {edit_clip});
    heard("B: back", b, {core_b});
    heard("A: the panel again", a, {edit_clip});
    heard("Start in the panel", start, {core_a, help_cue});
    if (create) heard("D-pad left on a camera row: nothing to change", left, {});
    else {
        for (int i = 0; i < 1; ++i) heard("D-pad up, round to Shake", up, {nav_up});
        heard("A on Shake does nothing", a, {});
        heard("D-pad left on Shake", left, {nav_left});
        heard("D-pad right on Shake", right, {nav_right});
        for (int i = 0; i < 1; ++i) heard("D-pad down, back to the camera", down, {nav_down});
    }
    heard("A: edit the camera", a, {core_a});
    heard("Start while a camera is edited", start, {core_a, help_cue});
    heard("A: keep the camera", a, {edit_commit});
}
} // namespace

int main() {
    ReplayModel model;
    model.seconds = 10.0;
    ReplayEditorScreen editor(empty_movie(), model, true);
    editor.open();
    constexpr std::uint16_t kLeft = 0x0004, kRight = 0x0008;
    const auto wait = [&](int frames) { for (int i = 0; i < frames; ++i) editor.pad({}, 0.1); };
    const auto press = [&](std::uint16_t button) { editor.pad({.buttons = button}, 0.1); wait(1); };
    const auto scrub_back = [&] { for (int i = 0; i < 15; ++i) editor.pad({.left_trigger = 255}, 0.1); wait(5); return editor.take().param; };
    wait(10);
    const double middle = scrub_back();
    check(middle > 0.4 && middle < 0.7, "the triggers left the end of the clip");
    editor.audio_cues.clear();
    press(kLeft);
    check(editor.take().param == 0.0, "instant replay: D-pad left goes to the start of the clip");
    press(kRight);
    check(editor.take().param == 1.0, "instant replay: D-pad right goes to the end of the clip");
    check(editor.audio_cues == std::vector<std::string>{"FE sound 0xD7C5D294", "FE sound 0x6845CADE"}, "each jump has the game's sound");
    check(editor.take().camera.count() == 1, "the jumps do not wake the instant replay's follow camera");

    editor.audio_cues.clear();
    press(0x1000); // A: the edit timeline
    check(editor.audio_cues == std::vector<std::string>{"FE sound 0xDFFAA0FE"}, "instant replay: A has the game's sound");
    const double marker = scrub_back();
    press(0x0002); // a clip marker there
    check(editor.take().camera.count() == 2 && editor.take().camera.start(1) > marker, "a clip marker was set, stored a little after the cursor (rounded)");
    for (const auto& [button, wanted] : {std::pair{kRight, 1.0}, {kLeft, marker}, {kLeft, 0.0}, {kRight, marker}, {kRight, 1.0}}) {
        press(button);
        check(std::abs(editor.take().param - wanted) < 1e-4, "edit timeline: D-pad left / right stops at the clip marker, then at the clip's ends");
    }
    check_sounds(true);
    check_sounds(false);
    return g_failures ? 1 : 0;
}
