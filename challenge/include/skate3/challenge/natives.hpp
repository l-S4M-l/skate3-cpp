// SPDX-License-Identifier: GPL-3.0-only
// The natives of the challenge Lua (TU3 `Lua::Module<Name>`), bound onto a challenge::Runtime.
// Per-native evidence (addresses, argument reads, messages posted): the trace notes `tu3-natives-*.md` of the
// career-story session, summarised in research/CAREER_STORY.md.
#pragma once
#include "skate3/challenge/runtime.hpp"

namespace skate3::challenge {

// Natives that need nothing from the game: TU3's retail no-op stubs (Debug.*, the challenge-asset load-screen pair,
// GameMode debug flags, Telemetry), and what the online / simultaneous-play natives answer in an offline career
// (every one is gated by IsNetworkGame() in TU3).
void bind_offline_natives(Runtime& runtime);

} // namespace skate3::challenge
