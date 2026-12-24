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
    return g_failures ? 1 : 0;
}
