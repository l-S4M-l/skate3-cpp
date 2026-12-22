// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== (research/CAREER_STORY.md) The running challenge's RETAIL state graph in the game.
//
// TU3's challenge is its state graph (db.big `challenge_stategraph`, Lua 5.1 handlers): setup, countdown, the running state,
// result, the end dialog, cleanup, Challenge.CompleteChallenge. challenge::Runtime runs that graph and challenge::Managers
// keeps what its natives can observe; this class is the game side (challenge::Host): it starts the graph when the mission
// host accepts a challenge, feeds it the game's messages (wipeout, trigger volumes, the end dialog's answer), and turns what
// the graph asks for into what the deck viewer already has (MissionHost's objective HUD / callouts / result edges, and the
// state main.cpp reads below).
//
// The objective predicates keep running in MissionHost's own missions::ObjectiveRuntime on the real telemetry; Managers
// adopts that runtime, so the graph sees objectiveactivate / objectivecomplete / allobjectivecomplete / objectivefailed
// exactly as it does headless (skate3_challenge_run).
//
// What is not acted on yet is logged once per native as `CHALLENGE_HOST not acted on: Module.Function`.
#pragma once
#include "mission_host.hpp"
#include "race_progress.hpp"
#include "../../tools/deck_viewer/contest_ai.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/managers.hpp"
#include "skate3/challenge/natives.hpp"
#include "skate3/challenge/retail_npcs.hpp"
#include "skate3/challenge/runtime.hpp"
#include <algorithm>
#include "skate3/assets/hud_leaderboard.hpp"
#include "skate3/assets/hud_dpo.hpp"
#include "skate3/assets/end_challenge.hpp"
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/hud_timer.hpp"
#include <array>
#include <bit>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iostream>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::host {

// ==== Hall of Meat ==== the retail handler a world script's command runs (missions/world_script.hpp); empty without one.
inline std::span<const std::uint8_t> world_script_chunk(const assets::ChallengeDb& db, const std::string& graph, const std::string& command) {
    const auto handler = db.find("data/db/skatercollections", 0x9BBB506A777245F5ull,
                                 assets::attrib_hash64("worldscripting_stategraph/" + graph + "/oncommand_" + command + "/execute/stateenter"));
    const auto* chunk = handler ? db.field(handler, 0xC3CD4B4183274819ull) : nullptr;
    return chunk ? assets::ChallengeDb::blob(*chunk) : std::span<const std::uint8_t>{};
}

class ChallengeBridge final : public challenge::Host {
public:
    // HUD2.Show*CentralMessage: the HAL key, HUD2.eMessageColour (White 0, Red 1, Green 2), HUD2.eMessageAudioHook (Default 0,
    // Fail 1, Success 2, Owned 3).
    // `args`: the values for the text's {0..} placeholders (ShowCentralMessage / ShowModifiedCentralMessage pass them one by
    // one, ShowCustomCentralMessage as one comma list).
    struct Central { std::string key; int colour{}; int audio{}; bool modified{}; std::vector<std::string> args; };
    // FrontEnd.OpenContinueRetryDialog(won, killed) with the slots FrontEnd.SetEndChallengeOption stored (eSk8BEEndMissionOptions).
    struct EndDialog { bool won{}, killed{}; std::vector<int> options; std::string title;
                       int photos{-1}; }; // >= 0: FrontEnd.OpenPhotoSelection(n), the photo picker with n shots
    enum class Choice { continue_, retry, quit };
    // ==== contests ==== what cChallengeDMOManager does to the open world's props (world_dmos.hpp run_operation), in order: the
    // challenge's authored operations (`undo` false), or their undoing when it is over (`undo` true, no operations).
    struct DmoRequest { bool undo{}; std::vector<std::pair<int, const missions::Volume*>> operations; };

    ChallengeBridge(const assets::ChallengeDb& db, const missions::Catalog& catalog, MissionHost& host, bool trace = false)
        : db_(db), host_(host), runtime_(db), managers_(with_offline_natives(runtime_), this), trace_(trace) {
        managers_.set_catalog(&catalog);
        catalog_ = &catalog;
        host_.set_graph_flow(true);
        runtime_.trace = trace;
        runtime_.log = [this](std::string_view text) { std::cout << "CHALLENGE_GRAPH [" << runtime_.frame() << "] " << text << std::endl; };
        runtime_.on_shutdown = [this](challenge::Activity& gone) {
            managers_.shutdown(gone);
            if (&gone == activity_) activity_ = nullptr;
        };
        runtime_.on_complete = [this](challenge::Activity& activity, int type, bool is_main) {
            if (is_main && &activity == activity_) finished_ = type; // handled after this update (the handler is still running)
        };
        seen_accepts_ = host_.accepts();
        host_.set_accept_hook([this] { watch_accepts(); }); // the graph starts before the host evaluates the accepted challenge
    }
    ~ChallengeBridge() override { host_.set_accept_hook({}); }

    // The career's stored completion of a challenge (0 none, 1 Owned, 2 Killed), for Progression.GetChallengeCompletionType.
    std::function<int(std::string_view)> completion_type;
    // ==== career story ==== ChallengeSpeech.PlaySkaterSpeech: the speech character (eSk8Characters) of skater `index` (0 the player)
    std::function<int(int)> skater_speech_character;
    // The state graphs (by name: "objectives_shared", "tutorials" ...) the bridge runs; empty = every graph.
    void set_driven_graphs(std::set<std::string> names) { driven_ = std::move(names); }
    bool running() const { return running_; }
    // ==== manuals connect ==== whether a manual keeps the local skater's combo going while this challenge runs (the scoring's
    // manuals_are_connectors): the challenge's own rule from its start, changed by ChallengeManager.SetManualsAreConnectors
    bool manuals_connect() const { return !running_ || manuals_connect_; }
    const std::array<bool, scoring::kTrickTypeCount>& trick_types() const { return trick_types_; } // ==== contests ==== the trick types that score
    const std::string& id() const { return id_; }
    std::string state() const { return activity_ ? activity_->graph.state_name() : std::string{}; }
    challenge::Runtime& runtime() { return runtime_; }
    challenge::Managers& managers() { return managers_; }

    // Real time since the last call: the challenge system runs at 60 Hz (timers count sim frames), also while the end dialog
    // has the simulation paused (the dialog's answer is a message). Call once per presented frame, after MissionHost::step.
    void advance(float seconds) {
        watch_accepts();
        if (!running_) return;
        accumulator_ += seconds;
        int steps = 0;
        while (accumulator_ >= kStep && steps < 4 && running_) {
            accumulator_ -= kStep;
            ++steps;
            tick();
        }
        if (accumulator_ > 4 * kStep) accumulator_ = 0.f; // a hitch: drop the backlog
    }

    // The same on the simulation's clock: one challenge tick per simulation tick (`sim_ticks` is the simulation's running
    // 60 Hz tick count), so timers agree with the game however long a frame takes; while the simulation stands still (the
    // graph's own pause under the end dialog) real time carries it.
    void advance(std::uint64_t sim_ticks, float seconds) {
        watch_accepts();
        const std::uint64_t passed = ticks_known_ && sim_ticks > seen_ticks_ ? sim_ticks - seen_ticks_ : 0;
        seen_ticks_ = sim_ticks;
        ticks_known_ = true;
        if (!running_) return;
        if (passed == 0) {
            accumulator_ += seconds;
            for (int steps = 0; accumulator_ >= kStep && steps < 4 && running_; ++steps) {
                accumulator_ -= kStep;
                tick();
            }
            if (accumulator_ > 4 * kStep) accumulator_ = 0.f;
            return;
        }
        accumulator_ = 0.f;
        for (std::uint64_t i = 0; i < passed && i < 8 && running_; ++i) tick();
    }

    // ---- the game's answers ---------------------------------------------------------------------------------------------
    // The end dialog's choice. Continue / Quit: EndChallengeOptions::OnOutroDone posts cMsgHUDContinue (the graph maps a lost
    // result to Abandoned). Retry: cActivityManager::RestartMainChallenge, then cMsgHUDRetry (825F1A08).
    void end_choice(Choice choice) {
        if (!running_) return;
        std::cout << "CHALLENGE_HOST end dialog: " << (choice == Choice::retry ? "Retry" : choice == Choice::quit ? "Quit" : "Continue") << std::endl;
        if (choice == Choice::retry) {
            runtime_.restart_main();
            runtime_.post(challenge::Message{challenge::hash32("cMsgHUDRetry"), {}});
            new_attempt();
            redo_dmo_operations();
        } else {
            runtime_.post(challenge::Message{challenge::hash32("cMsgHUDContinue"), {}});
        }
    }
    // The pause menu's Quit Challenge: cMsgAbandonChallenge (global/abandonchallenge: quit speech, `complete` as Abandoned).
    bool quit() {
        if (!running_) return false;
        std::cout << "CHALLENGE_HOST Quit Challenge: abandonchallenge" << std::endl;
        runtime_.post(challenge::Message{challenge::hash32("cMsgAbandonChallenge"), {}});
        return true;
    }
    // The pause menu's Restart Challenge: RestartMainChallenge (restartchallenge).
    bool restart() {
        if (!running_) return false;
        std::cout << "CHALLENGE_HOST Restart Challenge: restartchallenge" << std::endl;
        runtime_.restart_main();
        new_attempt();
        redo_dmo_operations();
        return true;
    }

    // A challenge AI skater (slot 1..: the leader, race opponents): where it is this tick. Its trigger-volume crossings are
    // posted like the player's (TU3 tests every skater), and a race measures it (tick_race).
    void set_rider(int player, missions::Point position) {
        if (player > 0) riders_[player] = position;
    }
    void clear_riders() { riders_.clear(); }

    // ---- what the game reads --------------------------------------------------------------------------------------------
    bool pinned(int player) const { return pinned_.contains(player); }           // AI.PinAI / UnpinAI (0 = the player)
    bool spawned(int player) const { return spawned_.contains(player); }         // AI.SpawnAIAtLocation / UnspawnAI
    bool path_started(int player) const { return started_.contains(player); }    // AI.StartPath
    bool simulation_paused() const { return running_ && sim_paused_; }           // Pause.PauseSimulation
    bool pause_menu_enabled() const { return !running_ || pause_menu_; }         // Pause.Enable / DisablePauseMenuAndBackpack
    // ==== career story ==== SessionMarker.Disable / EnableSetSessionMarker and Disable / EnableUseSessionMarker (0x82D4E4E0 / 488,
    // 0x82D4E590 / 538, RECOVERED: the challenge teleport manager's per-activity overrides: while one is on the player can not set /
    // use a marker); SetSessionMarker (0x82D4E3D8: a marker at the player as he stands) and ClearSessionMarker (0x82D4E400).
    bool marker_set_allowed() const { return !running_ || !marker_set_blocked_; }
    bool marker_use_allowed() const { return !running_ || !marker_use_blocked_; }
    bool take_marker_set() { return std::exchange(marker_set_request_, false); }
    // AI.RepositionAI(local player, ..., repositionMarker = true): the marker goes to the challenge start once the player stands there.
    bool take_marker_spawn() { return std::exchange(marker_spawn_request_, false); }
    bool take_marker_clear() { return std::exchange(marker_clear_request_, false); }
    bool component_visible(int component) const { // HUD2.Show (HUD2.eHUDComponent)
        const auto it = components_.find(component);
        return it != components_.end() && it->second;
    }
    std::optional<float> timer_seconds() const { return seconds_of(hud_timer_); }         // HUD2.StartTimer
    std::optional<float> countdown_seconds() const { return seconds_of(hud_countdown_); } // HUD2.StartCountdown
    std::optional<Central> take_central() {
        if (host_.take_spot_found()) return Central{"ID_EVENT_SPOT_FOUND", 2, 0, false, {}}; // RECOVERED 8255BC80..BD2C: green, no sound
        if (centrals_.empty()) return std::nullopt;
        auto out = std::move(centrals_.front());
        centrals_.pop_front();
        return out;
    }
    std::optional<EndDialog> take_end_dialog() { return std::exchange(end_dialog_, std::nullopt); }
    // Personal bests the graph stored since the last call (ChallengeStatus.SetHighScore).
    std::vector<std::pair<std::string, float>> take_high_scores() { return std::exchange(high_scores_, {}); }
    // The challenge ended through the graph's `complete` state since the last call: 1 Owned, 2 Killed, 0 Abandoned
    // (Challenge.EActivityCompletionType).
    std::optional<int> take_finished() { return std::exchange(reported_, std::nullopt); }
    // The check tool's stand-in for the player's scoring feed: the score Trick.GetCompletedSequenceScore(0) answers next.
    void test_sequence(float score) {
        last_sequence_score_ = score;
        last_sequence_grind_ = last_grind_ = score; // (a grind-distance accumulation reads the sequence's grind length)
        // the simulation's messages of a landed sequence (a contest scores the player through these, inside a spot volume)
        const float frame = static_cast<float>(runtime_.frame());
        const bool spot = activity_ && activity_->graph.name == "contest_shared" && !contest_spots_.empty();
        if (spot) runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerEnterCollision"), {{"VolumeID", challenge::U64{contest_spots_.front()}}, {"PlayerID", 0.f}}});
        sequence_types_.fill(1);
        runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceBegin"), {{"PlayerID", 0.f}}});
        runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceComplete"),
                                         {{"PlayerID", 0.f}, {"SequenceScore", score}, {"StartVisualGameTick", frame}, {"StartTick", frame}, {"TotalTrickCount", 3.f},
                                          {"StoredTrickCount", 3.f}, {"Wipedout", false}, {"UsedSessionMarker", false}, {"StartSimGameTick", frame}}});
        if (activity_ && activity_->graph.name == "contest_shared") { // the metric rounds: an air and a grind of that size
            last_air_height_ = last_air_distance_ = score;
            runtime_.post(challenge::Message{challenge::hash32("cMsgAirCompleted"), {{"PlayerID", 0.f}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"FirstScorableId", 0.f}, {"WasSketchy", false}}});
            runtime_.post(challenge::Message{challenge::hash32("cMsgGrindCompleted"),
                                             {{"PlayerID", 0.f}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"GrindLength", score}, {"PathedSplineID", challenge::U64{0}}, {"LocalSplineID", challenge::U64{0}}}});
        }
        if (spot) runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerExitCollision"), {{"VolumeID", challenge::U64{contest_spots_.front()}}, {"PlayerID", 0.f}}});
    }

    // ---- challenge::Host ------------------------------------------------------------------------------------------------
    void request(const challenge::Request& r) override {
        if (trace_) print(r);
        const std::string& n = r.name;
        // ==== manuals connect ==== ChallengeManager.SetManualsAreConnectors(on, player) 0x828443F8: the player's row byte +0x74
        // (the career's street contests turn it on when a round starts); the local player is 0
        if (n == "ChallengeManager.SetManualsAreConnectors") {
            if (r.args.size() < 2 || integer(r, 1) == 0) manuals_connect_ = r.args.empty() || boolean(r, 0);
            return;
        }
        // ==== contests ==== which trick types score, for every skater (82844490 / 828444E8 / 82844558; 8275F5F0 hands the table to each
        // scorer): an Air_Only round counts airs, flips and grabs alone (street_dwtn_01 round 2), a Grind_Only one grinds.
        if (n == "ChallengeManager.DisableAllTrickTypes") { trick_types_.fill(false); return; }
        if (n == "ChallengeManager.ResetTrickTypeScoring") { trick_types_.fill(true); return; }
        if (n == "ChallengeManager.EnableTrickType") {
            if (const int type = integer(r, 0); type >= 0 && type < scoring::kTrickTypeCount) trick_types_[static_cast<std::size_t>(type)] = true;
            return;
        }
        if (n == "SequenceConnector.SetContestRound") { contest_round_ = integer(r, 0); return; } // setup_round: the round every solo run of it plays
        if (n == "DMO.RunDMOOperations") { run_dmo_operations(); return; } // 8283B7D0: contest_shared, at each round's set-up
        if (n == "AI.PinAI") {
            pinned_.insert(integer(r, 0));
            if (pro_run_ && pro_run_->id == integer(r, 0)) pro_run_.reset(); // end_run pins the skater whose turn it was
            return;
        }
        // The 1-Up graph only SETS the opponent's strength: which recorded path set it follows and a multiplier on its scores.
        if (n == "AI.SetPreferredAIPathSkillLevel") { ai_level_[integer(r, 0)] = integer(r, 1); return; }
        if (n == "AI.SetScoreBiasMultiplier") { ai_bias_[integer(r, 0)] = real(r, 1, 1.f); return; }
        if (n == "AI.UnpinAI") { pinned_.erase(integer(r, 0)); return; }
        if (n == "AI.SetAIRespawnBehaviour") { contest_respawn_at_start_ = boolean(r, 0); return; } // where a contestant who fell rides on: the start slot, else his line
        if (n == "AI.SpawnAIAtLocation") { spawned_.insert(integer(r, 0)); return; }
        if (n == "NIS.EnterNISUsingDefinition" && presents_nis) {
            nis_queue_.push_back({-1, text(r, 0)});
            nis_kill_ = false;
            if (r.args.size() >= 11) nis_overrides_[text(r, 0)] = {real(r, 5), real(r, 6), real(r, 7), real(r, 8), real(r, 9), real(r, 10)};
            else nis_overrides_.erase(text(r, 0));
            return;
        }
        if (n == "NIS.KillNIS" && presents_nis) { nis_kill_ = true; return; }
        // ChallengePresentation.StartPresentation(group id, event...): each event is a tChallengePresentationEvent {type, arg1,
        // arg2} (argument words into the record's string pool). Type 5 is a cutscene (arg1 = the scene name): it is queued and
        // ==== career story ==== a challenge voice line (Managers: every ChallengeSpeech native ends here): character, id, param
        // ==== career story ==== Trigger.ResetTriggerVolumeState(volume): the volume forgets who is inside, so a skater who
        // already stands in it enters it again on the next test (contest_shared run_round calls it for every spot volume: a
        // sequence scores only after triggerentercollision set hitSpotVol, and at the Maloof park the round starts inside
        // the spot). INFERRED from the script's use; the native itself is not traced.
        // ==== career story ==== Online.SwitchCamera(id) / ChallengeManager.SwitchCamera(id): the gameplay camera goes to that
        // skater (a 1-Up: the competitor whose turn it is; the local player's id gives it back)
        if (n == "Online.SwitchCamera" || n == "ChallengeManager.SwitchCamera") {
            camera_skater_ = integer(r, 0);
            return;
        }
        if (n == "Trigger.ResetTriggerVolumeState") {
            if (!r.args.empty() && std::holds_alternative<challenge::U64>(r.args[0])) {
                const auto volume = std::get<challenge::U64>(r.args[0]).value;
                for (auto it = inside_.begin(); it != inside_.end();) it = it->first.second == volume ? inside_.erase(it) : std::next(it);
                reset_volumes_.insert(volume);
            }
            return;
        }
        // RECOVERED (0x82843C58 -> ChallengeAudioManager::PlaySkaterSpeech 82D54658): PlaySkaterSpeech(index, id): index 0 the
        // player (eSk8Character_Player 0), else the skater's characters_marquee eSk8Characters (+12; Unknown 0x27 without one);
        // then PlayMissionSpeech(character, id). E.g. the race's pass taunt (ChallengeSpeech.PlaySkaterSpeech(5, 908)).
        if (n == "ChallengeSpeech.PlaySkaterSpeech") {
            const int index = integer(r, 0);
            const int character = index == 0 ? 0 : skater_speech_character ? skater_speech_character(index) : 0x27;
            speech_requests_.push_back({character, integer(r, 1), -1, 104});
            return;
        }
        if (n == "ChallengeSpeech.PlayMissionSpeech") {
            speech_requests_.push_back({integer(r, 0), integer(r, 1), integer(r, 2), r.args.size() > 3 ? integer(r, 3) : 104});
            return;
        }
        // ==== career story ==== a highlight reel's scene (Managers: HighlightReel.PlayScene before PlayHighlightReel): the photo
        // challenges' photo scene at the objective's LocationOverride. It joins the cutscene queue under the reel's group; the
        // reel's wait ("reel:<id>") lasts until it has played.
        if (n == "HighlightReel.PlayScene" && presents_nis) {
            const int reel = integer(r, 0);
            const std::string scene = text(r, 1);
            if (!scene.empty()) {
                if (r.args.size() >= 9 && boolean(r, 2)) nis_overrides_[scene] = {real(r, 3), real(r, 4), real(r, 5), real(r, 6), real(r, 7), real(r, 8)};
                nis_queue_.emplace_back(-(1000 + reel), scene);
                if (trace_) std::cout << "CHALLENGE_BRIDGE reel " << reel << " scene " << scene << std::endl;
            }
            return;
        }
        if (n == "HighlightReel.PlayScene") return;
        // ==== career story ==== a contest round's props hull (contest_shared setup_round / cleanup_round): the argument points at
        // a tRequiredChallengeHull element, a heap string = the missions.big group. The game switches it on / off
        // (take_hull_requests); the completion message is posted by Managers at the call.
        if (n == "ChallengeAsset.LoadAdditionalChallengeHull" || n == "ChallengeAsset.UnloadAdditionalChallengeHull") {
            const bool load = n == "ChallengeAsset.LoadAdditionalChallengeHull";
            for (const auto& arg : r.args)
                if (const auto* pointer = std::get_if<challenge::LightPointer>(&arg)) {
                    const auto element = runtime_.element(pointer->pointer);
                    if (element.bytes.size() < 4) continue;
                    const std::size_t at = std::size_t(element.bytes[0]) << 24 | std::size_t(element.bytes[1]) << 16 | std::size_t(element.bytes[2]) << 8 | element.bytes[3];
                    if (!at || at >= element.heap.size()) continue;
                    const auto* begin = reinterpret_cast<const char*>(element.heap.data()) + at;
                    const auto* end = reinterpret_cast<const char*>(element.heap.data()) + element.heap.size();
                    std::string group(begin, std::find(begin, end, '\0'));
                    for (auto& c : group) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (group.empty()) continue;
                    if (trace_) std::cout << "CHALLENGE_BRIDGE " << (load ? "load" : "unload") << " additional hull " << group << std::endl;
                    hull_requests_.push_back({std::move(group), load});
                }
            return;
        }
        // ==== Hall of Meat ==== events 58 WorldScriptCommand and 59 WorldScriptCommandAndWait (guid, command): "start" / "stop" of a script
        // placed in the challenge (RECOVERED: challenge_local_data intro / restart / outro events of hom_dwtn_05, hom_dwtn_09, hom_indu_02).
        if (n == "ChallengePresentation.StartPresentation")
            for (std::size_t i = 1; i < r.args.size(); ++i)
                if (const auto* pointer = std::get_if<challenge::LightPointer>(&r.args[i])) {
                    const auto element = runtime_.element(pointer->pointer);
                    if (element.bytes.size() < 12 || element.bytes[0] || element.bytes[1] || element.bytes[2] || (element.bytes[3] != 58 && element.bytes[3] != 59)) continue;
                    const auto heap_text = [&](std::size_t word) {
                        const auto at = std::size_t(element.bytes[word]) << 24 | std::size_t(element.bytes[word + 1]) << 16 | std::size_t(element.bytes[word + 2]) << 8 | element.bytes[word + 3];
                        if (!at || at >= element.heap.size()) return std::string();
                        const auto* begin = reinterpret_cast<const char*>(element.heap.data()) + at;
                        return std::string(begin, std::find(begin, reinterpret_cast<const char*>(element.heap.data()) + element.heap.size(), '\0'));
                    };
                    world_script(std::strtoull(heap_text(4).c_str(), nullptr, 10), heap_text(8));
                }
        // the group's wait ("presentation:<id>") lasts until its cutscenes are done. The other events are not presented here.
        if (n == "ChallengePresentation.StartPresentation" && presents_nis) {
            const int group = integer(r, 0);
            for (std::size_t i = 1; i < r.args.size(); ++i)
                if (const auto* pointer = std::get_if<challenge::LightPointer>(&r.args[i])) {
                    const auto element = runtime_.element(pointer->pointer);
                    if (element.bytes.size() < 8) continue;
                    const auto word = [&](std::size_t at) { return std::uint32_t(element.bytes[at]) << 24 | std::uint32_t(element.bytes[at + 1]) << 16 | std::uint32_t(element.bytes[at + 2]) << 8 | element.bytes[at + 3]; };
                    if (trace_) std::cout << "CHALLENGE_BRIDGE presentation group " << group << " event type " << word(0) << std::endl;
                    if (word(0) != 5) continue;
                    const auto at = word(4);
                    if (!at || at >= element.heap.size()) continue;
                    const auto* begin = reinterpret_cast<const char*>(element.heap.data()) + at;
                    const auto* end = reinterpret_cast<const char*>(element.heap.data()) + element.heap.size();
                    const std::string scene(begin, std::find(begin, end, '\0'));
                    if (!scene.empty()) nis_queue_.push_back({group, scene});
                }
            return note(n);
        }
        if (n == "AI.UnspawnAI") { spawned_.erase(integer(r, 0)); started_.erase(integer(r, 0)); pinned_.erase(integer(r, 0)); return; }
        if (n == "AI.StartPath") {
            started_.insert(integer(r, 0));
            if (integer(r, 0) > 0 && activity_ && activity_->graph.name == "1up") start_pro_run(integer(r, 0));
            return;
        }
        if (n == "AI.RepositionAI") {
            // ==== career story ==== (id, location, position, ...) for an AI skater: the game places its rider at slot `position`
            // of the named locator (the round's start / wait locator); its path starts again with the next AI.StartPath.
            if (const int id = integer(r, 0); id != 0) {
                std::string name;
                if (r.args.size() > 1)
                    if (const auto* pointer = std::get_if<challenge::LightPointer>(&r.args[1])) {
                        const auto element = runtime_.element(pointer->pointer);
                        if (element.bytes.size() >= 4) {
                            const std::size_t at = std::size_t(element.bytes[0]) << 24 | std::size_t(element.bytes[1]) << 16 | std::size_t(element.bytes[2]) << 8 | element.bytes[3];
                            if (at && at < element.heap.size()) {
                                const auto* begin = reinterpret_cast<const char*>(element.heap.data()) + at;
                                const auto* end = reinterpret_cast<const char*>(element.heap.data()) + element.heap.size();
                                name.assign(begin, std::find(begin, end, '\0'));
                            }
                        }
                    }
                for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto riding = contest_riding_.find(id);
                if (riding == contest_riding_.end()) started_.erase(id);
                if (!name.empty() && activity_ && activity_->graph.name == "contest_shared") { // ==== contests ====
                    contest_places_[id] = {name, integer(r, 2)};
                    if (riding != contest_riding_.end()) { // a timed run's end or out of bounds: he rides on from his start slot
                        // shortcut: planned alone, so he does not keep off the others' lines; plan everybody anew if two are seen to share one
                        plan_contest({id});
                        riding->second = {0, runtime_.frame()};
                    } else {
                        contest_rides_.clear();
                        if (const auto spot = contest_slot(id)) riders_[id] = {(*spot)[12], (*spot)[13], (*spot)[14]};
                    }
                }
                if (!name.empty()) ai_teleports_.push_back({id, std::move(name), integer(r, 2)});
                else note(n);
                return;
            }
            // ==== career story ==== the 4th argument, repositionMarker (RECOVERED, marker-on-spawn-report.md): AI.RepositionAI 0x8284A950 ->
            // cChallengeTeleportManager::TeleportPlayer 0x82D54C90 -> TeleportPlayerNow 0x82D550A8 posts cMsgSetSessionMarker with the
            // start location after the move when it is 1 (objectives_shared make_objectives passes true): the challenge start becomes
            // the session marker, forced (PlayerUI::ReceiveSetSessionMarkerMsg 0x82899E08: force 1, on board 1).
            if (boolean(r, 3)) { marker_spawn_request_ = true; std::cout << "CHALLENGE_HOST the challenge start becomes the session marker (AI.RepositionAI repositionMarker)" << std::endl; }
            // The accept (or a host restart) already placed the player and the leader for this attempt.
            if (std::exchange(placed_, false)) return;
            // ==== Hall of Meat ==== run_challenge moves the player back after every bail (wipeoutover 311e3918) and out of bounds
            // (timerexpired 60b75188) and resets no objective: points, bones and people hit count on (RECOVERED).
            host_.graph_reposition(activity_ && activity_->graph.name == "hom_challenge" && state() == "run_challenge");
            seen_accepts_ = host_.accepts();
            return;
        }
        if (n == "HUD2.CreateGroup" || n == "HUD2.SetActiveGroup" || n == "HUD2.SetupObjectiveHUDData" || n == "HUD2.SetupDistanceHUDData") return;
        if (n == "HUD2.DeleteGroup") { components_.clear(); hud_timer_.reset(); hud_countdown_.reset(); dpo_title_.clear(); dpo_a_.reset(); dpo_b_.reset(); dpo_second_ = {}; dpo_second_used_ = false; board_.clear(); board_show_players_ = true; host_.clear_objective_texts(); return; }
        // The DPO HUD (a title and one or two numbers) and the leaderboard HUD (a value and a rank per skater): kept for the rows
        // the objective box shows (graph_rows).
        if (n == "Objectives.ChangeObjectiveText") { // (group, objective, HAL id)
            const auto id = text(r, 2);
            host_.set_objective_text(static_cast<std::size_t>(integer(r, 1)), localize ? localize(id).value_or(id) : id);
            return;
        }
        // The box is the last argument, both without one (RECOVERED 82852E78 / 82852D20; INFERRED for the format); DPOUseSecondDPO
        // 828530B8 shows the second: a team race's position beside its Killed It time, Own the Spot's personal best under its target.
        const auto dpo_box = [&](std::size_t at) { return r.args.size() > at ? integer(r, at) : -1; };
        if (n == "HUD2.DPOUseSecondDPO") { dpo_second_used_ = boolean(r, 1); return; }
        if (n == "HUD2.DPOSetTitle") { if (dpo_box(2) != 1) dpo_title_ = text(r, 1); if (dpo_box(2) != 0) dpo_second_.title = text(r, 1); return; }
        if (n == "HUD2.DPOSetFormatType") { if (dpo_box(2) != 1) dpo_format_ = integer(r, 1); if (dpo_box(2) != 0) dpo_second_.format = integer(r, 1); return; } // eDPOFormat: Ints 0, Points 1, Time 2, Distance 3, Players 4
        if (n == "HUD2.DPOSetStatus") { dpo_status_ = integer(r, 1); return; }     // eDPOStatus: None 0, Close 1, Failed 2, Success 3, Off 4
        if (n == "HUD2.DPOSetParams") {
            if (dpo_box(3) != 0) { dpo_second_.first = real(r, 1); dpo_second_.second = real(r, 2); } // a missing number is 0
            if (dpo_box(3) == 1) return;
            dpo_a_ = r.args.size() > 1 ? std::optional<float>(real(r, 1)) : std::nullopt;
            dpo_b_ = r.args.size() > 2 ? std::optional<float>(real(r, 2)) : std::nullopt;
            return;
        }
        if (n == "HUD2.LeaderboardHUDReset") { board_.clear(); board_show_players_ = true; return; }
        if (n == "HUD2.LeaderboardHUDSetShowPlayers") { board_show_players_ = boolean(r, 1); return; } // 0x828511B0; LeaderboardHUDInit keeps it
        if (n == "Race.StartRaceStats") { start_race(r); return; }
        if (n == "Race.ResetRaceStats") { race_ = {}; return; }
        // LeaderboardHUDInit(group, menuType, numPlayers, teams = false); LeaderboardHUDSetVariantString(group, key)
        if (n == "HUD2.LeaderboardHUDInit") {
            board_.clear(); board_variant_.clear(); board_type_ = integer(r, 1); board_players_ = integer(r, 2);
            board_teams_ = r.args.size() > 3 && boolean(r, 3); // ==== career story ==== a team challenge's two team rows
            team_rows_ = {};
            return;
        }
        // ==== career story ==== team challenges (session notes team-contests-report.md): Online.SetTeam(id, 1 | 2) puts a skater
        // on a team (team 1 = the player's: the player and his teammates; team 2 = the challenge's Competitors);
        // Teams.SetName(team, name); LeaderboardHUDSetTeamScore / SetTeamRank / SetTeamHighlight(group, team, value).
        if (n == "Online.SetTeam") { teams_[integer(r, 0)] = integer(r, 1) - 1; return; }
        if (n == "Teams.SetName") {
            const int team = integer(r, 0);
            std::string name = text(r, 1);
            if (!name.empty() && name.front() == '#') name.erase(0, 1);
            if (team >= 1 && team <= 2) team_names_[static_cast<std::size_t>(team - 1)] = std::move(name);
            return;
        }
        if (n == "HUD2.LeaderboardHUDSetTeamScore" || n == "HUD2.LeaderboardHUDSetTeamRank" || n == "HUD2.LeaderboardHUDSetTeamHighlight") {
            const int team = integer(r, 1);
            if (team < 1 || team > 2) return;
            auto& row = team_rows_[static_cast<std::size_t>(team - 1)];
            if (n == "HUD2.LeaderboardHUDSetTeamScore") row.value = real(r, 2);
            else if (n == "HUD2.LeaderboardHUDSetTeamRank") row.rank = integer(r, 2);
            else row.highlight = boolean(r, 2);
            return;
        }
        if (n == "HUD2.LeaderboardHUDSetVariantString") { board_variant_ = text(r, 1); return; }
        // LeaderboardHUDSetVariantType(group, Contest.eContestType, normal): the round's type line at the bottom right of the box
        // (user play 2026-11-15: "on street contests the challenge type doesn't show up"). RECOVERED TU3 0x828519E8: the string id
        // is table[type] (normal: 0x83025D30), the jam table's ids being the same with "_JAM" (session notes tu3-natives-ui.md).
        if (n == "HUD2.LeaderboardHUDSetVariantType") {
            static constexpr std::array<const char*, 13> kTypes{"SEQUENCE", "SEQUENCE_GRAB", "SEQUENCE_GRIND", "SEQUENCE_FLIP", "SEQUENCE_FOOTPLANT",
                "SEQUENCE_HANDPLANT", "SEQUENCE_HIPPYJUMP", "GRIND_LENGTH", "SPEED", "AIR_DISTANCE", "AIR_GRAB_TIME", "AIR_HEIGHT", "AIR_SPIN"};
            const int type = integer(r, 1);
            board_variant_.clear();
            if (type >= 0 && type < static_cast<int>(kTypes.size()))
                board_variant_ = std::string("ID_CONTEST_VARIANT_") + kTypes[static_cast<std::size_t>(type)] + (r.args.size() > 2 && !boolean(r, 2) ? "_JAM" : "");
            return;
        }
        if (n == "HUD2.LeaderboardHUDSetInt" || n == "HUD2.LeaderboardHUDSetFloat") { board_[integer(r, 1)].value = real(r, 2); return; }
        if (n == "HUD2.LeaderboardHUDSetRank") { board_[integer(r, 1)].rank = integer(r, 2); return; }
        if (n == "HUD2.Show") {
            const int component = integer(r, 1);
            const bool on = boolean(r, 2);
            components_[component] = on;
            if (on && (component == kOwnedItHud || component == kKilledItHud) && !won_presented_) {
                won_presented_ = true;
                killed_presented_ = component == kKilledItHud;
                host_.graph_won(component == kKilledItHud);
            }
            return;
        }
        if (n == "ChallengeMusic.PlayMusic") {
            music_triggers_.push_back({integer(r, 0), r.activity && r.activity->graph.name == "race_shared"});
            return;
        }
        if (n.starts_with("VisualIndicators.")) {
            const auto pointer = [&](std::size_t i) -> const void* {
                if (i < r.args.size()) if (const auto* p = std::get_if<challenge::LightPointer>(&r.args[i])) return p->pointer;
                return nullptr; };
            const auto volume = [&](std::size_t i) -> std::uint64_t {
                if (i < r.args.size()) if (const auto* v = std::get_if<challenge::U64>(&r.args[i])) return v->value;
                return 0; };
            const void* group = pointer(0);
            if (n == "VisualIndicators.AddIndicator") { indicator_groups_[group] = true; return; }
            if (n == "VisualIndicators.AddTriggerIndicator") { if (const auto id = volume(1)) trigger_indicators_[id] = {group, integer(r, 2)}; return; }
            if (n == "VisualIndicators.RemoveTriggerIndicator") { trigger_indicators_.erase(volume(1)); return; }
            if (n == "VisualIndicators.RemoveByType") {
                const int type = integer(r, 1);
                if (type != 0) std::erase_if(trigger_indicators_, [&](const auto& t) { return t.second.group == group && t.second.mode == type; });
                return;
            }
            if (n == "VisualIndicators.DeleteGroup" || n == "VisualIndicators.ClearAllIndicators") {
                indicator_groups_.erase(group);
                std::erase_if(trigger_indicators_, [&](const auto& t) { return t.second.group == group; });
                return;
            }
        }
        if (n == "SessionMarker.DisableSetSessionMarker") { marker_set_blocked_ = true; return; }
        if (n == "SessionMarker.EnableSetSessionMarker") { marker_set_blocked_ = false; return; }
        if (n == "SessionMarker.DisableUseSessionMarker") { marker_use_blocked_ = true; return; }
        if (n == "SessionMarker.EnableUseSessionMarker") { marker_use_blocked_ = false; return; }
        if (n == "SessionMarker.SetSessionMarker") { marker_set_request_ = true; return; }
        if (n == "SessionMarker.ClearSessionMarker") { marker_clear_request_ = true; return; }
        if (n == "HUD2.StartTimer") { hud_timer_ = integer(r, 1); components_[kTimerHud] = true; return; }
        if (n == "HUD2.StartCountdown") { hud_countdown_ = integer(r, 1); components_[kCountdownHud] = true; return; }
        if (n == "HUD2.ShowCentralMessage" || n == "HUD2.ShowCustomCentralMessage") {
            Central message{text(r, 0), integer(r, 1), integer(r, n == "HUD2.ShowCentralMessage" ? 6 : 3), false, {}};
            if (n == "HUD2.ShowCentralMessage") {
                for (std::size_t i = 2; i < 6 && i < r.args.size(); ++i) message.args.push_back(shown(r, i));
                while (!message.args.empty() && message.args.back().empty()) message.args.pop_back();
            } else {
                std::string list = shown(r, 2), item;
                for (const char c : list) { if (c == ',') { message.args.push_back(item); item.clear(); } else item.push_back(c); }
                if (!list.empty()) message.args.push_back(item);
            }
            centrals_.push_back(std::move(message));
            return;
        }
        // HUD2.ShowTeamCentralMessage(key, colour, team, ...): the team contests' round banner (the team colour is not shown).
        // RECOVERED (0x82850AF0): (key, colour, teamType, s1..s4, audioHook): FormatString(key, s1..s4). The team contests pass
        // the local team's name as s1 ("You are on {0:s}"); it is nil when the graph's Teams table has no name yet, then the
        // name the host knows for that team stands in (arg 2 = local team - 1: 0 the player's team, 1 the other; INFERRED).
        if (n == "HUD2.ShowTeamCentralMessage") {
            Central message{text(r, 0), integer(r, 1), 0, false, {}};
            for (std::size_t i = 3; i < 7 && i < r.args.size(); ++i) {
                auto arg = shown(r, i);
                if (!arg.empty() && arg.front() == '#') arg.erase(0, 1); // (a '#' literal name)
                message.args.push_back(std::move(arg));
            }
            while (!message.args.empty() && message.args.back().empty()) message.args.pop_back();
            const int team = integer(r, 1);
            if (message.args.empty() && team >= 0 && team <= 1) {
                const std::string fallback = !team_names_[static_cast<std::size_t>(team)].empty() ? team_names_[static_cast<std::size_t>(team)] : team == 0 ? team_name : std::string();
                if (!fallback.empty()) message.args.push_back(fallback);
            }
            if (message.args.empty()) message.args.push_back(" "); // (never the raw {0:s})
            centrals_.push_back(std::move(message));
            return;
        }
        // RECOVERED (0x82850C58): HUD2.ShowCustomTeamCentralMessage(key, colour, teamType, params, audioHook): as the team message
        // with the comma-separated params string of ShowCustomCentralMessage (1 retail graph). Not handled before: never shown.
        if (n == "HUD2.ShowCustomTeamCentralMessage") {
            Central message{text(r, 0), integer(r, 1), integer(r, 4), false, {}};
            std::string list = shown(r, 3), item;
            for (const char c : list) { if (c == ',') { message.args.push_back(item); item.clear(); } else item.push_back(c); }
            if (!list.empty()) message.args.push_back(item);
            if (message.args.empty()) message.args.push_back(" ");
            centrals_.push_back(std::move(message));
            return;
        }
        if (n == "HUD2.ShowModifiedCentralMessage") {
            Central message{text(r, 0), integer(r, 1), 0, true, {}};
            for (std::size_t i = 2; i < 6 && i < r.args.size(); ++i) message.args.push_back(shown(r, i));
            while (!message.args.empty() && message.args.back().empty()) message.args.pop_back();
            centrals_.push_back(std::move(message));
            last_modified_ = text(r, 0);
            return;
        }
        if (n == "HUD2.ShowChallengeFailedMessage") { centrals_.push_back({text(r, 0), 1, 1, false}); return; }
        if (n == "HUD2.ClearModifiedCentralMessage") { last_modified_.clear(); return; }
        if (n == "FrontEnd.OpenContinueRetryDialog") {
            EndDialog dialog;
            dialog.won = boolean(r, 0);
            dialog.killed = boolean(r, 1);
            dialog.options = managers_.results().end_options;
            dialog.title = managers_.results().title;
            // A contest's round results (first slot Next 13) are not the challenge's result: no win / loss presentation yet.
            // ==== career story ==== a team contest's round dialog has Continue (0) first: it is the round's while the
            // script has not set Results_SetIsFinalResults(true).
            const bool team_round = !teams_.empty() && results_round_active_ && !results_is_final_;
            const bool intermediate = team_round || (!dialog.options.empty() && dialog.options.front() == 13);
            if (!intermediate && dialog.won && !won_presented_) { // a family without the Owned It / Killed It HUD
                won_presented_ = true;
                killed_presented_ = dialog.killed;
                host_.graph_won(dialog.killed);
            }
            if (!intermediate && !dialog.won && !lost_reported_) {
                lost_reported_ = true;
                host_.graph_failed(last_modified_);
            }
            // HOST: the round results table is not ported, and the script opens this dialog with `true` after every round. The
            // banner of the stand-in end screen then says whether the player leads the round (the leaderboard HUD's ranks).
            if (intermediate && board_.contains(0)) {
                const int mine = board_.at(0).rank;
                dialog.won = std::none_of(board_.begin(), board_.end(), [&](const auto& entry) { return entry.first != 0 && entry.second.rank < mine; });
            }
            end_dialog_ = std::move(dialog);
            return;
        }
        if (n == "FrontEnd.OpenPhotoSelection") { // (count): the photo challenges' result screen (pick a shot; Continue / Retry as stored)
            // The picker (challenge/photoselect) carries the graph's slots: A = slot 0 (Continue), B = slot 1 (Retry).
            EndDialog dialog;
            dialog.photos = integer(r, 0);
            dialog.won = won_presented_;
            dialog.killed = killed_presented_;
            dialog.options = managers_.results().end_options;
            dialog.title = managers_.results().title;
            if (!dialog.won && !lost_reported_) {
                lost_reported_ = true;
                host_.graph_failed(last_modified_);
            }
            end_dialog_ = std::move(dialog);
            note(n);
            return;
        }
        // The results tables (TU3 FrontEndState_LeaderBoard, always allocated: Results_* always write). Two blocks, the final
        // standings and a round's results; rows go into the block that is active at the call (SetActiveResultsMenu 0 / 1).
        if (n == "FrontEnd.Results_SetActiveResultsMenu") { results_round_active_ = integer(r, 0) == 1; (results_round_active_ ? results_round_ : results_final_) = ResultsBlock{}; return; }
        if (n.starts_with("FrontEnd.Results_")) {
            auto& block = results_round_active_ ? results_round_ : results_final_;
            // ==== career story ==== the team result's second table (the other team's members) and the final flag
            if (n == "FrontEnd.Results_SetIsFinalResults") { results_is_final_ = boolean(r, 0); return; }
            if (n == "FrontEnd.Results_SetSecondLBNumPlayers") { block.second_players = integer(r, 0); return; }
            if (n == "FrontEnd.Results_SetSecondLBPlayerData") { // (player, row, place, score = 0, float = 0)
                auto& row = block.second[static_cast<std::size_t>(std::clamp(integer(r, 1), 0, 11))];
                row.set = true; row.player = integer(r, 0); row.place = integer(r, 2);
                row.score = r.args.size() > 3 ? integer(r, 3) : 0;
                row.number = r.args.size() > 4 ? real(r, 4) : 0.f;
                return;
            }
            if (n == "FrontEnd.Results_SetNumPlayers") block.players = integer(r, 0);
            else if (n == "FrontEnd.Results_SetMainTitle") block.title = text(r, 0);
            else if (n == "FrontEnd.Results_SetResultsMenuType") block.menu_type = integer(r, 0);
            else if (n == "FrontEnd.Results_SetColTitle") { const auto column = static_cast<std::size_t>(std::clamp(integer(r, 0), 0, 8)); if (block.columns.size() <= column) block.columns.resize(column + 1); block.columns[column] = text(r, 1); }
            else if (n == "FrontEnd.Results_SetPlayerData") { // (player, place, score = 0, float = 0, bonus = 0, row = player, arg7 = 0): the row slot is `row`
                const int player = integer(r, 0);
                const auto slot = static_cast<std::size_t>(std::clamp(r.args.size() > 5 ? integer(r, 5) : player, 0, 11));
                auto& row = block.rows[slot];
                row.set = true; row.player = player; row.place = integer(r, 1);
                row.score = r.args.size() > 2 ? integer(r, 2) : 0;
                row.number = r.args.size() > 3 ? real(r, 3) : 0.f;
                row.extra = r.args.size() > 6 ? integer(r, 6) : 0; // (a team row: the team's rounds won)
                if (player == 0) block.self_rank = row.place;
            }
            else if (n == "FrontEnd.Results_SetPlayerStatus") { for (auto& row : block.rows) if (row.set && row.player == integer(r, 0)) row.status = text(r, 1); }
            else if (n == "FrontEnd.Results_SetPlayerTime") { for (auto& row : block.rows) if (row.set && row.player == integer(r, 0)) row.time = real(r, 1); }
            return;
        }
        if (n == "FrontEnd.SetEndChallengeOption") return; // kept by Managers::results()
        if (n == "ChallengeStatus.SetHighScore") { // (name, score): the personal best, for the save's ChallengeStatusData score map
            float score = 0.f;
            if (r.args.size() > 1)
                if (const auto* value = std::get_if<float>(&r.args[1])) score = *value;
            high_scores_.emplace_back(text(r, 0), score);
            return;
        }
        if (n == "Pause.PauseSimulation") { sim_paused_ = true; return; }
        if (n == "Pause.UnpauseSimulation") { sim_paused_ = false; return; }
        if (n == "Pause.DisablePauseMenuAndBackpack") { pause_menu_ = false; return; }
        if (n == "Pause.EnablePauseMenuAndBackpack") { pause_menu_ = true; return; }
        if (n == "Objectives.PresentationEvent") { // (objective, source, type, arg1, arg2): an activation event or a hint
            host_.push_presentation(text(r, 0), text(r, 1), missions::PresentationEvent{static_cast<std::uint32_t>(integer(r, 2)), text(r, 3), text(r, 4)});
            return;
        }
        note(n);
    }

    std::optional<challenge::Value> query(const challenge::Request& r) override {
        if (r.name == "FollowTheLeader.GetDistance") {
            if (const auto distance = host_.leader_distance()) return challenge::Value{*distance};
            return std::nullopt;
        }
        if (r.name == "Entity.DoesSkaterExist") {
            const int player = integer(r, 0);
            return challenge::Value{player == 0 || spawned_.contains(player)};
        }
        if (r.name == "NIS.Skipped") return challenge::Value{false};
        if (r.name == "NIS.GetPhotoNISCount") return challenge::Value{static_cast<float>(photo_shots ? photo_shots(text(r, 0)) : 0)};
        // ==== career story ==== team challenges: the save's team name; a skater's team (1 | 2); a string id's text as the
        // scripts expect it from Localize.ConvertText(key) with no format arguments ('#' + the text: they strip the '#')
        if (r.name == "Progression.GetTeamName" && !team_name.empty()) return challenge::Value{team_name};
        if (r.name == "Online.GetTeam")
            if (const auto it = teams_.find(integer(r, 0)); it != teams_.end()) return challenge::Value{static_cast<float>(it->second + 1)};
        if (r.name == "Localize.ConvertText" && r.args.size() == 1 && localize)
            if (const auto words = localize(text(r, 0))) return challenge::Value{"#" + *words};
        // Race.GetEstimatedTimeToFinish 0x825600A0 (0: not in the race) and GetRank 0x82560108 (-1): what the last tick wrote.
        if (r.name == "Race.GetEstimatedTimeToFinish" || r.name == "Race.GetRank") {
            const bool rank = r.name == "Race.GetRank";
            const auto it = race_.racers.find(integer(r, 0));
            if (it == race_.racers.end()) return challenge::Value{rank ? -1.f : 0.f};
            return challenge::Value{rank ? static_cast<float>(it->second.rank) : it->second.estimated};
        }
        // Progression.GetChallengeCompletionType(self): the stored completion of the running challenge (Challenge.EActivityCompletionType:
        // 0 not completed, 1 Owned, 2 Killed); a replay of an Owned challenge then targets its Kill It objectives.
        if (r.name == "Progression.GetChallengeCompletionType") return challenge::Value{static_cast<float>(completion_type ? completion_type(id_) : 0)};
        if (r.name == "Trick.GetCompletedSequenceScore") {
            const int skater = integer(r, 0);
            if (skater <= 0) return challenge::Value{last_sequence_score_};
            const auto it = ai_sequence_score_.find(skater);
            return challenge::Value{it == ai_sequence_score_.end() ? 0.f : it->second};
        }
        // ==== Hall of Meat ==== the last finished bail (TU3 0x82856A68: ChallengeHOMManager +28)
        if (r.name == "Trick.GetHOMScore" || r.name == "HOM.GetHOMScore") return challenge::Value{integer(r, 0) <= 0 ? static_cast<float>(host_.last_bail_score()) : 0.f};
        if (r.name == "Trick.GetCompletedSequenceGrindDistance") return challenge::Value{last_sequence_grind_};
        if (r.name == "Random.Value" && random_) return challenge::Value{static_cast<float>((*random_)())};
        // Trick.GetNumTrickType(id, Trick.eTrickType) 8283C938: how many tricks of that type the skater's last ended sequence holds
        // (the contest's grind / grab rounds zero a sequence without one). A model contestant's sequence is of the round's type.
        if (r.name == "Trick.GetNumTrickType") {
            const int skater = integer(r, 0), type = integer(r, 1);
            if (const auto own = ai_types_.find(skater); own != ai_types_.end()) return challenge::Value{type > 0 && type < scoring::kTrickTypeCount ? static_cast<float>(own->second[static_cast<std::size_t>(type)]) : 0.f};
            if (skater > 0) return challenge::Value{contest_ai_.contains(skater) ? 1.f : 0.f};
            return challenge::Value{type >= 0 && type < static_cast<int>(sequence_types_.size()) ? static_cast<float>(sequence_types_[static_cast<std::size_t>(type)]) : 0.f};
        }
        // The last completed air of a skater (metres).
        if (r.name == "Trick.GetCompletedAirHeight") {
            const int skater = integer(r, 0);
            if (skater <= 0) return challenge::Value{last_air_height_};
            const auto it = ai_metric_.find(skater);
            return challenge::Value{it == ai_metric_.end() ? 0.f : it->second[0]};
        }
        if (r.name == "Trick.GetCompletedAirHorizontalDistance") {
            const int skater = integer(r, 0);
            if (skater <= 0) return last_air_distance_ > 0.f ? std::optional<challenge::Value>(challenge::Value{last_air_distance_}) : std::nullopt;
            const auto it = ai_metric_.find(skater);
            return challenge::Value{it == ai_metric_.end() ? 0.f : it->second[1]};
        }
        if (r.name == "Trick.GetCompletedGrindDistance") return challenge::Value{last_grind_};
        // Challenge.GetGameMode: Challenge.GameMode.SinglePlayer (1). Online.GetSkaterName(id): the HUD name of a skater.
        if (r.name == "Challenge.GetGameMode") return challenge::Value{1.f};
        // RECOVERED (TU3 8284B910): the skater's natural stance; the Goofy vs Regular contest names its teams by the player's
        if (r.name == "AI.GetIfSkaterIsRegularStance" && integer(r, 0) == 0) return challenge::Value{player_regular};
        if (r.name == "Online.GetSkaterName") return challenge::Value{skater_name(integer(r, 0))};
        // ChallengeStatus.IsChallengePassed(name) / GetChallengeCompletionLevel(name): the same store, for any challenge.
        if (r.name == "ChallengeStatus.IsChallengePassed") return challenge::Value{completion_type && completion_type(text(r, 0)) != 0};
        if (r.name == "ChallengeStatus.GetChallengeCompletionLevel") {
            const int type = completion_type ? completion_type(text(r, 0)) : 0;
            return challenge::Value{static_cast<float>(type == 1 ? 0 : type == 2 ? 1 : 2)};
        }
        if (r.name == "Challenge.IsReplayingChallenge" || r.name == "Objectives.IsTrackedUniqueTrickGroup" || r.name == "ChallengeAsset.IsChallengeAssetLoadComplete")
            return std::nullopt; // the natives' own answers with nothing there (false / false / true)
        if (unanswered_.insert(r.name).second) std::cout << "CHALLENGE_HOST not answered: " << r.name << std::endl;
        return std::nullopt;
    }

    // ==== cutscenes ==== a challenge graph's cutscene (NIS.EnterNISUsingDefinition: the scene name of its
    // tNISPlaybackDefinition). With `presents_nis` (the game) the request is handed over (take_nis_request) and the graph's
    // wait ("nis") lasts until nis_finished(); without (the headless tools) it finishes at once.
    // The running contest round's Contest.eRunType (3 TimedRunSingle / 4 TimedRunMulti: the run must reach its end volume).
    int contest_run_type() const { return contest_run_type_; }
    bool presents_nis = false;
    // The definition's LocationOverride of a requested cutscene (position x y z, direction x y z), when it has one.
    std::optional<std::array<float, 6>> nis_override(const std::string& scene) const {
        const auto it = nis_overrides_.find(scene);
        return it == nis_overrides_.end() ? std::nullopt : std::optional<std::array<float, 6>>(it->second);
    }
    // ==== career story ==== which entry of the challenge's Competitors list AI skater `id` is: id - 1, except in a team
    // challenge, where the list is the opposing team in id order and the player's teammates are not in it (nullopt).
    std::optional<int> competitor_index(int id) const {
        if (id <= 0) return std::nullopt;
        if (teams_.empty()) return id - 1;
        const auto mine = teams_.find(0);
        const int my_team = mine != teams_.end() ? mine->second : 0;
        const auto its = teams_.find(id);
        if (its == teams_.end()) return id - 1;
        if (its->second == my_team) return std::nullopt;
        int before = 0;
        for (const auto& [other, team] : teams_)
            if (other > 0 && other < id && team != my_team) ++before;
        return before;
    }
    // ==== mission characters ==== who AI skater `id` is: the name of his ai_characters record. RECOVERED (TU3 8256D970, set up by
    // cChallengeAIManager 82566740): the opponents are the challenge's Competitors, in random order unless it is a team challenge or
    // its Bool Hash_DE4FA13F38FB5D7D is false (follow the leader); in a Goofy vs Regular challenge both teams have a list of their
    // own and the player's team mates come, in random order (8256D4F0), from the one of the player's stance. nullopt: one of the
    // player's own team mates (his Skate team's skater), or nobody.
    std::optional<std::string> ai_character(int id) const {
        const auto mate = teammate_index(id);
        const auto entry = goofy_vs_regular_ && mate ? mate : competitor_index(id);
        if (!entry || !activity_) return std::nullopt;
        const auto list = !goofy_vs_regular_ ? assets::attrib_hash64("Competitors")
                          : mate.has_value() == player_regular ? challenge::kRegularTeam : challenge::kGoofyTeam;
        const auto names = challenge::competitor_names(db_, activity_->records.global_data, list);
        auto at = static_cast<std::size_t>(*entry);
        if (at < competitor_order_.size() && (mate || !goofy_vs_regular_)) at = competitor_order_[at];
        return at < names.size() && !names[at].empty() ? std::optional(names[at]) : std::nullopt;
    }
    // Whether an ai_characters record has that name; without one TU3 has key 0 for the slot (82566DF0), loads no character for it
    // (82567B28) and binds none to the skater it spawns (8245D6D0). That such a skater is not seen is INFERRED.
    bool character_exists(const std::string& record) const {
        if (ai_records_.empty()) ai_records_ = challenge::ai_characters(db_);
        return ai_records_.contains(record);
    }
    bool player_regular = true; // the local skater's natural stance (the game sets it before a challenge starts)
    // The additional hulls the graph asked to load (true) / unload (false) since the last call, in order.
    std::vector<std::pair<std::string, bool>> take_hull_requests() { return std::exchange(hull_requests_, {}); }
    std::optional<std::string> take_nis_request() { // the next queued cutscene, once the one before it is done
        if (nis_playing_ || nis_queue_.empty()) return std::nullopt;
        nis_playing_ = true;
        return nis_queue_.front().second;
    }
    void nis_finished() {
        nis_playing_ = false;
        if (!nis_queue_.empty()) {
            if (nis_queue_.front().first <= -1000) reels_played_.insert(-nis_queue_.front().first - 1000);
            nis_queue_.pop_front();
        }
    }
    // The number of PhotoShot marks of a scene's take (NIS.GetPhotoNISCount); set by the game (it reads scene.big).
    std::function<int(const std::string& scene)> photo_shots;
    bool take_nis_kill() { return std::exchange(nis_kill_, false); }
    bool finished(std::string_view what) override {
        if (presents_nis) { // a wait ends when no cutscene of it is queued or playing
            const auto waits = [&](int group) { return std::any_of(nis_queue_.begin(), nis_queue_.end(), [&](const auto& entry) { return entry.first == group; }); };
            if (what == "nis") return !waits(-1);
            if (what.starts_with("presentation:") && waits(std::atoi(std::string(what.substr(13)).c_str()))) return false;
            if (what.starts_with("reel:")) { // a reel whose scenes the game plays (HighlightReel.PlayScene); one without is finished at once
                const int reel = std::atoi(std::string(what.substr(5)).c_str());
                if (waits(-(1000 + reel))) return false;
                if (reels_played_.contains(reel)) return true;
            }
        }
        // Nothing the graph waits for is presented by the game yet (cutscenes, presentation groups, highlight reels, the
        // teleport fade): each finishes at once.
        if ((what == "nis" || what.starts_with("presentation:") || what.starts_with("reel:")) && skipped_.insert(std::string(what.substr(0, what.find(':')))).second)
            std::cout << "CHALLENGE_HOST not presented, finished at once: " << what.substr(0, what.find(':')) << std::endl;
        return true;
    }

private:
    static constexpr float kStep = 1.f / 60.f;
    static constexpr int kDpoHud = 15, kLeaderboardHud = 10;
    static constexpr int kTimerHud = 0, kDistanceMeter = 3, kCountdownHud = 4, kOwnedItHud = 24, kKilledItHud = 25; // HUD2.eHUDComponent

    const assets::ChallengeDb& db_;
    MissionHost& host_;
    challenge::Runtime runtime_;
    challenge::Managers managers_;
    bool trace_{};

    bool running_{};
    bool manuals_connect_ = true; // ==== manuals connect ==== the local player's row byte +0x74 while the challenge runs
    std::string id_;
    challenge::Activity* activity_{};
    missions::ObjectiveRuntime* adopted_{};
    std::uint64_t seen_accepts_{};
    float accumulator_{};
    std::uint64_t seen_ticks_{};
    bool ticks_known_{};
    std::optional<int> finished_, reported_;

    // per attempt
    std::set<int> pinned_, spawned_, started_;
    std::map<int, bool> components_;
    std::optional<int> hud_timer_, hud_countdown_;
    std::deque<Central> centrals_;
    std::vector<std::pair<std::string, float>> high_scores_;
    std::optional<EndDialog> end_dialog_;
    std::string last_modified_;
    bool sim_paused_{}, pause_menu_{true}, placed_{}, won_presented_{}, killed_presented_{}, lost_reported_{}, was_wiping_{};
    std::map<std::pair<int, std::uint64_t>, bool> inside_; // (skater, volume): inside the challenge's trigger volumes
    int camera_skater_{};
    std::set<int> rider_landed_, contest_ridden_; // riders that landed a line this tick / in this round
    std::set<std::uint64_t> reset_volumes_; // volumes the graph reset (Trigger.ResetTriggerVolumeState): the player standing inside enters
    float last_sequence_score_{}, last_sequence_grind_{}, last_grind_{};
    struct ProRun { int id{}; std::vector<std::pair<std::uint64_t, float>> landings; std::size_t next{}; }; // frame, sequence score
    std::optional<ProRun> pro_run_;
    std::map<int, int> ai_level_;
    std::map<int, float> ai_bias_, ai_sequence_score_;
    std::uint32_t pro_seed_{0x53334B38u};
    struct ContestEvent { std::uint64_t frame{}; int kind{}; float value{}; };
    struct ContestAi { std::vector<ContestEvent> events; std::size_t next{}; };
    std::map<int, ContestAi> contest_ai_;
    std::map<int, std::array<float, 2>> ai_metric_; // height, distance of his last air
    // ==== contests ==== the contestants' rides (contest_ai.hpp) in the coming / running round
    std::map<int, std::pair<std::string, int>> contest_places_; // his start slot: locator, position (AI.RepositionAI)
    std::map<int, std::shared_ptr<const contest_ai::Ride>> contest_rides_;
    struct ContestRiding { std::size_t next{}; std::uint64_t start{}; }; // his next event, the frame his ride began
    std::map<int, ContestRiding> contest_riding_;
    std::map<int, std::array<std::uint8_t, scoring::kTrickTypeCount>> ai_types_; // Trick.GetNumTrickType of his last sequence
    std::optional<living_world::ChallengeLines> contest_lines_;
    std::string contest_lines_id_;
    bool contest_respawn_at_start_{};
    std::optional<std::mt19937> random_;
    const missions::Catalog* catalog_{};
    std::vector<DmoRequest> dmo_requests_;
    bool dmo_active_ = false;
    std::array<bool, scoring::kTrickTypeCount> trick_types_ = scoring::FrameInput{}.trick_type_enabled; // all
    std::vector<std::uint64_t> contest_spots_;
    std::string contest_state_;
    int contest_round_{}, contest_run_type_{};
    std::array<std::int8_t, 14> sequence_types_{}; // the last ended sequence's tricks by Trick.eTrickType (Scoring2 +0x1676)
    float last_air_height_{}, last_air_distance_{};
    std::deque<std::pair<int, std::string>> nis_queue_; // (presentation group id, or -1 for NIS.EnterNISUsingDefinition; scene name)
    std::map<std::string, std::array<float, 6>> nis_overrides_;
    bool nis_playing_ = false, nis_kill_ = false;
    std::string dpo_title_;
    std::optional<float> dpo_a_, dpo_b_;
    int dpo_format_ = 0, dpo_status_ = 0;
    assets::DpoBox dpo_second_;
    bool dpo_second_used_ = false;
    RaceProgress race_;
    std::optional<float> race_killed_it_; // the running heat's KilledItTime, when the player races against it
    int race_board_ticks_ = 0;
    struct BoardEntry { float value{}; int rank{}; bool finished{}; };
    bool board_show_players_ = true;
    std::map<int, BoardEntry> board_;
    struct ResultsRow { bool set = false; int player = 0, place = 0, score = 0, extra = 0; float number = 0.f, time = -1.f; std::string status; };
    struct ResultsBlock { int players = 0, menu_type = 5, self_rank = 0; std::string title; std::vector<std::string> columns; std::array<ResultsRow, 12> rows;
                          int second_players = 0; std::array<ResultsRow, 12> second; }; // (second: Results_SetSecondLB*, the other team's members)
    bool results_is_final_ = false; // Results_SetIsFinalResults
    ResultsBlock results_final_, results_round_;
    bool results_round_active_ = false;
    int board_type_ = 14, board_players_ = 0; // HUD2.eLeaderboardHUDMenuType (14 = undefined), LeaderboardHUDInit's player count
    std::string board_variant_;
    std::vector<std::pair<std::string, bool>> hull_requests_; // (group, load) in call order
public:
    struct AiTeleport { int id{}; std::string locator; int position{}; }; // AI.RepositionAI of an AI skater
    std::vector<AiTeleport> take_ai_teleports() { return std::exchange(ai_teleports_, {}); }
    // The contest round whose indicators are up (1-based; 0 none): the graph adds them in setup_round and removes them when
    // the round is cleaned up, so the coming round counts from its set-up and the results screen shows none.
    // ==== career story ==== VisualIndicators the graph keeps in its groups (RECOVERED natives: AddIndicator 0x82D500A8 group,
    // tVisualIndicator; AddTriggerIndicator 0x82D50418 group, volume id, mode (eChallengeIndicators: a race gate 2, the finish 4),
    // ribbon record; RemoveTriggerIndicator 0x82D504E0; RemoveByType 0x82D50678 (every member of that type); DeleteGroup).
    // The challenge's own indicators are shown while a group holds one (HOST: which record a pointer names is not resolved: the
    // catalogue's list of the challenge's own field is shown whole).
    bool challenge_indicators_shown() const {
        for (const auto& [group, added] : indicator_groups_) if (added) return true;
        return false;
    }
    // ==== career story ==== ChallengeMusic.PlayMusic(self, trigger) (0x82845670 -> AudioInterface vtbl[13]: Lua TriggerMissionMusic
    // 8248B198): eSk8MissionMusicTrigger 0 Countdown, 1 Start, 2 HalfWay, 3 ThreeQuarters, 4 StraightAway, 5 Abort, 6 AlmostOver,
    // 7 Over, 8 Win, 9 Lose, 10 JumpShort. Only contest_shared and race_shared call it (graph-natives.tsv): the other challenges
    // leave the world music playing. `race`: the calling graph is race_shared (RaceTrigger on the game project), else the
    // challenge song (ChallengeTrigger on the ipod project).
    struct MusicTrigger { int trigger{}; bool race{}; };
    std::vector<MusicTrigger> take_music_triggers() { return std::exchange(music_triggers_, {}); }
    struct TriggerIndicator { const void* group{}; int mode{}; };
    // A race gate's ribbon (Sk8::Challenge::tSplineBankObject: a ribbon_indicator RefSpec, key +8, and a ribbon_spline_colour
    // RefSpec, key +0x20; AddTriggerIndicator copies exactly those two words, RECOVERED 82D4F390): the gate record's
    // RibbonInstance (local data RaceHeats[] -> Legs[] -> Gates[]: GateVolume, IndicatorType, RibbonInstance); the finish
    // (mode 4) the local data's RaceFinalGateRibbon, as race_shared's setup_heat passes them.
    struct GateStyle { std::uint64_t ribbon{}, colour{}; };
    std::optional<GateStyle> gate_style(std::uint64_t volume, int mode) const {
        if (!activity_ || !activity_->records.local_data) return std::nullopt;
        const auto& local = activity_->records.local_data;
        const auto be64 = [](std::span<const std::uint8_t> raw, std::size_t at) { std::uint64_t v = 0; for (std::size_t i = 0; i < 8 && at + i < raw.size(); ++i) v = v << 8 | raw[at + i]; return v; };
        const auto bank = [&](const auto* v) -> std::optional<GateStyle> {
            if (!v || v->array || v->raw.size() < 0x28) return std::nullopt;
            return GateStyle{be64(v->raw, 8), be64(v->raw, 0x20)};
        };
        if (mode == 4) return bank(db_.field(local, "RaceFinalGateRibbon"));
        const auto* heats = db_.field(local, "RaceHeats");
        if (!heats || !heats->array) return std::nullopt;
        for (const auto& heat : db_.follow_all(local, *heats)) {
            const auto* legs = heat ? db_.field(heat, "Legs") : nullptr;
            if (!legs || !legs->array) continue;
            for (const auto& leg : db_.follow_all(heat, *legs)) {
                const auto* gates = leg ? db_.field(leg, "Gates") : nullptr;
                if (!gates || !gates->array) continue;
                for (const auto& gate : db_.follow_all(leg, *gates)) {
                    const auto* v = gate ? db_.field(gate, "GateVolume") : nullptr;
                    if (!v || v->array) continue;
                    const std::uint64_t id = v->raw.size() >= 16 ? be64(v->raw, 8) : be64(v->raw, 0); // (a tTriggerID: the id at +8)
                    if (id == volume) return bank(db_.field(gate, "RibbonInstance"));
                }
            }
        }
        return std::nullopt;
    }
    // The running race's volumes, leg by leg, in the record's order (their centres): "SplitTimeTriggers" or "Gates".
    std::vector<std::vector<missions::Point>> race_points(std::string_view field) const {
        std::vector<std::vector<missions::Point>> out;
        const auto heat = race_heat();
        const auto* mission = host_.active_mission();
        const auto* legs = heat && mission ? db_.field(heat, "Legs") : nullptr;
        if (!legs || !legs->array) return out;
        for (const auto& leg : db_.follow_all(heat, *legs)) {
            out.emplace_back();
            const auto* list = leg ? db_.field(leg, field) : nullptr;
            if (!list || !list->array) continue;
            const auto add = [&](std::span<const std::uint8_t> raw) { // a tTriggerVolumeInstanceID: the id at +8
                const auto id = big_endian(raw, 8, 8);
                const auto volume = std::find_if(mission->volumes.begin(), mission->volumes.end(), [&](const auto& v) { return v.id == id; });
                if (volume != mission->volumes.end()) out.back().push_back(volume->center);
                else std::cout << "CHALLENGE_HOST " << id_ << ": the race volume 0x" << std::hex << id << std::dec << " is not in the challenge's group" << std::endl;
            };
            if (field == "Gates") {
                for (const auto& gate : db_.follow_all(leg, *list))
                    if (const auto* v = gate ? db_.field(gate, "GateVolume") : nullptr) add(v->raw);
            } else for (const auto& item : list->array->items) add(item);
        }
        return out;
    }
    const std::map<std::uint64_t, TriggerIndicator>& trigger_indicators() const { return trigger_indicators_; }
    int contest_round() const {
        return contest_state_ == "setup_round" || contest_state_ == "countdown" || contest_state_ == "run_round" ? contest_round_ : 0;
    }
    // An AI skater on the player's side (Online.SetTeam): his index among the player's teammates (0-based, by id).
    std::optional<int> teammate_index(int id) const {
        if (id <= 0 || teams_.empty()) return std::nullopt;
        const auto mine = teams_.find(0);
        const int my_team = mine != teams_.end() ? mine->second : 0;
        const auto its = teams_.find(id);
        if (its == teams_.end() || its->second != my_team) return std::nullopt;
        int before = 0;
        for (const auto& [other, team] : teams_)
            if (other > 0 && other < id && team == my_team) ++before;
        return before;
    }
    std::string hud_name(int id) const { return skater_name(id); } // a skater's name as the standings show it
    // ==== contests ==== what contest_ai.hpp reads: the scorer's data and the game's data/big. Unset, or no recorded line for the
    // round: the contestants' points come from the score model (start_contest_ai).
    const RetailScoring* contest_scoring = nullptr;
    // The game's draws differ from session to session (TU3's one generator runs with the game); the headless checks stay repeatable.
    void seed(std::uint32_t value) { random_.emplace(value); pro_seed_ = value; }
    std::filesystem::path contest_big_dir;
    // The lines contestant `id` rides in the round that is coming up / running; the game's rider takes the same ones, so what is
    // seen is what scores. Null: the round has none for him (a solo round, no recorded line).
    std::shared_ptr<const contest_ai::Ride> contest_ride(int id) {
        if (contest_rides_.empty()) plan_contest({spawned_.begin(), spawned_.end()});
        const auto it = contest_rides_.find(id);
        return it == contest_rides_.end() ? nullptr : it->second;
    }
    std::vector<DmoRequest> take_dmo_requests() { return std::exchange(dmo_requests_, {}); }
    // The first spot volume of the running round (null: it has none, everywhere inside its boundary counts).
    const missions::Volume* contest_spot() const {
        if (const auto* mission = host_.active_mission(); mission && !contest_spots_.empty())
            for (const auto& volume : mission->volumes)
                if (volume.supported && volume.id == contest_spots_.front()) return &volume;
        return nullptr;
    }
    // A challenge rider landed a line (the living world's take_rider_landings): the contest's score model lands with him.
    void rider_landed(int id) { rider_landed_.insert(id); contest_ridden_.insert(id); }
    int camera_skater() const { return camera_skater_; } // the skater the challenge's camera follows (0: the local player)
    struct MissionSpeech { int character{}, id{}, param{}, host{104}; }; // AudioSystem::PlayMissionSpeech requests, in call order (host: the challenge's HostCharacter)
    std::vector<MissionSpeech> take_speech_requests() { return std::exchange(speech_requests_, {}); }
private:
    std::vector<AiTeleport> ai_teleports_;
    std::vector<MissionSpeech> speech_requests_;
    std::set<int> reels_played_;                              // the highlight reels whose scenes the game has played
    std::map<int, int> teams_;                                // ==== career story ==== skater id -> team 0 | 1 (Online.SetTeam)
    struct TeamRow { float value = 0.f; int rank = 1; bool highlight = false; };
    std::array<TeamRow, 2> team_rows_;
    std::array<std::string, 2> team_names_;                   // Teams.SetName, without the '#'
    bool marker_set_blocked_ = false, marker_use_blocked_ = false, marker_set_request_ = false, marker_clear_request_ = false; // SessionMarker.*
    bool marker_spawn_request_ = false; // AI.RepositionAI's repositionMarker
    std::map<const void*, bool> indicator_groups_;            // VisualIndicators groups the graph added an indicator to
    std::vector<MusicTrigger> music_triggers_;                // ChallengeMusic.PlayMusic
    std::map<std::uint64_t, TriggerIndicator> trigger_indicators_; // AddTriggerIndicator, by volume id
    bool board_teams_ = false;
    std::vector<std::string> shown_rows_;
    std::map<int, missions::Point> riders_;                    // challenge AI skaters: position
    std::map<int, missions::Point> last_points_;               // each skater's point at the last trigger test
    std::vector<std::uint64_t> player_volumes_;
    std::set<std::string> not_acted_, unanswered_, skipped_, driven_;

    static challenge::Runtime& with_offline_natives(challenge::Runtime& runtime) {
        challenge::bind_offline_natives(runtime);
        return runtime;
    }
    static int integer(const challenge::Request& r, std::size_t index) {
        if (index >= r.args.size()) return 0;
        if (const auto* n = std::get_if<float>(&r.args[index])) return static_cast<int>(*n);
        if (const auto* b = std::get_if<bool>(&r.args[index])) return *b ? 1 : 0;
        return 0;
    }
    // The name TU3 shows for an ai_characters record (824FF158): the text of its string id (ID_COMMON_LUCAS_PUIG); without the
    // game's texts (the headless tools) the record's name without its variant suffix.
    std::string character_name(const std::string& record) const {
        if (const auto known = character_names_.find(record); known != character_names_.end()) return known->second;
        if (!character_exists(record)) return character_names_[record] = "DefaultName"; // RECOVERED text (824FF47C); that a missing record takes that branch is INFERRED
        if (const auto id = challenge::ai_character_name_id(ai_records_.at(record)); localize && !id.empty())
            if (auto words = localize(id); words && !words->empty()) return character_names_[record] = std::move(*words);
        std::string name = record;
        for (const char* suffix : {"_contests", "_contest", "_race", "_races", "_vert", "_street", "_demo", "_1up"})
            if (name.size() > std::strlen(suffix) && name.ends_with(suffix)) { name.resize(name.size() - std::strlen(suffix)); break; }
        bool start = true;
        for (auto& c : name) {
            if (c == '_') { c = ' '; start = true; continue; }
            if (start) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            start = false;
        }
        return character_names_[record] = name;
    }
    mutable std::unordered_map<std::string, assets::ChallengeDb::Ref> ai_records_; // by name, read once
    mutable std::map<std::string, std::string> character_names_;
    bool goofy_vs_regular_ = false;
    std::vector<std::size_t> competitor_order_; // the AI slots' order -> entry of the list (Goofy vs Regular: the team mates'); empty: the list's own
    // The HUD name of a skater: the player; an AI skater: his character's (ai_character), else what the title names ("Joey
    // Brezinski - 1-Up"), else a numbered label.
    std::string skater_name(int id) const {
        if (id <= 0) return local_player_name.empty() ? std::string("Player") : local_player_name;
        if (const auto who = ai_character(id)) return character_name(*who);
        // ==== career story ==== a team mate: the TeamData member's name (TU3's default "Teammate N")
        if (const auto mate = teammate_index(id)) {
            const auto at = static_cast<std::size_t>(*mate);
            return at < teammate_names.size() && !teammate_names[at].empty() ? teammate_names[at] : "Teammate " + std::to_string(at + 1);
        }
        if (const auto* mission = host_.active_mission())
            if (const auto dash = mission->title.find(" - "); dash != std::string::npos && dash > 0 && id == 1) return mission->title.substr(0, dash);
        return "Skater " + std::to_string(id + 1);
    }
    // The score rows of the objective box: the DPO HUD's title and numbers, then the leaderboard HUD by rank.
public:
    // The results tables for the standings screen (hudComponents/endchallengeoptions): the round's results first when the
    // graph filled them last, then the final standings (TU3: the screen opens on the active block, Next shows the other).
    // ==== career story ==== a team challenge's result (hudComponents/endchallenge_teams, screen 35; session notes
    // team-contests-report.md 4): the FinalResults block's rows 0 / 1 are the TEAMS (place, round score, rounds won), the
    // RoundResults block's rows the player's team's members and its second table the other team's. nullopt: not a team dialog.
    std::optional<assets::EndChallengeTeams> team_results() const {
        if (teams_.empty() || !results_round_active_ || !results_final_.rows[0].set || !results_final_.rows[1].set) return std::nullopt;
        assets::EndChallengeTeams out;
        out.final_results = results_is_final_;
        out.type = results_round_.menu_type;
        const auto members = [&](const std::array<ResultsRow, 12>& rows) {
            std::vector<const ResultsRow*> sorted;
            for (const auto& row : rows) if (row.set) sorted.push_back(&row);
            std::stable_sort(sorted.begin(), sorted.end(), [](const ResultsRow* a, const ResultsRow* b) { return a->place < b->place; });
            return sorted;
        };
        const auto number = [&](const ResultsRow& row) {
            if (out.type == 11) { char text[32]; std::snprintf(text, sizeof text, "#%.1f", static_cast<double>(row.number)); return std::string(text); }
            return assets::leaderboard_hud_value(0, row.score, 0.f);
        };
        for (std::size_t t = 0; t < 2; ++t) {
            auto& team = out.teams[t];
            const auto& summary = results_final_.rows[t];
            team.name = "#" + (!team_names_[t].empty() ? team_names_[t] : t == 0 ? team_name : std::string());
            team.place = summary.place;
            team.score = assets::leaderboard_hud_value(0, summary.score, 0.f);
            team.second = "#" + std::to_string(summary.extra);
            int index = 0;
            for (const auto* row : members(t == 0 ? results_round_.rows : results_round_.second)) {
                std::vector<std::string> cells{"#" + std::to_string(row->place), "#" + skater_name(row->player)};
                if (out.type != 13) cells.push_back(number(*row));
                team.rows.push_back(std::move(cells));
                if (row->player == 0) { out.local_team = static_cast<int>(t); out.local_row = index; }
                ++index;
            }
        }
        return out;
    }
    std::vector<assets::EndChallengeTable> results_tables() const {
        std::vector<assets::EndChallengeTable> tables;
        const auto add = [&](const ResultsBlock& block, int group) {
            assets::EndChallengeTable table;
            table.type = block.menu_type; table.group = group; table.self_rank = block.self_rank; table.title = block.title.empty() ? std::string("#") : block.title;
            table.columns = block.columns;
            for (const auto& row : block.rows)
                if (row.set) {
                    assets::EndChallengeTable::Row out;
                    out.place = row.place; out.name = "#" + skater_name(row.player); out.number = row.number;
                    out.score = row.score < 0 ? std::string("#DNF") : assets::leaderboard_hud_value(0, row.score, 0.f);
                    out.status = row.status;
                    if (row.time >= 0.f) out.time = "#" + assets::HudHomScoringScreen::time_text(row.time); // 0x8265E950 / 0x8265F660: BuildTimeFormatString with hundredths
                    table.rows.push_back(std::move(out));
                }
            std::stable_sort(table.rows.begin(), table.rows.end(), [](const auto& a, const auto& b) { return a.place < b.place; });
            if (!table.rows.empty()) tables.push_back(std::move(table));
        };
        if (results_round_active_) { add(results_round_, 1); add(results_final_, 0); }
        else add(results_final_, 0);
        return tables;
    }
    // The Leaderboard HUD's data (HUD2 component 10) for the game's hud2/leaderboardhud movie; nullopt while it is not shown.
    // `leaderboard_movie`: the game shows that movie, so graph_rows leaves the standings out of the objective box.
    // A 1-Up (the graph `1up`): its result is the throw-down screen (Mission.GetEndMissionThrowDownType 1).
    bool throwdown() const { return activity_ && activity_->graph.name == "1up"; }
    // The DPO HUD's data (HUD2 component 15) for the game's hud2/dpo movie; `dpo_movie`: the game shows it (no text rows).
    bool dpo_movie = false;
    std::optional<assets::DpoHudModel> dpo_model() const {
        if (!component_visible(kDpoHud) || (!dpo_a_ && dpo_title_.empty())) return std::nullopt;
        assets::DpoHudModel model;
        model.title = dpo_title_;
        model.format = dpo_format_;
        model.status = dpo_status_;
        model.first = dpo_a_.value_or(-1.f);
        model.second = dpo_b_.value_or(-1.f);
        if (dpo_second_used_) model.other = dpo_second_;
        return model;
    }
    bool leaderboard_movie = false;
    std::string local_player_name; // the profile name (TU3 PlayersBackEnd name of the local player); empty: "Player"
    // ==== career story ==== team challenges: the save's team name (Progression.GetTeamName), the teammates' names in roster
    // order (TeamData member records), and the game's string table for Localize.ConvertText (key -> text, UTF-8)
    std::string team_name;
    std::vector<std::string> teammate_names;
    std::function<std::optional<std::string>(const std::string& key)> localize;
    std::optional<assets::LeaderboardHudModel> leaderboard_model() const {
        if (!component_visible(kLeaderboardHud) || board_.empty()) return std::nullopt;
        assets::LeaderboardHudModel model;
        model.menu_type = board_type_;
        model.variant = board_variant_; // a string id: the game localizes it
        model.teams = board_teams_ && !teams_.empty();
        model.show_players = board_show_players_;
        if (model.teams)
            for (std::size_t t = 0; t < 2; ++t) {
                auto& team = model.team[t];
                team.number = team_rows_[t].value;
                team.value = static_cast<int>(team.number);
                team.rank = team_rows_[t].rank;
                team.highlight = team_rows_[t].highlight;
                team.name = !team_names_[t].empty() ? team_names_[t] : t == 0 ? team_name : std::string();
            }
        const int players = std::max(board_players_, board_.rbegin()->first + 1);
        for (int id = 0; id < players && id < 8; ++id) { // MAX_PLAYERS_AVAILABLE = 8
            assets::LeaderboardHudModel::Row row;
            const auto it = board_.find(id);
            row.rank = it != board_.end() && it->second.rank > 0 ? it->second.rank : id + 1; // TU3 default rank: slot + 1
            row.number = it != board_.end() ? it->second.value : 0.f;
            row.value = static_cast<int>(row.number);
            row.finished = it != board_.end() && it->second.finished;
            row.name = skater_name(id);
            row.highlight = id == 0; // LeaderboardHUDInit: the local player's row
            row.slot = id;
            if (model.teams)
                if (const auto team = teams_.find(id); team != teams_.end()) row.team = team->second;
            model.rows.push_back(std::move(row));
        }
        return model;
    }
private:
    std::vector<std::string> graph_rows() const {
        std::vector<std::string> rows;
        const auto number = [](float value) {
            const float rounded = std::round(value);
            if (std::abs(value - rounded) < 0.005f) return std::to_string(static_cast<long long>(rounded));
            char text[32];
            std::snprintf(text, sizeof text, "%.2f", value);
            return std::string(text);
        };
        if (component_visible(kDpoHud) && (dpo_a_ || !dpo_title_.empty()) && !dpo_movie) {
            std::string value = dpo_a_ ? number(*dpo_a_) : std::string();
            if (dpo_b_) value += " / " + number(*dpo_b_);
            if (dpo_title_.starts_with('#')) rows.push_back(dpo_title_.substr(1) + (value.empty() ? std::string() : ": " + value));
            else { // a HAL id: the label localizes it when it is the whole text
                if (!dpo_title_.empty()) rows.push_back(dpo_title_);
                if (!value.empty()) rows.push_back(value);
            }
            if (dpo_second_used_) { rows.push_back(dpo_second_.title); rows.push_back(number(dpo_second_.first) + " / " + number(dpo_second_.second)); }
        }
        if (component_visible(kLeaderboardHud) && !board_.empty() && !leaderboard_movie) {
            std::vector<std::pair<int, int>> order; // rank, skater
            for (const auto& [skater, entry] : board_) order.push_back({entry.rank, skater});
            std::sort(order.begin(), order.end());
            const bool letters = activity_ && activity_->graph.name == "1up"; // the value is the number of letters
            for (const auto& [rank, skater] : order) {
                const float value = board_.at(skater).value;
                rows.push_back(skater_name(skater) + ": " + (letters ? std::string("1UP").substr(0, static_cast<std::size_t>(std::clamp(value, 0.f, 3.f))) + std::string(3 - static_cast<std::size_t>(std::clamp(value, 0.f, 3.f)), '-') : number(value)));
            }
        }
        return rows;
    }
    // An argument as the text a message shows: a string as it is, a number without a fraction when it has none.
    static std::string shown(const challenge::Request& r, std::size_t index) {
        if (index >= r.args.size()) return {};
        if (const auto* t = std::get_if<std::string>(&r.args[index])) return *t;
        if (const auto* n = std::get_if<float>(&r.args[index])) {
            if (std::abs(*n - std::round(*n)) < 0.005f) return std::to_string(static_cast<long long>(std::round(*n)));
            char buffer[32];
            std::snprintf(buffer, sizeof buffer, "%.2f", *n);
            return buffer;
        }
        return {};
    }
    static float real(const challenge::Request& r, std::size_t index, float fallback = 0.f) {
        if (index >= r.args.size()) return fallback;
        if (const auto* n = std::get_if<float>(&r.args[index])) return *n;
        return fallback;
    }
    // ==== contests ==== the AI contestants' scores in the rounds where everybody skates at once. TU3: the AI skaters ride their
    // paths and their tricks score through the trick system, i.e. the graph only ever sees each skater's own cMsgSequenceBegin /
    // cMsgSequenceComplete / cMsgAirCompleted / cMsgGrindCompleted and spot-volume trigger messages (contract: session notes
    // graphs\contest-ai-scoring-contract.md). A round with recorded lines does that (contest_ai.hpp). One without (street_dwtn_04,
    // vert_dwtn_03 round 3, vert_ind_01, the *_dwgh_01, no scorer data) has a MODEL (INFERRED, a stand-in) that posts exactly those messages. Scale: the only retail numbers for an AI's round score are the solo rounds'
    // SoloRunAIScoreMin / Max (the script assigns them itself); per second of round time they give a rate per contest family,
    // and a model contestant's round total is rate x RoundTime (best-single rounds: its best sequence). The metric rounds
    // (air height / distance, grind length, metres) have no number in the data: plain plausible ranges.
    struct ContestRound { int variant{}, run_type{}; float time{90.f}, adjust{1.f}; bool cumulative{}; std::vector<std::uint64_t> spots;
        std::vector<std::array<std::uint64_t, 5>> indicators; // (size, kind, GUID, class, key) of each VisualIndicators element
        std::vector<std::string> paths; }; // `Paths`: the recorded lines the AI may ride (AI.FilterPaths), 200 string slots
    std::optional<ContestRound> contest_round(int number) const { // 1-based: ContestRounds[number] of the challenge's local data
        if (!activity_ || !activity_->records.local_data || number < 1) return std::nullopt;
        const auto* list = db_.field(activity_->records.local_data, assets::attrib_hash64("ContestRounds"));
        if (!list || !list->array) return std::nullopt;
        const auto rounds = db_.follow_all(activity_->records.local_data, *list);
        if (static_cast<std::size_t>(number) > rounds.size() || !rounds[static_cast<std::size_t>(number - 1)]) return std::nullopt;
        const auto& record = rounds[static_cast<std::size_t>(number - 1)];
        const auto value = [&](const char* name) { const auto* v = db_.field(record, assets::attrib_hash64(name)); return v && !v->array && !v->raw.empty() ? v : nullptr; };
        // A 4-byte field is an enum / integer when its word is small, else an IEEE float (90.0 = 0x42B40000).
        const auto number_of = [&](const char* name, float fallback) {
            const auto* v = value(name);
            if (!v || v->raw.size() < 4) return fallback;
            // (also a 16-bit value in the high half: RoundTime 90 is stored 00 5A 00 00)
            const auto word = v->as_u32();
            if (word < 0x00100000u) return static_cast<float>(word);
            return (word >> 24) == 0 ? static_cast<float>(word >> 16) : v->as_float();
        };
        ContestRound out;
        out.variant = static_cast<int>(number_of("ContestVariant", 0.f));
        out.run_type = static_cast<int>(number_of("RunType", 0.f));
        if (const auto* time = value("RoundTime"); time && time->raw.size() >= 2) out.time = static_cast<float>(time->raw[0] << 8 | time->raw[1]); // a 16-bit value (vert_ind_01: 15)
        out.adjust = number_of("AIScoreAdjustment", 1.f);
        if (out.adjust <= 0.f) out.adjust = 1.f;
        if (const auto* v = value("CumulativeScoring")) out.cumulative = std::any_of(v->raw.begin(), v->raw.end(), [](std::uint8_t b) { return b != 0; });
        if (const auto* spots = db_.field(record, assets::attrib_hash64("SpotVolumes")); spots && spots->array)
            for (const auto& item : spots->array->items)
                if (item.size() >= 16) {
                    std::uint64_t id = 0;
                    for (std::size_t i = 8; i < 16; ++i) id = id << 8 | item[i];
                    if (id) out.spots.push_back(id);
                }
        if (const auto* list_of = db_.field(record, assets::attrib_hash64("Paths")); list_of && !list_of->array)
            for (std::size_t at = 0; at + 4 <= std::min<std::size_t>(list_of->raw.size(), 800); at += 4) {
                const auto& b = list_of->raw;
                if (auto name = list_of->heap_string(std::uint32_t{b[at]} << 24 | std::uint32_t{b[at + 1]} << 16 | std::uint32_t{b[at + 2]} << 8 | b[at + 3]); !name.empty())
                    out.paths.push_back(std::move(name));
            }
        // the round's VisualIndicators (setup_round: VisualIndicators.AddIndicator(group, CurRound.VisualIndicators[i])): the
        // 80-byte tVisualIndicator records as the objectives' (kind, spline GUID at +16, indicator class / key at +32 / +40)
        if (const auto* shown = db_.field(record, assets::attrib_hash64("VisualIndicators")); shown && shown->array)
            for (const auto& item : shown->array->items) {
                const auto word = [&](std::size_t at) { std::uint64_t v = 0; for (std::size_t i = 0; i < 8 && at + i < item.size(); ++i) v = v << 8 | item[at + i]; return v; };
                out.indicators.push_back({item.size(), item.size() >= 4 ? word(0) >> 32 : 0, word(16), word(32), word(40)});
            }
        return out;
    }
    // ==== contests ==== RunDMOOperations 8255EBE0 (RECOVERED): the challenge's global data holds an array of 24-byte tDMOResetInfo
    // (field 915C7BF8B06D5A58: type +0 = 0 Reset, 1 Clear, 2 Save; trigger volume GUID +16, any loaded challenge group's volume).
    // It runs when the challenge is accepted (OnChallengeAccept 8255FA18) and at each DMO.RunDMOOperations; a restart runs it again
    // when the local data's Bool 53688086474E81EB says so (8255E9E0). CompleteChallenge 8255E968 undoes it.
    void run_dmo_operations() {
        const auto* list = activity_ && activity_->records.global_data ? db_.field(activity_->records.global_data, std::uint64_t{0x915C7BF8B06D5A58ull}) : nullptr;
        if (!list || !list->array) return;
        DmoRequest request;
        for (const auto& item : list->array->items) {
            if (item.size() < 24) continue;
            std::uint64_t guid = 0;
            for (std::size_t k = 16; k < 24; ++k) guid = guid << 8 | item[k];
            const missions::Volume* found = nullptr;
            for (const auto& mission : catalog_->missions)
                for (const auto& volume : mission.volumes)
                    if (!found && volume.id == guid && volume.supported) found = &volume;
            if (found) request.operations.emplace_back(item[3], found);
            else std::cout << "CHALLENGE_BRIDGE " << id_ << ": the volume 0x" << std::hex << guid << std::dec << " of DMO operation " << int(item[3]) << " is not in the catalogue" << std::endl;
        }
        if (trace_) std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] DMO operations: " << request.operations.size() << " of " << list->array->items.size() << std::endl;
        if (request.operations.empty()) return;
        dmo_requests_.push_back(std::move(request));
        dmo_active_ = true;
    }
    void redo_dmo_operations() { // RestartChallenge
        if (const auto* redo = activity_ && activity_->records.local_data ? db_.field(activity_->records.local_data, std::uint64_t{0x53688086474E81EBull}) : nullptr; redo && !redo->array && !redo->raw.empty() && redo->raw.front())
            run_dmo_operations();
    }
    // ==== contests ==== a contestant's start slot (AI.RepositionAI), nullopt when the challenge's group has no such locator
    std::optional<std::array<float, 16>> contest_slot(int id) const {
        const auto* mission = host_.active_mission();
        const auto place = contest_places_.find(id);
        if (!mission || place == contest_places_.end()) return std::nullopt;
        // (a record names a locator that begins with a digit with a leading underscore)
        auto slots = mission->locator_slots.find(place->second.first);
        if (slots == mission->locator_slots.end() && place->second.first.starts_with('_')) slots = mission->locator_slots.find(place->second.first.substr(1));
        if (slots == mission->locator_slots.end() || slots->second.empty()) return std::nullopt;
        return slots->second[std::min(static_cast<std::size_t>(std::max(0, place->second.second)), slots->second.size() - 1)];
    }
    // The rides of `ids` through the coming / running round, from their start slots (contest_ai.hpp).
    void plan_contest(const std::vector<int>& ids) {
        const int number = contest_round();
        const auto* mission = host_.active_mission();
        const auto round = contest_round(number);
        if (!round || !mission || !contest_scoring || contest_big_dir.empty() || round->run_type == 1 || round->run_type == 2) return; // (solo rounds: the script sets the AI scores)
        if (contest_lines_id_ != id_) {
            contest_lines_id_ = id_;
            contest_lines_.reset();
            try { contest_lines_ = living_world::load_challenge_lines(contest_big_dir, id_); }
            catch (const std::exception& e) { std::cout << "CHALLENGE_BRIDGE contest lines: " << e.what() << std::endl; }
        }
        if (!contest_lines_) return;
        std::vector<contest_ai::Contestant> contestants;
        for (const int id : ids)
            if (const auto spot = contest_slot(id); spot && spawned_.contains(id)) {
                contest_ai::Contestant c;
                c.id = id;
                c.at = {(*spot)[12], (*spot)[13], (*spot)[14]};
                c.forward = {(*spot)[8], (*spot)[9], (*spot)[10]};
                read_profile(id, c);
                contestants.push_back(c);
            }
        contest_ai::Round plan;
        plan.paths = round->paths;
        plan.seconds = round->time + 2.f; // (the round clock ends it)
        plan.respawn_at_start = contest_respawn_at_start_;
        plan.trick_types = trick_types_;
        plan.seed = pro_seed_ = pro_seed_ * 1664525u + 1013904223u;
        plan.manuals_connect = [&](const std::array<float, 3>& at) { // run_round: SetManualsAreConnectors(true, id) while he is in a spot volume
            const missions::Point point{at[0], at[1], at[2]};
            for (const auto& volume : mission->volumes)
                if (volume.supported && std::find(round->spots.begin(), round->spots.end(), volume.id) != round->spots.end() && volume.overlaps(point, point, 0.3f, 0.5f, 1.74f)) return true;
            return false;
        };
        for (auto& [id, ride] : contest_ai::plan_round(*contest_lines_, plan, contestants, *contest_scoring)) contest_rides_[id] = std::make_shared<const contest_ai::Ride>(std::move(ride));
        if (ids.size() > 1 && !contest_rides_.empty())
            std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest round " << number << ": " << contest_rides_.size() << " contestant(s) ride recorded lines (" << round->paths.size()
                      << " in the round's list)" << std::endl;
    }
    // How often he lands a trick (RECOVERED: 8245FFD8 from the character's `ai_skater_profiles` record, 82460460): his `ai_characters`
    // record (ai_character: the order is shuffled) names the profile. A player's own team mate, or one without: `default`.
    void read_profile(int id, contest_ai::Contestant& c) const {
        const auto record = ai_character(id);
        if (!record || !character_exists(*record)) return;
        const auto* spec = db_.field(ai_records_.at(*record), std::uint64_t{0x1540C7101EAEF5A6ull});
        const auto profile = spec ? db_.find("data/db/skatercollections", spec->refspec().class_key, spec->refspec().key) : assets::ChallengeDb::Ref{};
        if (!profile) return;
        const auto number = [&](std::uint64_t key, float fallback) { const auto* v = db_.field(profile, key); return v ? v->as_float() : fallback; };
        c.land_percent = {number(0x913D2B5F07880189ull, 100.f), number(0xF83A843573435E6Cull, 90.f), number(0x06025FDC568AA983ull, 75.f)}; // layout +392, +384, +388
        c.land_spin_factor = number(0x1DD7BEA0203DD57Bull, 1.f);
    }
    // Points per second of round time a model contestant totals (low, high), by the challenge's family and district.
    std::pair<float, float> contest_rate() const {
        const std::string& id = id_;
        const auto has = [&](const char* part) { return id.find(part) != std::string::npos; };
        if (has("skp5")) return {500.f, 686.f};
        if (has("dwmc")) return {300.f, 400.f};
        if (has("mmcp") || has("mmcn")) return {48.3f, 68.3f};
        if (has("vert_ind")) return {55.6f, 94.4f};
        if (has("street_ind") || has("demo")) return {83.3f, 166.7f};
        if (has("vert_")) return {44.4f, 66.7f};
        return {22.2f, 38.9f};
    }
    // The round counter follows the graph's states (the bridge sees a state once per tick): a new run_round is the next round;
    // the end states and a new attempt start over.
    void watch_contest_round() {
        if (!activity_ || activity_->graph.name != "contest_shared") return;
        const auto state = activity_->graph.state_name();
        if (state == contest_state_) return;
        contest_state_ = state;
        if (state == "run_round") {
            start_contest_ai();
        } else {
            contest_ai_.clear();
            if (!contest_riding_.empty()) contest_rides_.clear(); // (rides planned in setup_round stay for their run_round)
            contest_riding_.clear();
        }
    }
    void start_contest_ai() {
        contest_ridden_.clear();
        contest_ai_.clear();
        contest_spots_.clear();
        ai_types_.clear();
        const auto round = contest_round(contest_round_);
        contest_run_type_ = round ? round->run_type : 0;
        if (round) contest_spots_ = round->spots;
        if (!round || round->run_type == 1 || round->run_type == 2) return; // solo rounds: the script sets the AI scores itself
        const auto random = [&] { pro_seed_ = pro_seed_ * 1664525u + 1013904223u; return static_cast<float>(pro_seed_ >> 8) / 16777216.f; };
        const auto [low, high] = contest_rate();
        const std::uint64_t start = runtime_.frame();
        const float frames = std::max(10.f, round->time) * 60.f;
        for (const int skater : spawned_) {
            if (skater <= 0) continue;
            if (contest_ride(skater)) { contest_riding_[skater] = {0, start}; continue; } // ==== contests ==== he scores what he rides
            ContestAi ai;
            const int kind = round->variant == 9 || round->variant == 11 ? 1 : round->variant == 7 ? 2 : 0; // air metres, grind metres, sequence points
            if (kind == 0) {
                // posted values are multiplied by AIScoreAdjustment; a best-single round counts one sequence, taken as 0.45 of what
                // a cumulative round of that length totals (INFERRED; the tuning knob of these rounds)
                const float total = (low + (high - low) * random()) * round->time / round->adjust * (round->cumulative ? 1.f : 0.45f);
                const int count = round->cumulative ? 4 : 3;
                float best_at = std::floor(random() * static_cast<float>(count));
                for (int i = 0; i < count; ++i) {
                    const float share = round->cumulative ? (0.8f + 0.4f * random()) / static_cast<float>(count) : (static_cast<float>(i) == best_at ? 1.f : 0.45f + 0.4f * random());
                    ai.events.push_back({start + static_cast<std::uint64_t>(frames * ((static_cast<float>(i) + 0.35f + 0.5f * random()) / static_cast<float>(count))), kind, std::round(total * share)});
                }
            } else {
                // metres: air height 1.2 .. 2.6, air distance 3 .. 7, grind length 6 .. 18 (no retail number exists)
                const float lo = round->variant == 11 ? 1.2f : round->variant == 9 ? 3.f : 6.f, hi = round->variant == 11 ? 2.6f : round->variant == 9 ? 7.f : 18.f;
                for (int i = 0; i < 3; ++i)
                    ai.events.push_back({start + static_cast<std::uint64_t>(frames * ((static_cast<float>(i) + 0.35f + 0.5f * random()) / 3.f)), kind, lo + (hi - lo) * random()});
            }
            contest_ai_[skater] = std::move(ai);
        }
        if (!contest_ai_.empty())
            std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest round " << contest_round_ << ": " << contest_ai_.size() << " model contestant(s), variant " << round->variant
                      << (round->cumulative ? " cumulative" : " best single") << ", " << round->time << " s, AI adjustment " << round->adjust << " (score model; a contestant whose rider is on screen lands it with the rider)" << std::endl;
        for (const auto& i : round->indicators)
            std::cout << "CHALLENGE_BRIDGE contest round " << contest_round_ << " indicator: " << i[0] << " bytes, kind " << i[1] << ", guid 0x" << std::hex << i[2] << " class 0x" << i[3] << " key 0x"
                      << i[4] << std::dec << std::endl;
        // the round's spot volumes (a sequence scores only after the skater entered one): how many the volume watch can test
        if (const auto* mission = host_.active_mission(); mission && !contest_spots_.empty()) {
            std::size_t known = 0, testable = 0, inside = 0;
            const auto at = host_.last_point();
            for (const auto spot : contest_spots_)
                for (const auto& volume : mission->volumes)
                    if (volume.id == spot) {
                        ++known;
                        if (!volume.supported) continue;
                        ++testable;
                        if (volume.overlaps(at, at, 0.3f, 0.5f, 1.74f)) ++inside;
                        std::cout << "CHALLENGE_BRIDGE spot volume 0x" << std::hex << spot << std::dec << ' ' << volume.name << " centre " << volume.center[0] << ',' << volume.center[1] << ','
                                  << volume.center[2] << " half " << volume.half[0] << ',' << volume.half[1] << ',' << volume.half[2] << " | player " << at[0] << ',' << at[1] << ',' << at[2] << std::endl;
                    }
            std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest round " << contest_round_ << ": " << contest_spots_.size() << " spot volume(s), " << known
                      << " in the catalogue, " << testable << " testable, the player inside " << inside << std::endl;
        }
    }
    // ==== contests ==== the messages of what the riding contestants did this frame (82DF0878's order: grind, air, sequence), and
    // where they are for the volume tests (spots, boundary, path end): the plan's place, whatever the screen shows.
    void place_contest_riders() {
        for (const auto& [skater, riding] : contest_riding_) {
            const auto at = contest_rides_.at(skater)->position(static_cast<int>(runtime_.frame() - riding.start));
            riders_[skater] = {at[0], at[1], at[2]};
        }
    }
    void tick_contest_rides() {
        std::erase_if(contest_riding_, [&](const auto& riding) { return pinned_.contains(riding.first); }); // a timed run is over for him
        const float frame = static_cast<float>(runtime_.frame());
        for (auto& [skater, riding] : contest_riding_) {
            const int tick = static_cast<int>(runtime_.frame() - riding.start);
            auto& next = riding.next;
            const auto& events = contest_rides_.at(skater)->events;
            const float id = static_cast<float>(skater);
            for (; next < events.size() && events[next].tick <= tick; ++next) {
                const auto& e = events[next];
                using Kind = contest_ai::Event::Kind;
                if (trace_ && e.kind == Kind::sequence_end)
                    std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest skater " << skater << (e.wiped ? " bails: " : " lands a sequence: ") << e.score << " (" << e.tricks << " tricks)" << std::endl;
                if (e.kind == Kind::sequence_begin) runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceBegin"), {{"PlayerID", id}}});
                else if (e.kind == Kind::sequence_end) {
                    ai_types_[skater] = e.types;
                    runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceComplete"),
                                                     {{"PlayerID", id}, {"SequenceScore", e.score}, {"StartVisualGameTick", frame}, {"StartTick", frame}, {"TotalTrickCount", static_cast<float>(e.tricks)},
                                                      {"StoredTrickCount", static_cast<float>(e.tricks)}, {"Wipedout", e.wiped}, {"UsedSessionMarker", false}, {"StartSimGameTick", frame}}});
                } else if (e.kind == Kind::air) {
                    ai_metric_[skater] = {e.height, e.distance};
                    runtime_.post(challenge::Message{challenge::hash32("cMsgAirCompleted"), {{"PlayerID", id}, {"Wipedout", e.wiped ? 1.f : 0.f}, {"UsedSessionMarker", false}, {"FirstScorableId", 0.f}, {"WasSketchy", false}}});
                } else
                    runtime_.post(challenge::Message{challenge::hash32("cMsgGrindCompleted"),
                                                     {{"PlayerID", id}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"GrindLength", e.distance}, {"PathedSplineID", challenge::U64{0}}, {"LocalSplineID", challenge::U64{0}}}});
            }
        }
    }
    void tick_contest_ai() {
        for (auto& [skater, ai] : contest_ai_) {
            if (ai.next >= ai.events.size()) continue;
            // ==== career story ==== a contestant whose rider is on screen lands his modelled sequence WITH the rider: on a
            // landed line from 6 s before the model's time, or 8 s after it when no line was landed. The amounts stay the
            // model's (the round's data ranges). TU3 scores the AI's own tricks through the trick system: NOT done.
            if (const auto due = ai.events[ai.next].frame; contest_ridden_.contains(skater) && ai.events[ai.next].kind == 0) {
                if (!(rider_landed_.contains(skater) && runtime_.frame() + 360 >= due) && runtime_.frame() < due + 480) continue;
            } else if (runtime_.frame() < due) continue;
            const auto event = ai.events[ai.next++];
            const float id = static_cast<float>(skater);
            if (trace_) std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest skater " << skater << (event.kind == 0 ? " lands a sequence: " : event.kind == 1 ? " lands an air: " : " ends a grind: ") << event.value << std::endl;
            if (event.kind == 0) {
                const float frame = static_cast<float>(runtime_.frame());
                if (!contest_spots_.empty())
                    runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerEnterCollision"), {{"VolumeID", challenge::U64{contest_spots_.front()}}, {"PlayerID", id}}});
                runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceBegin"), {{"PlayerID", id}}});
                runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceComplete"),
                                                 {{"PlayerID", id}, {"SequenceScore", event.value}, {"StartVisualGameTick", frame}, {"StartTick", frame}, {"TotalTrickCount", 3.f},
                                                  {"StoredTrickCount", 3.f}, {"Wipedout", false}, {"UsedSessionMarker", false}, {"StartSimGameTick", frame}}});
                if (!contest_spots_.empty())
                    runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerExitCollision"), {{"VolumeID", challenge::U64{contest_spots_.front()}}, {"PlayerID", id}}});
            } else if (event.kind == 1) {
                ai_metric_[skater] = {event.value, event.value};
                runtime_.post(challenge::Message{challenge::hash32("cMsgAirCompleted"), {{"PlayerID", id}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"FirstScorableId", 0.f}, {"WasSketchy", false}}});
            } else {
                runtime_.post(challenge::Message{challenge::hash32("cMsgGrindCompleted"),
                                                 {{"PlayerID", id}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"GrindLength", event.value}, {"PathedSplineID", challenge::U64{0}}, {"LocalSplineID", challenge::U64{0}}}});
            }
        }
        rider_landed_.clear();
    }
    // ==== 1-Up ==== the pro's run. TU3 plays a recorded pro path (AI.StartPath; the path set by skill level) whose tricks score
    // through the trick system like the player's, times the score bias. The port has no recorded pro lines yet, so the run is
    // a SCORE MODEL (INFERRED, a stand-in): three landed sequences across the run's TimeLimit whose total follows the
    // challenge's own AIPathScoreThreshold* fields (the player's run score above which the graph raises the pro to that level)
    // and the bias the graph set. Each landing completes the pro's objective group (cMsgObjectiveComplete), and
    // Trick.GetCompletedSequenceScore(id) answers with that sequence's score: exactly what the graph reads for the player.
    void start_pro_run(int id) {
        const auto field = [&](const char* name, float fallback) {
            if (!activity_) return fallback;
            for (const auto* records : {&activity_->records.local_data, &activity_->records.global_data})
                if (*records)
                    if (const auto* value = db_.field(*records, assets::attrib_hash64(name)); value && !value->array && value->raw.size() >= 4)
                        return name == std::string_view("TimeLimit") ? value->as_float() : static_cast<float>(value->as_u32());
            return fallback;
        };
        const auto positive = [&](const char* name, float fallback) { const float v = field(name, fallback); return v > 0.f ? v : fallback; };
        const float medium = positive("AIPathScoreThresholdMedium", 750.f), hard = positive("AIPathScoreThresholdHard", 750.f);
        const float very_hard = positive("AIPathScoreThresholdVeryHard", 1300.f), extreme = positive("AIPathScoreThresholdExtreme", 1300.f);
        const int level = ai_level_.contains(id) ? ai_level_[id] : 2;
        const float base = level <= 0 ? 0.55f * medium : level == 1 ? 0.9f * medium : level == 2 ? 0.5f * (hard + very_hard) : level == 3 ? 1.1f * very_hard : 1.25f * extreme;
        const float bias = ai_bias_.contains(id) ? ai_bias_[id] : 1.f;
        const auto random = [&] { pro_seed_ = pro_seed_ * 1664525u + 1013904223u; return static_cast<float>(pro_seed_ >> 8) / 16777216.f; }; // 0..1
        const float total = base * bias * (0.92f + 0.16f * random());
        const float limit = positive("TimeLimit", 20.f);
        ProRun run;
        run.id = id;
        const float share[3] = {0.28f + 0.06f * random(), 0.30f + 0.06f * random(), 0.f};
        const float at[3] = {0.24f, 0.52f, 0.80f};
        for (int i = 0; i < 3; ++i) {
            const float part = i < 2 ? share[i] : 1.f - share[0] - share[1];
            run.landings.push_back({runtime_.frame() + static_cast<std::uint64_t>((at[i] + 0.04f * random()) * limit * 60.f), std::round(total * part)});
        }
        pro_run_ = std::move(run);
        std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] 1-Up opponent " << id << " run: level " << level << " bias " << bias << " target " << std::round(total)
                  << " (score model: no recorded pro lines yet)" << std::endl;
    }
    void tick_pro_run() {
        if (!pro_run_ || pro_run_->next >= pro_run_->landings.size() || runtime_.frame() < pro_run_->landings[pro_run_->next].first) return;
        const float score = pro_run_->landings[pro_run_->next++].second;
        ai_sequence_score_[pro_run_->id] = score;
        for (const auto& group : managers_.groups())
            if (group->activity == activity_ && group->player == pro_run_->id && !group->objectives.empty()) {
                if (trace_) std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] 1-Up opponent " << pro_run_->id << " lands a sequence: " << score << std::endl;
                managers_.complete(*group, 0);
                break;
            }
    }
    static bool boolean(const challenge::Request& r, std::size_t index) {
        if (index >= r.args.size()) return false;
        if (const auto* b = std::get_if<bool>(&r.args[index])) return *b;
        if (const auto* n = std::get_if<float>(&r.args[index])) return *n != 0.f;
        return false;
    }
    static std::string text(const challenge::Request& r, std::size_t index) {
        if (index >= r.args.size()) return {};
        if (const auto* t = std::get_if<std::string>(&r.args[index])) return *t;
        return {};
    }
    void note(const std::string& name) {
        if (not_acted_.insert(name).second) std::cout << "CHALLENGE_HOST not acted on: " << name << std::endl;
    }
    void print(const challenge::Request& r) const {
        std::cout << "CHALLENGE_HOST [" << runtime_.frame() << "] " << r.name << '(';
        bool first = true;
        for (const auto& arg : r.args) {
            if (!first) std::cout << ", ";
            first = false;
            if (const auto* b = std::get_if<bool>(&arg)) std::cout << (*b ? "true" : "false");
            else if (const auto* n = std::get_if<float>(&arg)) std::cout << *n;
            else if (const auto* t = std::get_if<std::string>(&arg)) std::cout << '"' << *t << '"';
            else if (std::holds_alternative<challenge::U64>(arg)) std::cout << "0x" << std::hex << std::get<challenge::U64>(arg).value << std::dec;
            else if (std::holds_alternative<challenge::LightPointer>(arg)) std::cout << "<ptr>";
            else std::cout << "nil";
        }
        std::cout << ')' << std::endl;
    }
    std::optional<float> seconds_of(std::optional<int> timer) const {
        if (!running_ || !timer) return std::nullopt;
        const auto it = runtime_.timers().find(*timer);
        if (it == runtime_.timers().end()) return std::nullopt;
        return static_cast<float>(it->second.frames) * kStep;
    }
    // A 64-bit attribute of the challenge (`self`: the challenges record, its global data, its local data).
    std::optional<std::uint64_t> self_u64(std::string_view name) const {
        if (!activity_) return std::nullopt;
        for (const auto* ref : {&activity_->records.definition, &activity_->records.global_data, &activity_->records.local_data}) {
            if (!*ref) continue;
            const auto* value = db_.field(*ref, name);
            if (!value || value->array || value->raw.size() < 8) continue;
            std::uint64_t out = 0;
            for (int k = 0; k < 8; ++k) out = (out << 8) | value->raw[static_cast<std::size_t>(k)];
            if (out) return out;
        }
        return std::nullopt;
    }

    // Race.StartRaceStats(start location, heat, the player races against Killed It, indicator group) 0x82856708 -> 0x8255FDF0
    void start_race(const challenge::Request& r) {
        race_ = {};
        race_board_ticks_ = 0;
        race_killed_it_.reset();
        const auto heat = race_heat();
        const auto* mission = host_.active_mission();
        if (!heat || !mission) return;
        if (const auto* killed = db_.field(heat, "KilledItTime"); boolean(r, 2) && killed && !killed->array && killed->raw.size() >= 4)
            race_killed_it_ = std::bit_cast<float>(static_cast<std::uint32_t>(big_endian(killed->raw, 0, 4)));
        const auto& start = mission->challenge_start ? mission->challenge_start : mission->start;
        race_start_ = start ? missions::Point{(*start)[12], (*start)[13], (*start)[14]} : host_.last_point();
        race_.start(race_start_, race_points("SplitTimeTriggers"));
    }
    assets::ChallengeDb::Ref race_heat() const { // shortcut: the first heat (every retail race has one), pass the graph's heat when one has more
        const auto* heats = activity_ && activity_->records.local_data ? db_.field(activity_->records.local_data, "RaceHeats") : nullptr;
        if (!heats || !heats->array) return {};
        const auto all = db_.follow_all(activity_->records.local_data, *heats);
        return all.empty() ? assets::ChallengeDb::Ref{} : all.front();
    }
    static std::uint64_t big_endian(std::span<const std::uint8_t> raw, std::size_t at, std::size_t count) {
        std::uint64_t v = 0;
        for (std::size_t i = at; i < at + count && i < raw.size(); ++i) v = v << 8 | raw[i];
        return v;
    }
    missions::Point race_start_{};
    // The race manager's tick 0x82560170 and its HUD update 0x82560468.
    void tick_race() {
        if (!managers_.race_active()) return;
        for (const auto& [id, from] : managers_.racers()) {
            auto& racer = race_.racers[id];
            const auto rider = riders_.find(id);
            racer.position = id == 0 ? host_.last_point() : rider != riders_.end() ? rider->second : race_start_;
            racer.team = from.team; racer.leg = from.leg; racer.split = from.gate;
            racer.finished = from.finished; racer.disconnected = from.disconnected;
            racer.finish_time = from.finish_time;
            racer.timer = seconds_of(from.timer).value_or(0.f);
        }
        race_.tick();
        if (board_teams_) {
            const int leading = race_.leading_team();
            for (int team = 0; team < 2; ++team) team_rows_[static_cast<std::size_t>(team)].rank = team == leading ? 1 : 2;
            const auto me = race_.racers.find(0);
            auto& place = race_killed_it_ ? dpo_second_.first : dpo_a_.emplace();
            place = static_cast<float>(me != race_.racers.end() ? me->second.rank : -1);
            if (race_killed_it_) dpo_second_.second = static_cast<float>(race_.racers.size());
            else dpo_b_ = static_cast<float>(race_.racers.size());
        } else {
            if (race_board_ticks_ >= 30) {
                race_board_ticks_ = 0;
                for (const auto& [id, racer] : race_.racers)
                    board_[id] = {racer.disconnected ? 0.f : racer.finished ? racer.finish_time : racer.gap, racer.rank, racer.finished && !racer.disconnected};
            }
            ++race_board_ticks_;
        }
        if (!race_killed_it_) return;
        float elapsed = 0.f;
        bool all_finished = true;
        for (const auto& [id, from] : managers_.racers())
            if (from.flag) { elapsed += from.finished ? from.finish_time : seconds_of(from.timer).value_or(0.f); all_finished = all_finished && from.finished; }
        const float left = *race_killed_it_ - elapsed;
        dpo_a_ = elapsed;
        dpo_b_ = std::max(left, 0.f);
        dpo_status_ = left < 0.f ? 4 : all_finished ? 3 : left < 10.f ? 1 : 0; // eDPOStatus Off / Success / Close / None
    }

    void new_attempt() {
        centrals_.clear();
        end_dialog_.reset();
        last_modified_.clear();
        won_presented_ = lost_reported_ = killed_presented_ = false;
        sim_paused_ = false;
        inside_.clear();
        camera_skater_ = 0;
        reset_volumes_.clear();
        last_points_.clear();
        nis_queue_.clear();
        nis_playing_ = nis_kill_ = false;
        pro_run_.reset();
        contest_ai_.clear();
        contest_places_.clear();
        contest_rides_.clear();
        contest_riding_.clear();
        contest_round_ = 0;
        contest_state_.clear();
    }

    // An accept the bridge did not cause: a new challenge starts its graph; the same challenge again (the host's own restart)
    // restarts it.
    void watch_accepts() {
        if (running_ && !host_.active_mission()) return abandon("the mission host left the challenge");
        if (host_.accepts() == seen_accepts_) return;
        seen_accepts_ = host_.accepts();
        const auto* mission = host_.active_mission();
        if (!mission) return;
        if (running_ && activity_ && id_ == mission->id) {
            adopt();
            placed_ = true;
            runtime_.restart_main();
            new_attempt();
            redo_dmo_operations();
            std::cout << "CHALLENGE_HOST " << id_ << ": restarted by the host (restartchallenge)" << std::endl;
            return;
        }
        if (running_) abandon("another challenge was accepted");
        start(mission->id);
    }

    void start(const std::string& id) {
        marker_set_blocked_ = marker_use_blocked_ = marker_set_request_ = marker_clear_request_ = false; // (the overrides are the activity's)
        indicator_groups_.clear();
        trigger_indicators_.clear();
        // The graph families the game can answer so far (set_driven_graphs): the others stop where they wait for a message
        // nothing sends yet (a photo's NIS, a race's gates, contest rounds ...), so the host's own flow keeps running them.
        if (const auto* candidate = runtime_.activity(id); candidate && !driven_.empty() && !driven_.contains(candidate->graph.name)) {
            std::cout << "CHALLENGE_HOST " << id << ": retail state graph " << candidate->graph.name << " is not driven by the game yet; the host's own challenge flow runs" << std::endl;
            host_.set_retail_graph(false);
            return;
        }
        if (!runtime_.start_main(id)) {
            std::cout << "CHALLENGE_HOST " << id << ": no retail state graph; the host's own challenge flow runs" << std::endl;
            host_.set_retail_graph(false);
            return;
        }
        activity_ = runtime_.activity(id);
        if (!activity_) return;
        id_ = id;
        running_ = true;
        // ==== manuals connect ==== RECOVERED (TU3 8256C840, the activity's start): a challenge whose global data sets the Bool
        // Hash_0661A17AA0E5C774 (no name string in the data) puts it in every player's row byte +0x74, the scoring's
        // manuals_are_connectors; one that does not leaves it (true). Own the Spot sets false: a landed trick banks after its
        // landing even into a manual (missions/challenge_data.hpp ChallengeDatabase::manuals_are_connectors).
        manuals_connect_ = true;
        if (activity_->records.global_data)
            if (const auto* v = db_.field(activity_->records.global_data, std::uint64_t{0x0661A17AA0E5C774ull}); v && !v->array && !v->raw.empty())
                manuals_connect_ = v->raw.front() != 0;
        finished_.reset();
        accumulator_ = 0.f;
        pinned_.clear();
        spawned_.clear();
        started_.clear();
        teams_.clear(); team_rows_ = {}; team_names_ = {}; board_teams_ = false; results_is_final_ = false;
        { // ==== mission characters ==== (ai_character)
            const auto flag = [&](std::uint64_t key, bool otherwise) {
                const auto* v = activity_->records.global_data ? db_.field(activity_->records.global_data, key) : nullptr;
                return v && !v->array && !v->raw.empty() ? v->raw.front() != 0 : otherwise;
            };
            goofy_vs_regular_ = challenge::goofy_vs_regular(db_, activity_->records.global_data);
            competitor_order_.clear();
            if (goofy_vs_regular_ || (!flag(0x68341E15DD55A179ull, false) && flag(0xDE4FA13F38FB5D7Dull, true))) {
                const auto list = !goofy_vs_regular_ ? assets::attrib_hash64("Competitors") : player_regular ? challenge::kRegularTeam : challenge::kGoofyTeam;
                competitor_order_.resize(challenge::competitor_names(db_, activity_->records.global_data, list).size());
                std::iota(competitor_order_.begin(), competitor_order_.end(), std::size_t{0});
                std::shuffle(competitor_order_.begin(), competitor_order_.end(), std::mt19937(random_ ? static_cast<std::uint32_t>((*random_)()) : pro_seed_));
            }
        }
        components_.clear();
        hud_timer_.reset();
        hud_countdown_.reset();
        pause_menu_ = true;
        was_wiping_ = false;
        new_attempt();
        placed_ = true; // the accept placed the player at the challenge's start
        // TU3 (cTriggerVolumeMessageGroup::Update 0x82DD70E8) tests the player against EVERY trigger volume of the "Challenge"
        // group of the loaded arenas, whatever challenge runs; the graphs compare VolumeID with their own fields
        // (ChallengeBoundary, PhotoChallengeBoundary, OTSTriggerBoundary, FTLEndVolume ...). Here: the volumes the catalogue
        // holds for this challenge (the ones its records reference).
        player_volumes_.clear();
        if (const auto* mission = host_.active_mission())
            for (const auto& volume : mission->volumes)
                if (volume.supported && volume.id) player_volumes_.push_back(volume.id);
        host_.set_retail_graph(true);
        adopt();
        run_dmo_operations();
        std::cout << "CHALLENGE_HOST " << id << ": retail state graph " << activity_->graph.name << " started" << std::endl;
    }

    void adopt() {
        adopted_ = host_.objective_runtime();
        if (activity_) managers_.adopt(*activity_, adopted_);
    }

    // The game left the challenge without the graph (a map teleport, travel): terminatechallenge, no result.
    void abandon(std::string_view why) {
        std::cout << "CHALLENGE_HOST " << id_ << ": " << why << " (terminatechallenge)" << std::endl;
        if (activity_) {
            managers_.adopt(*activity_, nullptr);
            runtime_.terminate(*activity_);
            runtime_.update(); // the pending reset
        }
        stop();
    }

    void world_script(std::uint64_t guid, const std::string& command) {
        const auto* placed = host_.world_script_placement(guid);
        if (!placed) return note("WorldScriptCommand");
        if (const auto chunk = world_script_chunk(db_, placed->graph, command); !chunk.empty())
            host_.run_world_script(guid, command, chunk, [&](const std::string& shape) -> std::uint64_t {
                const auto spline = db_.find("data/db/skatercollections", "ribbon_spline", shape);
                const auto* id = spline ? db_.field(spline, 0x1AFE1B981FB92727ull) : nullptr;
                std::uint64_t value = 0;
                if (id && id->raw.size() >= 8) for (std::size_t i = 0; i < 8; ++i) value = value << 8 | id->raw[i];
                return value;
            });
    }

    void stop() {
        trick_types_.fill(true); // ==== contests ==== the activity's end: every type scores again (82D5B5C8)
        if (std::exchange(dmo_active_, false)) dmo_requests_.push_back({true, {}});
        running_ = false;
        host_.clear_world_scripts();
        manuals_connect_ = true; // ==== manuals connect ==== the activity's end (TU3 8256CAB0): every row back to true
        adopted_ = nullptr;
        finished_.reset();
        host_.set_graph_timer(std::nullopt);
        host_.set_retail_graph(false);
        pinned_.clear();
        components_.clear();
        sim_paused_ = false;
        pause_menu_ = true;
    }

    void tick() {
        if (!activity_) return stop();
        if (host_.objective_runtime() != adopted_) adopt();
        // ---- the game's messages ----
        // cMsgWipeout {PlayerID, IsAPhysicsTeleport} (7BC66040): the local player bailed.
        const bool wiping = host_.wiping();
        if (wiping && !was_wiping_)
            runtime_.post(challenge::Message{challenge::hash32("cMsgWipeout"), {{"PlayerID", 0.f}, {"IsAPhysicsTeleport", false}}});
        was_wiping_ = wiping;
        // The player's scoring events (the simulation's messages; fields as the exporters name them). cMsgSequenceComplete's
        // Wipedout and every UsedSessionMarker are booleans (the scripts test them for truth); cMsgAirCompleted's and
        // cMsgGrindCompleted's Wipedout is a NUMBER (contest_shared tests `== 0`, skate `== 1`).
        const auto feed = host_.take_graph_feed();
        const float sim_frame = static_cast<float>(runtime_.frame());
        if (feed.sequence_begin) runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceBegin"), {{"PlayerID", 0.f}}});
        if (feed.air_completed) // Wipedout (82DF0878: +9862 == 0): he bailed before the air was rewarded; a contest's air rounds do not count it
            runtime_.post(challenge::Message{challenge::hash32("cMsgAirCompleted"), {{"PlayerID", 0.f}, {"Wipedout", feed.air_wiped ? 1.f : 0.f}, {"UsedSessionMarker", false}, {"FirstScorableId", 0.f}, {"WasSketchy", false}}});
        if (feed.grind_completed)
            runtime_.post(challenge::Message{challenge::hash32("cMsgGrindCompleted"),
                                             {{"PlayerID", 0.f}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"GrindLength", feed.grind_length}, {"PathedSplineID", challenge::U64{0}}, {"LocalSplineID", challenge::U64{0}}}});
        // Trick.GetCompletedSequenceScore / grind distance: the totals of the sequence that just ended (the Own the Lot
        // accumulation and simultaneous-trick graphs read them while handling the objective message of the same tick).
        if (feed.air_completed) { last_air_height_ = feed.air_height; last_air_distance_ = feed.air_distance; }
        if (feed.grind_completed) last_grind_ = feed.grind_length;
        if (feed.sequence_complete) { last_sequence_score_ = feed.sequence_score; last_sequence_grind_ = feed.sequence_grind; sequence_types_ = feed.sequence_types; }
        if (feed.sequence_complete)
            runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceComplete"),
                                             {{"PlayerID", 0.f}, {"SequenceScore", feed.sequence_score}, {"StartVisualGameTick", sim_frame}, {"StartTick", sim_frame},
                                              {"TotalTrickCount", static_cast<float>(feed.sequence_tricks)}, {"StoredTrickCount", static_cast<float>(std::min(feed.sequence_tricks, 4))}, // (the last four are kept, 82DA48B8)
                                              {"Wipedout", feed.sequence_wiped}, {"UsedSessionMarker", feed.sequence_marker}, {"StartSimGameTick", sim_frame}}});
        if (feed.wipeout_over) runtime_.post(challenge::Message{challenge::hash32("cMsgWipeoutOver"), {{"PlayerID", 0.f}}});
        if (feed.set_marker) runtime_.post(challenge::Message{challenge::hash32("cMsgSetMarker"), {{"PlayerID", 0.f}}});
        if (feed.use_marker) runtime_.post(challenge::Message{challenge::hash32("cMsgUseMarker"), {{"PlayerID", 0.f}}});
        // cMsgTriggerEnterCollision / cMsgTriggerExitCollision {VolumeID, PlayerID}: the leader (AI 1) reaching FTLEndVolume, the
        // player crossing the challenge's boundary volumes (a point in the authored box stands in for the physics trigger).
        const auto* mission = host_.active_mission();
        if (host_.take_leader_arrival() && mission && mission->follow_end_volume_id)
            runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerEnterCollision"), {{"VolumeID", challenge::U64{*mission->follow_end_volume_id}}, {"PlayerID", 1.f}}});
        if (mission) {
            // TU3's tester is the skater's box (0.29 m wide, 1.74 m tall from the feet), not a point: a point at deck height
                        // drops out of a volume whose floor is at ground level. HOST stand-in: the same swept capsule the objective
                        // predicates use (radius 0.3 m, 0.5 m under to 1.74 m over the tracked point).
            const auto test = [&](int player, const missions::Point& at) {
                const auto before = last_points_.find(player);
                missions::Point from = before == last_points_.end() ? at : before->second;
                const float jump[3]{at[0] - from[0], at[1] - from[1], at[2] - from[2]};
                if (jump[0] * jump[0] + jump[1] * jump[1] + jump[2] * jump[2] > 25.f) from = at; // a teleport is not a path through the volumes between
                last_points_[player] = at;
                for (const auto id : player_volumes_)
                    for (const auto& volume : mission->volumes) {
                        if (volume.id != id || !volume.supported) continue;
                        const bool inside = volume.overlaps(from, at, 0.3f, 0.5f, 1.74f);
                        const auto key = std::make_pair(player, id);
                        const auto known = inside_.find(key);
                        if (known == inside_.end()) {
                            inside_[key] = inside;
                            // the player's first sample only records where he stands, but not in a volume the graph reset
                            if (!inside || (player == 0 && !reset_volumes_.count(id))) continue;
                        } else if (known->second == inside) {
                            continue;
                        } else {
                            known->second = inside;
                        }
                        if (player == 0)
                            std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] player " << (inside ? "enters" : "leaves") << " volume 0x" << std::hex << id << std::dec << std::endl;
                        runtime_.post(challenge::Message{challenge::hash32(inside ? "cMsgTriggerEnterCollision" : "cMsgTriggerExitCollision"),
                                                         {{"VolumeID", challenge::U64{id}}, {"PlayerID", static_cast<float>(player)}}});
                    }
            };
            place_contest_riders();
            test(0, host_.last_point());
            for (const auto& [player, rider] : riders_) test(player, rider);
        }
        tick_race();
        // ---- one frame of the challenge system ----
        managers_.sync();
        managers_.update();
        tick_pro_run();
        tick_contest_rides();
        tick_contest_ai();
        runtime_.update();
        watch_contest_round();
        if (state_logged_ != activity_->graph.current) {
            state_logged_ = activity_->graph.current;
            std::cout << "CHALLENGE_GRAPH [" << runtime_.frame() << "] " << id_ << " state " << activity_->graph.state_name() << std::endl;
        }
        host_.set_graph_timer(component_visible(kTimerHud) ? timer_seconds() : std::nullopt);
        {
            auto rows = graph_rows();
            if (trace_ && rows != shown_rows_) {
                std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] score rows:";
                for (const auto& row : rows) std::cout << " [" << row << ']';
                std::cout << std::endl;
                shown_rows_ = rows;
            }
            host_.set_graph_rows(std::move(rows));
        }
        host_.set_graph_distance_meter(component_visible(kDistanceMeter));
        if (finished_) {
            const int type = *finished_;
            managers_.adopt(*activity_, nullptr);
            if (type == 1 || type == 2) {
                if (!won_presented_) host_.graph_won(type == 2);
                host_.graph_completed(type == 2);
            } else {
                host_.graph_abandoned();
            }
            reported_ = type;
            std::cout << "CHALLENGE_HOST " << id_ << ": Challenge.CompleteChallenge " << (type == 2 ? "Killed" : type == 1 ? "Owned" : "Abandoned") << std::endl;
            stop();
        }
    }
    std::uint64_t state_logged_{};
};

} // namespace skate3::viewer::host
