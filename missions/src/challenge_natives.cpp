// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/challenge_natives.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace skate3::missions {
namespace {

using V = ChallengeValue;
using Args = std::span<const ChallengeValue>;
using Out = std::vector<ChallengeValue>;

// Lua::Binding::GetInt / GetFloat / GetBool / GetString with TU3's defaults.
int geti(Args a, std::size_t i, int def = 0) {
    if (i >= a.size()) return def;
    if (a[i].kind == V::Kind::Number) return static_cast<int>(a[i].n);
    if (a[i].kind == V::Kind::String) { try { return std::stoi(a[i].s); } catch (...) {} }
    return def;
}
double getf(Args a, std::size_t i, double def = 0) {
    if (i >= a.size() || a[i].kind != V::Kind::Number) return def;
    return a[i].n;
}
bool getb(Args a, std::size_t i, bool def = false) {
    if (i >= a.size() || a[i].kind == V::Kind::Nil) return def;
    return a[i].truthy();
}
std::string gets(Args a, std::size_t i, std::string def = {}) {
    if (i >= a.size()) return def;
    if (a[i].kind == V::Kind::String) return a[i].s;
    if (a[i].kind == V::Kind::Number) { std::ostringstream o; o << a[i].n; return o.str(); }
    return def;
}
bool is_string(Args a, std::size_t i) { return i < a.size() && (a[i].kind == V::Kind::String || a[i].kind == V::Kind::Number); }
V num(double v) { return V::number(v); }
V boolean(bool v) { return V::boolean(v); }
// A light handle (TU3 pushes a light userdata: highlight / presentation / objective groups); a table keeps it a Lua value.
// TU3 pushes manager objects as light userdata; the port's are small ids, tagged by kind in the high bits.
V handle(const char* type, int id) {
    const std::uint64_t tag = std::string_view(type) == "presentation" ? 1 : std::string_view(type) == "highlights" ? 2
                            : std::string_view(type) == "indicators"   ? 3 : 4;
    return V::handle((tag << 24) | static_cast<std::uint64_t>(id & 0xFFFFFF));
}
int handle_id(Args a, std::size_t i) { return i < a.size() && a[i].kind == V::Kind::Handle ? static_cast<int>(a[i].key & 0xFFFFFF) : -1; }
std::string locator_of(Args a, std::size_t i) {
    if (i >= a.size()) return {};
    if (const auto* l = a[i].get("Locator")) return l->s;
    if (a[i].kind == V::Kind::String) return a[i].s;
    return {};
}

} // namespace

std::uint32_t tu3_hash32(std::string_view text) {
    // GetHashValue32: ChangeState 0x82D05F10 hashes the same way (seed 0x84222325, h = (435 * h) ^ c). INFERRED that the HUD
    // group / location hashes use this routine; the port only compares names.
    std::uint32_t h = 0x84222325u;
    for (const unsigned char c : text) h = (435u * h) ^ c;
    return h;
}

void register_challenge_natives(ChallengeRuntime& rt, ChallengeGame& g, ChallengeContext& c) {
    // ---------------------------------------------------------------- enums (Lua::Binding::BindEnum<...>)
    {
        std::map<std::pair<std::string, std::string>, std::vector<std::pair<std::string, double>>> tables;
#define X(module, table, name, value) tables[{module, table}].emplace_back(name, value);
#include "challenge_enums.inc"
#undef X
        // Effects.eChallengeEffect 0x82D5B600 (registered with the Effects table at 0x823277AC)
        tables[{"Effects", "eChallengeEffect"}] = {{"OOB", 0}, {"FadeIn", 1}, {"FadeOut", 2}, {"FadeOutFadeIn", 3}};
        for (const auto& [k, v] : tables) rt.add_enum(k.first, k.second, v);
    }
    const auto add = [&](const char* m, const char* n, ChallengeNative f) { rt.add_native(m, n, std::move(f)); };
    const auto none = [](ChallengeRuntime&, Args) -> Out { return {}; };
    const auto ret_false = [](ChallengeRuntime&, Args) -> Out { return {boolean(false)}; };
    const auto trace = [&c](std::string s) { if (c.trace.size() < 4096) c.trace.push_back(std::move(s)); };

    // ---------------------------------------------------------------- Challenge (ModuleChallenge)
    add("Challenge", "GetGameMode", [&c](ChallengeRuntime&, Args) -> Out { return {num(c.game_mode)}; }); // 0x828401D0
    add("Challenge", "GetChallengeType", [&c](ChallengeRuntime&, Args) -> Out { return {num(c.challenge_type)}; }); // 0x8283FEF0
    add("Challenge", "GetPlayerName", [&g](ChallengeRuntime&, Args a) -> Out { return {V::string(g.player_name(geti(a, 0, 0)))}; });
    add("Challenge", "CompleteChallenge", [&c, trace](ChallengeRuntime&, Args a) -> Out { // 0x8283FD00
        c.challenge_completed = true;
        c.completion = geti(a, 1, 0);
        trace("Challenge.CompleteChallenge " + std::to_string(c.completion));
        return {};
    });
    add("Challenge", "NotifyChallengeRunning", none);              // 0x82840600: audio / ChallengeAudioManager state 11
    add("Challenge", "NotifyChallengeCompleteForObjectives", none); // 0x82840130: message 465417748 to objectives
    add("Challenge", "SendPlayerRoundResult", none);               // 0x8283FF98: online result message
    add("Challenge", "SendPlayerOverallResult", none);             // 0x82840070: online result message
    add("Challenge", "OpenLoadingScreen", [&g](ChallengeRuntime&, Args a) -> Out { g.loading_screen(true, getb(a, 0, false)); return {}; }); // 0x82840578
    add("Challenge", "CloseLoadingScreen", [&g](ChallengeRuntime&, Args) -> Out { g.loading_screen(false, false); return {}; });           // 0x82840460
    add("Challenge", "GetTeleportFadeInProgress", [&g](ChallengeRuntime&, Args) -> Out { return {V::boolean(g.teleport_fade_in_progress())}; }); // 0x828402D0 (+52 of the teleport manager)

    // ---------------------------------------------------------------- ChallengeManager
    add("ChallengeManager", "GetSkaterCount", [&g](ChallengeRuntime&, Args) -> Out { return {num(g.player_count())}; }); // 0x828446E0
    add("ChallengeManager", "GetNumHumanSkaters", [&g](ChallengeRuntime&, Args) -> Out { return {num(g.player_count())}; }); // 0x82844760
    add("ChallengeManager", "SetPlayer", [&g, trace](ChallengeRuntime&, Args a) -> Out { // 0x828448C8: message 1221864495
        trace("ChallengeManager.SetPlayer " + std::to_string(geti(a, 0)));
        g.set_active_player(geti(a, 0));
        return {};
    });
    add("ChallengeManager", "SwitchCamera", [&g](ChallengeRuntime&, Args a) -> Out { g.set_input_player(geti(a, 0)); return {}; }); // 0x82844960
    add("ChallengeManager", "SwitchChallengeCamera", none); // 0x828449A8: static camera at a locator (UseStaticCameras is false here)
    add("ChallengeManager", "SetManualsAreConnectors", [&g](ChallengeRuntime&, Args a) -> Out { // 0x828443F8: players[+116] (scoring connector rule)
        // RECOVERED (TU3 828443F8): the bool argument stored at the player's row byte +0x74 (the career's street contests call
        // it with true when a round starts).
        g.manuals_are_connectors(geti(a, 1, 0), getb(a, 0, true));
        return {};
    });

    // ---------------------------------------------------------------- GameMode (debug tweakables, retail values)
    add("GameMode", "OneUpSpeedRounds", ret_false);    // 0x82839358
    add("GameMode", "SkateSpeedRounds", ret_false);    // 0x82839358
    add("GameMode", "SpotBattleHOMRoundOverride", ret_false); // 0x82839358
    add("GameMode", "SpotBattleHOMNumRounds", [](ChallengeRuntime&, Args) -> Out { return {num(2)}; }); // 0x828393B8
    add("GameMode", "GetMinPlayersForVoting", [](ChallengeRuntime&, Args) -> Out { return {num(3)}; }); // 0x828393E8

    // ---------------------------------------------------------------- Online (offline answers: IsNetworkGame() == 0)
    add("Online", "IsOnline", ret_false);                 // 0x82846248
    add("Online", "IsTeamChallenge", ret_false);          // 0x82846340
    add("Online", "IsPlayerDisconnected", ret_false);     // 0x82847208
    add("Online", "GetLocalPlayerID", [&g](ChallengeRuntime&, Args) -> Out { return {num(g.input_player())}; }); // 0x828466C8
    add("Online", "GetNumOnlineSkaters", [&g](ChallengeRuntime&, Args) -> Out { return {num(g.player_count())}; }); // 0x82846778
    add("Online", "GetSkaterName", [&g](ChallengeRuntime&, Args a) -> Out { return {V::string(g.player_name(geti(a, 0)))}; }); // 0x828464C8
    add("Online", "GetTeam", [](ChallengeRuntime&, Args) -> Out { return {num(1)}; }); // 0x828463D8: players[+112] + 1 (team 0)
    add("Online", "GetGhostID", [](ChallengeRuntime&, Args) -> Out { return {num(6)}; }); // 0x82847998
    add("Online", "SwitchCamera", [&g](ChallengeRuntime&, Args a) -> Out { g.set_input_player(geti(a, 0)); return {}; }); // 0x82844960
    add("Online", "OnlineChallengeRoundSyncPoint", none); // 0x82846E58: network game only
    add("Online", "OnlineChallengeComplete", none);       // 0x82846878: network game only
    add("Online", "UnpauseSim", none);                    // 0x828471B8: pulls the online sign-in pause
    add("Online", "LeaveGame", [&c, trace](ChallengeRuntime&, Args) -> Out { // 0x828465E0: Flow message 15 (back to the FE)
        c.challenge_completed = true;
        trace("Online.LeaveGame");
        return {};
    });
    // Voting (ChallengeVotingManager): InitVoting creates the "voting" HUD group, StartVoting opens it; offline nobody else votes.
    add("Online", "InitVoting", none);
    add("Online", "DeInitVoting", none);
    add("Online", "StartVoting", none);
    add("Online", "StopVoting", none);
    add("Online", "SetPlayersChoice", none);

    // ---------------------------------------------------------------- AI (Party Play competitors are all players)
    add("AI", "SelectCharacters", none);                 // 0x8284B338: ChallengeAIManager picks pros (none in Party Play)
    add("AI", "LoadPaths", [](ChallengeRuntime&, Args) -> Out { return {num(0)}; }); // 0x8284A440 returns 0
    add("AI", "UnloadPaths", none);
    add("AI", "FilterPaths", none);
    add("AI", "FilterReset", none);
    add("AI", "GetNumCompetitors", [](ChallengeRuntime&, Args) -> Out { return {num(0)}; });
    // 0x8284ADC8 / 0x8284AF20: a human player's skater -> message 2034883265 (pin 1 / 0); HOST: inactive players are not drawn
    add("AI", "PinAI", [&g](ChallengeRuntime&, Args a) -> Out { g.pin_player(geti(a, 0), true); return {}; });
    add("AI", "UnpinAI", [&g](ChallengeRuntime&, Args a) -> Out { g.pin_player(geti(a, 0), false); return {}; });
    add("AI", "ClearBehavior", none);
    add("AI", "SetPreferredAIPathSkillLevel", none);
    add("AI", "SetScoreBiasMultiplier", none);
    add("AI", "StartPath", none);
    add("AI", "UnspawnAI", none);
    add("AI", "FollowTrickPattern", ret_false);
    add("AI", "GetCharacterPercentageWillDoABDTrick", [](ChallengeRuntime&, Args) -> Out { return {num(0)}; });
    add("AI", "SpawnAIAtLocation", [&g](ChallengeRuntime& r, Args a) -> Out { // 0x8284A248: a player's skater at a location
        g.teleport_player(r, geti(a, 0), locator_of(a, 1), geti(a, 0), true, 0, false);
        return {};
    });
    add("AI", "RepositionAI", [&g, trace](ChallengeRuntime& r, Args a) -> Out { // 0x8284A950 -> TeleportPlayer 0x82D54C90
        const int id = geti(a, 0);
        trace("AI.RepositionAI " + std::to_string(id) + " " + locator_of(a, 1));
        g.teleport_player(r, id, locator_of(a, 1), geti(a, 2, id), getb(a, 3, false), getf(a, 4, 0), getb(a, 5, false));
        return {};
    });

    // ---------------------------------------------------------------- ChallengeTimer (cChallengeTimerManager)
    add("ChallengeTimer", "AddCountdownTimer", [](ChallengeRuntime& r, Args a) -> Out { return {num(r.add_timer(getf(a, 0)))}; }); // 0x82D5C230
    add("ChallengeTimer", "AddHUDCountdownTimer", [](ChallengeRuntime& r, Args a) -> Out { return {num(r.add_timer(getf(a, 0), true))}; }); // 0x82D5C378
    add("ChallengeTimer", "RemoveCountdownTimer", [](ChallengeRuntime& r, Args a) -> Out { r.remove_timer(geti(a, 0)); return {}; }); // 0x82D5C4E0
    add("ChallengeTimer", "RemoveHUDCountdownTimer", [](ChallengeRuntime& r, Args a) -> Out { r.remove_timer(geti(a, 0)); return {}; });
    add("ChallengeTimer", "ResetCountdownTimer", [](ChallengeRuntime& r, Args a) -> Out { r.reset_timer(geti(a, 0), getf(a, 1)); return {}; }); // 0x82D5C5C0

    // ---------------------------------------------------------------- HUD2 (HUDManager2 state)
    const auto hud_changed = [&g]() { g.hud_changed(); };
    add("HUD2", "GetGroupHash", [](ChallengeRuntime&, Args a) -> Out { return {num(tu3_hash32(gets(a, 0)))}; }); // 0x8284FCC8
    add("HUD2", "CreateGroup", [&c, &g](ChallengeRuntime& r, Args a) -> Out { // 0x8284FD78
        auto& grp = c.hud.groups[gets(a, 0)];
        grp.components.clear();
        if (a.size() > 2)
            for (const auto& item : a[2].items) if (item.kind == V::Kind::Number) grp.components.push_back(static_cast<int>(item.n));
        // HUDManager2 loads the group's movies, then sends hudloaded { GroupHash } (the port's HUD is drawn by the host: at once)
        V m = V::table();
        m.set("GroupHash", num(tu3_hash32(gets(a, 0))));
        r.post("hudloaded", m);
        grp.loaded = true;
        g.hud_changed();
        return {handle("hudgroup", static_cast<int>(tu3_hash32(gets(a, 0)) & 0x7FFFFFFF))};
    });
    add("HUD2", "DeleteGroup", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x8284FFD8
        c.hud.groups.erase(gets(a, 0));
        std::erase(c.hud.active, gets(a, 0));
        hud_changed();
        return {};
    });
    add("HUD2", "SetActiveGroup", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82850080 AddGroupToActive
        const auto n = gets(a, 0);
        if (std::find(c.hud.active.begin(), c.hud.active.end(), n) == c.hud.active.end()) c.hud.active.push_back(n);
        hud_changed();
        return {};
    });
    add("HUD2", "RemoveGroupFromActive", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { std::erase(c.hud.active, gets(a, 0)); hud_changed(); return {}; });
    add("HUD2", "Show", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82850138: component visible flag
        if (auto it = c.hud.groups.find(gets(a, 0)); it != c.hud.groups.end()) it->second.shown[geti(a, 1)] = getb(a, 2, false);
        // the in-game HUD group "main" (always there in TU3, not a challenge group): its TrickDisplayHUD (gHUDComponentNames[8]) is
        // the trick text / score / multiplier movie; HUDManager2::Update sends it OnHide (SetScreenState 19) and its update stops
        if (gets(a, 0) == "main" && geti(a, 1) == 8) c.hud.trick_display = getb(a, 2, false);
        hud_changed();
        return {};
    });
    const auto central = [&c, hud_changed](ChallengeHud::Central::Kind kind, Args a) {
        auto& m = c.hud.central;
        m.kind = kind;
        m.id = gets(a, 0);
        m.type = geti(a, 1, 0);
        m.args = {};
        if (kind == ChallengeHud::Central::Kind::Custom) {
            // 0x82850968 -> 0x82664038: the third argument is one parameter string, handed to the localizer's formatter
            // (0x8290C9A0) with the message id; INFERRED: a comma-separated list (the graphs build it with '%s,%d').
            const std::string list = is_string(a, 2) ? gets(a, 2) : std::string();
            std::size_t from = 0;
            for (std::size_t i = 0; i < m.args.size(); ++i) {
                const auto comma = i + 1 < m.args.size() ? list.find(',', from) : std::string::npos;
                m.args[i] = from <= list.size() ? list.substr(from, comma == std::string::npos ? std::string::npos : comma - from) : std::string();
                if (comma == std::string::npos) break;
                from = comma + 1;
            }
            m.audio = geti(a, 3, 0);
        } else {
            for (std::size_t i = 0; i < 4; ++i) m.args[i] = is_string(a, 2 + i) ? gets(a, 2 + i) : std::string();
            m.audio = kind == ChallengeHud::Central::Kind::Modified ? (getb(a, 6, false) ? 1 : 0) : geti(a, 6, 0);
        }
        ++m.serial;
        if (kind == ChallengeHud::Central::Kind::Modified) c.hud.modified_visible = true;
        hud_changed();
    };
    add("HUD2", "ShowCentralMessage", [central](ChallengeRuntime&, Args a) -> Out { central(ChallengeHud::Central::Kind::Plain, a); return {}; }); // 0x82850618
    add("HUD2", "ShowModifiedCentralMessage", [central](ChallengeRuntime&, Args a) -> Out { // 0x82850770 (nothing for a non-string id)
        if (is_string(a, 0)) central(ChallengeHud::Central::Kind::Modified, a);
        return {};
    });
    add("HUD2", "ShowCustomCentralMessage", [central](ChallengeRuntime&, Args a) -> Out { central(ChallengeHud::Central::Kind::Custom, a); return {}; }); // 0x82850968
    // Team messages: teams are online only (Online.IsTeamChallenge is false offline); shown like the plain message.
    add("HUD2", "ShowTeamCentralMessage", [central](ChallengeRuntime&, Args a) -> Out { central(ChallengeHud::Central::Kind::Plain, a); return {}; });
    add("HUD2", "ShowCustomTeamCentralMessage", [central](ChallengeRuntime&, Args a) -> Out { central(ChallengeHud::Central::Kind::Custom, a); return {}; });
    add("HUD2", "ClearModifiedCentralMessage", [&c, hud_changed](ChallengeRuntime&, Args) -> Out { c.hud.modified_visible = false; hud_changed(); return {}; }); // 0x828508E0
    add("HUD2", "StartCountdown", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82850468: "countdown" value, shown
        if (!c.hud.groups.contains(gets(a, 0))) return {};
        c.hud.countdown.value = geti(a, 1);
        c.hud.countdown.on = true;
        ++c.hud.countdown.serial;
        hud_changed();
        return {};
    });
    add("HUD2", "StartTimer", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82850540: "timer" follows a timer id
        const auto group = c.hud.groups.find(gets(a, 0));
        if (group == c.hud.groups.end()) return {};
        c.hud.timer.timer_id = geti(a, 1);
        c.hud.timer.on = true;
        c.hud.timer.group = group->first;
        group->second.shown[0] = true; // the timer instance's visible byte (+8 = 1)
        hud_changed();
        return {};
    });
    add("HUD2", "ShowSkateMessage", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82850F18 "throwdownmessage": letters
        if (!c.hud.groups.contains(gets(a, 0))) return {};
        c.hud.skate.letters = geti(a, 1);
        c.hud.skate.on = getb(a, 2, true);
        c.hud.skate.flag = getb(a, 3, false);
        ++c.hud.skate.serial;
        hud_changed();
        return {};
    });
    // Leaderboard (LeaderboardHUDData, challenge_natives.hpp): rows are player ids. RECOVERED writes: SetRank 0x82851598 row+0,
    // SetInt 0x82851680 row+4, SetFloat 0x828517D0 row+16, SetIgnoreStatus 0x82851708 row+57, SetPlayerHighlight 0x82851B20 row+56,
    // LeaderboardSetTurn 0x828513C8 row+58 (only: that row on, the others off), each marking the data dirty (+560).
    const auto row = [&c](int id) -> ChallengeHud::Row* {
        auto& lb = c.hud.leaderboard;
        if (lb.rows.empty()) lb.reset();
        if (id < 0 || id >= static_cast<int>(lb.rows.size())) return nullptr;
        return &lb.rows[static_cast<std::size_t>(id)];
    };
    const auto dirty = [&c, hud_changed]() { ++c.hud.leaderboard.serial; hud_changed(); };
    add("HUD2", "LeaderboardHUDInit", [&c, &g, dirty](ChallengeRuntime&, Args a) -> Out { // 0x82851018
        auto& lb = c.hud.leaderboard;
        if (lb.rows.empty()) lb.reset();
        lb.menu_type = geti(a, 1); // +556
        lb.count = std::clamp(geti(a, 2), 0, static_cast<int>(lb.rows.size())); // +412
        lb.teams = getb(a, 3, false); // +562
        const int local = g.input_player(); // Simulation::GetLocalPlayerID
        for (int i = 0; i < lb.count; ++i) {
            auto& r = lb.rows[static_cast<std::size_t>(i)];
            r.name = "#" + g.player_name(i); // "#%s" of the PlayersBackEnd name
            r.highlight = i == local;        // row+56
            r.team = 0;                      // INFERRED: the players table's team (+0x70), 0 offline
        }
        dirty();
        return {};
    });
    add("HUD2", "LeaderboardHUDReset", [&c, dirty](ChallengeRuntime&, Args) -> Out { c.hud.leaderboard.reset(); dirty(); return {}; }); // 0x82851978 -> 0x8266A5D0
    add("HUD2", "LeaderboardHUDSetRank", [row, dirty](ChallengeRuntime&, Args a) -> Out { if (auto* r = row(geti(a, 1))) r->rank = geti(a, 2); dirty(); return {}; });
    add("HUD2", "LeaderboardHUDSetInt", [row, dirty](ChallengeRuntime&, Args a) -> Out { if (auto* r = row(geti(a, 1))) r->value = geti(a, 2); dirty(); return {}; });
    add("HUD2", "LeaderboardHUDSetFloat", [row, dirty](ChallengeRuntime&, Args a) -> Out { if (auto* r = row(geti(a, 1))) r->fvalue = getf(a, 2); dirty(); return {}; });
    add("HUD2", "LeaderboardHUDSetPlayerHighlight", [row, dirty](ChallengeRuntime&, Args a) -> Out { if (auto* r = row(geti(a, 1, 0))) r->highlight = getb(a, 2, true); dirty(); return {}; });
    add("HUD2", "LeaderboardHUDSetIgnoreStatus", [row, dirty](ChallengeRuntime&, Args a) -> Out { if (auto* r = row(geti(a, 1))) r->ignored = getb(a, 2, false); dirty(); return {}; });
    add("HUD2", "LeaderboardHUDSetVariantString", [&c, dirty](ChallengeRuntime&, Args a) -> Out { c.hud.leaderboard.variant = gets(a, 1); dirty(); return {}; }); // 0x82851AA0 -> +424
    add("HUD2", "LeaderboardHUDSetTeamRank", none);  // teams: online only
    add("HUD2", "LeaderboardHUDSetTeamScore", none);
    add("HUD2", "LeaderboardSetTurn", [&c, row, dirty](ChallengeRuntime&, Args a) -> Out { // 0x828513C8
        const int id = geti(a, 1);
        const bool on = getb(a, 2, true), only = getb(a, 3, on);
        if (!only) { if (auto* r = row(id)) r->turn = on; }
        else for (int i = 0; i < c.hud.leaderboard.count; ++i) c.hud.leaderboard.rows[static_cast<std::size_t>(i)].turn = (i == id) && on;
        dirty();
        return {};
    });
    // ABD (S.K.A.T.E.): the set trick, the copy attempt and the already-been-done list (cSkateChallengeManager +228 / +272 / list).
    // SetTrickRefresh / CopyTrickRefresh / SetListRefresh: an item's HAL name (TrickScoringSettings), the gesture of its first input
    // and 180 x |completed air 180s|; an empty item is "#", "none", 0.
    const auto abd_trick = [&g](const std::optional<SkateTrackers::Item>& item, bool gesture) {
        ChallengeHud::Abd::Trick t;
        if (!item || item->trick < 0) return t;
        t.hal = g.trick_hal(item->trick);
        if (gesture) t.gesture = g.trick_gesture(item->trick);
        t.spin = 180 * std::abs(item->spin);
        return t;
    };
    add("HUD2", "ABDHUDRefreshSetTrick", [&c, abd_trick, hud_changed](ChallengeRuntime&, Args) -> Out { // 0x82852858 (+272 mSetItem)
        c.hud.abd.set = abd_trick(c.skate.set, true);
        ++c.hud.abd.set_serial;
        hud_changed();
        return {};
    });
    add("HUD2", "ABDHUDRefreshCopyTrick", [&c, abd_trick, hud_changed](ChallengeRuntime&, Args) -> Out { // 0x828528D0 (+228 mAttemptItem)
        c.hud.abd.copy = abd_trick(c.skate.attempt, true);
        ++c.hud.abd.copy_serial;
        hud_changed();
        return {};
    });
    add("HUD2", "ABDHUDRefreshTrickList", [&c, abd_trick, hud_changed](ChallengeRuntime&, Args) -> Out { // 0x82852678
        // row i = ring slot i (storage order, not recency) for i < the item limit (at most 5); the count ends at the limit, "#" rows
        // included (SetHalName sets the count to index + 1)
        c.hud.abd.list.clear();
        const int limit = std::clamp(c.skate.list_limit, 0, 5);
        for (int i = 0; i < limit; ++i) {
            const auto slot = static_cast<std::size_t>(i);
            c.hud.abd.list.push_back(abd_trick(slot < c.skate.already_done.size() ? std::optional<SkateTrackers::Item>(c.skate.already_done[slot]) : std::nullopt, false));
        }
        ++c.hud.abd.list_serial;
        hud_changed();
        return {};
    });
    add("HUD2", "ABDHUDSetListVisible", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82852AF0 (+16, dirty +2355)
        c.hud.abd.list_visible = getb(a, 1, true);
        ++c.hud.abd.visible_serial;
        hud_changed();
        return {};
    });
    add("HUD2", "DPOSetTitle", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { c.hud.dpo.title = gets(a, 1); hud_changed(); return {}; });
    add("HUD2", "DPOSetFormatType", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { c.hud.dpo.format = geti(a, 1); hud_changed(); return {}; });
    add("HUD2", "DPOSetIcon", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { c.hud.dpo.icon = geti(a, 1); hud_changed(); return {}; });
    add("HUD2", "DPOSetParams", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { // 0x82852D20: a missing number is 0
        c.hud.dpo.a = getf(a, 1); c.hud.dpo.b = getf(a, 2); ++c.hud.dpo.params_serial; hud_changed(); return {}; });
    add("HUD2", "DPOSetTeamColour", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { const int t = geti(a, 1, -1); c.hud.dpo.colour = t == 0 ? 0 : t == 1 ? 1 : 2; hud_changed(); return {}; });

    // ---------------------------------------------------------------- FrontEnd (results screen, dialogs)
    add("FrontEnd", "Results_SetNumPlayers", [&c, hud_changed](ChallengeRuntime&, Args a) -> Out { c.results.players = geti(a, 0); c.results.rows.resize(static_cast<std::size_t>(std::max(0, c.results.players))); hud_changed(); return {}; });
    add("FrontEnd", "Results_SetMainTitle", [&c](ChallengeRuntime&, Args a) -> Out { c.results.title = gets(a, 0); return {}; });
    add("FrontEnd", "Results_SetColTitle", [&c](ChallengeRuntime&, Args a) -> Out {
        const int i = geti(a, 0);
        if (i >= 0 && i < 16) { if (static_cast<int>(c.results.columns.size()) <= i) c.results.columns.resize(static_cast<std::size_t>(i) + 1); c.results.columns[static_cast<std::size_t>(i)] = gets(a, 1); }
        return {};
    });
    add("FrontEnd", "Results_SetResultsMenuType", [&c](ChallengeRuntime&, Args a) -> Out { c.results.menu_type = geti(a, 0); return {}; });
    add("FrontEnd", "Results_SetActiveResultsMenu", [&c](ChallengeRuntime&, Args a) -> Out { c.results.active_menu = geti(a, 0, 0); return {}; });
    // Results_SetPlayerData 0x82854CD8 (index, ...): the row's values as passed (place, name / player id, ints, the float).
    add("FrontEnd", "Results_SetPlayerData", [&c, &g](ChallengeRuntime&, Args a) -> Out {
        const int i = geti(a, 0);
        if (i < 0 || i > 15) return {};
        if (static_cast<int>(c.results.rows.size()) <= i) c.results.rows.resize(static_cast<std::size_t>(i) + 1);
        auto& r = c.results.rows[static_cast<std::size_t>(i)];
        r.values.assign(a.begin() + 1, a.end());
        r.name = g.player_name(geti(a, 5, i)); // the 6th argument defaults to the row index: the player whose name shows
        return {};
    });
    add("FrontEnd", "Results_SetPlayerScoreIgnored", [&c](ChallengeRuntime&, Args a) -> Out {
        const int i = geti(a, 0);
        if (i >= 0 && i < static_cast<int>(c.results.rows.size())) c.results.rows[static_cast<std::size_t>(i)].ignored = getb(a, 1, false);
        return {};
    });
    add("FrontEnd", "Results_SetSecondLBPlayerScoreIgnored", none);
    add("FrontEnd", "SetEndChallengeOption", [&c](ChallengeRuntime&, Args a) -> Out { // 0x82855548: slot Int -> option
        const int slot = geti(a, 0);
        if (slot >= 0 && slot < 8) { if (static_cast<int>(c.results.end_options.size()) <= slot) c.results.end_options.resize(static_cast<std::size_t>(slot) + 1, -1); c.results.end_options[static_cast<std::size_t>(slot)] = geti(a, 1); }
        return {};
    });
    add("FrontEnd", "OpenContinueRetryDialog", [&c, &g, trace](ChallengeRuntime&, Args a) -> Out { // 0x82854360: FE state 4 (end challenge)
        c.results.open = true;
        c.results.dialog = "continue_retry";
        c.results.retry_allowed = getb(a, 0, false);
        c.results.continue_allowed = getb(a, 1, c.results.retry_allowed);
        trace("FrontEnd.OpenContinueRetryDialog");
        g.hud_changed();
        return {};
    });
    add("FrontEnd", "OpenPressADialog", [&c, &g, trace](ChallengeRuntime&, Args a) -> Out { // 0x828545D0: FE state 32 (partyplay_start)
        c.results.dialog = "press_a";
        c.results.press_a_player = geti(a, 0, 1);
        c.results.press_a_round = geti(a, 1, 1);
        trace("FrontEnd.OpenPressADialog player " + std::to_string(c.results.press_a_player) + " round " + std::to_string(c.results.press_a_round));
        g.hud_changed();
        return {};
    });

    // ---------------------------------------------------------------- Skate (cSkateChallengeManager)
    add("Skate", "ResetSkateTrackers", [&c](ChallengeRuntime&, Args) -> Out { // 0x82847BB0
        c.skate.current = -1;
        for (auto& i : c.skate.already_done) i = {};
        c.skate.already_done.clear();
        c.skate.attempt.reset();
        c.skate.set.reset();
        return {};
    });
    add("Skate", "ResetAttemptItem", [&c](ChallengeRuntime&, Args) -> Out { c.skate.attempt.reset(); return {}; }); // 0x82848340 (+228 = 0)
    add("Skate", "ResetSetItem", [&c](ChallengeRuntime&, Args) -> Out { c.skate.set.reset(); return {}; });         // 0x82848360 (+272 = 0)
    add("Skate", "SetAlreadyBeenDoneListItemLimit", [&c](ChallengeRuntime&, Args a) -> Out { c.skate.list_limit = std::min(geti(a, 0, 5), 5); return {}; }); // 0x82848218: min(n, 5)
    add("Skate", "AddTrickToAlreadyBeenDoneList", [&c, &g](ChallengeRuntime&, Args a) -> Out { // 0x82848188 -> 0x8256CE20
        const int trick = geti(a, 0), player = geti(a, 1);
        SkateTrackers::Item item{trick, player, std::abs(g.completed_air_180s(player)), false};
        // RECOVERED (0x8256CE20): refused when the trick with the same spin count is in the first `limit` slots; else the ring of
        // `limit` 44-byte slots advances (index = (index + 1) mod limit, -1 at first) and the slot is written
        const int limit = std::clamp(c.skate.list_limit, 1, 5);
        for (int i = 0; i < limit && i < static_cast<int>(c.skate.already_done.size()); ++i) {
            const auto& d = c.skate.already_done[static_cast<std::size_t>(i)];
            if (d.trick == trick && d.spin == item.spin) return {boolean(false)}; // already been done
        }
        item.switched = g.completed_air_switched(player);
        c.skate.current = (c.skate.current + 1) % limit;
        if (static_cast<int>(c.skate.already_done.size()) <= c.skate.current) c.skate.already_done.resize(static_cast<std::size_t>(c.skate.current) + 1);
        c.skate.already_done[static_cast<std::size_t>(c.skate.current)] = item;
        c.skate.set = item; // the set trick the followers copy (+272)
        return {boolean(true)};
    });
    add("Skate", "UpdateAttemptItem", [&c, &g](ChallengeRuntime&, Args a) -> Out { // 0x82848278: the attempt (+228..+268)
        SkateTrackers::Item item{geti(a, 0), geti(a, 1), std::abs(g.completed_air_180s(geti(a, 1))), false}; // the attempt's spin count, as the list's
        item.switched = g.completed_air_switched(geti(a, 1));
        c.skate.attempt = item;
        return {};
    });
    add("Skate", "MatchedPattern", [&c, &g](ChallengeRuntime&, Args a) -> Out { // 0x82847C08
        // RECOVERED: a copy is the set trick's exact scorable anywhere in the player's sequence AND the same number of half turns:
        // |output +9840| (AirPeriodData's 180 count) == the set item's +36. The stance (+40) and the difficulty are not looked at.
        const int player = geti(a, 0);
        return {boolean(c.skate.set && g.sequence_has_trick(player, c.skate.set->trick) &&
                        std::abs(g.completed_air_180s(player)) == c.skate.set->spin)};
    });
    add("Skate", "ChallengeCompleted", none); // 0x8283D650 (a debug flag)
    add("Skate", "StartSkatePath", none);     // 0x82847FB8: AI pros only
    add("Skate", "SetPlayerRank", none);
    add("Skate", "SetPlayerOrder", none);

    // ---------------------------------------------------------------- Trick
    add("Trick", "GetTrickTypeFromScorableID", [&g](ChallengeRuntime&, Args a) -> Out { return {num(g.trick_type(geti(a, 0)))}; }); // 0x8283D850
    add("Trick", "GetTrickIndexFromScorableID", [&g](ChallengeRuntime&, Args a) -> Out { return {num(g.trick_index(geti(a, 0)))}; }); // 0x8283D8F8
    add("Trick", "GetTrickName", [&g](ChallengeRuntime&, Args a) -> Out { return {V::string(g.trick_name(geti(a, 0)))}; }); // 0x8283DAB8
    add("Trick", "GetHOMScore", [&g](ChallengeRuntime&, Args a) -> Out { return {num(g.hom_score(geti(a, 0)))}; }); // 0x8283DDE0
    add("Trick", "GetCompletedAir180Count", [&g](ChallengeRuntime&, Args a) -> Out { return {num(g.completed_air_180s(geti(a, 0)))}; }); // 0x8283DA20
    add("Trick", "GetCompletedSequenceScore", [&g](ChallengeRuntime&, Args a) -> Out { return {num(g.completed_sequence_score(geti(a, 0)))}; }); // 0x8283DC98
    add("Trick", "IsInAirWithValidLaunchTrick", [&g](ChallengeRuntime&, Args a) -> Out { return {boolean(g.in_air_with_valid_launch(geti(a, 0)))}; }); // 0x8283CC30

    // ---------------------------------------------------------------- Results / Random / Teams / Pause / misc
    add("Results", "SetWinner", [&c](ChallengeRuntime&, Args a) -> Out { c.winner = geti(a, 0, -1); return {}; }); // 0x82857260
    add("Results", "SetWinningTeam", [&c](ChallengeRuntime&, Args a) -> Out { c.winning_team = geti(a, 0) - 1; return {}; }); // 0x828572B0
    add("Random", "GetRandomNumber", [&g](ChallengeRuntime&, Args a) -> Out { // 0x828479F0: (int)GetRandom(1, n + 1)
        return {num(static_cast<int>(g.random(1.0, static_cast<double>(geti(a, 0) + 1))))};
    });
    add("Random", "GetRandomNumberRange", [&g](ChallengeRuntime&, Args a) -> Out { // 0x82847AB8: (int)GetRandom(lo, hi + 1)
        return {num(static_cast<int>(g.random(geti(a, 0), static_cast<double>(geti(a, 1) + 1))))};
    });
    add("Teams", "GetName", [](ChallengeRuntime&, Args a) -> Out { return {V::string("Team " + std::to_string(geti(a, 0)))}; }); // 0x828383B8 (online teams)
    add("Pause", "DisablePauseMenuAndBackpack", [&c](ChallengeRuntime&, Args) -> Out { c.pause_disabled = true; return {}; });  // 0x82840A28
    add("Pause", "EnablePauseMenuAndBackpack", [&c](ChallengeRuntime&, Args) -> Out { c.pause_disabled = false; return {}; }); // 0x82840A58
    add("Progression", "LockForPresentation", none);
    add("Progression", "UnlockFromPresentation", none);
    add("Debug", "IsDebugEnabled", ret_false);                 // 0x82839358
    add("Debug", "DebugTextTimed", none);
    add("Debug", "DebugTextPermanent", [](ChallengeRuntime&, Args) -> Out { return {num(0)}; });
    add("Debug", "RemoveTextPermanent", none);
    add("Entity", "DoesSkaterExist", [&g](ChallengeRuntime&, Args a) -> Out { const int id = geti(a, 0); return {boolean(id >= 0 && id < g.player_count())}; }); // 0x8283C1B8
    add("Telemetry", "BeginNewRound", none);
    add("Telemetry", "RoundFinished", none);
    add("Telemetry", "SendAttempt", none);
    add("Transition", "EndTransition", none);
    add("Trigger", "ResetTriggerVolumeState", none);
    add("HOM", "EnableHOMVisuals", [&c](ChallengeRuntime&, Args a) -> Out { c.hom_visuals = getb(a, 0, false); return {}; }); // 0x82856BE8 -> +0x2C
    add("ChallengeReplay", "GetLastFrameNumberWritten", [](ChallengeRuntime&, Args) -> Out { return {num(0)}; });
    add("SessionMarker", "SetSessionMarker", [&g](ChallengeRuntime&, Args) -> Out { g.session_marker(true); return {}; });
    add("SessionMarker", "ClearSessionMarker", [&g](ChallengeRuntime&, Args) -> Out { g.session_marker(false); return {}; });
    add("DMO", "ResetChallengeDMOs", [&g](ChallengeRuntime&, Args) -> Out { g.reset_dmos(); return {}; });
    add("DMO", "RequestOwnershipOfAllDMOs", none);
    add("DMO", "ReleaseOwnershipOfAllDMOs", none);
    add("DMO", "SetDMOOwnershipByGrabbing", none);
    // ChallengeSpeech: the speech audio is not ported (no-op).
    for (const char* n : {"PlayNPCSpeechUsingAttribute", "PlayNPCSpeechUsingOverrideAttribute", "PlaySkaterSpeech", "StartThrowdownChallenge",
                          "StartTurnNotification", "OneUpSuccessNotification", "OneUpFailureNotification", "PlayNPCSpeech"})
        add("ChallengeSpeech", n, none);

    // ---------------------------------------------------------------- asset load / presentation / NIS / highlights / effects
    add("ChallengeAsset", "IsChallengeAssetLoadComplete", [](ChallengeRuntime&, Args) -> Out { return {boolean(true)}; }); // assets are resident
    add("ChallengeAsset", "ActivateChallengeAssetLoadScreen", none);   // 0x8274CA90 (an empty stub)
    add("ChallengeAsset", "DeactivateChallengeAssetLoadScreen", none); // 0x8274CA90
    add("ChallengePresentation", "AddPresentationGroup", [&c](ChallengeRuntime&, Args) -> Out { return {handle("presentation", c.next_handle++)}; });
    add("ChallengePresentation", "AddPresentationEvent", [&g](ChallengeRuntime&, Args a) -> Out { // 0x82856EE0
        if (a.size() > 1) g.presentation_add_event(handle_id(a, 0), a[1]);
        return {};
    });
    add("ChallengePresentation", "StartPresentation", [&g](ChallengeRuntime& r, Args a) -> Out { g.play_presentation(r, handle_id(a, 0)); return {}; });
    add("NIS", "EnterNISUsingDefinition", [&g](ChallengeRuntime& r, Args a) -> Out { g.enter_nis(r, a.empty() ? V{} : a[0]); return {}; }); // 0x828490C8
    add("NIS", "ResetNISPlayerIndexes", none);
    add("NIS", "SubmitNISPlayerIndex", none);
    add("HighlightReel", "CreateHighlightGroup", [&c](ChallengeRuntime&, Args) -> Out { return {handle("highlights", c.next_handle++)}; });
    add("HighlightReel", "DestroyHighlightGroup", none);
    add("HighlightReel", "AddHighlightUsingDefinition", [&c](ChallengeRuntime&, Args) -> Out { return {num(c.next_handle++)}; });
    add("HighlightReel", "RemoveHighlight", none);
    add("HighlightReel", "RemoveAllHighlights", none);
    add("HighlightReel", "GetNumberOfHighlights", [](ChallengeRuntime&, Args) -> Out { return {num(0)}; });
    add("HighlightReel", "PlayHighlightReel", [&g](ChallengeRuntime& r, Args a) -> Out { g.play_highlights(r, handle_id(a, 0)); return {}; });
    add("HighlightReel", "PlayHighlightReelWithSpecifiedOrder", [&g](ChallengeRuntime& r, Args a) -> Out { g.play_highlights(r, handle_id(a, 0)); return {}; });
    add("Effects", "StartEffect", [&g](ChallengeRuntime& r, Args a) -> Out { g.start_effect(r, geti(a, 0), getf(a, 1)); return {}; }); // 0x82D5B7B8
    add("Effects", "ResetEffect", [&g](ChallengeRuntime& r, Args a) -> Out { g.reset_effect(r, geti(a, 0)); return {}; }); // 0x82D5B860
    add("VisualIndicators", "CreateGroup", [&c](ChallengeRuntime&, Args) -> Out { return {handle("indicators", c.next_handle++)}; }); // 0x82D50598
    add("VisualIndicators", "DeleteGroup", [&g](ChallengeRuntime&, Args a) -> Out { g.indicator_group_delete(handle_id(a, 0)); return {}; }); // 0x82D50628
    add("VisualIndicators", "AddIndicator", [&g](ChallengeRuntime&, Args a) -> Out { // 0x82D500A8
        if (a.size() > 1) g.indicator_add(handle_id(a, 0), a[1]);
        return {};
    });
    add("VisualIndicators", "RemoveIndicator", [&g](ChallengeRuntime&, Args a) -> Out { // 0x82D500F8
        if (a.size() > 1) g.indicator_remove(handle_id(a, 0), a[1]);
        return {};
    });
    add("VisualIndicators", "SetObjectiveVisualIndicator", none);
    // Objectives: 1-Up's score objective (MakeObjectives 0x82C609B8). INFERRED for now: an objective group handle per call.
    add("Objectives", "MakeObjectives", [&c](ChallengeRuntime&, Args a) -> Out { // 0x82C609B8: the challenge's objectives for a player
        const int id = c.next_handle++;
        c.objective_groups[id] = {geti(a, 0, -1), true};
        return {num(id)};
    });
    add("Objectives", "MakeOnlineBonusObjective", [&c](ChallengeRuntime&, Args) -> Out { return {num(c.next_handle++)}; });
    add("Objectives", "DeleteObjectiveGroup", [&c](ChallengeRuntime&, Args a) -> Out { c.objective_groups.erase(geti(a, 0, -1)); return {}; });
    add("Objectives", "ResetObjectives", none);
    add("Objectives", "ResetObjective", none);
    add("Objectives", "SetEvaluationStatus", [&c](ChallengeRuntime&, Args a) -> Out { // 0x82C61500
        if (auto it = c.objective_groups.find(geti(a, 0, -1)); it != c.objective_groups.end()) it->second.enabled = getb(a, 1, false);
        return {};
    });
    add("Objectives", "GetObjectiveHALText", [](ChallengeRuntime&, Args) -> Out { return {V::string("")}; });
}

void challenge_sequence_complete(ChallengeRuntime& rt, ChallengeContext& c, int player, double score, bool wipedout) {
    V m = V::table();
    m.set("PlayerID", num(player));
    m.set("SequenceScore", num(score));
    m.set("Wipedout", boolean(wipedout));
    rt.post("sequencecomplete", m);
    if (wipedout) return;
    for (const auto& [id, grp] : c.objective_groups) {
        if (grp.player != player || !grp.enabled) continue;
        V o = V::table();
        o.set("ObjectiveGroup", num(id));
        o.set("ObjectiveIndex", num(0));
        o.set("PlayerID", num(player));
        rt.post("objectivecomplete", o);
    }
}

// ==================================================================== ChallengeFades
void ChallengeFades::start_effect(int effect, double seconds, const Post& post) { // StartEffect 0x82D5BEB0
    if (effect < 0 || effect > 3) return;
    // (effect != OOB also sets two game flags, +104 byte 130 and +108 bit 8; 0x82D5BFB0 clears them. Not ported.)
    if (slots_[2].persistent) {
        if (effect == 2) finished(2, post); // already out: the FadeOut's effectfinished again
        else if (effect != 0) slots_[2] = {};
    }
    auto& s = slots_[static_cast<std::size_t>(effect)];
    s.time = s.total = static_cast<float>(seconds);
    s.active = true;
}
void ChallengeFades::reset_effect(int effect) { // ResetEffect 0x82D5B860 -> 0x82D5BFB0
    if (effect < 0 || effect > 3) return;
    auto& s = slots_[static_cast<std::size_t>(effect)];
    if (s.active) s.finishing = true;
}
bool ChallengeFades::teleport(double seconds, Move move, const Post& post) { // TeleportPlayer 0x82D54C90
    if (seconds > 0.001 || in_transition_) {
        queue_.push_back(std::move(move));
        if (!in_transition_) {
            in_transition_ = true;
            fade_in_seconds_ = static_cast<float>(seconds) * 0.5f;
            // TU3 asks its ITeleportManager (vt+20, with the location's hash) first and, when that answers true, teleports at
            // once and only waits the 30 updates. What that test is was not found; the port always fades out (INFERRED).
            start_effect(2, seconds * 0.5, post);
        }
        return true;
    }
    move();
    return false;
}
void ChallengeFades::finished(int effect, const Post& post) {
    V m = V::table();
    m.set("Effect", num(effect));
    post("effectfinished", m);
    if (!in_transition_) return; // the teleport manager's listener 0x82D55940
    if (effect == 2) {
        for (auto& mv : std::exchange(queue_, {})) mv(); // 0x82D55FA8
        wait_ = 30;
    } else if (effect == 1) {
        in_transition_ = false;
        wait_ = 0;
        for (auto& mv : std::exchange(queue_, {})) mv();
        post("teleporttransitionfinished", V::table()); // message -2012647376, 16 bytes: no fields
    }
}
void ChallengeFades::loading_screen(bool open, bool instant) {
    if (open) { // 0x82840578 (the fader's +2 / +4 hold test is not ported)
        reasons_ |= 2u;
        if (alpha_ < 1.f) speed_ = instant ? 1.f : 0.04f;
        return;
    }
    reasons_ &= ~2u; // 0x825E6BF8(fader, 1, false)
    if (reasons_ == 0 && (alpha_ > 0.f || speed_ > 0.f)) speed_ = std::exchange(instant_out_, false) ? -1.f : -0.04f;
}
void ChallengeFades::open_loading_screen_now() { reasons_ |= 2u; alpha_ = 1.f; speed_ = 0.f; }
void ChallengeFades::update(const Post& post) {
    amount_ = 0.f;
    for (int i = 0; i < 4; ++i) { // 0x82D5BB80
        auto& s = slots_[static_cast<std::size_t>(i)];
        if (s.finishing) { s = {}; finished(i, post); continue; }
        if (!s.active) continue;
        if (s.delay != 0) {
            if (--s.delay == 0 && s.active) s.finishing = true; // 0x82D5BFB0
            continue;
        }
        s.time -= 0.016666668f;
        const float half = s.total * 0.5f;
        float amount = 0.f;
        if (i == 1) amount = s.total > 0.f ? s.time / s.total : 0.f;
        else if (i == 2) amount = s.persistent || s.total <= 0.f ? 1.f : (s.total - s.time) / s.total;
        else if (i == 3) amount = half <= 0.f ? 0.f : s.time <= half ? s.time / half : (s.total - s.time) / half;
        if (i != 0) amount_ = std::clamp(amount, 0.f, 1.f); // OOB sends its own message (the out-of-bounds effect, not a fade)
        if (s.time <= 0.f) {
            if (i == 2) { if (!s.persistent) { s.persistent = true; finished(2, post); } }
            else s.delay = 5;
        }
    }
    if (in_transition_ && wait_ > 0 && --wait_ == 0) start_effect(1, fade_in_seconds_, post); // 0x82D55A20
    fe_carry_ += 1.f / 60.f;
    while (fe_carry_ >= 1.f / 30.f - 1e-6f) {
        fe_carry_ -= 1.f / 30.f;
        if (speed_ == 0.f) continue;
        alpha_ += speed_;
        if (alpha_ >= 1.f) { alpha_ = 1.f; speed_ = 0.f; }
        else if (alpha_ <= 0.f) { alpha_ = 0.f; speed_ = 0.f; }
    }
}

// ==================================================================== HeadlessPartyGame
HeadlessPartyGame::HeadlessPartyGame(int players) : players_(std::clamp(players, 1, 4)) {}

std::string HeadlessPartyGame::player_name(int id) const {
    if (id < 0 || id >= players_) return {};
    return "Player " + std::to_string(id + 1);
}
void HeadlessPartyGame::set_input_player(int id) { input_ = active_ = id; log_.push_back("input player " + std::to_string(id)); }
void HeadlessPartyGame::set_active_player(int id) { active_ = id; log_.push_back("active player " + std::to_string(id)); }
// cChallengeTeleportManager::TeleportPlayer 0x82D54C90 (ChallengeFades::teleport): a transition > 0.001 s queues the teleport
// behind one FadeOut (t / 2); the queue moves when it ends, 30 updates later a FadeIn (t / 2) runs and its end sends one
// teleporttransitionfinished. Otherwise the player moves at once. PhysOutModule_MissionSystem::Update 0x82DF18B0 posts skaterteleportcomplete { PlayerID } the next sim frame
// for a skater whose physics output says it was teleported. INFERRED (research/PARTY_PLAY.md): spot_battle / hall_of_meat's
// countdown re-teleports everyone on every skaterteleportcomplete (it could never finish if each repeat reported again), while
// 1up's setup_run waits for one from every competitor, also those put back at the waiting spot they already stand at. The one
// reading under which both run: a player teleported again to the same locator in the same graph state entry is not reported.
void HeadlessPartyGame::teleport_player(ChallengeRuntime& r, int id, const std::string& locator, int, bool, double seconds, bool set_local) {
    log_.push_back("teleport player " + std::to_string(id) + " -> " + locator + (seconds > 0.001 ? " (faded)" : "") + (set_local ? " (local)" : ""));
    const auto entry = r.state_entries();
    const auto move = [this, id, locator, entry, set_local]() {
        const auto last = teleported_.find(id);
        const bool repeat = last != teleported_.end() && last->second.first == entry && last->second.second == locator;
        teleported_[id] = {entry, locator};
        at_[id] = locator;
        if (set_local) { set_input_player(id); set_active_player(id); } // SetLocalIndex + the SetPlayer message (0x82D54C90)
        if (repeat) return;
        V m = V::table();
        m.set("PlayerID", V::number(id));
        delayed_.push_back({1, {"skaterteleportcomplete", m}});
    };
    fades_.teleport(seconds, move, [&r](const std::string& message, V fields) { r.post(message, std::move(fields)); });
}
void HeadlessPartyGame::start_effect(ChallengeRuntime& r, int effect, double seconds) {
    fades_.start_effect(effect, seconds, [&r](const std::string& message, V fields) { r.post(message, std::move(fields)); });
}
void HeadlessPartyGame::play_presentation(ChallengeRuntime&, int group) {
    V m = V::table();
    m.set("ChallengePresentationGroup", V::handle((1ull << 24) | static_cast<std::uint64_t>(group)));
    delayed_.push_back({1, {"presentationeventgroupfinished", m}});
}
void HeadlessPartyGame::enter_nis(ChallengeRuntime&, const ChallengeValue&) { delayed_.push_back({1, {"nischallengenotify", V::table()}}); }
void HeadlessPartyGame::play_highlights(ChallengeRuntime&, int) { delayed_.push_back({1, {"highlightreelcomplete", V::table()}}); }
int HeadlessPartyGame::hom_score(int id) const { const auto it = hom_.find(id); return it == hom_.end() ? 0 : it->second; }
int HeadlessPartyGame::trick_type(int scorable) const { return scorable >= 100 ? 1 : 2; } // lab: < 100 flip tricks, else air
std::string HeadlessPartyGame::trick_name(int scorable) const { return "trick" + std::to_string(scorable); }
double HeadlessPartyGame::random(double lo, double hi) {
    seed_ = seed_ * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((seed_ >> 8) / 16777216.0);
}
void HeadlessPartyGame::hud_changed() {
    if (context && context->hud.central.serial != last_central_) {
        last_central_ = context->hud.central.serial;
        const auto& m = context->hud.central;
        std::string s = "central " + m.id;
        for (const auto& x : m.args) if (!x.empty()) s += " [" + x + "]";
        log_.push_back(s);
    }
}

void HeadlessPartyGame::policy(ChallengeRuntime& rt) {
    const std::string st = rt.state();
    if (st != policy_state_) { policy_state_ = st; policy_frames_ = 0; }
    const int f = ++policy_frames_;
    const int p = active_;
    const auto field_str = [&](const char* n) -> std::string {
        const auto v = self ? self->field(n) : std::nullopt;
        return v && v->kind == V::Kind::String ? v->s : std::string();
    };
    const auto volumes = [&]() {
        std::vector<std::string> out;
        if (const auto v = self ? self->field("SpotVolumes") : std::nullopt)
            for (const auto& i : v->items) if (i.kind == V::Kind::String) out.push_back(i.s);
        return out;
    };
    const auto post = [&](const char* msg, std::vector<std::pair<std::string, V>> fields) {
        V m = V::table();
        for (auto& [k, v] : fields) m.set(k, v);
        log_.push_back(std::string("auto ") + msg + " (player " + std::to_string(p) + ")");
        rt.post(msg, m);
    };
    const int behind = (p - best + players_) % players_; // 0: the best player
    const double skill_score = 5000.0 - 1500.0 * behind;
    if (st == "wait_for_scoring" || st == "wait_for_copy" || st == "perform_run" || st == "challenge_running") at_[p].clear(); // skating off
    const bool hom = self && self->field("ScoringBoundary") && !self->field("NumSequencesToEndTurn");
    if (st == "wait_for_leader" || st == "wait_for_follower") {
        if (f == 20) post("triggerexitcollision", {{"VolumeID", V::string(field_str("TurnBasedStartVolume"))}, {"PlayerID", V::number(p)}});
    } else if (st == "wait_for_scoring" || st == "wait_for_copy") {
        if (f == 10) for (const auto& v : volumes()) post("triggerentercollision", {{"VolumeID", V::string(v)}, {"PlayerID", V::number(p)}});
        if (f == 30 && st == "wait_for_scoring" && behind) post("wipeout", {{"PlayerID", V::number(p)}, {"IsAPhysicsTeleport", V::boolean(false)}}); // the lead passes on
        else if (f == 30) {
            const int trick = st == "wait_for_scoring" ? set_trick_++
                            : (behind <= 1 && context && context->skate.set ? context->skate.set->trick : 60 + p);
            last_trick_[p] = trick;
            spins_[p] = st == "wait_for_copy" && behind == 1 ? 1 : 0;
            post("aircompleted", {{"PlayerID", V::number(p)}, {"FirstScorableId", V::number(trick)}, {"Wipedout", V::number(0)}});
        }
    } else if (st == "perform_run" || (st == "challenge_running" && !hom)) {
        if (st == "challenge_running" && f == 10) {
            const auto v = volumes();
            if (!v.empty()) post("triggerentercollision", {{"VolumeID", V::string(v[0])}, {"PlayerID", V::number(p)}});
            post("sequencebegin", {{"PlayerID", V::number(p)}});
        }
        if (f == 60 && context) {
            seq_[p] = skill_score;
            log_.push_back("auto line " + std::to_string(static_cast<int>(skill_score)) + " (player " + std::to_string(p) + ")");
            challenge_sequence_complete(rt, *context, p, skill_score, false);
        }
    } else if (st == "challenge_running") { // hall_of_meat
        if (f == 20) {
            hom_[p] = static_cast<int>(skill_score);
            post("wipeout", {{"PlayerID", V::number(p)}, {"IsAPhysicsTeleport", V::boolean(false)}});
            post("bonesbroken", {{"PlayerID", V::number(p)}});
        }
        if (f == 90) post("wipeoutalmostover", {{"PlayerID", V::number(p)}, {"TimeToTeleport", V::number(1)}});
        if (f == 120) post("wipeoutover", {{"PlayerID", V::number(p)}});
    }
}

void HeadlessPartyGame::add_script_line(const std::string& line) {
    std::istringstream in(line);
    Event e;
    if (!(in >> e.frame >> e.message)) return;
    if (e.message.starts_with("#")) return;
    for (std::string kv; in >> kv;) {
        const auto eq = kv.find('=');
        if (eq != std::string::npos) e.fields.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
    }
    script_.push_back(std::move(e));
}

void HeadlessPartyGame::frame(ChallengeRuntime& rt, int frame) {
    frame_ = frame;
    fades_.update([&rt](const std::string& message, V fields) { rt.post(message, std::move(fields)); });
    for (auto it = delayed_.begin(); it != delayed_.end();) {
        if (--it->first <= 0) { rt.post(it->second.first, it->second.second); it = delayed_.erase(it); }
        else ++it;
    }
    for (const auto& e : script_) {
        if (e.frame != frame) continue;
        if (e.message == "end") { finished_ = true; continue; }
        V m = V::table();
        int player = active_;
        for (const auto& [k, v] : e.fields) {
            if (v == "$active") m.set(k, V::number(active_));
            else if (v == "$input") m.set(k, V::number(input_));
            else if (v == "true" || v == "false") m.set(k, V::boolean(v == "true"));
            else {
                try { m.set(k, V::number(std::stod(v))); } catch (...) { m.set(k, V::string(v)); }
            }
            if (k == "PlayerID") player = static_cast<int>(m.fields.back().second.n);
        }
        if (e.message == "hom") { hom_[player] = static_cast<int>(m.get("Score") ? m.get("Score")->n : 0); continue; }
        if (e.message == "trick") { // set the player's last trick (Scorable) and its half turns (Spins) before an aircompleted
            last_trick_[player] = static_cast<int>(m.get("Scorable") ? m.get("Scorable")->n : -1);
            spins_[player] = static_cast<int>(m.get("Spins") ? m.get("Spins")->n : 0);
            continue;
        }
        log_.push_back("post " + e.message);
        rt.post(e.message, m);
    }
    if (auto_play) policy(rt);
    // The press-A screen (A -> hudcomplete) and the end dialog (A -> hudcontinue) answered after half a second.
    if (context && !context->results.dialog.empty()) {
        if (++dialog_frames_ >= 30) {
            dialog_frames_ = 0;
            const std::string d = std::exchange(context->results.dialog, {});
            if (d == "press_a") { log_.push_back("press A (player " + std::to_string(context->results.press_a_player) + ", round " + std::to_string(context->results.press_a_round) + ")"); rt.post("hudcomplete", V::table()); }
            else if (rematches > 0) { --rematches; log_.push_back("end dialog: retry"); context->results.open = false; rt.post("hudretry", V::table()); }
            else { log_.push_back("end dialog: continue"); context->results.open = false; rt.post("hudcontinue", V::table()); }
        }
    } else dialog_frames_ = 0;
    if (context && context->challenge_completed && !finished_) { finished_ = true; log_.push_back("challenge complete"); }
}

HeadlessResult play_headless(const ChallengeDatabase& db, const ChallengeDatabase::Challenge& c, int players, int best, int frames) {
    HeadlessResult out;
    const auto graph = db.graph(c);
    const auto self = db.data(c);
    HeadlessPartyGame game(players);
    game.auto_play = true;
    game.best = best;
    game.self = self;
    ChallengeRuntime rt(graph, self, c.key);
    ChallengeContext ctx;
    ctx.game_mode = 2; // Challenge.GameMode.PartyPlay
    ctx.challenge_name = c.name;
    ctx.challenge_type = c.type;
    game.context = &ctx;
    register_challenge_natives(rt, game, ctx);
    rt.start();
    for (int f = 0; f < frames && out.end < 0; ++f) {
        game.frame(rt, f);
        rt.tick();
        for (const auto& l : rt.take_log())
            if (l.starts_with("ERROR") || l.starts_with("MISSING")) {
                if (!out.errors++) out.first_error = l;
            }
        game.take_log();
        if (game.finished()) out.end = f;
    }
    if (rt.failed() && !out.errors) out.errors = 1;
    out.state = rt.state();
    for (const auto& row : ctx.results.rows) {
        const auto value = [&](std::size_t i) { return i < row.values.size() ? static_cast<int>(row.values[i].n) : 0; };
        out.places.push_back(value(0));
        out.letters.push_back(value(1));
    }
    return out;
}

} // namespace skate3::missions
