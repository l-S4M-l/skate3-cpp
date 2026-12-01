// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/challenge/natives.hpp"

namespace skate3::challenge {

void bind_offline_natives(Runtime& runtime) {
    const auto nothing = [](Call&) { return 0; };
    const auto no = [](Call& call) { return call.push(false); };

    // Debug (RECOVERED): Print 0x8274CA90 is the shared consume-and-return stub; DebugTextTimed has no effect in retail;
    // IsDebugEnabled always false. DebugTextPermanent returns a shape handle the scripts only pass back to
    // RemoveTextPermanent: a null handle here (HOST: no debug text is drawn).
    runtime.bind("Debug", "Print", nothing);
    runtime.bind("Debug", "DebugTextTimed", nothing);
    runtime.bind("Debug", "IsDebugEnabled", no);
    runtime.bind("Debug", "DebugTextPermanent", [](Call& call) { return call.push(LightPointer{nullptr}); });
    runtime.bind("Debug", "RemoveTextPermanent", nothing);

    // ChallengeAsset load screen (RECOVERED): both are the same no-op stub as Debug.Print.
    runtime.bind("ChallengeAsset", "ActivateChallengeAssetLoadScreen", nothing);
    runtime.bind("ChallengeAsset", "DeactivateChallengeAssetLoadScreen", nothing);

    // GameMode (RECOVERED 0x82839358 / 0x82839388): debug flag stubs, always false; the ratio is always 1.0.
    for (const char* name : {"ContestSpeedRounds", "ContestLongRounds", "ContestPlayerScoreCheat", "ContestAISkaterScoreCheat",
                             "ContestDebugAIScoreAdjustmentEnabled", "OneUpSpeedRounds", "SkateSpeedRounds"})
        runtime.bind("GameMode", name, no);
    runtime.bind("GameMode", "ContestDebugAIScoreAdjustmentRatio", [](Call& call) { return call.push(1.0f); });

    // Telemetry (RECOVERED): counters sent to EA's telemetry; nothing in the game reads them back.
    for (const char* name : {"SendAttempt", "BeginNewRound", "RoundFinished"}) runtime.bind("Telemetry", name, nothing);

    // Online, offline career (RECOVERED: each tests IsNetworkGame()).
    runtime.bind("Online", "IsOnline", no);
    runtime.bind("Online", "IsConnectedReady", no);
    runtime.bind("Online", "IsTeamChallenge", no);
    runtime.bind("Online", "IsPlayerDisconnected", no);
    runtime.bind("Online", "OnlineChallengeComplete", nothing);
    runtime.bind("Online", "OnlineChallengeRoundSyncPoint", nothing);
    runtime.bind("Online", "GetGhostID", [](Call& call) { return call.push(6); });       // always slot 6
    runtime.bind("Online", "GetLocalPlayerID", [](Call& call) { return call.push(0); }); // SkaterManager local index: 0 in a career
    runtime.bind("Online", "GetTopFriendScore", [](Call& call) { return call.push(0); });
    runtime.bind("Online", "GetTopFriendName", [](Call& call) { return call.push(std::string_view{}); });

    // SimulPlay: true only in an online simultaneous-play match.
    runtime.bind("SimulPlay", "IsInSimulPlay", no);
}

} // namespace skate3::challenge
